#include "FunctionsWidget.h"
#include "common/ShortcutManager.h"
#include "ui_ListDockWidget.h"

#include "common/FunctionsTask.h"
#include "common/Helpers.h"
#include "common/Json.h"
#include "common/TempConfig.h"
#include "core/MainWindow.h"
#include "menus/AddressableItemContextMenu.h"
#include "menus/ColorPickerMenu.h"
#include "menus/PinPickerMenu.h"
#include "widgets/QuickFilterView.h"

#include <algorithm>
#include <QActionGroup>
#include <QApplication>
#include <QBoxLayout>
#include <QBrush>
#include <QCheckBox>
#include <QDebug>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLinearGradient>
#include <QMenu>
#include <QResource>
#include <QShortcut>
#include <QString>

namespace {

static const int kMaxTooltipWidth = 400;
static const int kMaxTooltipDisasmPreviewLines = 10;
static const int kMaxTooltipHighlightsLines = 5;

} // namespace

FunctionModel::FunctionModel(
    QList<FunctionDescription> *functions,
    QSet<RVA> *importAddresses,
    ut64 *mainAddress,
    bool nested,
    QFont default_font,
    QFont highlight_font,
    QObject *parent)
    : AddressableItemModel<>(parent)
    , functions(functions)
    , importAddresses(importAddresses)
    , mainAddress(mainAddress)
    , highlightFont(highlight_font)
    , defaultFont(default_font)
    , nested(nested)
    , currentIndex(-1)

{
    connect(Core(), &IaitoCore::seekChanged, this, &FunctionModel::seekChanged);
    connect(Core(), &IaitoCore::functionRenamed, this, &FunctionModel::functionRenamed);
}

QModelIndex FunctionModel::index(int row, int column, const QModelIndex &parent) const
{
    if (!parent.isValid())
        return createIndex(row, column,
                           (quintptr) 0); // root function nodes have id = 0

    return createIndex(
        row,
        column,
        (quintptr) (parent.row() + 1)); // sub-nodes have id = function index + 1
}

QModelIndex FunctionModel::parent(const QModelIndex &index) const
{
    if (!index.isValid() || index.column() != 0) {
        return QModelIndex();
    }

    if (index.internalId() == 0) {
        return QModelIndex();
    }
    return this->index((int) (index.internalId() - 1), 0);
}

int FunctionModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return functions->count();
    }

    if (nested) {
        if (parent.internalId() == 0) {
            // sub-nodes for nested functions
            return ColumnCount - 1;
        }
    }
    return 0;
}

int FunctionModel::columnCount(const QModelIndex & /*parent*/) const
{
    return nested ? 1 : ColumnCount;
}

bool FunctionModel::functionIsImport(ut64 addr) const
{
    return importAddresses->contains(addr);
}

bool FunctionModel::functionIsMain(ut64 addr) const
{
    return addr != RVA_INVALID && *mainAddress == addr;
}

