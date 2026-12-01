#ifndef CONSOLEWIDGET_H
#define CONSOLEWIDGET_H

#include "IaitoDockWidget.h"
#include "common/CommandTask.h"
#include "common/DirectionalComboBox.h"
#include "core/MainWindow.h"

#include <QLocalSocket>
#include <QSocketNotifier>
#include <QStringListModel>

#include <memory>

class ConsoleProcess;
class QCompleter;
class QToolButton;
class QShortcut;

namespace Ui {
class ConsoleWidget;
}

class ConsoleWidget : public IaitoDockWidget
{
    Q_OBJECT

public:
    explicit ConsoleWidget(MainWindow *main);

    ~ConsoleWidget();

    void setDebugOutputEnabled(bool enabled) { debugOutputEnabled = enabled; }

    void setMaxHistoryEntries(int max) { maxHistoryEntries = max; }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    QWidget *widgetToFocusOnRaise() override;

public slots:
    void focusInputLineEdit();

    void addOutput(const QString &msg);
    void addDebugOutput(const QString &msg);

private slots:
    void setupFont();

    void on_r2InputLineEdit_returnPressed();
    void on_debugeeInputLineEdit_returnPressed();
    void onIndexChange();

    void on_execButton_clicked();

    void showCustomContextMenu(const QPoint &pt);

    void historyNext();
    void historyPrev();

    void triggerCompletion();
    void disableCompletion();
    void updateCompletion();

    void clear();

    /**
     * @brief Passes redirected output from the pipe to the terminal and console
     */
    void processQueuedOutput();

public:
    void unredirectOutput();

private:
    void scrollOutputToEnd();
    QStringList &commandHistory();
    void historyAdd(const QString &input);
    void invalidateHistoryPosition();
    void removeLastLine();
    void executeCommand(const QString &input);
    void runPackageManager(const QString &arguments);
    void runShellCommand(const QString &input);
    void runConsoleProcess(ConsoleProcess *process, const QString &program, const QStringList &args);
    enum class Language { R2, JavaScript, Sql, Shell };
    void setLanguage(Language language);
    void sendToStdin(const QString &input);
    void setWrap(bool wrap);

    /**
     * @brief Redirects stderr and stdout to the output pipe which is handled by
     *        processQueuedOutput
     */
    void redirectOutput();

    QSharedPointer<CommandTask> commandTask;
    ConsoleProcess *consoleProcess = nullptr;

    std::unique_ptr<Ui::ConsoleWidget> ui;
    QAction *actionWrapLines;
    QList<QAction *> actions;
    bool debugOutputEnabled;
    int maxHistoryEntries;
    int lastHistoryPosition;
    QStringList history;
    QStringList shellHistory;
    QToolButton *languageButton = nullptr;
    Language language = Language::R2;
    bool completionActive;
    QStringListModel completionModel;
    QCompleter *completer;
    QShortcut *historyUpShortcut;
    QShortcut *historyDownShortcut;
    FILE *origStderr = nullptr;
    FILE *origStdout = nullptr;
    FILE *origStdin = nullptr;
    QLocalSocket *pipeSocket = nullptr;
    bool processingOutput = false;
    QString lastOutputLine;
    int lastOutputRepeat = 0;
#ifdef Q_OS_WIN
    HANDLE hRead;
    HANDLE hWrite;
#else
    int redirectPipeFds[2];
    int stdinFile = -1;
    QString stdinFifoPath;
    QVector<char> *redirectionBuffer;
#endif
};

#endif // CONSOLEWIDGET_H
