#ifndef DECOMPILETASK_H
#define DECOMPILETASK_H

#include "common/AsyncTask.h"
#include "common/Decompiler.h"
#include "core/IaitoCommon.h"

#include <atomic>
#include <QPointer>

class DecompileRequestQueue;

class DecompileTask : public AsyncTask
{
    Q_OBJECT

public:
    explicit DecompileTask(Decompiler *decompiler, RVA addr, QObject *parent = nullptr);
    ~DecompileTask() override;

    void interrupt() override;

    RCodeMeta *takeCode();

protected:
    void runTask() override;

private:
    friend class DecompileRequestQueue;

    QPointer<Decompiler> decompiler;
    RVA addr;
    RCodeMeta *code;
    std::atomic_bool cancelRequested = false;
};

#endif // DECOMPILETASK_H
