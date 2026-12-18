#include "FlagsWidget.h"
#include "NameListView.h"
#include "common/Helpers.h"
#include "common/ShortcutManager.h"
#include "core/MainWindow.h"
#include "ui_FlagsWidget.h"

#include <QComboBox>
#include <QInputDialog>
#include <QMenu>
#include <QShortcut>
#include <QStandardItemModel>
#include <QTreeWidget>

FlagsModel::FlagsModel(QList<FlagDescription> *flags, QObject *parent)
    : AddressableItemModel<QAbstractListModel>(parent)
    , flags(flags)
{}

int FlagsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : flags->count();
}

int FlagsModel::columnCount(const QModelIndex &) const
{
    return Columns::COUNT;
}

QVariant FlagsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= flags->count())
        return QVariant();

    const FlagDescription &flag = flags->at(index.row());

    switch (role) {
    case AddressableItemModelI::FlagNameRole:
        return flag.name;
    case Qt::ForegroundRole:
        if (index.column() == NAME) {
            const QColor color(Core()->flagColor(flag.name));
            if (color.isValid()) {
                return color;
            }
        }
        return {};
    case Qt::DisplayRole:
        switch (index.column()) {
        case SIZE:
            return RSizeString(flag.size);
        case OFFSET:
            return RAddressString(flag.offset);
        case NAME:
            return flag.name;
        case REALNAME:
            return flag.realname;
        case COMMENT:
            return Core()->getCommentAt(flag.offset);
        default:
            return QVariant();
        }
    case FlagDescriptionRole:
        return QVariant::fromValue(flag);
    default:
        return QVariant();
    }
}

QVariant FlagsModel::headerData(int section, Qt::Orientation, int role) const
{
    switch (role) {
    case Qt::DisplayRole:
        switch (section) {
        case SIZE:
            return tr("Size");
        case OFFSET:
            return tr("Offset");
        case NAME:
            return tr("Name");
        case REALNAME:
            return tr("Real Name");
        case COMMENT:
            return tr("Comment");
        default:
            return QVariant();
        }
    default:
        return QVariant();
    }
}

RVA FlagsModel::address(const QModelIndex &index) const
{
    const FlagDescription &flag = flags->at(index.row());
    return flag.offset;
}

QString FlagsModel::name(const QModelIndex &index) const
{
    const FlagDescription &flag = flags->at(index.row());
    return flag.name;
}

const FlagDescription *FlagsModel::description(QModelIndex index) const
{
    if (index.row() < flags->size()) {
        return &flags->at(index.row());
    }
    return nullptr;
}

FlagsSortFilterProxyModel::FlagsSortFilterProxyModel(FlagsModel *source_model, QObject *parent)
    : AddressableFilterProxyModel(source_model, parent)
{}

bool FlagsSortFilterProxyModel::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    QModelIndex index = sourceModel()->index(row, 0, parent);
    FlagDescription flag = index.data(FlagsModel::FlagDescriptionRole).value<FlagDescription>();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return flag.name.contains(this->filterRegularExpression())
           || flag.realname.contains(this->filterRegularExpression());
#else
    return flag.name.contains(filterRegExp()) || flag.realname.contains(filterRegExp());
#endif
}

bool FlagsSortFilterProxyModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    auto source = static_cast<FlagsModel *>(sourceModel());
    auto left_flag = source->description(left);
    auto right_flag = source->description(right);

    switch (left.column()) {
    case FlagsModel::SIZE:
        if (left_flag->size != right_flag->size)
            return left_flag->size < right_flag->size;
    // fallthrough
    case FlagsModel::OFFSET:
        if (left_flag->offset != right_flag->offset)
            return left_flag->offset < right_flag->offset;
    // fallthrough
    case FlagsModel::NAME:
        return left_flag->name < right_flag->name;

    case FlagsModel::REALNAME:
        return left_flag->realname < right_flag->realname;

    case FlagsModel::COMMENT:
        return Core()->getCommentAt(left_flag->offset) < Core()->getCommentAt(right_flag->offset);

    default:
        break;
    }

    // fallback
    return left_flag->offset < right_flag->offset;
}

