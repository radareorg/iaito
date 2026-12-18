#ifndef FUNCTIONSWIDGET_H
#define FUNCTIONSWIDGET_H

#include <memory>

#include "IaitoDockWidget.h"
#include "core/Iaito.h"
#include "widgets/ListDockWidget.h"

class MainWindow;
class FunctionsWidget;
class QCheckBox;

class FunctionModel : public AddressableItemModel<>
{
    Q_OBJECT

    friend FunctionsWidget;

private:
    QList<FunctionDescription> *functions;
    QSet<RVA> *importAddresses;
    ut64 *mainAddress;

    QFont highlightFont;
    QFont defaultFont;
    bool nested;

    int currentIndex;

    bool functionIsImport(ut64 addr) const;

    bool functionIsMain(ut64 addr) const;

public:
    static const int FunctionDescriptionRole = Qt::UserRole;
    static const int IsImportRole = Qt::UserRole + 1;

    enum Column {
        NameColumn = 0,
        SizeColumn,
        ImportColumn,
        OffsetColumn,
        NargsColumn,
        NlocalsColumn,
        NbbsColumn,
        CalltypeColumn,
        EdgesColumn,
        FrameColumn,
        CommentColumn,
#if R2_ABIVERSION >= 184
        AttributesColumn,
#endif
        ColumnCount
    };

    FunctionModel(
        QList<FunctionDescription> *functions,
        QSet<RVA> *importAddresses,
        ut64 *mainAddress,
        bool nested,
        QFont defaultFont,
        QFont highlightFont,
        QObject *parent = nullptr);

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &index) const override;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;

    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(
        int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    /**
     * @return true if the index changed
     */
    bool updateCurrentIndex();

    void setNested(bool nested);
    bool isNested() { return nested; }

    RVA address(const QModelIndex &index) const override;
    QString name(const QModelIndex &index) const override;
private slots:
    void seekChanged(RVA addr);
    void functionRenamed(const RVA offset, const QString &new_name);
};

class FunctionSortFilterProxyModel : public AddressableFilterProxyModel
{
    Q_OBJECT

public:
    FunctionSortFilterProxyModel(FunctionModel *source_model, QObject *parent = nullptr);

    void setPinnedOnly(bool enabled);
    bool pinnedOnly() const { return pinnedOnlyEnabled; }

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    bool pinnedOnlyEnabled = false;
};

class FunctionsWidget : public ListDockWidget
{
    Q_OBJECT

public:
    explicit FunctionsWidget(MainWindow *main);
    ~FunctionsWidget() override;
    void showAnalysisProgress(const QList<FunctionDescription> &snapshot);
    void changeSizePolicy(QSizePolicy::Policy hor, QSizePolicy::Policy ver);

private slots:
    void onActionFunctionsRenameTriggered();
    void onActionFunctionsUndefineTriggered();
    void onActionFunctionColorPicked(const QString &r2Color);
    void onActionFunctionPinPicked(const QString &emoji);
    void onActionHorizontalToggled(bool enable);
    void onActionVerticalToggled(bool enable);
    void showTitleContextMenu(const QPoint &pt);
    void setTooltipStylesheet();
    void refreshTree();

private:
    QList<FunctionDescription> functions;
    QSet<RVA> importAddresses;
    RVA mainAddress = RVA_INVALID;
    FunctionModel *functionModel;
    FunctionSortFilterProxyModel *functionProxyModel;

    QMenu *titleContextMenu;

    QAction actionRename;
    QAction actionUndefine;
    QAction actionHorizontal;
    QAction actionVertical;
    QAction *actionSetColorMenu = nullptr;
    QAction *actionSetPinMenu = nullptr;
    QCheckBox *pinnedOnlyCheckBox = nullptr;
};

#endif // FUNCTIONSWIDGET_H
