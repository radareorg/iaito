#include "RefsWidget.h"
#include "common/Helpers.h"
#include "common/ReferenceModel.h"
#include "core/MainWindow.h"
#include "ui_ListDockWidget.h"

#include <utility>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

RefsWidget::RefsWidget(MainWindow *main)
    : ListDockWidget(main)
{
    setWindowTitle(tr("Refs"));
    setObjectName("RefsWidget");
    setStatusBarSizeGripEnabled(false);

    model = new ReferenceModel(ReferenceModel::Direction::Outgoing, this);
    setModels(new ReferenceProxyModel(model, this), -1, model->column(ReferenceModel::Type));
    ui->treeView->sortByColumn(model->column(ReferenceModel::From), Qt::AscendingOrder);

    refreshDeferrer = createRefreshDeferrer([this]() { refreshRefs(); });
    connect(Core(), &IaitoCore::seekChanged, this, &RefsWidget::refreshRefs);
    connect(Core(), &IaitoCore::codeRebased, this, &RefsWidget::refreshRefs);
    connect(Core(), &IaitoCore::refreshAll, this, &RefsWidget::refreshRefs);
}

void RefsWidget::refreshRefs()
{
    if (!refreshDeferrer->attemptRefresh(nullptr)) {
        return;
    }
    QList<XrefDescription> refs;
    RVA offset = Core()->getOffset();
    RVA fcnAddr = Core()->getFunctionStart(offset);
    if (fcnAddr != RVA_INVALID) {
        QJsonArray arr = Core()->cmdj("axffj@" + QString::number(fcnAddr)).array();
        for (const QJsonValue value : arr) {
            QJsonObject o = value.toObject();
            XrefDescription ref;
            ref.type = o.value("type").toString();
            ref.from = o.value("at").toVariant().toULongLong();
            ref.to = o.value("ref").toVariant().toULongLong();
            ref.from_str = RAddressString(ref.from);
            QString name = o.value("name").toString();
            ref.to_str = name.isEmpty() ? RAddressString(ref.to) : name;
            refs << ref;
        }
    }
    model->setReferences(std::move(refs));

    qhelpers::adjustColumns(ui->treeView, model->columnCount(), 0);
}
