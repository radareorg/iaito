#include "common/Configuration.h"
#include "common/R2AiConnection.h"
#include "core/Iaito.h"
#include "dialogs/R2AiSettingsDialog.h"
#include "widgets/R2AIWidget.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>

class R2AiTests : public QObject
{
    Q_OBJECT
    QTemporaryDir home;
    QString agentCommand;

    void snapshot(QWidget &widget, const QString &name)
    {
        const auto dir = qEnvironmentVariable("IAITO_AI_SCREENSHOTS");
        if (!dir.isEmpty()) {
            widget.show();
            QCoreApplication::processEvents();
            QVERIFY(widget.grab().save(dir + "/" + name + ".png"));
        }
    }

    static void send(R2AIWidget &widget, const QString &text)
    {
        auto *input = widget.findChild<QLineEdit *>();
        QVERIFY(input);
        input->setText(text);
        QTest::keyClick(input, Qt::Key_Return);
    }

    static QString reply(R2AIWidget &widget)
    {
        QMetaObject::invokeMethod(&widget, "pollAsyncTasks");
        auto *page = widget.findChild<QTabWidget *>()->currentWidget();
        auto *transcript = page->findChild<QScrollArea *>("aiTranscript");
        const auto browsers
            = transcript->widget()
                  ->findChildren<QTextBrowser *>("aiChatText", Qt::FindDirectChildrenOnly);
        return browsers.isEmpty() ? QString() : browsers.last()->toPlainText().trimmed();
    }

private slots:
    void taskResponseParsing()
    {
        const QString json = QStringLiteral(R"({"state":"complete"})");
        for (const QString &result : QStringList{json, "info\n" + json, json + "\ndone",
                                                "info\n" + json + "\ndone"}) {
            const auto response = R2AiResponse::parseJsonObjectResult(result);
            QCOMPARE(response.object()["state"].toString(), QStringLiteral("complete"));
        }
        QVERIFY(R2AiResponse::parseJsonObjectResult("bad {invalid}").isNull());
        QVERIFY(R2AiResponse::parseJsonObjectResult("[{}]").isNull());
        QCOMPARE(R2AiResponse::queuedTaskId("\x1b[32m[async] task 27 queued\x1b[0m"), 27);
        QCOMPARE(R2AiResponse::normalizeNewlines("a\r\nb\rc"), QStringLiteral("a\nb\nc"));
        for (const auto *state : {"complete", "error", "cancelled", "stopped"}) {
            QVERIFY(R2AiResponse::isFinalState(state));
        }
        QVERIFY(!R2AiResponse::isFinalState("running"));
    }

    void initTestCase()
    {
        QVERIFY(home.isValid());
        qputenv(R_SYS_HOME, home.path().toUtf8());
        qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
        QCoreApplication::setOrganizationName("iaito-tests");
        QCoreApplication::setApplicationName("r2ai");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
        Core()->initialize(false);
        Config()->loadInitial();
        Config()->setOutputRedirectionEnabled(false);
        const QString agent = QFINDTESTDATA("agent.py");
        const QString python = QStandardPaths::findExecutable("python3");
        if (!agent.isEmpty() && !python.isEmpty()) {
            agentCommand = QStringLiteral("\"%1\" \"%2\"").arg(python, agent);
        }
    }

    void noPlugin()
    {
        R2AIWidget widget(nullptr);
        widget.resize(460, 420);
        snapshot(widget, "empty");
        QVERIFY(widget.findChild<QToolButton *>("aiConnection")->isHidden());
        QVERIFY(widget.findChild<QToolButton *>("aiTools")->isHidden());
        QCOMPARE(
            R2AiConnection::executable("\"/Applications/Test Agent\" --acp"),
            QString("/Applications/Test Agent"));
    }

    void init()
    {
        const QByteArray name = QTest::currentTestFunction();
        if (name == "noPlugin" || name == "taskResponseParsing") {
            return;
        }
        const auto plugin = qEnvironmentVariable("IAITO_TEST_R2AI_PLUGIN");
        if (plugin.isEmpty()) {
            QSKIP("Set IAITO_TEST_R2AI_PLUGIN to the r2ai core plugin");
        }
        if (!Core()->cmd("Lc~^r2ai").isEmpty()) {
            return;
        }
        QVERIFY(QFileInfo::exists(plugin));
        QDir(home.path()).mkpath(".config/r2ai");
        QFile rc(home.filePath(".config/r2ai/rc"));
        QVERIFY(rc.open(QIODevice::WriteOnly));
        rc.write(
            "# keep\n-p ollama\n-m sample\n-b http://localhost:1234/v1\n"
            "-e acp.command=first\nr2ai -e r2ai.acp.command=opencode acp\n"
            "-e acp.timeout=123\n");
        rc.close();
        Core()->cmd("L " + plugin);
        QVERIFY(!Core()->cmd("Lc~^r2ai").isEmpty());
    }

