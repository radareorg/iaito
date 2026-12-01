#include "R2AIWidget.h"
#include "common/DeepLink.h"
#include "common/Markdown.h"
#include "common/TempConfig.h"
#include "core/Iaito.h"
#include "core/MainWindow.h"
#include "dialogs/R2AiSettingsDialog.h"

#include <utility>
#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QCompleter>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyle>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr int ACTIVE_POLL_INTERVAL_MS = 1000;
constexpr int IDLE_POLL_INTERVAL_MS = 5000;
constexpr int MAX_TAB_TITLE_LENGTH = 36;
constexpr int MAX_INSTRUCTIONS = 16;
const auto CONTEXT_TOOL = QStringLiteral("iaito_context");
const auto DISASSEMBLY_TOOL = QStringLiteral("iaito_disassembly");
const auto COMMAND_TOOL = QStringLiteral("iaito_r2cmd");

QString frontendTools()
{
    const QJsonObject count{{"type", "integer"}, {"minimum", 1}, {"maximum", MAX_INSTRUCTIONS}};
    const QJsonObject properties{{"count", count}};
    const QJsonArray required{"count"};
    const QJsonObject contextParameters{
        {"type", "object"}, {"properties", QJsonObject()}, {"additionalProperties", false}};
    const QJsonObject disassemblyParameters{
        {"type", "object"},
        {"properties", properties},
        {"required", required},
        {"additionalProperties", false}};
    const QJsonObject context{
        {"name", CONTEXT_TOOL},
        {"description",
         "Get the number of analyzed functions and the captured iaito address context."},
        {"parameters", contextParameters}};
    const QJsonObject disassembly{
        {"name", DISASSEMBLY_TOOL},
        {"description", "Read a bounded list of instructions from the captured address in iaito."},
        {"parameters", disassemblyParameters}};
    const QJsonObject command{
        {"name", COMMAND_TOOL},
        {"description", "Get radare2 output for i (binary info) or aflc (analyzed function count)."},
        {"parameters",
         QJsonObject{
             {"type", "object"},
             {"properties",
              QJsonObject{
                  {"command", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"i", "aflc"}}}}}},
             {"required", QJsonArray{"command"}},
             {"additionalProperties", false}}}};
    const QJsonArray tools{
        QJsonObject{{"type", "function"}, {"function", context}},
        QJsonObject{{"type", "function"}, {"function", disassembly}},
        QJsonObject{{"type", "function"}, {"function", command}}};
    return QStringLiteral("base64:")
           + QString::fromLatin1(QJsonDocument(tools).toJson(QJsonDocument::Compact).toBase64());
}

QString stripAnsi(QString text)
{
    static const QRegularExpression ansiPattern(QStringLiteral("\x1b\\[[0-?]*[ -/]*[@-~]"));
    text.remove(ansiPattern);
    return text;
}

QString normalizeNewlines(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

QString literalCommand(QString command)
{
    // Radare2 dispatches a fully quoted command without interpreting its arguments.
    command = normalizeNewlines(command);
    command.replace(QLatin1Char('\n'), QLatin1Char(' '));
    command.replace(QChar::Null, QChar::ReplacementCharacter);
    command.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    // A trailing backslash in the prompt must not escape the closing quote.
    if (command.endsWith(QLatin1Char('\\'))) {
        command.append(QLatin1Char(' '));
    }
    return QStringLiteral("\"") + command + QStringLiteral("\"");
}

QString quoteMarkdown(QString text)
{
    text = normalizeNewlines(stripAnsi(text)).trimmed();
    if (text.isEmpty()) {
        return QString();
    }
    text.replace(QLatin1Char('\n'), QStringLiteral("\n> "));
    return QStringLiteral("> %1").arg(text);
}

QString fencedMarkdown(QString text, const QString &language = QStringLiteral("text"))
{
    text = normalizeNewlines(stripAnsi(text)).trimmed();
    text.replace(QStringLiteral("```"), QStringLiteral("'''"));
    return QStringLiteral("```%1\n%2\n```").arg(language, text);
}

QString normalizeThinkingTags(QString text)
{
    text = normalizeNewlines(stripAnsi(text));
    static const QRegularExpression thinkingPattern(
        QStringLiteral("<thinking>\\s*([\\s\\S]*?)\\s*</thinking>"),
        QRegularExpression::DotMatchesEverythingOption);

    QString result;
    int last = 0;
    auto it = thinkingPattern.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        result += text.mid(last, match.capturedStart() - last);

        const QString thinking = match.captured(1).trimmed();
        if (!thinking.isEmpty()) {
            result += QStringLiteral("\n\n**Thinking**\n\n%1\n\n").arg(quoteMarkdown(thinking));
        }
        last = match.capturedEnd();
    }
    result += text.mid(last);
    return result.trimmed();
}

QString formatR2AiOutput(QString text)
{
    text = normalizeNewlines(stripAnsi(text));
    static const QRegularExpression toolResultPattern(
        QStringLiteral("(^|\\n)Tool result \\(([^\\n\\)]+)\\):\\n"));

    QString result;
    auto appendBlock = [&result](const QString &block) {
        const QString trimmed = block.trimmed();
        if (trimmed.isEmpty()) {
            return;
        }
        if (!result.trimmed().isEmpty()) {
            result += QStringLiteral("\n\n");
        }
        result += trimmed;
    };

    int pos = 0;
    while (pos < text.size()) {
        const QRegularExpressionMatch match = toolResultPattern.match(text, pos);
        if (!match.hasMatch()) {
            appendBlock(normalizeThinkingTags(text.mid(pos)));
            break;
        }

        appendBlock(normalizeThinkingTags(text.mid(pos, match.capturedStart() - pos)));

        const int bodyStart = match.capturedEnd();
        int bodyEnd = text.size();
        const int nextThinking = text.indexOf(QStringLiteral("<thinking>"), bodyStart);
        if (nextThinking >= 0) {
            bodyEnd = nextThinking;
        }
        const QRegularExpressionMatch nextToolMatch = toolResultPattern.match(text, bodyStart);
        if (nextToolMatch.hasMatch()) {
            bodyEnd = qMin(bodyEnd, nextToolMatch.capturedStart());
        }

        const QString toolName = match.captured(2).trimmed();
        const QString body = text.mid(bodyStart, bodyEnd - bodyStart).trimmed();
        appendBlock(
            QStringLiteral("**Tool result (%1)**\n\n%2")
                .arg(toolName.isEmpty() ? QStringLiteral("?") : toolName, fencedMarkdown(body)));
        pos = bodyEnd;
    }
    return result.trimmed();
}

QString compactTitle(QString title)
{
    title = title.simplified();
    if (title.isEmpty()) {
        title = QStringLiteral("Task");
    }
    if (title.size() > MAX_TAB_TITLE_LENGTH) {
        title = title.left(MAX_TAB_TITLE_LENGTH - 3) + QStringLiteral("...");
    }
    return title;
}