QVariant FunctionModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    }

    int function_index;
    bool subnode;
    if (index.internalId() != 0) { // sub-node
        function_index = index.parent().row();
        subnode = true;
    } else { // root function node
        function_index = index.row();
        subnode = false;
    }

    if (function_index < 0 || function_index >= functions->count()) {
        return QVariant();
    }

    const FunctionDescription &function = functions->at(function_index);

    switch (role) {
    case Qt::DisplayRole:
        if (nested) {
            if (subnode) {
                switch (index.row()) {
                case 0:
                    return tr("Address: %1").arg(RAddressString(function.offset));
                case 1:
                    return tr("Size: %1").arg(RSizeString(function.realSize)); // linearSize
                case 2:
                    return tr("Import: %1")
                        .arg(functionIsImport(function.offset) ? tr("true") : tr("false"));
                case 3:
                    return tr("Nargs: %1").arg(RSizeString(function.nargs));
                case 4:
                    return tr("Nbbs: %1").arg(RSizeString(function.nbbs));
                case 5:
                    return tr("Nlocals: %1").arg(RSizeString(function.nlocals));
                case 6:
                    return tr("Call type: %1").arg(function.calltype);
                case 7:
                    return tr("Edges: %1").arg(function.edges);
                case 8:
                    return tr("StackFrame: %1").arg(function.stackframe);
                case 9:
                    return tr("Comment: %1").arg(Core()->getCommentAt(function.offset));
#if R2_ABIVERSION >= 184
                case 10:
                    return tr("Attributes: %1").arg(function.attributes);
#endif
                default:
                    return QVariant();
                }
            } else
                return function.pin.isEmpty()
                           ? function.name
                           : QStringLiteral("%1 %2").arg(function.pin, function.name);
        } else {
            switch (index.column()) {
            case NameColumn:
                return function.pin.isEmpty()
                           ? function.name
                           : QStringLiteral("%1 %2").arg(function.pin, function.name);
            case SizeColumn:
                return QString::number(function.realSize);
                // return QString::number(function.linearSize);
            case OffsetColumn:
                return RAddressString(function.offset);
            case NargsColumn:
                return QString::number(function.nargs);
            case NlocalsColumn:
                return QString::number(function.nlocals);
            case NbbsColumn:
                return QString::number(function.nbbs);
            case CalltypeColumn:
                return function.calltype;
            case EdgesColumn:
                return QString::number(function.edges);
            case FrameColumn:
                return QString::number(function.stackframe);
            case CommentColumn:
                return Core()->getCommentAt(function.offset);
#if R2_ABIVERSION >= 184
            case AttributesColumn:
                return function.attributes;
#endif
            default:
                return QVariant();
            }
        }

    case Qt::DecorationRole:
        if (importAddresses->contains(function.offset)
            && (nested ? false : index.column() == ImportColumn)) {
            const static QIcon importIcon(":/img/icons/import_light.svg");
            return importIcon;
        }
        return QVariant();

    case Qt::FontRole:
        if (currentIndex == function_index)
            return highlightFont;
        return defaultFont;

    case Qt::TextAlignmentRole:
        if (index.column() == 1)
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);

    case Qt::ToolTipRole: {
        QStringList disasmPreview
            = Core()->getDisassemblyPreview(function.offset, kMaxTooltipDisasmPreviewLines);
        // its slow, so disabled
        // const QStringList &similar = Core()->cmdList(QStringLiteral("cgfa @
        // %1").arg(function.offset));
        const QStringList &summary = Core()->cmdList(
            QStringLiteral("pdsf @ %1").arg(function.offset));
        const QFont &fnt = Config()->getFont();
        QFontMetrics fm{fnt};

        // elide long strings using current disasm font metrics
        QStringList highlights;
        for (const QString &s : summary) {
            highlights << fm.elidedText(s, Qt::ElideRight, kMaxTooltipWidth);
            if (highlights.length() > kMaxTooltipHighlightsLines) {
                highlights << "...";
                break;
            }
        }
        if (disasmPreview.isEmpty() && highlights.isEmpty())
            return QVariant();

        QString toolTipContent
            = QStringLiteral(
                  "<html><div style=\"font-family: %1; font-size: %2pt; "
                  "white-space: nowrap;\">")
                  .arg(fnt.family())
                  .arg(qMax(6, fnt.pointSize() - 1)); // slightly decrease font size, to keep
                                                      // more text in the same box

        if (!disasmPreview.isEmpty())
            toolTipContent += tr("<div style=\"margin-bottom: 10px;\"><strong>Disassembly "
                                 "preview</strong>:<br>%1</div>")
                                  .arg(disasmPreview.join("<br>"));

        if (!highlights.isEmpty()) {
            toolTipContent += tr("<div><strong>Highlights</strong>:<br>%1</div>")
                                  .arg(highlights.join(QLatin1Char('\n'))
                                           .toHtmlEscaped()
                                           .replace(QLatin1Char('\n'), "<br>"));
        }
#if 0
        if (!similar.isEmpty()) {
            toolTipContent += tr("<div><strong>Similar</strong>:<br>%1</div>")
                              .arg(similar.join(QLatin1Char('\n')).toHtmlEscaped().replace(QLatin1Char('\n'), "<br>"));
        }
#endif
        toolTipContent += "</div></html>";
        return toolTipContent;
    }

    case Qt::BackgroundRole:
        if (!function.color.isEmpty()) {
            QColor bg(function.color);
            if (bg.isValid()) {
                QLinearGradient grad(1.0, 0.0, 0.2, 0.0);
                grad.setCoordinateMode(QGradient::ObjectBoundingMode);
                QColor tintStart = bg;
                tintStart.setAlpha(110);
                QColor tintEnd = bg;
                tintEnd.setAlpha(0);
                grad.setColorAt(0.0, tintStart);
                grad.setColorAt(1.0, tintEnd);
                return QVariant(QBrush(grad));
            }
        }
        return QVariant();

    case AddressableItemModelI::FlagNameRole:
        return Core()->flagNameAt(function.offset, {function.name});
    case Qt::ForegroundRole:
        if (index.column() == NameColumn) {
            const QColor color(Core()->flagColor(data(index, FlagNameRole).toString()));
            if (color.isValid()) {
                return qhelpers::readableColor(color, qApp->palette().color(QPalette::Base));
            }
        }
        if (functionIsImport(function.offset))
            return qhelpers::readableColor(
                ConfigColor("gui.imports"), qApp->palette().color(QPalette::Base));
        if (functionIsMain(function.offset))
            return qhelpers::readableColor(
                ConfigColor("gui.main"), qApp->palette().color(QPalette::Base));
        return QVariant(this->property("color"));

    case FunctionDescriptionRole:
        return QVariant::fromValue(function);

    case IsImportRole:
        return importAddresses->contains(function.offset);

    default:
        return QVariant();
    }
}

