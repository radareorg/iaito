#include "CommandProcess.h"

#if QT_CONFIG(process)
#include <QCoreApplication>
#include <QTimer>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

namespace {

constexpr int SHELL_TIMEOUT_SECONDS = 30;

} // namespace

CommandProcess::CommandProcess(QObject *parent, Kind kind)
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
            stopShell(
                QCoreApplication::translate(
                    "ConsoleWidget", "Could not start the shell in an isolated job."));
        }
    });
#elif QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#elif QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    setChildProcessModifier(&startSession);
#endif
    connect(this, &QProcess::started, this, [this]() {
        QTimer::singleShot(SHELL_TIMEOUT_SECONDS * 1000, Qt::PreciseTimer, this, [this]() {
            stopShell(
                QCoreApplication::translate(
                    "ConsoleWidget", "Shell command timed out after %1 seconds.")
                    .arg(SHELL_TIMEOUT_SECONDS));
        });
    });
}

CommandProcess::~CommandProcess()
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

bool CommandProcess::setShellCommand(const QString &command)
{
#ifdef Q_OS_WIN
    wchar_t systemDir[MAX_PATH];
    const auto length = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return false;
    }
    setProgram(QString::fromWCharArray(systemDir, length) + QStringLiteral("/cmd.exe"));
    setNativeArguments(QStringLiteral("/D /S /C \"%1\"").arg(command));
#else
    setProgram(QStringLiteral("/bin/sh"));
    setArguments({QStringLiteral("-c"), command});
#endif
    return true;
}

void CommandProcess::stopShell(const QString &message)
{
    if (state() != QProcess::NotRunning && stopMessage.isEmpty()) {
        stopMessage = message;
        killShell();
    }
}

QByteArray CommandProcess::readOutput(bool &truncated)
{
    QByteArray output = readAllStandardOutput();
    truncated = isShell && output.size() > remainingOutputBytes;
    if (truncated) {
        output.truncate(remainingOutputBytes);
        closeReadChannel(QProcess::StandardOutput);
    }
    if (isShell) {
        remainingOutputBytes -= output.size();
    }
    return output;
}

void CommandProcess::killShell()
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

#if !defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
void CommandProcess::startSession()
{
    if (::setsid() == -1) {
        ::_exit(126);
    }
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
void CommandProcess::setupChildProcess()
{
    if (isShell) {
        startSession();
    }
}
#endif
#endif
#endif