bool isLiveState(const QString &state)
{
    return state == QLatin1String("pending") || state == QLatin1String("running")
           || state == QLatin1String("wait-approve") || state == QLatin1String("wait-input")
           || state == QLatin1String("wait-frontend") || state == QLatin1String("run-tool");
}

bool isFinalState(const QString &state)
{
    return state == QLatin1String("complete") || state == QLatin1String("error")
           || state == QLatin1String("cancelled") || state == QLatin1String("stopped");
}

QJsonDocument parseJsonObjectResult(const QString &result)
{
    QByteArray json = result.toUtf8().trimmed();
    const int begin = json.indexOf('{');
    const int end = json.lastIndexOf('}');
    if (begin > 0 && end > begin) {
        json = json.mid(begin, end - begin + 1);
    }

    QJsonParseError error;
    QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return QJsonDocument();
    }
    return document;
}

int queuedTaskId(const QString &result)
{
    static const QRegularExpression queuedPattern(
        QStringLiteral("\\[async\\]\\s+task\\s+(\\d+)\\s+queued"));
    const QRegularExpressionMatch match = queuedPattern.match(stripAnsi(result));
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

QString toolDetailsText(const QString &toolName, const QString &args)
{
    QStringList lines;
    lines << QStringLiteral("Tool: %1").arg(toolName.isEmpty() ? QStringLiteral("?") : toolName);

    const QJsonDocument document = QJsonDocument::fromJson(args.toUtf8());
    const QJsonObject object = document.object();
    if (!object.isEmpty()) {
        const QString primaryKey = toolName == QLatin1String("execute_js")
                                       ? QStringLiteral("script")
                                       : QStringLiteral("command");
        const QString primaryValue = object.value(primaryKey).toString();
        if (!primaryValue.isEmpty()) {
            lines << QStringLiteral("%1: %2").arg(primaryKey, primaryValue);
        }
    }

    if (!args.isEmpty()) {
        lines << QString();
        lines << QStringLiteral("Arguments:");
        lines << args;
    }
    return lines.join(QLatin1Char('\n'));
}

QString statusText(const QString &state, int age, int steps)
{
    static const QHash<QString, QString> states{
        {"submitting", R2AIWidget::tr("Submitting…")},
        {"pending", R2AIWidget::tr("Queued")},
        {"running", R2AIWidget::tr("Working…")},
        {"run-tool", R2AIWidget::tr("Running tool…")},
        {"wait-approve", R2AIWidget::tr("Tool review")},
        {"wait-frontend", R2AIWidget::tr("Waiting for tools")},
        {"wait-input", R2AIWidget::tr("Waiting for input")},
        {"complete", R2AIWidget::tr("Finished")},
        {"error", R2AIWidget::tr("Error")},
        {"cancelled", R2AIWidget::tr("Cancelled")},
        {"stopped", R2AIWidget::tr("Stopped")}};
    QStringList parts{states.value(state, state)};
    if (age >= 0) {
        parts << QStringLiteral("%1s").arg(age);
    }
    if (steps > 0) {
        parts << R2AIWidget::tr("%n model step(s)", "", steps);
    }
    return parts.join(QStringLiteral(" | "));
}

QString queryPromptLabel(const QString &name, const QString &summary)
{
    const QString prompt = QStringLiteral("/%1").arg(name);
    return summary.isEmpty() ? prompt : QStringLiteral("%1 - %2").arg(prompt, summary);
}

QString queryPromptCommand(QString input)
{
    input = input.mid(1).trimmed();
    return input.isEmpty() ? QString() : QStringLiteral("r2ai -q %1").arg(input);
}

QJsonObject chatMessage(const QString &role, const QString &content)
{
    return {{"role", role}, {"content", content}};
}

QString chatCommand(const QString &command, const QJsonArray &history, bool savedPrompt)
{
    if (history.isEmpty()) {
        return command;
    }
    const auto context
        = QStringLiteral(
              "This JSON array contains the prior conversation in order. "
              "Use it as context for the current request. %1")
              .arg(QString::fromUtf8(QJsonDocument(history).toJson(QJsonDocument::Compact)));
    return savedPrompt ? command + QLatin1Char(' ') + context
                       : QStringLiteral("r2ai %1 Current request: %2").arg(context, command.mid(5));
}

} // namespace

R2AIWidget::R2AIWidget(MainWindow *main)
    : IaitoDockWidget(main)
{
    setObjectName("r2aiWidget");
    setWindowTitle(tr("AI"));
    setupUI();
    updateAvailability();
    if (main) {
        connect(main, &MainWindow::uiReady, this, [this]() {
            for (TaskView *view : std::as_const(taskViews)) {
                view->draftAddress = RVA_INVALID;
            }
            updatePromptContext();
        });
    }
}

R2AIWidget::~R2AIWidget()
{
    qDeleteAll(taskViews);
}

void R2AIWidget::updateAvailability()
{
    r2aiAvailable = !Core()->cmd("Lc~^r2ai").trimmed().isEmpty();
    const QString help = r2aiAvailable ? Core()->cmd("r2ai -s?") : QString();
    frontendToolsAvailable = help.contains(QLatin1String("-sr <id>"));
    continuationAvailable = help.contains(QLatin1String("-sc <id>"));
    const bool pluginsEnabled = Core()->getConfigb("cfg.plugins");
    inputLineEdit->setEnabled(r2aiAvailable);
    newTabButton->setVisible(r2aiAvailable);
    settingsButton->setVisible(r2aiAvailable);
    loadPluginButton->setVisible(!r2aiAvailable && pluginsEnabled);
    toolsCheckBox->setVisible(frontendToolsAvailable);
    toolOptionsButton->setVisible(
        frontendToolsAvailable && !Core()->getConfig("r2ai.async.r2cmd").isNull());
    updatePromptContext();
    if (r2aiAvailable) {
        inputLineEdit->setPlaceholderText(tr("Ask a question or type / for prompts"));
    } else {
        inputLineEdit->setPlaceholderText(
            pluginsEnabled ? tr("Load or install the r2ai plugin")
                           : tr("Radare2 plugin loading is disabled"));
        hideQueryPromptCompletion();
    }
    updateCurrentControls();
}

