#include "ConsoleWidget.h"
#include "common/FilePaths.h"
#include "common/Helpers.h"
#include "common/ShortcutManager.h"
#include "common/SvgIconEngine.h"
#include "common/theme/TouchScrollController.h"
#include "core/Iaito.h"
#include "ui_ConsoleWidget.h"
#include <iostream>
#include <QAction>
#include <QCompleter>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QProcess>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStringListModel>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUuid>

#ifdef Q_OS_WIN
#include <io.h>
#include <qt_windows.h>
#define dup2 _dup2
#define dup _dup
#define fileno _fileno
#define fdopen _fdopen
#define PIPE_SIZE 65536 // Match Linux size
#define PIPE_NAME "\\\\.\\pipe\\iaitooutput-%1"
#else
#include <signal.h>
#include <unistd.h>
#define PIPE_READ (0)
#define PIPE_WRITE (1)
#define STDIN_PIPE_NAME "%1/iaito-stdin-%2"
#endif

#define CONSOLE_R2_INPUT ("R2 Console")
#define CONSOLE_DEBUGEE_INPUT ("Debugee Input")

static const int invalidHistoryPos = -1;

static const char *consoleWrapSettingsKey = "console.wrap";

#if QT_CONFIG(process) && !defined(Q_OS_IOS) && !defined(Q_OS_ANDROID)
static constexpr bool shellCommandsSupported = true;
#else
static constexpr bool shellCommandsSupported = false;
#endif

#if QT_CONFIG(process)
static constexpr int shellTimeoutSeconds = 30;
static constexpr int shellOutputLimitKiB = 256;
static constexpr int shellOutputLineLimit = 4096;

class ConsoleProcess : public QProcess
{
public:
    enum class Kind { PackageManager, Shell };

