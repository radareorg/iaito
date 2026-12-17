#pragma once

#include "common/FunctionNameCache.h"
#include "common/AddressableItemModel.h"
#include "core/IaitoDescriptions.h"

class ReferenceModel : public AddressableItemModel<QAbstractTableModel>
{
    Q_OBJECT

public:
    enum class Direction { Incoming, Outgoing };
    enum Field { From, Type, To, Function, Code, Comment };

    explicit ReferenceModel(Direction direction, QObject *parent = nullptr);
    void setReferences(QList<XrefDescription> rows);
    int column(Field field) const { return fields.indexOf(field); }
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    RVA address(const QModelIndex &index) const override;

    static QString typeLabel(const QString &type);
    static QString instruction(const XrefDescription &ref, bool incoming);

private:
    friend class ReferenceProxyModel;
    FunctionNameCache functionNames{this};
    const bool incoming;
    const QList<Field> fields;
    QList<XrefDescription> refs;
};

class ReferenceProxyModel : public AddressableFilterProxyModel
{
public:
    explicit ReferenceProxyModel(ReferenceModel *model, QObject *parent = nullptr);

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    ReferenceModel *model;
};