void R2AIWidget::loadPlugin()
{
    updateAvailability();
    if (r2aiAvailable || !Core()->getConfigb("cfg.plugins")) {
        return;
    }

    char *dataPath = r_xdg_datadir("plugins");
    const QString userDirectory = QString::fromUtf8(dataPath);
    r_mem_free(dataPath);
    const QString fileName = QStringLiteral("r2ai." R_LIB_EXT);
    const QStringList directories{
        Core()->getConfig("dir.plugins"), qEnvironmentVariable(R_LIB_ENV), userDirectory};
    QString path;
    for (const QString &directory : directories) {
        if (!directory.isEmpty()) {
            const QFileInfo candidate(QDir(directory), fileName);
            if (candidate.isFile()) {
                path = candidate.absoluteFilePath();
                break;
            }
        }
    }
    if (path.isEmpty()) {
        path = QFileDialog::getOpenFileName(
            this, tr("Locate the r2ai Plugin"), userDirectory, tr("r2ai plugin (%1)").arg(fileName));
        if (path.isEmpty()) {
            return;
        }
    }
    {
        auto core = Core()->core();
        const QByteArray nativePath = QFile::encodeName(path);
        r_lib_open(core->lib, nativePath.constData());
    }
    updateAvailability();
    if (r2aiAvailable) {
        inputLineEdit->setFocus();
    } else {
        QMessageBox::warning(
            this,
            tr("Load r2ai"),
            tr("Could not load %1. Check the Console for radare2's plugin error.").arg(path));
    }
}

QWidget *R2AIWidget::widgetToFocusOnRaise()
{
    return inputLineEdit;
}

void R2AIWidget::focusPrompt(RVA address)
{
    updateAvailability();
    if (r2aiAvailable && address != RVA_INVALID) {
        TaskView *view = currentTaskView();
        if (frontendToolsAvailable && view) {
            view->draftAddress = address;
            updatePromptContext();
        }
        if (inputLineEdit->text().isEmpty()) {
            inputLineEdit->setText(tr("Explain the code at %1.").arg(RAddressString(address)));
            inputLineEdit->selectAll();
        }
    }
    raiseMemoryWidget();
}

void R2AIWidget::updateDraft()
{
    const TaskView *view = currentTaskView();
    const QSignalBlocker blocker(inputLineEdit);
    inputLineEdit->setText(view ? view->draft : QString());
    hideQueryPromptCompletion();
    updatePromptContext();
    updateCurrentControls();
}

void R2AIWidget::updatePromptContext()
{
    const TaskView *view = currentTaskView();
    const RVA promptAddress = view ? view->draftAddress : RVA_INVALID;
    contextButton->setVisible(
        frontendToolsAvailable && toolsCheckBox->isChecked() && promptAddress != RVA_INVALID);
    if (promptAddress != RVA_INVALID) {
        contextButton->setText(tr("%1 ×").arg(RAddressString(promptAddress)));
    }
}

void R2AIWidget::setupUI()
{
    QWidget *container = new QWidget(this);
    QVBoxLayout *layout = new QVBoxLayout(container);

    tabWidget = new QTabWidget(container);
    tabWidget->setTabsClosable(true);
    newTabButton = new QPushButton(QStringLiteral("+"), tabWidget);
    const QKeySequence newConversationKey(Qt::CTRL | Qt::Key_T);
    auto *newConversation = new QShortcut(newConversationKey, this);
    newConversation->setContext(Qt::WidgetWithChildrenShortcut);
    connect(newConversation, &QShortcut::activated, this, &R2AIWidget::onNewTabClicked);
    newTabButton->setToolTip(
        tr("New conversation (%1)").arg(newConversationKey.toString(QKeySequence::NativeText)));
    newTabButton->setFlat(true);
    newTabButton->setFixedSize(28, 24);
    tabWidget->setCornerWidget(newTabButton, Qt::TopRightCorner);
    layout->addWidget(tabWidget, 1);

    QHBoxLayout *hLayout = new QHBoxLayout();
    inputLineEdit = new QLineEdit(container);
    inputLineEdit->setAccessibleName(tr("AI prompt"));
    toolsCheckBox = new QCheckBox(tr("Tools"), container);
    toolsCheckBox->setChecked(true);
    toolsCheckBox->setToolTip(
        tr("Allow the model to read session data and request radare2 commands."));
    toolOptionsButton = new QToolButton(container);
    toolOptionsButton->setAccessibleName(tr("Tool options"));
    toolOptionsButton->setToolTip(tr("Tool options"));
    toolOptionsButton->setAutoRaise(true);
    toolOptionsButton->setPopupMode(QToolButton::InstantPopup);
    auto *toolOptions = new QMenu(toolOptionsButton);
    yoloAction = toolOptions->addAction(tr("YOLO mode"));
    yoloAction->setCheckable(true);
    yoloAction->setToolTip(tr("Run radare2 commands without prompting in this conversation."));
    toolOptions->setToolTipsVisible(true);
    toolOptionsButton->setMenu(toolOptions);
    auto *toolsLayout = new QHBoxLayout();
    toolsLayout->setSpacing(0);
    toolsLayout->addWidget(toolsCheckBox);
    toolsLayout->addWidget(toolOptionsButton);
    contextButton = new QPushButton(container);
    contextButton->setToolTip(tr("Remove the pinned address"));
    sendButton = new QPushButton(tr("Send"), container);
    interruptButton = new QPushButton(tr("Stop"), container);
    settingsButton = new QPushButton(tr("Settings…"), container);
    loadPluginButton = new QPushButton(tr("Load r2ai"), container);
    loadPluginButton->setToolTip(tr("Install r2ai from the Console with r2pm -ci r2ai."));
    tabWidget->setCornerWidget(settingsButton, Qt::TopLeftCorner);
    hLayout->addWidget(inputLineEdit, 1);
    hLayout->addWidget(contextButton);
    hLayout->addLayout(toolsLayout);
    hLayout->addWidget(sendButton);
    hLayout->addWidget(interruptButton);
    hLayout->addWidget(loadPluginButton);
    layout->addLayout(hLayout);

    setWidget(container);

    createTaskTab(tr("New"));

    queryPromptModel = new QStandardItemModel(this);
    queryPromptCompleter = new QCompleter(queryPromptModel, this);
    queryPromptCompleter->setWidget(inputLineEdit);
    queryPromptCompleter->setCompletionMode(QCompleter::PopupCompletion);
    queryPromptCompleter->setCompletionRole(Qt::UserRole);
    queryPromptCompleter->setCaseSensitivity(Qt::CaseInsensitive);
    queryPromptCompleter->setFilterMode(Qt::MatchStartsWith);
    queryPromptCompleter->setMaxVisibleItems(20);

    pollTimer = new QTimer(this);
    pollTimer->setInterval(ACTIVE_POLL_INTERVAL_MS);

    connect(sendButton, &QPushButton::clicked, this, &R2AIWidget::onSendClicked);
    connect(inputLineEdit, &QLineEdit::returnPressed, this, &R2AIWidget::onSendClicked);
    connect(inputLineEdit, &QLineEdit::textEdited, this, [this]() {
        updateQueryPromptCompletion();
    });
    connect(inputLineEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (TaskView *view = currentTaskView()) {
            view->draft = text;
        }
        updateCurrentControls();
    });
    connect(toolsCheckBox, &QCheckBox::toggled, this, &R2AIWidget::updatePromptContext);
    connect(toolsCheckBox, &QCheckBox::toggled, this, &R2AIWidget::updateCurrentControls);
    connect(yoloAction, &QAction::triggered, this, [this](bool checked) {
        if (TaskView *view = currentTaskView(); view && !view->external) {
            view->yolo = checked;
            updateCurrentControls();
            if (checked) {
                pollAsyncTasks();
            }
        }
    });
    connect(contextButton, &QPushButton::clicked, this, [this]() {
        if (TaskView *view = currentTaskView()) {
            view->draftAddress = RVA_INVALID;
        }
        updatePromptContext();
        inputLineEdit->setFocus();
    });
    connect(
        queryPromptCompleter,
        QOverload<const QString &>::of(&QCompleter::activated),
        this,
        &R2AIWidget::applyQueryPromptCompletion);
    connect(settingsButton, &QPushButton::clicked, this, &R2AIWidget::onSettingsClicked);
    connect(loadPluginButton, &QPushButton::clicked, this, &R2AIWidget::loadPlugin);
    connect(interruptButton, &QPushButton::clicked, this, &R2AIWidget::onInterruptCurrentClicked);
    connect(newTabButton, &QPushButton::clicked, this, &R2AIWidget::onNewTabClicked);
    connect(tabWidget, &QTabWidget::tabCloseRequested, this, &R2AIWidget::onTabCloseRequested);
    connect(tabWidget, &QTabWidget::currentChanged, this, &R2AIWidget::updateDraft);
    connect(pollTimer, &QTimer::timeout, this, &R2AIWidget::pollAsyncTasks);

    if (QAction *act = toggleViewAction()) {
        act->setText(tr("AI Panel"));
    }

    pollTimer->start();
}

