#include "DecompileTask.h"
#include "common/Configuration.h"
#include "core/Iaito.h"

#include <future>
#include <memory>
#include <utility>
#include <QMetaObject>
#include <QQueue>

namespace {
using DecompileResult = std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)>;

struct DecompileRequest
{
    DecompileTask *task;
    RVA addr;
    std::promise<DecompileResult> completion;
};
} // namespace

class DecompileRequestQueue : public QObject
{
public:
    explicit DecompileRequestQueue(Decompiler *decompiler)
        : QObject(decompiler)
        , decompiler(decompiler)
    {}

    static DecompileRequestQueue *find(Decompiler *decompiler)
    {
        for (auto *child : decompiler->children()) {
            if (auto *queue = dynamic_cast<DecompileRequestQueue *>(child)) {
                return queue;
            }
        }
        return nullptr;
    }

    void enqueue(std::shared_ptr<DecompileRequest> request)
    {
        pending.enqueue(std::move(request));
        scheduleNext();
    }

    void cancel(DecompileTask *task)
    {
        if (active && active->task == task) {
            if (!decompiler->isCancelable()) {
                // Preserve the interrupt fallback for backends without task cancellation.
                task->AsyncTask::interrupt();
                Core()->setConsBreaked();
            }
            decompiler->cancel();
            return;
        }
        for (qsizetype i = 0; i < pending.size(); ++i) {
            if (pending.at(i)->task == task) {
                auto request = pending.takeAt(i);
                request->completion.set_value(cancelledResult());
                return;
            }
        }
    }

private:
    static DecompileResult cancelledResult()
    {
        return {Decompiler::makeWarning(tr("Decompilation cancelled")), r_codemeta_free};
    }

    void scheduleNext()
    {
        if (!active && !pending.isEmpty()) {
            QMetaObject::invokeMethod(this, &DecompileRequestQueue::startNext, Qt::QueuedConnection);
        }
    }

    void startNext()
    {
        if (active || pending.isEmpty()) {
            return;
        }
        active = pending.dequeue();
        if (active->task->cancelRequested) {
            finish(cancelledResult());
            return;
        }
        if (decompiler->isRunning()) {
            finish({Decompiler::makeWarning(tr("Decompiler is already running")), r_codemeta_free});
            return;
        }

        const bool runSync = !Config()->getDecompilerRunInBackground()
                             && !decompiler->prefersBackground();
        if (runSync) {
            finish({decompiler->decompileSync(active->addr), r_codemeta_free});
            return;
        }

        // Take ownership at emission, even when the backend finishes on a worker thread.
        completionConnection = connect(
            decompiler,
            &Decompiler::finished,
            this,
            [this](RCodeMeta *code) {
                auto result = std::make_shared<DecompileResult>(code, r_codemeta_free);
                QMetaObject::invokeMethod(this, [this, result]() {
                    disconnect(completionConnection);
                    completionConnection = {};
                    if (!*result && !active->task->cancelRequested) {
                        result->reset(
                            Decompiler::makeWarning(tr("Failed to decompile (no result)")));
                    }
                    finish(std::move(*result));
                });
            },
            Qt::DirectConnection);
        decompiler->decompileAt(active->addr);
    }

    void finish(DecompileResult result)
    {
        auto request = std::exchange(active, nullptr);
        if (!result && request->task->cancelRequested) {
            result = cancelledResult();
        }
        request->completion.set_value(std::move(result));
        // The backend may still be returning from decompileAt() or its finished signal.
        scheduleNext();
    }

    Decompiler *decompiler;
    QQueue<std::shared_ptr<DecompileRequest>> pending;
    std::shared_ptr<DecompileRequest> active;
    QMetaObject::Connection completionConnection;
};

DecompileTask::DecompileTask(Decompiler *decompiler, RVA addr, QObject *parent)
    : AsyncTask()
    , decompiler(decompiler)
    , addr(addr)
    , code(nullptr)
{
    setParent(parent);
}

DecompileTask::~DecompileTask()
{
    wait();
    if (code) {
        r_codemeta_free(code);
    }
}

RCodeMeta *DecompileTask::takeCode()
{
    return std::exchange(code, nullptr);
}

void DecompileTask::interrupt()
{
    cancelRequested = true;
    if (auto *backend = decompiler.data()) {
        QMetaObject::invokeMethod(backend, [backend, task = QPointer<DecompileTask>(this)]() {
            if (task && task->cancelRequested) {
                if (auto *queue = DecompileRequestQueue::find(backend)) {
                    queue->cancel(task);
                }
            }
        });
    }
}

void DecompileTask::runTask()
{
    auto *backend = decompiler.data();
    if (!backend) {
        code = Decompiler::makeWarning(tr("No decompiler available"));
        cancelRequested = false;
        return;
    }

    auto request = std::make_shared<DecompileRequest>(DecompileRequest{this, addr, {}});
    auto result = request->completion.get_future();
    const bool invoked = QMetaObject::invokeMethod(
        backend,
        [backend, request = std::move(request)]() mutable {
            auto *queue = DecompileRequestQueue::find(backend);
            if (!queue) {
                queue = new DecompileRequestQueue(backend);
            }
            queue->enqueue(std::move(request));
        },
        Qt::QueuedConnection);
    if (invoked) {
        try {
            code = result.get().release();
        } catch (const std::future_error &) {
            // Destroying the backend drops its pending and active requests.
            code = Decompiler::makeWarning(tr("Decompiler is no longer available"));
        }
    } else {
        code = Decompiler::makeWarning(tr("Failed to start decompilation"));
    }
    cancelRequested = false;
}