    ConsoleProcess(QObject *parent, Kind kind)
        : QProcess(parent)
        , isShell(kind == Kind::Shell)
    {
        setProcessChannelMode(QProcess::MergedChannels);
        setStandardInputFile(QProcess::nullDevice());
        if (!isShell) {
            return;
        }
#ifdef Q_OS_WIN
        setCreateProcessArgumentsModifier([this](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW | CREATE_SUSPENDED;
            processInformation = args->processInformation;
        });
        connect(this, &QProcess::started, this, [this]() {
            // Assign the interpreter before it can launch any child processes.
            job = CreateJobObjectW(nullptr, nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!job
                || !SetInformationJobObject(
                    job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
                || !AssignProcessToJobObject(job, processInformation->hProcess)
                || ResumeThread(processInformation->hThread) == DWORD(-1)) {
                stopShell(ConsoleWidget::tr("Could not start the shell in an isolated job."));
            }
        });
#elif QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#elif QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        setChildProcessModifier(&startSession);
#endif
    }

    ~ConsoleProcess() override
    {
        if (isShell) {
            killShell();
        }
#ifdef Q_OS_WIN
        if (job) {
            CloseHandle(job);
        }
#endif
    }

    void stopShell(const QString &message)
    {
        if (state() != QProcess::NotRunning && stopMessage.isEmpty()) {
            stopMessage = message;
            killShell();
        }
    }

    const bool isShell;
    QByteArray pendingOutput;
    int remainingOutputBytes = shellOutputLimitKiB * 1024;
    QString stopMessage;

private:
    void killShell()
    {
        if (state() == QProcess::NotRunning) {
            return;
        }
#ifdef Q_OS_WIN
        if (job) {
            TerminateJobObject(job, 1);
        }
#else
        // The session has its own process group, including foreground pipelines.
        const auto pid = static_cast<pid_t>(processId());
        if (pid > 0 && ::kill(-pid, SIGKILL) == 0) {
            return;
        }
#endif
        kill();
    }

#ifdef Q_OS_WIN
    HANDLE job = nullptr;
    PROCESS_INFORMATION *processInformation = nullptr;
#elif QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
    static void startSession()
    {
        if (::setsid() == -1) {
            ::_exit(126);
        }
    }

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    void setupChildProcess() override
    {
        if (isShell) {
            startSession();
        }
    }
#endif
#endif
};
#endif

static const char *refreshAllCommandPrefixes[] = {
    "/",
    ".",
    "C",
    "aa",
    "af",
    "avg",
    "m ",
    "m-",
    "o",
    "w",
};

static bool consoleCommandRefreshesAll(const QString &command)
{
    for (QString subcommand : command.split(QLatin1Char(';'))) {
        subcommand = subcommand.trimmed();
        if (subcommand.startsWith(QLatin1Char('\''))) {
            subcommand = subcommand.mid(1).trimmed();
        }
        for (const char *prefix : refreshAllCommandPrefixes) {
            if (subcommand.startsWith(QLatin1String(prefix))) {
                return true;
            }
        }
    }
    return false;
}

ConsoleWidget::ConsoleWidget(MainWindow *main)
    : IaitoDockWidget(main)
    , ui(new Ui::ConsoleWidget)
    , debugOutputEnabled(true)
    , maxHistoryEntries(1000)
    , lastHistoryPosition(invalidHistoryPos)
    , completer(nullptr)
    , historyUpShortcut(nullptr)
    , historyDownShortcut(nullptr)
{
    ui->setupUi(this);
    TouchScrollController::enableTextZoom(ui->outputTextEdit);

    // Adjust console lineedit
    ui->r2InputLineEdit->setTextMargins(10, 0, 0, 0);
    ui->debugeeInputLineEdit->setTextMargins(10, 0, 0, 0);

    setupFont();

    // Adjust text margins of consoleOutputTextEdit
    QTextDocument *console_docu = ui->outputTextEdit->document();
    console_docu->setDocumentMargin(10);
    ui->outputTextEdit->setMaximumBlockCount(5000);

    QAction *toggleConsole = toggleViewAction();
    ShortcutMgr()->bindAction("console.toggle", toggleConsole);
    connect(toggleConsole, &QAction::triggered, this, [this, toggleConsole]() {
        if (toggleConsole->isChecked()) {
            widgetToFocusOnRaise()->setFocus();
        }
    });

    QAction *actionClear = new QAction(tr("Clear Output"), this);
    connect(actionClear, &QAction::triggered, ui->outputTextEdit, &QPlainTextEdit::clear);
    addAction(actionClear);

    // Ctrl+l to clear the output
    ShortcutMgr()->bindAction("console.clearOutput", actionClear);
    actionClear->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    actions.append(actionClear);

    actionWrapLines = new QAction(tr("Wrap Lines"), ui->outputTextEdit);
    actionWrapLines->setCheckable(true);
    setWrap(QSettings().value(consoleWrapSettingsKey, true).toBool());
    connect(actionWrapLines, &QAction::triggered, this, [this](bool checked) { setWrap(checked); });
    actions.append(actionWrapLines);

    // Completion
    completionActive = false;
    completer = new QCompleter(&completionModel, this);
    completer->setMaxVisibleItems(20);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchStartsWith);
    ui->r2InputLineEdit->setCompleter(completer);

    connect(ui->r2InputLineEdit, &QLineEdit::textEdited, this, &ConsoleWidget::updateCompletion);
    updateCompletion();

    // Set console output context menu
    ui->outputTextEdit->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(
        ui->outputTextEdit,
        &QWidget::customContextMenuRequested,
        this,
        &ConsoleWidget::showCustomContextMenu);

    // Esc clears r2InputLineEdit and debugeeInputLineEdit (like OmniBar)
    QShortcut *r2_clear_shortcut
        = ShortcutMgr()->registerShortcut("console.clearInput", ui->r2InputLineEdit);
    connect(r2_clear_shortcut, &QShortcut::activated, this, &ConsoleWidget::clear);
    r2_clear_shortcut->setContext(Qt::WidgetShortcut);

    QShortcut *debugee_clear_shortcut
        = ShortcutMgr()->registerShortcut("console.clearInput", ui->debugeeInputLineEdit);
    connect(debugee_clear_shortcut, &QShortcut::activated, this, &ConsoleWidget::clear);
    debugee_clear_shortcut->setContext(Qt::WidgetShortcut);

    // Up and down arrows show history
    historyUpShortcut = ShortcutMgr()->registerShortcut("console.historyPrev", ui->r2InputLineEdit);
    connect(historyUpShortcut, &QShortcut::activated, this, &ConsoleWidget::historyPrev);
    historyUpShortcut->setContext(Qt::WidgetShortcut);