R2AIWidget::TaskView *R2AIWidget::createTaskTab(const QString &title, bool select)
{
    TaskView *view = new TaskView;
    view->title = title.isEmpty() ? tr("New") : title;
    view->state = QStringLiteral("idle");

    view->page = new QWidget(tabWidget);
    QVBoxLayout *layout = new QVBoxLayout(view->page);

    view->statusLabel = new QLabel(view->page);
    view->statusLabel->setTextFormat(Qt::PlainText);
    layout->addWidget(view->statusLabel);

    QFrame *approvalFrame = new QFrame(view->page);
    approvalFrame->setFrameShape(QFrame::StyledPanel);
    QVBoxLayout *approvalLayout = new QVBoxLayout(approvalFrame);
    view->approvalPanel = approvalFrame;
    view->approvalLabel = new QLabel(approvalFrame);
    view->approvalLabel->setTextFormat(Qt::PlainText);
    view->approvalLabel->setWordWrap(true);
    view->approvalDetails = new QPlainTextEdit(approvalFrame);
    view->approvalDetails->setReadOnly(true);
    view->approvalDetails->setMaximumHeight(120);

    QHBoxLayout *approvalButtons = new QHBoxLayout();
    approvalButtons->addStretch();
    view->declineButton = new QPushButton(tr("Decline"), approvalFrame);
    view->approveButton = new QPushButton(tr("Run Tool"), approvalFrame);
    approvalButtons->addWidget(view->declineButton);
    approvalButtons->addWidget(view->approveButton);

    approvalLayout->addWidget(view->approvalLabel);
    approvalLayout->addWidget(view->approvalDetails);
    approvalLayout->addLayout(approvalButtons);
    view->approvalPanel->hide();
    layout->addWidget(view->approvalPanel);

    view->outputBrowser = new QTextBrowser(view->page);
    Markdown::configureBrowser(view->outputBrowser);
    // Handle clicks ourselves so iaito:// deep links navigate in this session
    // instead of being handed to the OS handler (which would spawn a new instance).
    view->outputBrowser->setOpenLinks(false);
    view->outputBrowser->setOpenExternalLinks(false);
    connect(view->outputBrowser, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        if (url.scheme().compare(QStringLiteral("iaito"), Qt::CaseInsensitive) == 0) {
            DeepLink::handle(mainWindow, url.toString());
        } else {
            QDesktopServices::openUrl(url);
        }
    });
    layout->addWidget(view->outputBrowser, 1);

    taskViews.append(view);
    taskByPage.insert(view->page, view);

    const int index = tabWidget->addTab(view->page, compactTitle(view->title));
    if (select) {
        tabWidget->setCurrentIndex(index);
    }
    updateTaskStatus(view);

    connect(view->declineButton, &QPushButton::clicked, this, [this, view]() {
        reviewTask(view, false);
    });
    connect(view->approveButton, &QPushButton::clicked, this, [this, view]() {
        reviewTask(view, true);
    });
    return view;
}

R2AIWidget::TaskView *R2AIWidget::currentTaskView() const
{
    return taskByPage.value(tabWidget->currentWidget(), nullptr);
}

void R2AIWidget::onNewTabClicked()
{
    if (!r2aiAvailable) {
        return;
    }
    createTaskTab(tr("New %1").arg(nextUntitledTab++));
    updateCurrentControls();
    inputLineEdit->setFocus();
}

void R2AIWidget::onTabCloseRequested(int index)
{
    QWidget *page = tabWidget->widget(index);
    closeTaskTab(taskByPage.value(page, nullptr));
}

void R2AIWidget::closeTaskTab(TaskView *view)
{
    if (!view || actionInProgress) {
        return;
    }

    if (view->taskId > 0 && taskById.value(view->taskId) == view) {
        if (isLiveState(view->state)) {
            interruptTask(view);
            if (!view->finished) {
                return;
            }
        }
        dismissedTaskIds.insert(view->taskId);
        taskById.remove(view->taskId);
    }
    if (view->continuationTaskId > 0) {
        Core()->cmd(QStringLiteral("r2ai -sk %1").arg(view->continuationTaskId));
    }

    const int index = tabWidget->indexOf(view->page);
    if (index >= 0) {
        tabWidget->removeTab(index);
    }
    taskByPage.remove(view->page);
    taskViews.removeOne(view);
    view->page->deleteLater();
    delete view;

    if (tabWidget->count() == 0) {
        createTaskTab(tr("New"));
    }
}

void R2AIWidget::resetTurn(TaskView *view)
{
    if (view->taskId > 0 && taskById.value(view->taskId) == view) {
        dismissedTaskIds.insert(view->taskId);
        taskById.remove(view->taskId);
    }
    view->taskId = 0;
    view->finished = false;
    view->ownsFrontendTools = false;
    view->submittedToolSequence = 0;
    view->pendingToolSequence = 0;
    view->lastOutput.clear();
    view->lastError.clear();
    view->lastPendingToolCall.clear();
    view->assistantOutput.clear();
    view->pendingTool.clear();
    view->pendingToolArgs.clear();
    view->actionError.clear();
    view->context = {};
    view->instructions = {};
    view->binaryInfo.clear();
    view->functionCount.clear();
}