QVariant FunctionModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role == Qt::DisplayRole && orientation == Qt::Horizontal) {
        if (nested) {
            return tr("Name");
        } else {
            switch (section) {
            case NameColumn:
                return tr("Name");
            case SizeColumn:
                return tr("Size");
            case ImportColumn:
                return tr("Imp.");
            case OffsetColumn:
                return tr("Address");
            case NargsColumn:
                return tr("Nargs");
            case NlocalsColumn:
                return tr("Nlocals");
            case NbbsColumn:
                return tr("Nbbs");
            case CalltypeColumn:
                return tr("Call type");
            case EdgesColumn:
                return tr("Edges");
            case FrameColumn:
                return tr("StackFrame");
            case CommentColumn:
                return tr("Comment");
#if R2_ABIVERSION >= 184
            case AttributesColumn:
                return tr("Attributes");
#endif
            default:
                return QVariant();
            }
        }
    }

    return QVariant();
}

void FunctionModel::setNested(bool nested)
{
    beginResetModel();
    this->nested = nested;
    updateCurrentIndex();
    endResetModel();
}

RVA FunctionModel::address(const QModelIndex &index) const
{
    auto function = data(index, FunctionDescriptionRole).value<FunctionDescription>();
    return function.offset;
}

QString FunctionModel::name(const QModelIndex &index) const
{
    auto function = data(index, FunctionDescriptionRole).value<FunctionDescription>();
    return function.name;
}

void FunctionModel::seekChanged(RVA)
{
    int previousIndex = currentIndex;
    if (updateCurrentIndex()) {
        if (previousIndex >= 0) {
            emit dataChanged(index(previousIndex, 0), index(previousIndex, columnCount() - 1));
        }
        if (currentIndex >= 0) {
            emit dataChanged(index(currentIndex, 0), index(currentIndex, columnCount() - 1));
        }
    }
}

bool FunctionModel::updateCurrentIndex()
{
    const RVA start = Core()->getFunctionStart(Core()->getOffset());
    int row = -1;
    if (start != RVA_INVALID) {
        for (int i = 0; i < functions->size(); ++i) {
            if (functions->at(i).offset == start) {
                row = i;
                break;
            }
        }
    }
    const bool changed = currentIndex != row;
    currentIndex = row;
    return changed;
}

