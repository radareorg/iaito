#include "ListDockWidget.h"
#include "NameListView.h"
#include "common/Helpers.h"
#include "common/ShortcutManager.h"
#include "core/MainWindow.h"
#include "menus/AddressableItemContextMenu.h"
#include "ui_ListDockWidget.h"

#include <QFont>
#include <QMenu>
#include <QResizeEvent>
#include <QShortcut>

ListDockWidget::ListDockWidget(MainWindow *main, SearchBarPolicy searchBarPolicy)
    : IaitoDockWidget(main)
    , ui(new Ui::ListDockWidget)
    , tree(new IaitoTreeWidget(this))
    , searchBarPolicy(searchBarPolicy)
{
    ui->setupUi(this);
    qhelpers::bindFont(ui->treeView, false, true);

    if (searchBarPolicy != SearchBarPolicy::Hide) {
        // Ctrl-F to show/hide the filter entry
        QShortcut *searchShortcut = ShortcutMgr()->registerShortcut("list.showFilter", this);
        connect(
            searchShortcut,
            &QShortcut::activated,
            ui->quickFilterView,
            &QuickFilterView::showFilter);
        searchShortcut->setContext(Qt::WidgetWithChildrenShortcut);

        // Esc to clear the filter entry
        QShortcut *clearShortcut = ShortcutMgr()->registerShortcut("list.clearFilter", this);
        connect(clearShortcut, &QShortcut::activated, [this]() {
            ui->quickFilterView->clearFilter();
            ui->treeView->setFocus();
        });
        clearShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    }

    qhelpers::setVerticalScrollMode(ui->treeView);

    ui->treeView->setMainWindow(mainWindow);

    if (searchBarPolicy != SearchBarPolicy::ShowByDefault) {
        ui->quickFilterView->closeFilter();
    }
}

ListDockWidget::~ListDockWidget()
{
    // Detach the view from its model early to avoid Qt asking the model
    // for data during widget teardown after our backing data members
    // have already been destroyed in derived classes.
    // The static_cast disambiguates against
    // AddressableItemList::setModel(AddressableItemModelI *).
    if (ui && ui->treeView) {
        ui->treeView->setModel(static_cast<QAbstractItemModel *>(nullptr));
    }
}

void ListDockWidget::showCount(bool show)
{
    if (show) {
        tree->addStatusBar(ui->verticalLayout);
        if (objectFilterProxyModel) {
            tree->showItemsNumber(objectFilterProxyModel->rowCount());
        }
    }
    tree->showStatusBar(show);
}

void ListDockWidget::setStatusBarSizeGripEnabled(bool enabled)
{
    tree->setStatusBarSizeGripEnabled(enabled);
}

void ListDockWidget::setModels(
    AddressableFilterProxyModel *objectFilterProxyModel, int nameColumn, int typeColumn)
{
    this->objectFilterProxyModel = objectFilterProxyModel;
    if (typeColumn >= 0) {
        ui->quickFilterView->setTypeFilter(objectFilterProxyModel, typeColumn);
    }

    // AddressableFilterProxyModel inherits both AddressableItemModelI and
    // QSortFilterProxyModel, so pin the QAbstractItemModel overload
    // explicitly against AddressableItemList::setModel(AddressableItemModelI *).
    ui->treeView->setModel(static_cast<QAbstractItemModel *>(objectFilterProxyModel));
    if (nameColumn >= 0) {
        auto names = new NameListView(
            ui->treeView,
            ui->treeView->getItemContextMenu()->viewMenu(),
            objectFilterProxyModel,
            nameColumn,
            objectName());
        ui->quickFilterView->addActionButton(names->toggleAction());
    }

    connect(
        ui->quickFilterView,
        &QuickFilterView::filterTextChanged,
        objectFilterProxyModel,
        &AddressableFilterProxyModel::setFilterWildcard);
    connect(
        ui->quickFilterView,
        &QuickFilterView::filterClosed,
        ui->treeView,
        static_cast<void (QWidget::*)()>(&QWidget::setFocus));

    const auto updateCount = [this, objectFilterProxyModel] {
        tree->showItemsNumber(objectFilterProxyModel->rowCount());
    };
    connect(objectFilterProxyModel, &QAbstractItemModel::modelReset, this, updateCount);
    connect(objectFilterProxyModel, &QAbstractItemModel::rowsInserted, this, updateCount);
    connect(objectFilterProxyModel, &QAbstractItemModel::rowsRemoved, this, updateCount);
}