void R2AIWidget::recordTurn(TaskView *view, const QString &reply)
{
    if (view->currentPrompt.isEmpty() || reply.trimmed().isEmpty()) {
        return;
    }
    view->history.append(chatMessage(QStringLiteral("user"), view->currentPrompt));
    view->history.append(chatMessage(QStringLiteral("assistant"), reply));
    const int previous
        = std::exchange(view->continuationTaskId, continuationAvailable ? view->taskId : 0);
    view->continuationUsesTools = view->ownsFrontendTools;
    if (previous > 0 && previous != view->taskId) {
        Core()->cmd(QStringLiteral("r2ai -sk %1").arg(previous));
    }
}

void R2AIWidget::reloadQueryPrompts()
{
    queryPromptModel->clear();
    const QJsonArray prompts = Core()->cmdj("r2ai -qj").array();
    QSet<QString> names;
    for (const QJsonValue &value : prompts) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject prompt = value.toObject();
        if (prompt.contains(QStringLiteral("valid"))
            && !prompt.value(QStringLiteral("valid")).toBool()) {
            continue;
        }

        const QString name = prompt.value(QStringLiteral("name")).toString().trimmed();
        if (name.isEmpty() || names.contains(name)) {
            continue;
        }
        names.insert(name);

        QString summary = prompt.value(QStringLiteral("title")).toString().simplified();
        if (summary.isEmpty()) {
            summary = prompt.value(QStringLiteral("description")).toString().simplified();
        }
        auto *item = new QStandardItem(queryPromptLabel(name, summary));
        item->setData(QStringLiteral("/%1").arg(name), Qt::UserRole);
        if (!summary.isEmpty()) {
            item->setToolTip(summary);
        }
        queryPromptModel->appendRow(item);
    }
}

void R2AIWidget::updateQueryPromptCompletion()
{
    const QString text = inputLineEdit->text();
    if (!r2aiAvailable || !text.startsWith(QLatin1Char('/'))) {
        hideQueryPromptCompletion();
        return;
    }

    if (text.contains(QLatin1Char(' '))) {
        hideQueryPromptCompletion();
        return;
    }

    if (!queryPromptCompletionActive) {
        queryPromptCompletionActive = true;
        reloadQueryPrompts();
    }
    if (queryPromptModel->rowCount() == 0) {
        hideQueryPromptCompletion();
        return;
    }

    queryPromptCompleter->setCompletionPrefix(text);
    queryPromptCompleter->popup()->setCurrentIndex(
        queryPromptCompleter->completionModel()->index(0, 0));

    QRect rect = inputLineEdit->rect();
    const int popupWidth = queryPromptCompleter->popup()->sizeHintForColumn(0)
                           + queryPromptCompleter->popup()->verticalScrollBar()->sizeHint().width();
    rect.setWidth(qMax(inputLineEdit->width(), popupWidth));
    queryPromptCompleter->complete(rect);
}

void R2AIWidget::applyQueryPromptCompletion(const QString &completion)
{
    const QString prompt = completion.section(QLatin1Char(' '), 0, 0);
    inputLineEdit->setText(prompt + QLatin1Char(' '));
    inputLineEdit->setCursorPosition(inputLineEdit->text().size());
    hideQueryPromptCompletion();
}

void R2AIWidget::hideQueryPromptCompletion()
{
    queryPromptCompletionActive = false;
    queryPromptCompleter->popup()->hide();
}

void R2AIWidget::onSendClicked()
{
    if (!r2aiAvailable || actionInProgress) {
        return;
    }

    TaskView *view = currentTaskView();
    if (view && !view->external && view->taskId > 0 && !view->finished) {
        return;
    }
    const QString input = inputLineEdit->text().trimmed();
    if (input.isEmpty()) {
        return;
    }

    const bool savedPrompt = input.startsWith(QLatin1Char('/'));
    const bool looksLikeOption = input.startsWith(QLatin1Char('-'))
                                 || input.startsWith(QLatin1Char('?'));
    const QString question = looksLikeOption ? tr("Question: %1").arg(input) : input;
    const QString command = savedPrompt ? queryPromptCommand(input)
                                        : QStringLiteral("r2ai %1").arg(question);
    if (command.isEmpty()) {
        updateQueryPromptCompletion();
        return;
    }

    const RVA address = view ? view->draftAddress : RVA_INVALID;
    if (!view || view->external) {
        if (view) {
            view->draft.clear();
            view->draftAddress = RVA_INVALID;
        }
        view = createTaskTab();
    }

    resetTurn(view);
    view->currentPrompt = input;
    if (view->transcript.isEmpty()) {
        view->title = input;
    }
    appendMarkdown(view, QStringLiteral("**User**\n\n%1").arg(quoteMarkdown(input)));
    const bool useTools = !savedPrompt && frontendToolsAvailable && toolsCheckBox->isChecked();
    if (useTools) {
        captureContext(view, address == RVA_INVALID ? Core()->getOffset() : address);
    }
    inputLineEdit->clear();
    hideQueryPromptCompletion();
    view->draftAddress = RVA_INVALID;
    updatePromptContext();

    actionInProgress = true;
    view->state = QStringLiteral("submitting");
    updateTaskStatus(view);
    updateTaskTabTitle(view);
    updateCurrentControls();
    QString result;
    {
        // The worker snapshots these settings when it is queued.
        TempConfig config;
        config.set("r2ai.async", true).set("r2ai.auto.yolo", false);
        if (!Core()->getConfig("r2ai.auto.query").isNull()) {
            config.set("r2ai.auto.query", false);
        }
        const bool commandToolAvailable = !Core()->getConfig("r2ai.async.r2cmd").isNull();
        if (commandToolAvailable) {
            config.set("r2ai.async.r2cmd", useTools);
        }
        if (frontendToolsAvailable) {
            const QString tools = useTools ? frontendTools() : QStringLiteral("[]");
            config.set("r2ai.async.tools", tools);
            view->ownsFrontendTools = useTools && Core()->getConfig("r2ai.async.tools") == tools;
        }
        if (view->ownsFrontendTools) {
            QString systemPrompt = Core()->getConfig("r2ai.system")
                                   + QStringLiteral(
                                       " Use the advertised iaito tools for session context. "
                                       "Use iaito_r2cmd for i and aflc. Show the tool output "
                                       "when the user asks to see it.");
            if (commandToolAvailable) {
                systemPrompt += QStringLiteral(
                    " Use r2cmd to run other radare2 commands needed for the request. "
                    "Iaito handles approval for r2cmd calls.");
            }
            config.set("r2ai.system", systemPrompt);
        }
        if (useTools && !view->ownsFrontendTools) {
            view->state = QStringLiteral("error");
            appendMarkdown(view, tr("r2ai rejected the iaito tool definitions."));
        } else {
            if (!savedPrompt && continuationAvailable && view->continuationTaskId > 0
                && view->continuationUsesTools == useTools) {
                const auto encoded = QString::fromLatin1(input.toUtf8().toBase64());
                result = Core()->cmd(
                    QStringLiteral("r2ai -sc %1 %2").arg(view->continuationTaskId).arg(encoded));
            }
            if (queuedTaskId(result) == 0) {
                result = Core()->cmd(
                    literalCommand(chatCommand(command, view->history, savedPrompt)));
            }
        }
    }
    actionInProgress = false;
    const int taskId = queuedTaskId(result);
    if (taskId > 0) {
        attachTaskId(view, taskId);
        view->state = QStringLiteral("pending");
    } else if (view->state != QLatin1String("error")) {
        if (result.trimmed().isEmpty()) {
            view->state = QStringLiteral("error");
            appendMarkdown(view, tr("r2ai returned no response."));
        } else {
            view->state = QStringLiteral("complete");
            appendMarkdown(view, formatR2AiOutput(result));
            recordTurn(view, stripAnsi(result).trimmed());
        }
    }
    view->finished = taskId == 0;
    updateTaskStatus(view);
    updateTaskTabTitle(view);
    updateCurrentControls();
    if (taskId > 0) {
        pollAsyncTasks();
    }
}