    historyDownShortcut
        = ShortcutMgr()->registerShortcut("console.historyNext", ui->r2InputLineEdit);
    connect(historyDownShortcut, &QShortcut::activated, this, &ConsoleWidget::historyNext);
    historyDownShortcut->setContext(Qt::WidgetShortcut);

    QShortcut *completionShortcut
        = ShortcutMgr()
              ->registerShortcut("console.complete", ui->r2InputLineEdit, Qt::WidgetShortcut);
    connect(completionShortcut, &QShortcut::activated, this, &ConsoleWidget::triggerCompletion);

    connect(ui->r2InputLineEdit, &QLineEdit::editingFinished, this, &ConsoleWidget::disableCompletion);

    connect(Config(), &Configuration::fontsUpdated, this, &ConsoleWidget::setupFont);

    connect(
        ui->inputCombo,
        static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
        this,
        &ConsoleWidget::onIndexChange);

    languageButton = new QToolButton(this);
    languageButton->setObjectName(QStringLiteral("consoleLanguageButton"));
    languageButton->setFocusPolicy(Qt::NoFocus);
    languageButton->setMinimumWidth(64);
    languageButton->setStyleSheet(QStringLiteral(
        "QToolButton#consoleLanguageButton { background: palette(base);"
        " border: 1px solid palette(mid); border-radius: 4px; padding: 1px 8px; }"));
    ui->gridLayout->addWidget(languageButton, 0, 0);
    connect(languageButton, &QToolButton::clicked, this, [this]() {
        if (!commandTask.isNull()) {
            return;
        }
        Language next = Language::R2;
        if (language == Language::R2) {
            next = Language::JavaScript;
        } else if (language != Language::Shell && shellCommandsSupported) {
            next = Language::Shell;
        }
        if (language == Language::JavaScript) {
            for (const auto &plugin : Core()->getRCorePluginDescriptions()) {
                if (plugin.name == QStringLiteral("r2xsql")) {
                    next = Language::Sql;
                    break;
                }
            }
        }
        setLanguage(next);
        ui->r2InputLineEdit->setFocus(Qt::OtherFocusReason);
    });
    setLanguage(Language::R2);

    connect(Core(), &IaitoCore::debugTaskStateChanged, this, [this]() {
        languageButton->setVisible(!Core()->isRedirectableDebugee());
        if (Core()->isRedirectableDebugee()) {
            ui->inputCombo->setVisible(true);
        } else {
            ui->inputCombo->setVisible(false);
            // Return to the r2 console
            ui->inputCombo->setCurrentIndex(ui->inputCombo->findText(CONSOLE_R2_INPUT));
        }
    });

    completer->popup()->installEventFilter(this);

    if (Config()->getOutputRedirectionEnabled()) {
        redirectOutput();
    }
}

ConsoleWidget::~ConsoleWidget()
{
#if QT_CONFIG(process)
    if (consoleProcess) {
        // QProcess may emit signals while its destructor waits for the child to exit.
        consoleProcess->disconnect();
        delete consoleProcess;
    }
#endif
#ifndef Q_OS_WIN
    ::close(stdinFile);
    remove(stdinFifoPath.toStdString().c_str());
#endif
}

bool ConsoleWidget::eventFilter(QObject *obj, QEvent *event)
{
    if (completer && obj == completer->popup() &&
        // disable up/down shortcuts if completer is shown
        (event->type() == QEvent::Type::Show || event->type() == QEvent::Type::Hide)) {
        bool enabled = !completer->popup()->isVisible();
        if (historyUpShortcut) {
            historyUpShortcut->setEnabled(enabled);
        }
        if (historyDownShortcut) {
            historyDownShortcut->setEnabled(enabled);
        }
    }
    return false;
}

QWidget *ConsoleWidget::widgetToFocusOnRaise()
{
    return ui->r2InputLineEdit;
}

void ConsoleWidget::setupFont()
{
    ui->outputTextEdit->setFont(Config()->getSmallFont());
}