void FunctionModel::functionRenamed(const RVA offset, const QString &new_name)
{
    for (int i = 0; i < functions->count(); i++) {
        FunctionDescription &function = (*functions)[i];
        if (function.offset == offset) {
            function.name = new_name;
            emit dataChanged(index(i, 0), index(i, columnCount() - 1));
        }
    }
}

FunctionSortFilterProxyModel::FunctionSortFilterProxyModel(
    FunctionModel *source_model, QObject *parent)
    : AddressableFilterProxyModel(source_model, parent)
{
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    setSortCaseSensitivity(Qt::CaseInsensitive);
}

void FunctionSortFilterProxyModel::setPinnedOnly(bool enabled)
{
    if (pinnedOnlyEnabled == enabled) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    pinnedOnlyEnabled = enabled;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    pinnedOnlyEnabled = enabled;
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    invalidateFilter();
    QT_WARNING_POP
#endif
}

bool FunctionSortFilterProxyModel::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    QModelIndex index = sourceModel()->index(row, 0, parent);
    FunctionDescription function
        = index.data(FunctionModel::FunctionDescriptionRole).value<FunctionDescription>();
    if (pinnedOnlyEnabled && function.pin.isEmpty()) {
        return false;
    }
    return function.name.contains(FILTER_REGEX);
}

bool FunctionSortFilterProxyModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    if (!left.isValid() || !right.isValid()) {
        return false;
    }

    if (left.parent().isValid() || right.parent().isValid()) {
        return false;
    }
    FunctionDescription left_function
        = left.data(FunctionModel::FunctionDescriptionRole).value<FunctionDescription>();
    FunctionDescription right_function
        = right.data(FunctionModel::FunctionDescriptionRole).value<FunctionDescription>();

    if (static_cast<FunctionModel *>(sourceModel())->isNested()) {
        return left_function.name < right_function.name;
    } else {
        switch (left.column()) {
        case FunctionModel::OffsetColumn:
            return left_function.offset < right_function.offset;
        case FunctionModel::SizeColumn:
            if (left_function.realSize != right_function.realSize)
                return left_function.realSize < right_function.realSize;
            // if (left_function.linearSize != right_function.linearSize)
            //    return left_function.linearSize < right_function.linearSize;
            break;
        case FunctionModel::ImportColumn: {
            bool left_is_import = left.data(FunctionModel::IsImportRole).toBool();
            bool right_is_import = right.data(FunctionModel::IsImportRole).toBool();
            if (left_is_import != right_is_import) {
                return !left_is_import;
            }
            break;
        }
        case FunctionModel::NameColumn:
            return left_function.name < right_function.name;
        case FunctionModel::NargsColumn:
            if (left_function.nargs != right_function.nargs)
                return left_function.nargs < right_function.nargs;
            break;
        case FunctionModel::NlocalsColumn:
            if (left_function.nlocals != right_function.nlocals)
                return left_function.nlocals < right_function.nlocals;
            break;
        case FunctionModel::NbbsColumn:
            if (left_function.nbbs != right_function.nbbs)
                return left_function.nbbs < right_function.nbbs;
            break;
        case FunctionModel::CalltypeColumn:
            return left_function.calltype < right_function.calltype;
#if R2_ABIVERSION >= 184
        case FunctionModel::AttributesColumn:
            if (left_function.attributes != right_function.attributes)
                return left_function.attributes < right_function.attributes;
            break;
#endif
        case FunctionModel::EdgesColumn:
            if (left_function.edges != right_function.edges)
                return left_function.edges < right_function.edges;
            break;
        case FunctionModel::FrameColumn:
            if (left_function.stackframe != right_function.stackframe)
                return left_function.stackframe < right_function.stackframe;
            break;
        case FunctionModel::CommentColumn:
            return Core()->getCommentAt(left_function.offset)
                   < Core()->getCommentAt(right_function.offset);
        default:
            return false;
        }

        return left_function.offset < right_function.offset;
    }
}