void R2AIWidget::attachTaskId(TaskView *view, int taskId)
{
    if (!view || taskId <= 0) {
        return;
    }
    if (view->taskId > 0) {
        taskById.remove(view->taskId);
    }
    view->taskId = taskId;
    taskById.insert(taskId, view);
}

void R2AIWidget::pollAsyncTasks()
{
    if (!r2aiAvailable) {
        updateAvailability();
        if (!r2aiAvailable) {
            pollTimer->setInterval(IDLE_POLL_INTERVAL_MS);
            return;
        }
    }
    if (pollInProgress || actionInProgress) {
        return;
    }

    const QScopedValueRollback<bool> polling(pollInProgress, true);
    QString result;
    {
        // Polling also services automatic built-in calls if YOLO is enabled.
        TempConfig config;
        config.set("r2ai.async.purge", false).set("r2ai.auto.yolo", false);
        result = Core()->cmd("r2ai -sj");
    }

    const QJsonDocument document = parseJsonObjectResult(result);
    if (!document.isObject()) {
        updateAvailability();
        pollTimer->setInterval(IDLE_POLL_INTERVAL_MS);
        return;
    }

    const QJsonArray tasks = document.object().value(QStringLiteral("tasks")).toArray();
    QSet<int> seenTasks;
    bool hasLiveTasks = false;
    for (const QJsonValue &value : tasks) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject task = value.toObject();
        const int taskId = task.value(QStringLiteral("id")).toInt();
        if (taskId > 0) {
            seenTasks.insert(taskId);
        }
        const QString state = task.value(QStringLiteral("state")).toString();
        hasLiveTasks = hasLiveTasks || isLiveState(state);
        updateTaskFromJson(task);
    }

    for (TaskView *view : std::as_const(taskViews)) {
        if (!seenTasks.contains(view->continuationTaskId)) {
            view->continuationTaskId = 0;
        }
        if (view->taskId <= 0 || view->finished || seenTasks.contains(view->taskId)) {
            continue;
        }
        if (isLiveState(view->state)) {
            view->state = QStringLiteral("stopped");
            view->finished = true;
            view->context = {};
            view->instructions = {};
            view->approvalPanel->hide();
            updateTaskStatus(view);
            updateTaskTabTitle(view);
        }
    }

    dismissedTaskIds.intersect(seenTasks);
    pollTimer->setInterval(hasLiveTasks ? ACTIVE_POLL_INTERVAL_MS : IDLE_POLL_INTERVAL_MS);
    updateCurrentControls();
}

void R2AIWidget::updateTaskFromJson(const QJsonObject &task)
{
    const int taskId = task.value(QStringLiteral("id")).toInt();
    if (taskId <= 0 || dismissedTaskIds.contains(taskId)) {
        return;
    }

    TaskView *view = taskById.value(taskId, nullptr);
    if (!view) {
        view = createTaskTab(task.value(QStringLiteral("title")).toString(), false);
        view->external = true;
        attachTaskId(view, taskId);
    }
    if (view->finished) {
        return;
    }

    view->state = task.value(QStringLiteral("state")).toString();
    const QString title = task.value(QStringLiteral("title")).toString();
    if (!title.isEmpty() && view->transcript.isEmpty()) {
        view->title = title;
    }

    const QString output = task.value(QStringLiteral("output")).toString();
    if (!output.isEmpty() && output != view->lastOutput) {
        QString delta = output;
        if (!view->lastOutput.isEmpty() && output.startsWith(view->lastOutput)) {
            delta = output.mid(view->lastOutput.size());
        }
        view->assistantOutput += delta;
        appendMarkdown(view, formatR2AiOutput(delta));
        view->lastOutput = output;
    }

    const QString error = task.value(QStringLiteral("error")).toString();
    if (!error.isEmpty() && error != view->lastError) {
        appendMarkdown(view, QStringLiteral("**Error**\n\n%1").arg(fencedMarkdown(error)));
        view->lastError = error;
    }

    view->pendingTool = task.value(QStringLiteral("pending_tool")).toString();
    view->pendingToolArgs = task.value(QStringLiteral("pending_tool_args")).toString();
    const double sequence = task.value(QStringLiteral("pending_tool_sequence")).toDouble();
    const auto integer = sequence >= 1 && sequence <= 9007199254740991.0
                             ? static_cast<quint64>(sequence)
                             : 0;
    view->pendingToolSequence = static_cast<double>(integer) == sequence ? integer : 0;
    const QString pendingToolCallKey = view->pendingTool.isEmpty()
                                           ? QString()
                                           : QStringLiteral("%1\n%2\n%3\n%4")
                                                 .arg(
                                                     QString::number(view->pendingToolSequence),
                                                     task.value("pending_tool_call_id").toString(),
                                                     view->pendingTool,
                                                     view->pendingToolArgs);
    if (pendingToolCallKey != view->lastPendingToolCall) {
        view->lastPendingToolCall = pendingToolCallKey;
        view->actionError.clear();
    }
    if (view->ownsFrontendTools && view->state == QLatin1String("wait-frontend")) {
        if (view->pendingToolSequence) {
            answerFrontendTool(view, view->pendingToolSequence);
        } else if (view->actionError.isEmpty()) {
            view->actionError = tr("r2ai did not provide a valid tool sequence.");
            appendMarkdown(view, view->actionError);
        }
    }
    if (view->yolo && view->ownsFrontendTools && view->state == QLatin1String("wait-approve")
        && view->pendingTool == QLatin1String("r2cmd") && view->pendingToolSequence
        && view->actionError.isEmpty()) {
        reviewTask(view, true);
    }
    updateApprovalPanel(view);

    if (isFinalState(view->state)) {
        if (view->state == QLatin1String("complete")) {
            static const QRegularExpression thinking(
                QStringLiteral("<thinking>[\\s\\S]*?</thinking>"));
            const QString captured = stripAnsi(view->assistantOutput).remove(thinking).trimmed();
            const QString response = task.value(QStringLiteral("response")).toString().trimmed();
            const QString reply = response.isEmpty() ? captured : response;
            if (reply.isEmpty() && !view->external) {
                view->state = QStringLiteral("error");
                if (error.isEmpty()) {
                    appendMarkdown(view, tr("The model finished without a reply."));
                }
            } else if (
                !view->external && reply.endsWith(QLatin1String("</tool_call>"))
                && (reply.startsWith(QLatin1String("<tool_call>"))
                    || reply.contains(QLatin1String("\n<tool_call>")))) {
                view->state = QStringLiteral("error");
                appendMarkdown(view, tr("The model returned an unhandled tool request."));
            } else {
                if (!response.isEmpty() && !captured.endsWith(response)) {
                    appendMarkdown(view, formatR2AiOutput(response));
                }
                recordTurn(view, reply);
            }
        }
        view->finished = true;
        view->context = {};
        view->instructions = {};
        view->binaryInfo.clear();
        view->functionCount.clear();
        view->approvalPanel->hide();
    }

    updateTaskStatus(
        view,
        task.value(QStringLiteral("age")).toInt(-1),
        task.value(QStringLiteral("steps")).toInt(-1));
    updateTaskTabTitle(view);
}