    void connectionSettings()
    {
        QFile rc(home.filePath(".config/r2ai/rc"));
        QCOMPARE(Core()->getConfig("r2ai.api"), QString("ollama"));
        QCOMPARE(Core()->getConfig("r2ai.acp.command"), QString("opencode acp"));

        R2AiSettingsDialog dialog(nullptr, true);
        auto *agent = dialog.findChild<QComboBox *>("aiAgent");
        auto *command = dialog.findChild<QLineEdit *>("aiAgentCommand");
        auto *timeout = dialog.findChild<QSpinBox *>("aiAgentTimeout");
        auto *save = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
        QVERIFY(dialog.findChild<QRadioButton *>("aiAgentMode")->isChecked());
        QCOMPARE(agent->currentText(), QString("OpenCode"));
        QCOMPARE(timeout->value(), 123);
        QVERIFY(!dialog.findChild<QLineEdit *>("aiModel")->isVisibleTo(&dialog));
        snapshot(dialog, "agent");
        command->clear();
        QVERIFY(!save->isEnabled());
        command->setText("agent;other");
        QVERIFY(!save->isEnabled());
        command->setText("my-agent --stdio");
        QCOMPARE(agent->currentText(), QString("Custom"));
        QVERIFY(save->isEnabled());
        agent->setCurrentIndex(agent->findText("Codex"));
        QCOMPARE(command->text(), QString("codex-acp"));
        timeout->setValue(45);
        save->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(Core()->getConfig("r2ai.api"), QString("acp"));
        QCOMPARE(Core()->getConfig("r2ai.acp.command"), QString("codex-acp"));
        QCOMPARE(Core()->getConfigi("r2ai.acp.timeout"), 45);
        QCOMPARE(Core()->getConfig("r2ai.model"), QString("sample"));
        QVERIFY(rc.open(QIODevice::ReadOnly));
        QCOMPARE(
            rc.readAll(),
            QByteArray(
                "# keep\n-m sample\n-p acp\n-b http://localhost:1234/v1\n"
                "-e acp.command=first\n-e acp.command=codex-acp\n"
                "-e acp.timeout=45\n"));
        R2AiSettingsDialog restored(nullptr);
        QCOMPARE(restored.findChild<QComboBox *>("aiAgent")->currentText(), QString("Codex"));
        restored.findChild<QRadioButton *>("aiDirectMode")->click();
        QVERIFY(
            !restored.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->isEnabled());
        restored.findChild<QComboBox *>("aiProvider")->setCurrentText("ollama");
        snapshot(restored, "direct");
        QVERIFY(restored.findChild<QLineEdit *>("aiModel")->isVisibleTo(&restored));
        restored.findChild<QLineEdit *>("aiModel")->clear();
        restored.findChild<QLineEdit *>("aiBaseUrl")->clear();
        restored.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        QCOMPARE(Core()->getConfig("r2ai.api"), QString("ollama"));
        QVERIFY(Core()->getConfig("r2ai.model").isEmpty());
        QVERIFY(Core()->getConfig("r2ai.baseurl").isEmpty());
        QCOMPARE(Core()->getConfig("r2ai.acp.command"), QString("codex-acp"));
    }

    void conversation()
    {
        QVERIFY(!agentCommand.isEmpty());
        Core()->setConfig("r2ai.api", "acp");
        Core()->setConfig("r2ai.acp.command", agentCommand);
        Core()->setConfig("r2ai.async.r2cmd", false);
        R2AIWidget widget(nullptr);
        widget.resize(460, 420);
        widget.show();
        snapshot(widget, "chat");
        auto *connection = widget.findChild<QToolButton *>("aiConnection");
        auto *tools = widget.findChild<QToolButton *>("aiTools");
        QVERIFY(connection->text().startsWith("ACP"));
        QVERIFY(tools->isVisible());
        send(widget, "Hello");
        QTRY_COMPARE(reply(widget), QString("1 Hello"));
        QCOMPARE(Core()->getConfigb("r2ai.async.r2cmd"), false);
        tools->click();
        Core()->setConfig("r2ai.acp.command", "missing-agent");
        send(widget, "Again");
        QTRY_COMPARE(reply(widget), QString("2 Again"));
        QCOMPARE(Core()->getConfig("r2ai.acp.command"), QString("missing-agent"));
        snapshot(widget, "messages");
        widget.closeCurrentConversation();
        QCOMPARE(connection->text(), QString("ACP · missing-agent"));
        Core()->setConfig("r2ai.acp.command", agentCommand);
        widget.focusPrompt();
        tools->click();
        send(widget, "Fresh");
        QTRY_COMPARE(reply(widget), QString("1 Fresh"));
        tools->click();
        send(widget, "Enable tools");
        QTRY_VERIFY(reply(widget).contains("started without tools"));
        tools->click();
        send(widget, "Resume");
        QTRY_COMPARE(reply(widget), QString("2 Resume"));
        Core()->cmd("r2ai -sp");
        QMetaObject::invokeMethod(&widget, "pollAsyncTasks");
        send(widget, "Expired");
        QTRY_VERIFY(reply(widget).contains("session has ended"));
        widget.closeCurrentConversation();
    }