void ConsoleWidget::addOutput(const QString &msg)
{
    ui->outputTextEdit->appendPlainText(msg);
    scrollOutputToEnd();
}

void ConsoleWidget::addDebugOutput(const QString &msg)
{
    if (debugOutputEnabled) {
        ui->outputTextEdit->appendHtml("<font color=\"red\"> [DEBUG]:\t" + msg + "</font>");
        scrollOutputToEnd();
    }
}

void ConsoleWidget::focusInputLineEdit()
{
    ui->r2InputLineEdit->setFocus();
}

void ConsoleWidget::removeLastLine()
{
    ui->outputTextEdit->setFocus();
    QTextCursor cur = ui->outputTextEdit->textCursor();
    ui->outputTextEdit->moveCursor(QTextCursor::End, QTextCursor::MoveAnchor);
    ui->outputTextEdit->moveCursor(QTextCursor::StartOfLine, QTextCursor::MoveAnchor);
    ui->outputTextEdit->moveCursor(QTextCursor::End, QTextCursor::KeepAnchor);
    ui->outputTextEdit->textCursor().removeSelectedText();
    ui->outputTextEdit->textCursor().deletePreviousChar();
    ui->outputTextEdit->setTextCursor(cur);
}

void ConsoleWidget::setLanguage(Language language)
{
    if (this->language == Language::Shell || language == Language::Shell) {
        invalidateHistoryPosition();
    }
    this->language = language;
    switch (language) {
    case Language::R2:
        languageButton->setText(QStringLiteral("r2"));
        ui->r2InputLineEdit->setPlaceholderText(tr(" Type \"?\" for help"));
        break;
    case Language::JavaScript:
        languageButton->setText(QStringLiteral("js"));
        ui->r2InputLineEdit->setPlaceholderText(tr(" Type r2js expression here"));
        break;
    case Language::Sql:
        languageButton->setText(QStringLiteral("sql"));
        ui->r2InputLineEdit->setPlaceholderText(tr(" Type SQL statement here"));
        break;
    case Language::Shell:
        languageButton->setText(QStringLiteral("sh"));
        ui->r2InputLineEdit->setPlaceholderText(tr(" Type a system command"));
        break;
    }
    languageButton->setToolTip(tr("Click to switch console language"));
    disableCompletion();
}

void ConsoleWidget::executeCommand(const QString &input)
{
    if (!commandTask.isNull() || consoleProcess) {
        return;
    }
    if (input == "clear" || input == "cls") {
        ui->outputTextEdit->clear();
        this->clear();
        return;
    }
    if (language == Language::Shell) {
        addOutput(QStringLiteral("sh> ") + input);
        historyAdd(input);
        runShellCommand(input);
        return;
    }
    const QString prompt = language == Language::R2
                               ? QStringLiteral("]> ")
                               : QStringLiteral("]%1> ").arg(languageButton->text());
    QString cmd_line = "[" + RAddressString(Core()->getOffset()) + prompt + input;
    addOutput(cmd_line);

    const QString trimmed = input.trimmed();
    if (language == Language::R2 && trimmed.startsWith(QLatin1String("r2pm"))
        && (trimmed.size() == 4 || trimmed.at(4).isSpace() || trimmed.at(4) == QLatin1Char('-'))) {
        historyAdd(input);
        runPackageManager(trimmed.mid(4));
        return;
    }

    ui->r2InputLineEdit->setEnabled(false);
    QString command = input;
    if (language == Language::JavaScript) {
        command = QStringLiteral("js base64:") + QString::fromLatin1(input.toUtf8().toBase64());
    } else if (language == Language::Sql) {
        command = QStringLiteral("b64:'")
                  + QString::fromLatin1((QStringLiteral("sql ") + input).toUtf8().toBase64());
    }
    RVA oldOffset = Core()->getOffset();
    bool refreshAll = language != Language::R2 || consoleCommandRefreshesAll(command);
    bool isPiped = language == Language::R2 && command.contains(">");
#if MONOTHREAD
    QString result;
    if (isPiped) {
        result = Core()->cmd(command.toStdString().c_str());
    } else {
        result = Core()->cmdHtml(command.toStdString().c_str());
    }
    if (oldOffset != Core()->getOffset()) {
        Core()->updateSeek();
    }
    if (refreshAll) {
        Core()->triggerRefreshAll();
    }
    ui->outputTextEdit->appendHtml(result);
    scrollOutputToEnd();
    historyAdd(input);
    commandTask.clear();
    ui->r2InputLineEdit->setEnabled(true);
    ui->r2InputLineEdit->setFocus();
#else
    commandTask = QSharedPointer<CommandTask>(
        new CommandTask(command, CommandTask::ColorMode::MODE_256, true));
    connect(
        commandTask.data(),
        &CommandTask::finished,
        this,
        [this, input, oldOffset, refreshAll](const QString &result) {
            ui->outputTextEdit->appendHtml(result);
            scrollOutputToEnd();
            historyAdd(input);
            commandTask.clear();
            ui->r2InputLineEdit->setEnabled(true);
            ui->r2InputLineEdit->setFocus();

            if (oldOffset != Core()->getOffset()) {
                Core()->updateSeek();
            }
            if (refreshAll) {
                Core()->triggerRefreshAll();
            }
        });

    Core()->getAsyncTaskManager()->start(commandTask);
#endif
}

