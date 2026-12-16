#include "common/RunScriptTask.h"
#include "common/R2Task.h"
#include <r_version.h>

RunScriptTask::RunScriptTask()
    : AsyncTask()
{}

RunScriptTask::~RunScriptTask() {}

void RunScriptTask::interrupt()
{
    AsyncTask::interrupt();
    QMutexLocker lock(&taskMutex);
#if R2_VERSION_NUMBER >= 60005
    if (activeTask) {
        activeTask->breakTask();
    }
#endif
}

void RunScriptTask::runTask()
{
    if (fileName.isNull() || isInterrupted()) {
        return;
    }
    log(tr("Executing script..."));
    R2Task task(". " + fileName);
    {
        QMutexLocker lock(&taskMutex);
        if (isInterrupted()) {
            return;
        }
        activeTask = &task;
        task.startTask();
    }
    task.joinTask();
    {
        QMutexLocker lock(&taskMutex);
        activeTask = nullptr;
    }
    const QString result = task.getResult();
    if (!result.isEmpty()) {
        log(result);
    }
}
