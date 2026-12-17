#include "ReferenceModel.h"
#include "common/Helpers.h"
#include "core/Iaito.h"

#include <utility>

QString ReferenceModel::typeLabel(const QString &type)
{
    if (type == "CODE") {
        return QStringLiteral("Code");
    } else if (type == "CALL") {
        return QStringLiteral("Call");
    } else if (type == "DATA") {
        return QStringLiteral("Data");
    } else if (type == "STRING") {
        return QStringLiteral("String");
    }
    return type;
}

QString ReferenceModel::instruction(const XrefDescription &ref, bool incoming)
{
    return incoming || ref.type != "DATA" ? Core()->disassembleSingleInstruction(ref.from)
                                          : QString();
}

ReferenceModel::ReferenceModel(Direction direction, QObject *parent)
    : AddressableItemModel(parent)
    , incoming(direction == Direction::Incoming)
    , fields(
          incoming ? QList<Field>{From, Type, Function, Code, Comment}
                   : QList<Field>{From, Type, To, Function, Code, Comment})
{
    connect(Core(), &IaitoCore::commentsChanged, this, [this]() {
        qhelpers::emitColumnChanged(this, column(Comment));
    });
}

void ReferenceModel::setReferences(QList<XrefDescription> rows)
{
    beginResetModel();
    refs = std::move(rows);
    endResetModel();
}

int ReferenceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : refs.size();
}

int ReferenceModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : fields.size();
}

RVA ReferenceModel::address(const QModelIndex &index) const
{
    const auto &ref = refs.at(index.row());
    return incoming ? ref.from : ref.to;
}

QVariant ReferenceModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= refs.size() || index.column() >= fields.size()) {
        return {};
    }
    const auto &ref = refs.at(index.row());
    if (role == Qt::UserRole) {
        return QVariant::fromValue(ref);
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (fields.at(index.column())) {
    case From:
        return ref.from_str;
    case Type:
        return typeLabel(ref.type);
    case To:
        return ref.to_str;
    case Function:
        return functionNames.name(address(index));
    case Code:
        return instruction(ref, incoming);
    case Comment:
        return Core()->getCommentAt(address(index));
    }
    return {};
}

QVariant ReferenceModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal || section < 0
        || section >= fields.size()) {
        return {};
    }
    switch (fields.at(section)) {
    case From:
        return tr("From");
    case Type:
        return tr("Type");
    case To:
        return tr("To");
    case Function:
        return incoming ? tr("Function") : tr("Name");
    case Code:
        return tr("Code");
    case Comment:
        return tr("Comment");
    }
    return {};
}

ReferenceProxyModel::ReferenceProxyModel(ReferenceModel *model, QObject *parent)
    : AddressableFilterProxyModel(model, parent)
    , model(model)
{
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    setSortCaseSensitivity(Qt::CaseInsensitive);
}

bool ReferenceProxyModel::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    if (!filterAcceptsType(row, parent)) {
        return false;
    }
    const auto &ref = model->refs.at(row);
    const auto matches = [this, row](ReferenceModel::Field field) {
        return model->index(row, model->column(field)).data().toString().contains(FILTER_REGEX);
    };
    return ref.from_str.contains(FILTER_REGEX) || ref.type.contains(FILTER_REGEX)
           || (!model->incoming && ref.to_str.contains(FILTER_REGEX))
           || matches(ReferenceModel::Function) || matches(ReferenceModel::Comment);
}

bool ReferenceProxyModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    const auto &l = model->refs.at(left.row());
    const auto &r = model->refs.at(right.row());
    switch (model->fields.at(left.column())) {
    case ReferenceModel::From:
        return l.from < r.from;
    case ReferenceModel::To:
        return l.to < r.to;
    case ReferenceModel::Type:
        return l.type < r.type;
    case ReferenceModel::Function:
    case ReferenceModel::Comment:
        return left.data().toString() < right.data().toString();
    case ReferenceModel::Code:
        return false;
    }
    return false;
}
