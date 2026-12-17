#include "XrefsWidget.h"
#include "common/Helpers.h"
#include "common/ReferenceModel.h"
#include "core/MainWindow.h"
#include "ui_ListDockWidget.h"

XrefsWidget::XrefsWidget(MainWindow *main)
    : ListDockWidget(main)
{
    setWindowTitle(tr("X-Refs"));
    setObjectName("XrefsWidget");
    setStatusBarSizeGripEnabled(false);

    model = new ReferenceModel(ReferenceModel::Direction::Incoming, this);
    setModels(new ReferenceProxyModel(model, this), -1, model->column(ReferenceModel::Type));
    ui->treeView->sortByColumn(model->column(ReferenceModel::From), Qt::AscendingOrder);

    refreshDeferrer = createRefreshDeferrer([this]() { refreshXrefs(); });
    connect(Core(), &IaitoCore::seekChanged, this, &XrefsWidget::refreshXrefs);
    connect(Core(), &IaitoCore::codeRebased, this, &XrefsWidget::refreshXrefs);
    connect(Core(), &IaitoCore::refreshAll, this, &XrefsWidget::refreshXrefs);
}

void XrefsWidget::refreshXrefs()
{
    if (!refreshDeferrer->attemptRefresh(nullptr)) {
        return;
    }
    model->setReferences(Core()->getXRefs(Core()->getOffset(), true, true));
    qhelpers::adjustColumns(ui->treeView, model->columnCount(), 0);
}
