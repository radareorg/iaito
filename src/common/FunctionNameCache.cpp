#include "FunctionNameCache.h"
#include "core/Iaito.h"

#include <QAbstractItemModel>

FunctionNameCache::FunctionNameCache(QAbstractItemModel *model)
{
    connect(model, &QAbstractItemModel::modelAboutToBeReset, this, [this]() { names.clear(); });
    const auto invalidate = [this, model]() {
        if (names.isEmpty()) {
            return;
        }
        names.clear();
        // Cover every column so dynamic filters that inspect other fields run again.
        if (model->rowCount() > 0) {
            emit model->dataChanged(model->index(0, 0),
                                    model->index(model->rowCount() - 1, model->columnCount() - 1));
        }
    };
    connect(Core(), &IaitoCore::functionRenamed, this, invalidate);
    connect(Core(), &IaitoCore::functionsChanged, this, invalidate);
    connect(Core(), &IaitoCore::flagsChanged, this, invalidate);
    connect(Core(), &IaitoCore::codeRebased, this, invalidate);
}

QString FunctionNameCache::name(RVA address) const
{
    const auto found = names.constFind(address);
    if (found != names.constEnd()) {
        return found.value();
    }
    const QString result = Core()->cmdFunctionAt(address);
    names.insert(address, result);
    return result;
}
