#ifndef COMMANDPROCESS_H
#define COMMANDPROCESS_H

#include <QProcess>

#if QT_CONFIG(process) && !defined(Q_OS_IOS) && !defined(Q_OS_ANDROID)
inline constexpr bool shellCommandsSupported = true;
#else
inline constexpr bool shellCommandsSupported = false;
#endif

#if QT_CONFIG(process)
class CommandProcess : public QProcess
{
public:
    enum class Kind { PackageManager, Shell };
    static constexpr int ShellOutputLimitKiB = 256;

    CommandProcess(QObject *parent, Kind kind);
    ~CommandProcess() override;

    bool setShellCommand(const QString &command);
    void stopShell(const QString &message);
    QByteArray readOutput(bool &truncated);

    const bool isShell;
    QByteArray pendingOutput;
    QString stopMessage;

private:
    void killShell();

    int remainingOutputBytes = ShellOutputLimitKiB * 1024;
#ifdef Q_OS_WIN
    void *job = nullptr;
    decltype(CreateProcessArguments::processInformation) processInformation = nullptr;
#elif QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
    static void startSession();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    void setupChildProcess() override;
#endif
#endif
};
#endif

#endif // COMMANDPROCESS_H
