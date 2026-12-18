#include "InitialLoadTask.h"
#include "common/TempConfig.h"
#include "core/Iaito.h"

InitialLoadTask::InitialLoadTask(const QString &path, RVA base)
    : path(path)
    , base(base)
{}

InitialLoadTask::InitialLoadTask(const QList<CommandDescription> &commands)
    : commands(commands)
{}

QString InitialLoadTask::getTitle()
{
    return loadingBin() ? tr("Loading binary information") : tr("Analyzing");
}

void InitialLoadTask::runTask()
{
    // Like r2 -t, share the live core without holding iaito's command lock for
    // the whole operation. Only the worker should act on its break checks.
    RCore *core = Core()->core_;
    RCons *cons = r_cons_thready(r_cons_new());
    static thread_local InitialLoadTask *current = nullptr;
    current = this;
    lastUpdate.start();
    const auto previous = core->cons->cb_break;
    core->cons->cb_break = [](void *) {
        if (current) {
            current->poll();
        }
    };

    if (loadingBin()) {
        loadFailed = !r_core_bin_load(core, path.toUtf8().constData(), base);
    } else {
        TempConfig config;
        config.set("esil.breakoninvalid", false);
        for (const auto &command : std::as_const(commands)) {
            if (isInterrupted()) {
                break;
            }
            log(command.command + " — " + command.description);
            r_core_cmd0(core, command.command.toUtf8().constData());
        }
    }

    core->cons->cb_break = previous;
    current = nullptr;
    r_cons_break_clear(core->cons);
    r_cons_free(cons);
}

void InitialLoadTask::poll()
{
    if (isInterrupted()) {
        // Some analysis passes reset the break flag between phases.
        Core()->setConsBreaked();
        return;
    }
    if (loadingBin() || !lastUpdate.hasExpired(1500)) {
        return;
    }
    lastUpdate.restart();
    // Copy cheap fields on the analysis thread. Walking the live list from a
    // UI timer races with insertions, and full function statistics are costly.
    RList *functions = Core()->core_->anal->fcns;
    if (functionCount == r_list_length(functions)) {
        return;
    }
    functionCount = r_list_length(functions);
    QList<FunctionDescription> snapshot;
    snapshot.reserve(functionCount);
    RListIter *it;
    RAnalFunction *fcn;
    IaitoRListForeach(functions, it, RAnalFunction, fcn)
    {
        FunctionDescription item;
        item.offset = fcn->addr;
        item.name = QString::fromUtf8(fcn->name);
        item.realSize = r_anal_function_realsize(fcn);
        snapshot.append(item);
    }
    emit functionsDiscovered(snapshot);
}
