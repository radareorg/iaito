#pragma once

#include "core/IaitoTypes.h"

#include <QHash>
#include <QObject>

class QAbstractItemModel;

class FunctionNameCache : public QObject
{
public:
    explicit FunctionNameCache(QAbstractItemModel *model);
    QString name(RVA address) const;

private:
    mutable QHash<RVA, QString> names;
};