    void attachFunction()
    {
        QVERIFY(!agentCommand.isEmpty());
        Core()->setConfig("r2ai.api", "acp");
        Core()->setConfig("r2ai.acp.command", agentCommand);
        Core()->setConfig("r2ai.cmds", "s");
        R2AIWidget widget(nullptr);
        widget.resize(380, 420);
        widget.focusPrompt(0x1234);
        snapshot(widget, "function");
        const auto initial = Core()->getOffset();
        send(widget, "Explain");
        QCOMPARE(Core()->getOffset(), initial);
        QTRY_VERIFY(reply(widget).contains("0x1234"));
        send(widget, "Follow up");
        send(widget, "Queued");
        QTRY_COMPARE(reply(widget), QString("3 Queued"));
        widget.closeCurrentConversation();
    }

    void switchAgent()
    {
        QVERIFY(!agentCommand.isEmpty());
        Core()->setConfig("r2ai.api", "acp");
        Core()->setConfig("r2ai.acp.command", agentCommand);
        R2AIWidget widget(nullptr);
        widget.show();
        send(widget, "First");
        QTRY_COMPARE(reply(widget), QString("1 First"));

        auto *tabs = widget.findChild<QTabWidget *>();
        auto *connection = widget.findChild<QToolButton *>("aiConnection");
        const QString original = connection->text();
        const int count = tabs->count();
        QTimer::singleShot(0, &widget, []() {
            auto *dialog = qobject_cast<R2AiSettingsDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>("aiAgentCommand")->setText("iaito-missing-agent");
            auto *save = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
            save->click();
        });
        connection->click();
        QCOMPARE(tabs->count(), count + 1);
        QCOMPARE(connection->text(), QString("ACP · iaito-missing-agent"));
        widget.selectConversation(0);
        QCOMPARE(connection->text(), original);
        send(widget, "Second");
        QTRY_COMPARE(reply(widget), QString("2 Second"));
        QCOMPARE(Core()->getConfig("r2ai.acp.command"), QString("iaito-missing-agent"));
        widget.closeCurrentConversation();
    }

    void reviewCommands()
    {
        QVERIFY(!agentCommand.isEmpty());
        Core()->setConfig("r2ai.api", "acp");
        Core()->setConfig("r2ai.acp.command", agentCommand + " --tools");
        Core()->setConfig("r2ai.auto.yolo", true);
        R2AIWidget widget(nullptr);
        widget.resize(460, 450);
        widget.show();
        const auto seek = Core()->cmd("s").trimmed();
        auto *details = widget.findChild<QPlainTextEdit *>();
        QVERIFY(details);
        send(widget, "First request");
        QTRY_VERIFY(details->isVisible() || !reply(widget).isEmpty());
        QVERIFY2(details->isVisible(), qPrintable(reply(widget)));
        QCOMPARE(details->toPlainText(), QString("s"));
        snapshot(widget, "review");
        auto *decline = widget.findChild<QPushButton *>("aiDecline");
        auto *approve = widget.findChild<QPushButton *>("aiApprove");
        QVERIFY(decline && approve);
        decline->click();
        QTRY_COMPARE(reply(widget), QString("1 declined"));
        send(widget, "Second request");
        QTRY_VERIFY(details->isVisible());
        approve->click();
        QTRY_COMPARE(reply(widget), "2 " + seek);
        QVERIFY(Core()->getConfigb("r2ai.auto.yolo"));
        widget.closeCurrentConversation();
        Core()->setConfig("r2ai.auto.yolo", false);
    }
};

QTEST_MAIN(R2AiTests)
#include "test_r2ai.moc"