void ConsoleWidget::runPackageManager(const QString &arguments)
{
#if QT_CONFIG(process)
    const QString executable = Iaito::findRadareTool(QStringLiteral("r2pm"));
    if (executable.isEmpty()) {
        addOutput(tr("Could not find r2pm. Install the radare2 command-line tools."));
        return;
    }

    QStringList args;
    int count = 0;
    char **argv = r_str_argv(arguments.toUtf8().constData(), &count);
    if (!argv) {
        addOutput(tr("Could not read the r2pm arguments."));
        return;
    }
    for (int i = 0; i < count; ++i) {
        args.append(QString::fromUtf8(argv[i]));
    }
    r_str_argv_free(argv);

    auto *process = new ConsoleProcess(this, ConsoleProcess::Kind::PackageManager);
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(
        QStringLiteral("PATH"),
        QFileInfo(executable).absolutePath() + QDir::listSeparator() + environment.value("PATH"));
    process->setProcessEnvironment(environment);
    runConsoleProcess(process, executable, args);
#else
    Q_UNUSED(arguments);
    addOutput(tr("This iaito build cannot run r2pm."));
#endif
}

void ConsoleWidget::runShellCommand(const QString &input)
{
#if QT_CONFIG(process)
#ifdef Q_OS_WIN
    wchar_t systemDir[MAX_PATH];
    const auto length = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        addOutput(tr("Could not locate cmd.exe."));
        return;
    }
#endif
    auto *process = new ConsoleProcess(this, ConsoleProcess::Kind::Shell);
#ifdef Q_OS_WIN
    process->setNativeArguments(QStringLiteral("/D /S /C \"%1\"").arg(input));
    const QString program = QString::fromWCharArray(systemDir, length) + QStringLiteral("/cmd.exe");
    runConsoleProcess(process, program, {});
#else
    runConsoleProcess(process, QStringLiteral("/bin/sh"), {QStringLiteral("-c"), input});
#endif
#else
    Q_UNUSED(input);
#endif
}

