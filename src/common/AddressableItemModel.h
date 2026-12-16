
#ifndef ADDRESSABLEITEMMODEL_H
#define ADDRESSABLEITEMMODEL_H

#include <QAbstractItemModel>
#include <QSortFilterProxyModel>

#include "core/IaitoTypes.h"

class IAITO_EXPORT AddressableItemModelI
{
public:
    // The exact r2 flag name, independent of the displayed or demangled name.
    enum { FlagNameRole = Qt::UserRole + 0x2000 };

    virtual ~AddressableItemModelI() = 0;
    virtual RVA address(const QModelIndex &index) const = 0;
    /**
     * @brief Get name for item, optional.
     * @param index item intex
     * @return Item name or empty QString if item doesn't have short descriptive
     * name.
     */
    virtual QString name(const QModelIndex &index) const
    {
        Q_UNUSED(index)
        return QString();
    }
    virtual QAbstractItemModel *asItemModel() = 0;
};

template<class ParentModel = QAbstractItemModel>
class IAITO_EXPORT AddressableItemModel : public ParentModel, public AddressableItemModelI
{
    static_assert(
        std::is_base_of<QAbstractItemModel, ParentModel>::value,
        "ParentModel needs to inherit from QAbstractItemModel");

public:
    explicit AddressableItemModel(QObject *parent = nullptr)
        : ParentModel(parent)
    {}
    virtual ~AddressableItemModel() {}
    QAbstractItemModel *asItemModel() { return this; }
};

class IAITO_EXPORT AddressableFilterProxyModel : public AddressableItemModel<QSortFilterProxyModel>
{
    Q_OBJECT

    using ParentClass = AddressableItemModel<QSortFilterProxyModel>;

public:
    AddressableFilterProxyModel(AddressableItemModelI *sourceModel, QObject *parent);

    RVA address(const QModelIndex &index) const override;
    QString name(const QModelIndex &) const override;
    void setSourceModel(AddressableItemModelI *sourceModel);
    void setTypeFilterColumn(int column);
    void setTypeFilter(const QVariant &type);
    QVariant typeFilter() const { return selectedType; }

public slots:
    void setFilterWildcard(const QString &pattern);

signals:
    void filterAboutToChange();
    void filterChanged();

protected:
    template<typename T>
    void setFilterValue(T &field, const T &value)
    {
        if (field == value) {
            return;
        }
        emit filterAboutToChange();
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
        field = value;
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        field = value;
        invalidateFilter();
#endif
        emit filterChanged();
    }

    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool filterAcceptsType(int row, const QModelIndex &parent) const;

private:
    void setSourceModel(QAbstractItemModel *sourceModel) override; // Don't use this directly
    AddressableItemModelI *addressableSourceModel = nullptr;
    int typeColumn = -1;
    QVariant selectedType;
};

#endif // ADDRESSABLEITEMMODEL_H
