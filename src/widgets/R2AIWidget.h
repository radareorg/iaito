#ifndef R2AIWIDGET_H
#define R2AIWIDGET_H

#include "IaitoDockWidget.h"
#include "common/R2AiConnection.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QQueue>
#include <QSet>
#include <QString>

class MainWindow;
class CommandProcess;
class QAction;
class QCompleter;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QStandardItemModel;
class QTabWidget;
class QTimer;
class QToolButton;
class QWidget;

class R2AIWidget : public IaitoDockWidget
{
    Q_OBJECT

public:
    explicit R2AIWidget(MainWindow *main);
    ~R2AIWidget() override;

    void focusPrompt(RVA address = RVA_INVALID);
    bool hasConversationFocus() const;
    void closeCurrentConversation();
    void selectConversation(int index);

protected:
    QWidget *widgetToFocusOnRaise() override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onSendClicked();
    void onSettingsClicked();
    void loadPlugin();
    void pollAsyncTasks();
    void onNewTabClicked();
    void updateCurrentControls();

private:
    class ComposerButton;
    class Transcript;

    struct Prompt
    {
        QString text;
        RVA address;
        bool useTools;
        bool attachFunction;
    };

    struct TaskView
    {
        ~TaskView();

        int taskId = 0;
        int continuationTaskId = 0;
        bool continuationUsesTools = false;
        R2AiConnection connection;
        bool toolsEnabled = true;
        bool external = false;
        bool finished = false;
        bool ownsFrontendTools = false;
        bool yolo = false;
        bool hasTranscript = false;
        quint64 submittedToolSequence = 0;
        quint64 pendingToolSequence = 0;
        QString title;
        QString state;
        QString draft;
        RVA draftAddress = RVA_INVALID;
        quint64 nextMessageId = 1;
        quint64 titleMessageId = 0;
        quint64 contextRevision = 0;
        quint64 submittedContextRevision = 0;
        quint64 continuationRevision = 0;
        QString assistantOutput;
        QMap<quint64, QJsonObject> history;
        QString lastOutput;
        QString lastError;
        QString lastPendingToolCall;
        QQueue<Prompt> queuedPrompts;
        QString pendingTool;
        QString pendingToolArgs;
        QJsonObject context;
        QJsonArray instructions;
        QString binaryInfo;
        QString functionCount;
        QString actionError;
        CommandProcess *shellProcess = nullptr;
        QWidget *page = nullptr;
        QStackedWidget *tabSlot = nullptr;
        QLabel *tabIcon = nullptr;
        QToolButton *tabClose = nullptr;
        QLabel *statusLabel = nullptr;
        QWidget *welcome = nullptr;
        QLabel *welcomeLogo = nullptr;
        QLabel *welcomeText = nullptr;
        QPushButton *setupButton = nullptr;
        QPushButton *exampleButton = nullptr;
        Transcript *transcript = nullptr;
        QWidget *approvalPanel = nullptr;
        QLabel *approvalLabel = nullptr;
        QPlainTextEdit *approvalDetails = nullptr;
        QPushButton *declineButton = nullptr;
        QPushButton *approveButton = nullptr;
    };

    void setupUI();
    void updateAvailability();
    void openSettings(bool chooseAgent);
    void updateConnection();
    void setupWelcome(TaskView *view);
    bool toolsAvailable() const;
    void updateDraft();
    void updatePromptContext();
    void reloadQueryPrompts();
    void updateQueryPromptCompletion();
    void applyQueryPromptCompletion(const QString &completion);
    void hideQueryPromptCompletion();

    TaskView *createTaskTab(const QString &title = QString(), bool select = true);
    TaskView *currentTaskView() const;
    void closeTaskTab(TaskView *view);
    void resetTurn(TaskView *view);
    void submitPrompt(TaskView *view, const Prompt &prompt);
    void submitCommand(TaskView *view, const QString &input);
    void finishCommand(TaskView *view, const QString &name, const QString &output);
    void scheduleQueuedPrompt(TaskView *view);
    void recordContinuation(TaskView *view);
    quint64 appendUserMessage(TaskView *view, const QString &text);
    void deleteMessage(TaskView *view, quint64 id);
    void attachTaskId(TaskView *view, int taskId);
    void updateTaskFromJson(const QJsonObject &task);
    void updateTaskStatus(TaskView *view, int age = -1, int steps = -1);
    void updateTaskTabTitle(TaskView *view);
    void updateTabCloseButtons(int hoveredIndex);
    void appendMarkdown(TaskView *view, const QString &markdown);
    void appendAssistant(TaskView *view, const QString &output, const QString &finalReply = {});
    void updateApprovalPanel(TaskView *view);
    void captureContext(TaskView *view, RVA address);
    QString frontendToolResult(const TaskView &view) const;
    void answerFrontendTool(TaskView *view, quint64 sequence);
    void reviewTask(TaskView *view, bool approve);
    void interruptTask(TaskView *view);
    bool runTaskAction(TaskView *view, const QString &command, const QString &expected);

    QTabWidget *tabWidget = nullptr;
    QWidget *newConversationPage = nullptr;
    QLineEdit *inputLineEdit = nullptr;
    QToolButton *connectionButton = nullptr;
    QToolButton *toolsButton = nullptr;
    QAction *toolsAction = nullptr;
    QAction *attachFunctionAction = nullptr;
    QAction *yoloAction = nullptr;
    QAction *settingsAction = nullptr;
    QAction *loadPluginAction = nullptr;
    QAction *clearQueueAction = nullptr;
    QLabel *queueLabel = nullptr;
    QPushButton *contextButton = nullptr;
    ComposerButton *optionsButton = nullptr;
    ComposerButton *sendButton = nullptr;
    ComposerButton *followUpButton = nullptr;
    QCompleter *queryPromptCompleter = nullptr;
    QStandardItemModel *queryPromptModel = nullptr;
    QTimer *pollTimer = nullptr;
    QHash<int, TaskView *> taskById;
    QHash<QWidget *, TaskView *> taskByPage;
    QList<TaskView *> taskViews;
    QSet<int> dismissedTaskIds;
    int nextUntitledTab = 1;
    bool r2aiAvailable = false;
    bool frontendToolsAvailable = false;
    bool commandToolAvailable = false;
    R2AiConnection connection;
    bool yoloAvailable = false;
    bool continuationAvailable = false;
    bool pollInProgress = false;
    bool actionInProgress = false;
    bool queryPromptCompletionActive = false;
};

#endif // R2AIWIDGET_H