FunctionsWidget::FunctionsWidget(MainWindow *main)
    : ListDockWidget(main)
    , actionRename(tr("Rename"), this)
    , actionUndefine(tr("Undefine"), this)
    , actionHorizontal(tr("Horizontal"), this)
    , actionVertical(tr("Vertical"), this)
{
    setWindowTitle(tr("Functions"));
    setObjectName("FunctionsWidget");

    setTooltipStylesheet();
    connect(Config(), &Configuration::colorsUpdated, this, &FunctionsWidget::setTooltipStylesheet);

    QFont default_font = Config()->getFont();
    QFont highlight_font = Config()->getFont();
    highlight_font.setBold(true);

    functionModel = new FunctionModel(
        &functions, &importAddresses, &mainAddress, false, default_font, highlight_font, this);
    functionProxyModel = new FunctionSortFilterProxyModel(functionModel, this);
    setModels(functionProxyModel, FunctionModel::NameColumn);
    ui->treeView->sortByColumn(FunctionModel::NameColumn, Qt::AscendingOrder);

    connect(Config(), &Configuration::fontsUpdated, this, [this]() {
        functionModel->defaultFont = Config()->getFont();
        functionModel->highlightFont = Config()->getFont();
        functionModel->highlightFont.setBold(true);
        const int rows = functionModel->rowCount();
        const int cols = functionModel->columnCount();
        if (rows > 0 && cols > 0) {
            emit functionModel->dataChanged(
                functionModel->index(0, 0),
                functionModel->index(rows - 1, cols - 1),
                {Qt::FontRole});
        }
    });

    titleContextMenu = new QMenu(this);
    auto viewTypeGroup = new QActionGroup(titleContextMenu);
    actionHorizontal.setCheckable(true);
    actionHorizontal.setActionGroup(viewTypeGroup);
    connect(&actionHorizontal, &QAction::toggled, this, &FunctionsWidget::onActionHorizontalToggled);
    actionVertical.setCheckable(true);
    actionVertical.setActionGroup(viewTypeGroup);
    connect(&actionVertical, &QAction::toggled, this, &FunctionsWidget::onActionVerticalToggled);
    titleContextMenu->addActions(viewTypeGroup->actions());

    ShortcutMgr()->bindAction("functions.rename", &actionRename);
    actionRename.setShortcutContext(Qt::ShortcutContext::WidgetWithChildrenShortcut);
    connect(
        &actionRename,
        &QAction::triggered,
        this,
        &FunctionsWidget::onActionFunctionsRenameTriggered);
    connect(
        &actionUndefine,
        &QAction::triggered,
        this,
        &FunctionsWidget::onActionFunctionsUndefineTriggered);

    auto itemConextMenu = ui->treeView->getItemContextMenu();
    itemConextMenu->editMenu()->addSeparator();
    itemConextMenu->setActionIcon(
        &actionRename, AddressableItemContextMenu::MenuIcon::Rename, QColor(67, 160, 71));
    itemConextMenu->editMenu()->addAction(&actionRename);
    itemConextMenu->setActionIcon(
        &actionUndefine, AddressableItemContextMenu::MenuIcon::Delete, QColor(216, 88, 64));
    itemConextMenu->editMenu()->addAction(&actionUndefine);
    auto *colorMenu = new ColorPickerMenu(tr("Set function color"), itemConextMenu);
    connect(
        colorMenu,
        &ColorPickerMenu::colorPicked,
        this,
        &FunctionsWidget::onActionFunctionColorPicked);
    actionSetColorMenu = itemConextMenu->appearanceMenu()->addMenu(colorMenu);
    itemConextMenu->setActionIcon(
        actionSetColorMenu, AddressableItemContextMenu::MenuIcon::Color, QColor(191, 128, 32));
    auto *pinMenu = new PinPickerMenu(tr("Pin function"), itemConextMenu);
    connect(pinMenu, &PinPickerMenu::pinPicked, this, &FunctionsWidget::onActionFunctionPinPicked);
    actionSetPinMenu = itemConextMenu->appearanceMenu()->addMenu(pinMenu);
    itemConextMenu->setActionIcon(
        actionSetPinMenu, AddressableItemContextMenu::MenuIcon::Pin, QColor(103, 80, 164));
    itemConextMenu->setWholeFunction(true);
    connect(itemConextMenu, &QMenu::aboutToShow, this, [this] {
        const bool hasFunction = ui->treeView->itemAddress(ui->treeView->currentIndex())
                                 != RVA_INVALID;
        actionRename.setEnabled(hasFunction);
        actionUndefine.setEnabled(hasFunction);
        actionSetColorMenu->setEnabled(hasFunction);
        actionSetPinMenu->setEnabled(hasFunction);
    });
    connect(
        ui->treeView->selectionModel(),
        &QItemSelectionModel::currentChanged,
        this,
        [this](const QModelIndex &index) {
            actionRename.setEnabled(ui->treeView->itemAddress(index) != RVA_INVALID);
        });

    addActions({&actionRename, &actionUndefine});

    if (auto *filterLayout = qobject_cast<QBoxLayout *>(ui->quickFilterView->layout())) {
        pinnedOnlyCheckBox = new QCheckBox(ui->quickFilterView);
        pinnedOnlyCheckBox->setAccessibleName(tr("Pinned only"));
        pinnedOnlyCheckBox->setToolTip(tr("Pinned only"));
        filterLayout->insertWidget(0, pinnedOnlyCheckBox);
        connect(pinnedOnlyCheckBox, &QCheckBox::toggled, this, [this](bool checked) {
            functionProxyModel->setPinnedOnly(checked);
        });
    }

    // Use a custom context menu on the dock title bar
    actionHorizontal.setChecked(true);
    this->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, &FunctionsWidget::showTitleContextMenu);

    connect(Core(), &IaitoCore::functionsChanged, this, &FunctionsWidget::refreshTree);
    connect(Core(), &IaitoCore::codeRebased, this, &FunctionsWidget::refreshTree);
    connect(Core(), &IaitoCore::refreshAll, this, &FunctionsWidget::refreshTree);
    connect(Core(), &IaitoCore::flagsChanged, this, [this] {
        qhelpers::emitColumnChanged(functionModel, FunctionModel::NameColumn);
    });
    connect(Core(), &IaitoCore::commentsChanged, this, [this]() {
        qhelpers::emitColumnChanged(functionModel, FunctionModel::CommentColumn);
    });
}