#if QT_CONFIG(process)
void ConsoleWidget::runConsoleProcess(
    ConsoleProcess *process, const QString &program, const QStringList &args)
{
    consoleProcess = process;
    const QIcon executeIcon = ui->execButton->icon();
    const QString executeToolTip = ui->execButton->toolTip();
    if (process->isShell) {
        languageButton->setEnabled(false);
        ui->execButton->setIcon(style()->standardIcon(QStyle::SP_MediaStop));
        ui->execButton->setToolTip(tr("Stop shell command"));
        QTimer::singleShot(shellTimeoutSeconds * 1000, Qt::PreciseTimer, process, [process]() {
            process->stopShell(
                tr("Shell command timed out after %1 seconds.").arg(shellTimeoutSeconds));
        });
    } else {
        ui->r2InputLineEdit->setEnabled(false);
    }

    const auto printOutput = [this, process](bool final) {
        auto output = process->readAllStandardOutput();
        const bool truncated = process->isShell && output.size() > process->remainingOutputBytes;
        if (truncated) {
            output.truncate(process->remainingOutputBytes);
        }
        if (process->isShell) {
            process->remainingOutputBytes -= output.size();
        }

        const auto length = final || truncated ? output.size() : output.lastIndexOf('\n') + 1;
        process->pendingOutput += output.left(length);
        if ((length > 0 || final || truncated) && !process->pendingOutput.isEmpty()) {
            if (process->pendingOutput.endsWith('\n')) {
                process->pendingOutput.chop(1);
            }
            QString text = QString::fromLocal8Bit(process->pendingOutput);
            if (process->isShell) {
                // Keep unusually long lines from monopolizing wrapped text layout.
                decltype(text.size()) lineStart = 0;
                while (lineStart + shellOutputLineLimit < text.size()) {
                    auto split = lineStart + shellOutputLineLimit;
                    const auto newline = text.indexOf(QLatin1Char('\n'), lineStart);
                    if (newline >= 0 && newline <= split) {
                        lineStart = newline + 1;
                        continue;
                    }
                    if (text.at(split).isLowSurrogate()) {
                        --split;
                    }
                    text.insert(split, QLatin1Char('\n'));
                    lineStart = split + 1;
                }
            }
            addOutput(text);
            process->pendingOutput.clear();
        }
        process->pendingOutput += output.mid(length);
        if (truncated) {
            process->closeReadChannel(QProcess::StandardOutput);
            addOutput(tr("Shell output truncated after %1 KiB.").arg(shellOutputLimitKiB));
        }
    };
    const auto finish = [this, process, executeIcon, executeToolTip]() {
        consoleProcess = nullptr;
        if (process->isShell) {
            languageButton->setEnabled(true);
            ui->execButton->setIcon(executeIcon);
            ui->execButton->setToolTip(executeToolTip);
        } else {
            ui->r2InputLineEdit->setEnabled(true);
        }
        process->deleteLater();
    };
    const QString name = process->isShell ? QStringLiteral("sh") : QStringLiteral("r2pm");
    connect(process, &QProcess::readyReadStandardOutput, this, [printOutput]() {
        printOutput(false);
    });
    connect(
        process,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        this,
        [this, process, name, printOutput, finish](int exitCode, QProcess::ExitStatus status) {
            printOutput(true);
            if (!process->stopMessage.isEmpty()) {
                addOutput(process->stopMessage);
            } else if (status != QProcess::NormalExit) {
                addOutput(tr("%1 stopped unexpectedly.").arg(name));
            } else if (exitCode != 0) {
                addOutput(tr("%1 exited with code %2.").arg(name).arg(exitCode));
            }
            finish();
        });
    connect(
        process,
        &QProcess::errorOccurred,
        this,
        [this, process, name, finish](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                addOutput(tr("Could not start %1. %2").arg(name, process->errorString()));
                finish();
            }
        });
    process->start(program, args);
}
#endif

void ConsoleWidget::sendToStdin(const QString &input)
{
#if R2__UNIX__
    ssize_t input_size = input.size() + 1;
    ssize_t res = write(stdinFile, (input + "\n").toStdString().c_str(), input_size);
    if (res == input_size) {
        fsync(stdinFile);
        addOutput("Sent input: '" + input + "'");
    } else {
        addOutput("Couldn't write to stdin.");
    }
#else
    Q_UNUSED(input);
    // Stdin redirection isn't currently available in windows because console
    // applications with stdin already get their own console window with stdin
    // when they are launched that the user can type into.
    addOutput("Unsupported feature");
#endif
}

void ConsoleWidget::onIndexChange()
{
    QString console = ui->inputCombo->currentText();
    if (console == CONSOLE_DEBUGEE_INPUT) {
        ui->r2InputLineEdit->setVisible(false);
        ui->debugeeInputLineEdit->setVisible(true);
    } else if (console == CONSOLE_R2_INPUT) {
        ui->r2InputLineEdit->setVisible(true);
        ui->debugeeInputLineEdit->setVisible(false);
    }
}