void R2AIWidget::updateTaskStatus(TaskView *view, int age, int steps)
{
    if (!view || !view->statusLabel) {
        return;
    }
    view->statusLabel->setVisible(view->state != QLatin1String("idle"));
    view->statusLabel->setText(statusText(view->state, age, steps));
}

void R2AIWidget::updateTaskTabTitle(TaskView *view)
{
    if (!view || !view->page) {
        return;
    }
    QString title = view->title;
    if (view->external && view->taskId > 0) {
        title = QStringLiteral("#%1 %2").arg(view->taskId).arg(title);
    }
    const int index = tabWidget->indexOf(view->page);
    if (index >= 0) {
        tabWidget->setTabText(index, compactTitle(title));
        const bool waiting = (!view->ownsFrontendTools
                              && view->state == QLatin1String("wait-frontend"))
                             || view->state == QLatin1String("wait-approve");
        tabWidget->setTabIcon(
            index, waiting ? style()->standardIcon(QStyle::SP_MessageBoxQuestion) : QIcon());
    }
}

void R2AIWidget::appendMarkdown(TaskView *view, const QString &markdown)
{
    if (!view) {
        return;
    }
    const QString normalized = normalizeThinkingTags(markdown);
    if (normalized.isEmpty()) {
        return;
    }
    if (!view->transcript.isEmpty()) {
        view->transcript += QStringLiteral("\n\n");
    }
    view->transcript += normalized;
    renderTask(view);
}

void R2AIWidget::renderTask(TaskView *view)
{
    if (!view || !view->outputBrowser) {
        return;
    }
    Markdown::render(view->outputBrowser, view->transcript);
}

void R2AIWidget::updateApprovalPanel(TaskView *view)
{
    if (!view || !view->approvalPanel) {
        return;
    }

    const bool frontend = view->state == QLatin1String("wait-frontend") && !view->ownsFrontendTools;
    const bool builtin = view->state == QLatin1String("wait-approve");
    view->approvalPanel->setVisible(frontend || builtin);
    if (!frontend && !builtin) {
        return;
    }

    const QString toolName = view->pendingTool.isEmpty() ? QStringLiteral("?") : view->pendingTool;
    const bool canApprove = builtin && !view->external && view->pendingToolSequence;
    QString label = tr("%1 is waiting for the frontend that submitted this task.");
    if (canApprove) {
        label = tr("Run the %1 request below?");
    } else if (builtin) {
        label = tr("%1 is a radare2 tool request. Review it in the submitting client.");
    }
    view->approvalLabel->setText(
        view->actionError.isEmpty() ? label.arg(toolName) : view->actionError);
    const QString details = toolDetailsText(view->pendingTool, view->pendingToolArgs);
    if (view->approvalDetails->toPlainText() != details) {
        view->approvalDetails->setPlainText(details);
    }
    view->declineButton->setVisible(builtin);
    view->declineButton->setEnabled(!actionInProgress);
    view->approveButton->setVisible(canApprove);
    view->approveButton->setEnabled(!actionInProgress);
}

void R2AIWidget::captureContext(TaskView *view, RVA address)
{
    const bool fileOpen = !Core()->getOpenedFiles().isEmpty();
    view->context = {{"file_open", fileOpen}};
    view->functionCount = stripAnsi(Core()->cmd("aflc")).trimmed();
    bool hasCount = false;
    const int count = view->functionCount.toInt(&hasCount);
    if (hasCount) {
        view->context.insert("analyzed_functions", count);
    }
    if (fileOpen) {
        view->binaryInfo = stripAnsi(Core()->cmd("i")).trimmed();
        constexpr int maxInfoLength = 2048;
        if (view->binaryInfo.size() > maxInfoLength) {
            view->binaryInfo = view->binaryInfo.left(maxInfoLength)
                               + QStringLiteral("\n[truncated]");
        }
    }
    if (address == RVA_INVALID || !Core()->isAddressMapped(address)) {
        return;
    }
    view->context.insert("address", RAddressString(address));
    view->context.insert("architecture", Core()->getConfig("asm.arch"));
    view->context.insert("bits", Core()->getConfigi("asm.bits"));
    {
        auto core = Core()->core();
        if (const RAnalFunction *function = Core()->functionIn(address)) {
            view->context.insert("function", QString::fromUtf8(function->name).left(160));
            view->context.insert("function_address", RAddressString(function->addr));
        }
    }

    const QJsonArray rows
        = Core()
              ->cmdj(
                  QStringLiteral("pdj %1 @ %2").arg(MAX_INSTRUCTIONS).arg(RAddressString(address)))
              .array();
    for (const QJsonValue &row : rows) {
        const QJsonObject instruction = row.toObject();
        QJsonValue offset = instruction.value("offset");
        if (offset.isUndefined()) {
            offset = instruction.value("addr");
        }
        const QString opcode = instruction.value("opcode").toString();
        if (!offset.isDouble() || opcode.isEmpty()
            || view->instructions.size() >= MAX_INSTRUCTIONS) {
            break;
        }
        view->instructions.append(
            QJsonObject{
                {"address", RAddressString(offset.toVariant().toULongLong())},
                {"instruction", opcode.left(96)}});
    }
}