FunctionsWidget::~FunctionsWidget() {}

void FunctionsWidget::refreshTree()
{
#if MONOTHREAD
    functionModel->beginResetModel();
    this->functions = Core()->getAllFunctions();
    importAddresses.clear();
    for (const ImportDescription &import : Core()->getAllImports()) {
        importAddresses.insert(import.plt);
    }

    mainAddress = JsonValueGetRVA(Core()->cmdj("iMj").object()["vaddr"]);

    functionModel->updateCurrentIndex();
    functionModel->endResetModel();

    // Fit the name, size, import marker and address columns.
    qhelpers::adjustColumns(ui->treeView, FunctionModel::OffsetColumn + 1, 0);
    if (ui->treeView->columnWidth(0) < 300) {
        ui->treeView->setColumnWidth(0, 300);
    }
#else
    if (task) {
        task->wait();
    }

    task = QSharedPointer<FunctionsTask>(new FunctionsTask());
    connect(
        task.data(),
        &FunctionsTask::fetchFinished,
        this,
        [this](const QList<FunctionDescription> &functions) {
            functionModel->beginResetModel();

            this->functions = functions;

            importAddresses.clear();
            for (const ImportDescription &import : Core()->getAllImports()) {
                importAddresses.insert(import.plt);
            }

            mainAddress = JsonValueGetRVA(Core()->cmdj("iMj").object()["vaddr"]);

            functionModel->updateCurrentIndex();
            functionModel->endResetModel();

            // Fit the name, size, import marker and address columns.
            qhelpers::adjustColumns(ui->treeView, FunctionModel::OffsetColumn + 1, 0);
            if (ui->treeView->columnWidth(0) < 300) {
                ui->treeView->setColumnWidth(0, 300);
            }
        });
    Core()->getAsyncTaskManager()->start(task);
#endif
}