void ConsoleWidget::setWrap(bool wrap)
{
    QSettings().setValue(consoleWrapSettingsKey, wrap);
    actionWrapLines->setChecked(wrap);
    ui->outputTextEdit->setLineWrapMode(wrap ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
}

void ConsoleWidget::on_r2InputLineEdit_returnPressed()
{
    QString input = ui->r2InputLineEdit->text();
    if (input.isEmpty() || consoleProcess) {
        return;
    }
    executeCommand(input);
    ui->r2InputLineEdit->clear();
}

void ConsoleWidget::on_debugeeInputLineEdit_returnPressed()
{
    QString input = ui->debugeeInputLineEdit->text();
    if (input.isEmpty()) {
        return;
    }
    sendToStdin(input);
    ui->debugeeInputLineEdit->clear();
}

void ConsoleWidget::on_execButton_clicked()
{
#if QT_CONFIG(process)
    if (consoleProcess && consoleProcess->isShell) {
        consoleProcess->stopShell(tr("Shell command stopped."));
        return;
    }
#endif
    on_r2InputLineEdit_returnPressed();
}

void ConsoleWidget::showCustomContextMenu(const QPoint &pt)
{
    actionWrapLines->setChecked(ui->outputTextEdit->lineWrapMode() == QPlainTextEdit::WidgetWidth);

    QMenu *menu = new QMenu(ui->outputTextEdit);
    menu->addActions(actions);
    menu->exec(ui->outputTextEdit->mapToGlobal(pt));
    menu->deleteLater();
}

void ConsoleWidget::historyNext()
{
    const auto &entries = commandHistory();
    if (!entries.isEmpty()) {
        if (lastHistoryPosition > invalidHistoryPos) {
            if (lastHistoryPosition >= entries.size()) {
                lastHistoryPosition = entries.size() - 1;
            }
            lastHistoryPosition--;
            if (lastHistoryPosition >= 0) {
                ui->r2InputLineEdit->setText(entries.at(lastHistoryPosition));
            } else {
                ui->r2InputLineEdit->clear();
            }
        }
    }
}

void ConsoleWidget::historyPrev()
{
    const auto &entries = commandHistory();
    if (!entries.isEmpty()) {
        if (lastHistoryPosition >= entries.size() - 1) {
            lastHistoryPosition = entries.size() - 2;
        }
        ui->r2InputLineEdit->setText(entries.at(++lastHistoryPosition));
    }
}

void ConsoleWidget::triggerCompletion()
{
    if (completionActive || language != Language::R2) {
        return;
    }
    completionActive = true;
    updateCompletion();
    completer->complete();
}

void ConsoleWidget::disableCompletion()
{
    if (!completionActive) {
        return;
    }
    completionActive = false;
    updateCompletion();
    completer->popup()->hide();
}

void ConsoleWidget::updateCompletion()
{
    if (!completionActive) {
        completionModel.setStringList({});
        return;
    }

    auto current = ui->r2InputLineEdit->text();
    auto completions = Core()->autocomplete(current, R_LINE_PROMPT_DEFAULT);
    int lastSpace = current.lastIndexOf(' ');
    if (lastSpace >= 0) {
        current = current.left(lastSpace + 1);
        for (auto &s : completions) {
            s = current + s;
        }
    }
    completionModel.setStringList(completions);
}

void ConsoleWidget::clear()
{
    disableCompletion();
    ui->r2InputLineEdit->clear();
    ui->debugeeInputLineEdit->clear();

    invalidateHistoryPosition();

    // Close the potential shown completer popup
    ui->r2InputLineEdit->clearFocus();
    ui->r2InputLineEdit->setFocus();
}

void ConsoleWidget::scrollOutputToEnd()
{
    const int maxValue = ui->outputTextEdit->verticalScrollBar()->maximum();
    ui->outputTextEdit->verticalScrollBar()->setValue(maxValue);
}

QStringList &ConsoleWidget::commandHistory()
{
    return language == Language::Shell ? shellHistory : history;
}

void ConsoleWidget::historyAdd(const QString &input)
{
    auto &entries = commandHistory();
    if (entries.size() + 1 > maxHistoryEntries) {
        entries.removeLast();
    }

    entries.prepend(input);

    invalidateHistoryPosition();
}

void ConsoleWidget::invalidateHistoryPosition()
{
    lastHistoryPosition = invalidHistoryPos;
}

void ConsoleWidget::processQueuedOutput()
{
    // Guard against re-entry from qWarning emitted during appendHtml (feedback loop via fd 2).
    if (processingOutput) {
        QTimer::singleShot(0, this, &ConsoleWidget::processQueuedOutput);
        return;
    }
    processingOutput = true;

    while (pipeSocket->canReadLine()) {
        QString output = QString(pipeSocket->readLine());
        if (origStderr) {
            fprintf(origStderr, "%s", output.toStdString().c_str());
        }
        output = output.trimmed();
        output = output.remove(0, output.lastIndexOf('\r')).trimmed();
        if (output.isEmpty()) {
            continue;
        }
        if (output == lastOutputLine) {
            ++lastOutputRepeat;
            continue;
        }
        if (lastOutputRepeat > 0) {
            ui->outputTextEdit->appendHtml(
                QStringLiteral("<i>(previous line repeated %1 times)</i>").arg(lastOutputRepeat));
            lastOutputRepeat = 0;
        }
        lastOutputLine = output;
        ui->outputTextEdit->appendHtml(IaitoCore::ansiEscapeToHtml(output));
        scrollOutputToEnd();
    }

    processingOutput = false;
}

// Haiku doesn't have O_ASYNC
#ifdef Q_OS_HAIKU
#define O_ASYNC O_NONBLOCK
#endif

void ConsoleWidget::unredirectOutput()
{
    dup2(fileno(origStdin), 0);
    dup2(fileno(origStdout), 1);
    dup2(fileno(origStderr), 2);
}

void ConsoleWidget::redirectOutput()
{
    // Make sure that we are running in a valid console with initialized output
    // handles
    if (0 > fileno(stderr) || 0 > fileno(stdout)) {
        addOutput(
            "Run iaito in a console to enable r2 output redirection into "
            "this widget.");
        return;
    }

    pipeSocket = new QLocalSocket(this);

    origStdin = fdopen(dup(fileno(stderr)), "r");
    origStderr = fdopen(dup(fileno(stderr)), "a");
    origStdout = fdopen(dup(fileno(stdout)), "a");
#ifdef Q_OS_WIN
    QString pipeName = QString::fromLatin1(PIPE_NAME).arg(QUuid::createUuid().toString());

    SECURITY_ATTRIBUTES attributes = {sizeof(SECURITY_ATTRIBUTES), 0, false};
    hWrite = CreateNamedPipeW(
        (wchar_t *) pipeName.utf16(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_WAIT,
        1,
        PIPE_SIZE,
        PIPE_SIZE,
        0,
        &attributes);

    int writeFd = _open_osfhandle((intptr_t) hWrite, _O_WRONLY | _O_TEXT);
    dup2(writeFd, fileno(stdout));
    dup2(writeFd, fileno(stderr));

    pipeSocket->connectToServer(pipeName, QIODevice::ReadOnly);
#else
    if (0 > pipe(redirectPipeFds)) {
        addOutput("Failed to create pipe.");
        return;
    }
    fcntl(redirectPipeFds[PIPE_WRITE], F_SETFL, O_NONBLOCK);
    stdinFifoPath = QString(STDIN_PIPE_NAME).arg(QDir::tempPath(), QUuid::createUuid().toString());
    mkfifo(stdinFifoPath.toStdString().c_str(), (mode_t) 0777);
    stdinFile = open(stdinFifoPath.toStdString().c_str(), O_RDWR | O_ASYNC);

    dup2(stdinFile, fileno(stdin));
    dup2(redirectPipeFds[PIPE_WRITE], fileno(stderr));
    dup2(redirectPipeFds[PIPE_WRITE], fileno(stdout));

    // Attempt to force line buffering to avoid calling processQueuedOutput
    // for partial lines
    setlinebuf(stderr);
    setlinebuf(stdout);

    // Configure the pipe to work in async mode
    fcntl(redirectPipeFds[PIPE_READ], F_SETFL, O_ASYNC | O_NONBLOCK);

    pipeSocket->setSocketDescriptor(redirectPipeFds[PIPE_READ]);
    pipeSocket->connectToServer(QIODevice::ReadOnly);
#endif

    connect(pipeSocket, &QIODevice::readyRead, this, &ConsoleWidget::processQueuedOutput);
}