QString R2AIWidget::frontendToolResult(const TaskView &view) const
{
    const QJsonDocument arguments = view.pendingToolArgs.size() <= 256
                                        ? QJsonDocument::fromJson(view.pendingToolArgs.toUtf8())
                                        : QJsonDocument();
    if (!arguments.isObject()) {
        return QStringLiteral("Invalid request: the tool arguments must be a JSON object.");
    }
    const QJsonObject values = arguments.object();
    if (view.pendingTool == CONTEXT_TOOL) {
        if (!values.isEmpty()) {
            return QStringLiteral("Invalid request: the context tool takes no arguments.");
        }
        return QString::fromUtf8(QJsonDocument(view.context).toJson());
    }
    if (view.pendingTool == COMMAND_TOOL) {
        const QString command = values.value("command").toString();
        if (values.size() != 1
            || (command != QLatin1String("i") && command != QLatin1String("aflc"))) {
            return QStringLiteral("Invalid request: choose i or aflc as the read-only command.");
        }
        const QString output = command == QLatin1String("i") ? view.binaryInfo : view.functionCount;
        return output.isEmpty() ? QStringLiteral("radare2 returned no output for %1.").arg(command)
                                : output;
    }
    if (view.pendingTool == DISASSEMBLY_TOOL) {
        const int count = values.value("count").toInt();
        if (values.size() != 1 || count < 1 || count > MAX_INSTRUCTIONS) {
            return QStringLiteral(
                       "Invalid request: specify an integer instruction count from 1 to %1.")
                .arg(MAX_INSTRUCTIONS);
        }
        if (view.instructions.isEmpty()) {
            return QStringLiteral("No instructions were captured at the requested address.");
        }
        QJsonArray instructions;
        for (int i = 0; i < qMin(count, int(view.instructions.size())); ++i) {
            instructions.append(view.instructions.at(i));
        }
        return QString::fromUtf8(QJsonDocument(instructions).toJson());
    }
    return QStringLiteral("Invalid request: unknown iaito tool.");
}

void R2AIWidget::answerFrontendTool(TaskView *view, quint64 sequence)
{
    if (sequence <= view->submittedToolSequence) {
        return;
    }
    view->submittedToolSequence = sequence;
    const QString result = frontendToolResult(*view);
    const QString command = QStringLiteral("r2ai -sr %1 %2 %3")
                                .arg(view->taskId)
                                .arg(sequence)
                                .arg(QString::fromLatin1(result.toUtf8().toBase64()));
    const QString accepted = QStringLiteral("Accepted tool result for task %1").arg(view->taskId);
    if (runTaskAction(view, command, accepted)) {
        // Skip the echoed result in the next poll so a fast final reply stays separate.
        view->lastOutput
            += QStringLiteral("\nTool result (%1):\n%2\n").arg(view->pendingTool, result);
        view->state = QStringLiteral("running");
    }
}

void R2AIWidget::reviewTask(TaskView *view, bool approve)
{
    if (!view || view->taskId <= 0 || view->state != QLatin1String("wait-approve")
        || (approve && (view->external || !view->pendingToolSequence))) {
        return;
    }
    QString command = (approve ? QStringLiteral("r2ai -sy %1") : QStringLiteral("r2ai -sn %1"))
                          .arg(view->taskId);
    if (view->pendingToolSequence) {
        command += QStringLiteral(" %1").arg(view->pendingToolSequence);
    }
    const QString accepted = (approve ? QStringLiteral("Approved task %1")
                                      : QStringLiteral("Declined task %1"))
                                 .arg(view->taskId);
    bool reviewed;
    {
        TempConfig config;
        config.set("r2ai.auto.verbose", false);
        reviewed = runTaskAction(view, command, accepted);
    }
    if (reviewed) {
        view->state = QStringLiteral("running");
        if (approve) {
            Core()->triggerRefreshAll();
        }
    }
    pollAsyncTasks();
}

void R2AIWidget::interruptTask(TaskView *view)
{
    if (!view || view->taskId <= 0 || !isLiveState(view->state)) {
        return;
    }
    const QString command = QStringLiteral("r2ai -sk %1").arg(view->taskId);
    const QString accepted = QStringLiteral("Killed task %1").arg(view->taskId);
    if (runTaskAction(view, command, accepted)) {
        view->state = QStringLiteral("stopped");
        view->finished = true;
        view->context = {};
        view->instructions = {};
        appendMarkdown(view, tr("**Interrupted**"));
        updateTaskStatus(view);
        updateTaskTabTitle(view);
        updateCurrentControls();
    }
}

bool R2AIWidget::runTaskAction(TaskView *view, const QString &command, const QString &expected)
{
    if (actionInProgress) {
        return false;
    }
    actionInProgress = true;
    const QString result = stripAnsi(Core()->cmd(command)).trimmed();
    actionInProgress = false;
    const bool accepted = result == expected;
    view->actionError = accepted ? QString() : tr("r2ai did not accept the request.");
    if (!accepted && !result.isEmpty()) {
        view->actionError += QLatin1Char(' ') + result;
    }
    if (!accepted && !view->approvalPanel->isVisible()) {
        appendMarkdown(view, fencedMarkdown(view->actionError));
    }
    updateCurrentControls();
    return accepted;
}

void R2AIWidget::onInterruptCurrentClicked()
{
    interruptTask(currentTaskView());
}

void R2AIWidget::updateCurrentControls()
{
    TaskView *view = currentTaskView();
    const bool canAct = r2aiAvailable && !actionInProgress;
    const bool live = view && view->taskId > 0 && isLiveState(view->state);
    const bool waitingForReply = view && !view->external && view->taskId > 0 && !view->finished;
    sendButton->setVisible(r2aiAvailable);
    sendButton->setEnabled(canAct && !waitingForReply && !inputLineEdit->text().trimmed().isEmpty());
    interruptButton->setVisible(live);
    interruptButton->setEnabled(canAct && live);
    const bool savedPrompt = inputLineEdit->text().trimmed().startsWith('/');
    toolsCheckBox->setEnabled(canAct && !waitingForReply && !savedPrompt);
    const bool toolsEnabled = waitingForReply ? view->ownsFrontendTools
                                              : toolsCheckBox->isChecked() && !savedPrompt;
    const bool toolOptionsAvailable = view && !view->external && toolsEnabled;
    const bool yolo = view && view->yolo;
    toolOptionsButton->setEnabled(canAct && toolOptionsAvailable);
    yoloAction->setChecked(yolo);
    toolsCheckBox->setText(yolo && toolOptionsAvailable ? tr("Tools (YOLO)") : tr("Tools"));

    updateApprovalPanel(view);
}

void R2AIWidget::onSettingsClicked()
{
    R2AiSettingsDialog dialog(this);
    dialog.exec();
}
