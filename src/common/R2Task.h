
#ifndef R2TASK_H
#define R2TASK_H

#include <QByteArray>
#include <QJsonDocument>
#include <QObject>
#include <QSharedPointer>

struct r_core_task_t;

class R2Task : public QObject
{
    Q_OBJECT

private:
    r_core_task_t *task;
    bool started = false;
    bool threadWaited = false;

    static void taskFinishedCallback(void *user, char *res);
    void taskFinished();
    void taskFinished(char *res);
    void waitForThread();

    QByteArray resultRaw; // copy of the task result, populated in the callback

public:
    using Ptr = QSharedPointer<R2Task>;

    explicit R2Task(const QString &cmd, bool transient = false);
    ~R2Task();

    void startTask();
    void breakTask();
    void joinTask();

    QString getResult();
    QJsonDocument getResultJson();
    const char *getResultRaw();

signals:
    void finished();
};

#endif // R2TASK_H
