#ifndef R2AIWIDGET_H
#define R2AIWIDGET_H

#include "IaitoDockWidget.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>

class MainWindow;
class QAction;
class QCheckBox;
class QCompleter;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStandardItemModel;
class QTabWidget;
class QTextBrowser;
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

protected:
    QWidget *widgetToFocusOnRaise() override;

private slots:
    void onSendClicked();
    void onSettingsClicked();
    void loadPlugin();
    void pollAsyncTasks();
    void onInterruptCurrentClicked();
    void onNewTabClicked();
    void onTabCloseRequested(int index);
    void updateCurrentControls();

private:
    struct TaskView
    {
        int taskId = 0;
        int continuationTaskId = 0;
        bool continuationUsesTools = false;
        bool external = false;
        bool finished = false;
        bool ownsFrontendTools = false;
        bool yolo = false;
        quint64 submittedToolSequence = 0;
        quint64 pendingToolSequence = 0;
        QString title;
        QString state;
        QString draft;
        RVA draftAddress = RVA_INVALID;
        QString currentPrompt;
        QString assistantOutput;
        QJsonArray history;
        QString lastOutput;
        QString lastError;
        QString lastPendingToolCall;
        QString transcript;
        QString pendingTool;
        QString pendingToolArgs;
        QJsonObject context;
        QJsonArray instructions;
        QString binaryInfo;
        QString functionCount;
        QString actionError;
        QWidget *page = nullptr;
        QLabel *statusLabel = nullptr;
        QTextBrowser *outputBrowser = nullptr;
        QWidget *approvalPanel = nullptr;
        QLabel *approvalLabel = nullptr;
        QPlainTextEdit *approvalDetails = nullptr;
        QPushButton *declineButton = nullptr;
        QPushButton *approveButton = nullptr;
    };

    void setupUI();
    void updateAvailability();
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
    void recordTurn(TaskView *view, const QString &reply);
    void attachTaskId(TaskView *view, int taskId);
    void updateTaskFromJson(const QJsonObject &task);
    void updateTaskStatus(TaskView *view, int age = -1, int steps = -1);
    void updateTaskTabTitle(TaskView *view);
    void appendMarkdown(TaskView *view, const QString &markdown);
    void renderTask(TaskView *view);
    void updateApprovalPanel(TaskView *view);
    void captureContext(TaskView *view, RVA address);
    QString frontendToolResult(const TaskView &view) const;
    void answerFrontendTool(TaskView *view, quint64 sequence);
    void reviewTask(TaskView *view, bool approve);
    void interruptTask(TaskView *view);
    bool runTaskAction(TaskView *view, const QString &command, const QString &expected);

    QTabWidget *tabWidget = nullptr;
    QLineEdit *inputLineEdit = nullptr;
    QCheckBox *toolsCheckBox = nullptr;
    QToolButton *toolOptionsButton = nullptr;
    QAction *yoloAction = nullptr;
    QPushButton *contextButton = nullptr;
    QPushButton *sendButton = nullptr;
    QPushButton *interruptButton = nullptr;
    QPushButton *newTabButton = nullptr;
    QPushButton *settingsButton = nullptr;
    QPushButton *loadPluginButton = nullptr;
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
    bool continuationAvailable = false;
    bool pollInProgress = false;
    bool actionInProgress = false;
    bool queryPromptCompletionActive = false;
};

#endif // R2AIWIDGET_H