FlagsWidget::FlagsWidget(MainWindow *main)
    : IaitoDockWidget(main)
    , ui(new Ui::FlagsWidget)
    , main(main)
    , tree(new IaitoTreeWidget(this))
{
    ui->setupUi(this);

    // Add Status Bar footer
    tree->addStatusBar(ui->verticalLayout);

    flags_model = new FlagsModel(&flags, this);
    flags_proxy_model = new FlagsSortFilterProxyModel(flags_model, this);
    connect(
        ui->quickFilterView,
        &QuickFilterView::filterTextChanged,
        flags_proxy_model,
        &AddressableFilterProxyModel::setFilterWildcard);
    ui->flagsTreeView->setMainWindow(mainWindow);
    ui->flagsTreeView->setModel(static_cast<QAbstractItemModel *>(flags_proxy_model));
    auto names = new NameListView(
        ui->flagsTreeView,
        ui->flagsTreeView->getItemContextMenu()->viewMenu(),
        flags_proxy_model,
        FlagsModel::NAME,
        objectName());
    ui->quickFilterView->addActionButton(names->toggleAction());
    ui->flagsTreeView->sortByColumn(FlagsModel::OFFSET, Qt::AscendingOrder);
    connect(ui->flagsTreeView, &QTreeView::clicked, this, &FlagsWidget::selectFlagRange);
    connect(ui->flagsTreeView, &QTreeView::activated, this, &FlagsWidget::selectFlagRange);

    // Ctrl-F to move the focus to the Filter search box
    QShortcut *searchShortcut = ShortcutMgr()->registerShortcut("list.showFilter", this);
    connect(searchShortcut, &QShortcut::activated, ui->quickFilterView, &QuickFilterView::showFilter);
    searchShortcut->setContext(Qt::WidgetWithChildrenShortcut);

    // Esc to clear the filter entry
    QShortcut *clearShortcut = ShortcutMgr()->registerShortcut("list.clearFilter", this);
    connect(clearShortcut, &QShortcut::activated, [this] { ui->quickFilterView->clearFilter(); });
    connect(
        ui->quickFilterView,
        &QuickFilterView::filterClosed,
        ui->flagsTreeView,
        static_cast<void (QWidget::*)()>(&QWidget::setFocus));
    clearShortcut->setContext(Qt::WidgetWithChildrenShortcut);

    connect(ui->quickFilterView, &QuickFilterView::filterTextChanged, this, [this] {
        tree->showItemsNumber(flags_proxy_model->rowCount());
    });

    setScrollMode();

    connect(Core(), &IaitoCore::flagsChanged, this, &FlagsWidget::flagsChanged);
    connect(Core(), &IaitoCore::codeRebased, this, &FlagsWidget::flagsChanged);
    auto *deferrer = createRefreshDeferrer([this]() { refreshFlagspaces(); });
    connect(Core(), &IaitoCore::refreshAll, this, [this, deferrer]() {
        if (deferrer->attemptRefresh(nullptr)) {
            refreshFlagspaces();
            return;
        }
        // Keep address completion available without parsing and sorting the full
        // flag table in a hidden dock at each stage of a background load.
        QStringList names;
        r_flag_foreach(
            Core()->core()->flags,
            [](RFlagItem *flag, void *user) {
                static_cast<QStringList *>(user)->append(QString::fromUtf8(flag->name));
                return true;
            },
            &names);
        this->main->refreshOmniBar(names);
    });
    connect(Core(), &IaitoCore::commentsChanged, this, [this]() {
        qhelpers::emitColumnChanged(flags_model, FlagsModel::COMMENT);
    });

    auto menu = ui->flagsTreeView->getItemContextMenu();
    menu->addSeparator();
    menu->addAction(ui->actionRename);
    menu->addAction(ui->actionDelete);
    connect(menu, &QMenu::aboutToShow, this, [this] {
        const bool hasFlag = ui->flagsTreeView->itemAddress(ui->flagsTreeView->currentIndex())
                             != RVA_INVALID;
        ui->actionRename->setEnabled(hasFlag);
        ui->actionDelete->setEnabled(hasFlag);
    });
    connect(
        ui->flagsTreeView->selectionModel(),
        &QItemSelectionModel::currentChanged,
        this,
        [this](const QModelIndex &index) {
            const bool hasFlag = ui->flagsTreeView->itemAddress(index) != RVA_INVALID;
            ui->actionRename->setEnabled(hasFlag);
            ui->actionDelete->setEnabled(hasFlag);
        });
    addAction(ui->actionRename);
    addAction(ui->actionDelete);
}

