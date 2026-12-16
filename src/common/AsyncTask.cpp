
#include "AsyncTask.h"

#include <chrono>

AsyncTask::AsyncTask()
    : QObject(nullptr)
    , QRunnable()
{
    setAutoDelete(false);
}

AsyncTask::~AsyncTask()
{
    wait();
}

void AsyncTask::wait()
{
    std::unique_lock lock(stateMutex);
    completed.wait(lock, [this] { return !running; });
}

bool AsyncTask::wait(int timeout)
{
    if (timeout < 0) {
        wait();
        return true;
    }
    std::unique_lock lock(stateMutex);
    return completed.wait_for(
        lock, std::chrono::milliseconds(timeout), [this] { return !running; });
}

bool AsyncTask::isRunning() const
{
    std::lock_guard lock(stateMutex);
    return running;
}

QString AsyncTask::getLog() const
{
    std::lock_guard lock(stateMutex);
    return logBuffer;
}

QElapsedTimer AsyncTask::getTimer() const
{
    std::lock_guard lock(stateMutex);
    return timer;
}

qint64 AsyncTask::getElapsedTime() const
{
    const auto snapshot = getTimer();
    return snapshot.isValid() ? snapshot.elapsed() : 0;
}

void AsyncTask::interrupt()
{
    interrupted = true;
}

void AsyncTask::prepareRun()
{
    std::unique_lock lock(stateMutex);
    completed.wait(lock, [this] { return !running; });
    // Queueing counts as running, including time spent waiting for a worker.
    running = true;
    interrupted = false;
    logBuffer.clear();
    timer.start();
}

void AsyncTask::run()
{
    emit logChanged({});
    if (!isInterrupted()) {
        runTask();
    }
    {
        std::lock_guard lock(stateMutex);
        running = false;
        completed.notify_all();
    }
    emit finished();
}

void AsyncTask::log(QString s)
{
    QString snapshot;
    {
        std::lock_guard lock(stateMutex);
        logBuffer += s.append(QLatin1Char('\n'));
        snapshot = logBuffer;
    }
    emit logChanged(snapshot);
}

AsyncTaskManager::AsyncTaskManager(QObject *parent)
    : QObject(parent)
{
    threadPool = new QThreadPool(this);
#if QT_VERSION >= 0x050a00
    threadPool->setStackSize(R2THREAD_STACK_SIZE);
#endif
}

AsyncTaskManager::~AsyncTaskManager()
{
    threadPool->waitForDone();
}

void AsyncTaskManager::start(AsyncTask::Ptr task)
{
    tasks.append(task);
    task->prepareRun();

    QWeakPointer<AsyncTask> weakPtr = task;
    connect(task.data(), &AsyncTask::finished, this, [this, weakPtr]() {
        tasks.removeOne(weakPtr);
        emit tasksChanged();
    });
    threadPool->start(task.data());
    emit tasksChanged();
}

bool AsyncTaskManager::getTasksRunning()
{
    return !tasks.isEmpty();
}
