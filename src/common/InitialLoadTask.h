#ifndef IAITO_INITIALLOADTASK_H
#define IAITO_INITIALLOADTASK_H

#include "common/AsyncTask.h"
#include "common/InitialOptions.h"
#include "core/IaitoDescriptions.h"

// One stage at a time. The GUI applies the file options between RBin and analysis.
class InitialLoadTask : public AsyncTask
{
    Q_OBJECT

public:
    InitialLoadTask(const QString &path, RVA base);
    explicit InitialLoadTask(const QList<CommandDescription> &commands);

    bool loadingBin() const { return !path.isEmpty(); }
    bool failed() const { return loadFailed; }
    QString getTitle() override;

signals:
    void functionsDiscovered(const QList<FunctionDescription> &functions);

protected:
    void runTask() override;

private:
    void poll();

    QString path;
    RVA base = RVA_INVALID;
    QList<CommandDescription> commands;
    bool loadFailed = false;
    QElapsedTimer lastUpdate;
    int functionCount = 0;
};

#endif