FlagsWidget::~FlagsWidget()
{
    delete flags_proxy_model;
    delete flags_model;
}

void FlagsWidget::selectFlagRange(const QModelIndex &index)
{
    const QVariant description = index.data(FlagsModel::FlagDescriptionRole);
    if (!description.isValid()) {
        return;
    }

    const auto flag = description.value<FlagDescription>();
    Core()->clearAddressRangeSelection();
    if (flag.size > 0 && flag.size < 1024 && flag.size <= RVA_MAX - flag.offset) {
        Core()->setAddressRangeSelection(flag.offset, flag.offset + flag.size - 1);
    }
}

void FlagsWidget::on_flagspaceCombo_currentTextChanged(const QString &arg1)
{
    Q_UNUSED(arg1);

    refreshFlags();
}

void FlagsWidget::on_actionRename_triggered()
{
    const QModelIndex index = ui->flagsTreeView->selectionModel()->currentIndex();
    if (!index.isValid() || !index.data(FlagsModel::FlagDescriptionRole).isValid()) {
        return;
    }
    FlagDescription flag = index.data(FlagsModel::FlagDescriptionRole).value<FlagDescription>();

    bool ok;
    QString newName = QInputDialog::getText(
        this,
        tr("Rename flag %1").arg(flag.name),
        tr("Flag name:"),
        QLineEdit::Normal,
        flag.name,
        &ok);
    if (ok && !newName.isEmpty()) {
        Core()->renameFlag(flag.name, newName);
    }
}

void FlagsWidget::on_actionDelete_triggered()
{
    const QModelIndex index = ui->flagsTreeView->selectionModel()->currentIndex();
    if (!index.isValid() || !index.data(FlagsModel::FlagDescriptionRole).isValid()) {
        return;
    }
    FlagDescription flag = index.data(FlagsModel::FlagDescriptionRole).value<FlagDescription>();
    Core()->delFlag(flag.name);
}

void FlagsWidget::flagsChanged()
{
    refreshFlagspaces();
}

void FlagsWidget::refreshFlagspaces()
{
    int cur_idx = ui->flagspaceCombo->currentIndex();
    if (cur_idx < 0)
        cur_idx = 0;

    disableFlagRefresh = true; // prevent duplicate flag refresh caused by
                               // flagspaceCombo modifications
    ui->flagspaceCombo->clear();
    ui->flagspaceCombo->addItem(tr("(all)"));

    for (const FlagspaceDescription &i : Core()->getAllFlagspaces()) {
        ui->flagspaceCombo->addItem(i.name, QVariant::fromValue(i));
    }

    if (cur_idx > 0)
        ui->flagspaceCombo->setCurrentIndex(cur_idx);
    disableFlagRefresh = false;

    refreshFlags();
}

void FlagsWidget::refreshFlags()
{
    if (disableFlagRefresh) {
        return;
    }
    QString flagspace;

    QVariant flagspace_data = ui->flagspaceCombo->currentData();
    if (flagspace_data.isValid())
        flagspace = flagspace_data.value<FlagspaceDescription>().name;

    flags_model->beginResetModel();
    flags = Core()->getAllFlags(flagspace);
    flags_model->endResetModel();

    qhelpers::adjustColumns(ui->flagsTreeView, FlagsModel::COUNT, 0);
    tree->showItemsNumber(flags_proxy_model->rowCount());

    // TODO: this is not a very good place for the following:
    QStringList flagNames;
    for (const FlagDescription &i : flags)
        flagNames.append(i.name);
    main->refreshOmniBar(flagNames);
}

void FlagsWidget::setScrollMode()
{
    qhelpers::setVerticalScrollMode(ui->flagsTreeView);
}