void FunctionsWidget::changeSizePolicy(QSizePolicy::Policy hor, QSizePolicy::Policy ver)
{
    ui->dockWidgetContents->setSizePolicy(hor, ver);
}

void FunctionsWidget::onActionFunctionsRenameTriggered()
{
    // Get selected item in functions tree view
    const QModelIndex index = ui->treeView->selectionModel()->currentIndex();
    if (!index.isValid() || !index.data(FunctionModel::FunctionDescriptionRole).isValid()) {
        return;
    }
    FunctionDescription function
        = index.data(FunctionModel::FunctionDescriptionRole).value<FunctionDescription>();

    bool ok;
    // Create dialog
    QString newName = QInputDialog::getText(
        this,
        tr("Rename function %1").arg(function.name),
        tr("Function name:"),
        QLineEdit::Normal,
        function.name,
        &ok);
    // If user accepted
    if (ok && !newName.isEmpty()) {
        // Rename function in r2 core
        Core()->renameFunction(function.offset, newName);

        // Seek to new renamed function
        Core()->seekAndShow(function.offset);
    }
}

void FunctionsWidget::onActionFunctionsUndefineTriggered()
{
    const auto offsets = ui->treeView->selectedAddresses();
    for (RVA offset : offsets) {
        Core()->delFunction(offset);
    }
}

void FunctionsWidget::onActionFunctionColorPicked(const QString &r2Color)
{
    const auto offsets = ui->treeView->selectedAddresses();
    for (RVA offset : offsets) {
        if (r2Color.isEmpty()) {
            Core()->cmd(QStringLiteral("abc- @ %1").arg(offset));
        } else {
            Core()->cmd(QStringLiteral("abc %1 @ %2").arg(r2Color).arg(offset));
        }
    }
    refreshTree();
    if (!offsets.isEmpty()) {
        emit Core() -> refreshCodeViews();
    }
}

void FunctionsWidget::onActionFunctionPinPicked(const QString &emoji)
{
    const auto offsets = ui->treeView->selectedAddresses();
    bool affectsView = false;
    RVA seek = Core()->getOffset();
    for (RVA offset : offsets) {
        if (emoji.isEmpty()) {
            Core()->cmd(QStringLiteral("aflp- @ %1").arg(offset));
        } else {
            Core()->cmd(QStringLiteral("aflp %1 @ %2").arg(emoji).arg(offset));
        }
        if (!affectsView && seek >= Core()->getFunctionStart(offset)
            && seek <= Core()->getFunctionEnd(offset)) {
            affectsView = true;
        }
    }
    refreshTree();
    if (affectsView) {
        emit Core() -> refreshCodeViews();
    }
}

void FunctionsWidget::showTitleContextMenu(const QPoint &pt)
{
    titleContextMenu->exec(this->mapToGlobal(pt));
}

void FunctionsWidget::onActionHorizontalToggled(bool enable)
{
    if (enable) {
        functionModel->setNested(false);
        ui->treeView->setIndentation(8);
    }
}

void FunctionsWidget::onActionVerticalToggled(bool enable)
{
    if (enable) {
        functionModel->setNested(true);
        ui->treeView->setIndentation(20);
    }
}

/**
 * @brief a SLOT to set the stylesheet for a tooltip
 */
void FunctionsWidget::setTooltipStylesheet()
{
    setStyleSheet(QStringLiteral(
                      "QToolTip { border-width: 1px; max-width: %1px;"
                      "opacity: 230; background-color: %2;"
                      "color: %3; border-color: %3;}")
                      .arg(kMaxTooltipWidth)
                      .arg(Config()->getColor("gui.tooltip.background").name())
                      .arg(Config()->getColor("gui.tooltip.foreground").name()));
}
