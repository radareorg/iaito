#ifndef HEXDUMPWIDGET_H
#define HEXDUMPWIDGET_H

#include <QAction>
#include <QDebug>
#include <QMouseEvent>
#include <QTextEdit>

#include <array>
#include <memory>

#include "HexWidget.h"
#include "MemoryDockWidget.h"
#include "common/Highlighter.h"
#include "common/IaitoSeekable.h"
#include "common/SvgIconEngine.h"
#include "common/TypeLayout.h"
#include "core/Iaito.h"

#include "Dashboard.h"

namespace Ui {
class HexdumpWidget;
}

// Forward declarations
class QLineEdit;
class QTreeWidgetItem;

class RefreshDeferrer;
class QSyntaxHighlighter;

class HexdumpWidget : public MemoryDockWidget
{
    Q_OBJECT
public:
    explicit HexdumpWidget(MainWindow *main);
    ~HexdumpWidget() override;
    Highlighter *highlighter;

    static QString getWidgetType();
    QVariantMap serializeViewProprties() override;
    void deserializeViewProperties(const QVariantMap &properties) override;

public slots:
    void initParsing();

protected:
    virtual void resizeEvent(QResizeEvent *event) override;
    QWidget *widgetToFocusOnRaise() override;
    // Catch resize events on the side tab to refresh values
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class SidePanelPosition { Left, Right, Bottom, Hidden };
    struct SidePanelTab
    {
        QWidget *page;
        QString title;
    };

    std::unique_ptr<Ui::HexdumpWidget> ui;
    SidePanelPosition sidePanelPosition = SidePanelPosition::Bottom;
    QList<SidePanelTab> sidePanelTabs;

    uint64_t current_address = 0;
    bool sent_seek = false;
    bool refreshingSelection = false;
    bool applyingAddressRangeSelection = false;
    bool publishingAddressRangeSelection = false;

    RefreshDeferrer *refreshDeferrer;
    QSyntaxHighlighter *syntaxHighLighter;

    void refresh();
    void refresh(RVA addr);
    void selectHexPreview();

    void setupFonts();

    void refreshSelectionInfo();
    void updateParseWindow(RVA start_address, RVA end_address);
    void clearParseWindow();
    void initSidePanelMenu();
    void setSidePanelPosition(SidePanelPosition position);
    void setSidePanelTabVisible(QWidget *page, bool visible);
    void resizeSidePanel(int percent);

    QString getWindowTitle() const override;
    // Helper to write edited value fields back to memory
    void writeValueEdit(QLineEdit *editor, int byteCount, bool isSigned);
    IOModesController ioModesController;

    TypeLayout typeLayout;
    RVA structureAddress = RVA_INVALID;
    QString structureType;
    bool updatingStructures = false;
    bool structurePanelSized = false;
    void initStructures();
    void reloadStructures();
    void inspectStructure();
    void populateStructure(QTreeWidgetItem *item);
    QTreeWidgetItem *addStructureField(
        QTreeWidgetItem *parent, const QString &name, const QString &type, RVA address);
    void updateStructureHighlights();
    void selectStructureField(QTreeWidgetItem *item);
    void activateStructurePin(QTreeWidgetItem *item);
    void pinStructure();
    void pinCommand();
    void removeStructurePin();

private slots:
    void onSeekChanged(RVA addr);

    void onHexSelectionChanged(HexWidget::Selection selection);
    void selectionChanged(HexWidget::Selection selection);
    void applyAddressRangeSelection(RVA start, RVA end);

    void on_parseArchComboBox_currentTextChanged(const QString &arg1);
    void on_parseBitsComboBox_currentTextChanged(const QString &arg1);
    void on_parseTypeComboBox_currentTextChanged(const QString &arg1);
    void on_parseEndianComboBox_currentTextChanged(const QString &arg1);
    // Handle endianness combo change for value display
    void on_valueEndian_currentIndexChanged(int index);

    void fontsUpdated();

    void on_hexSideTab_2_currentChanged(int index);
    void on_copyMD5_clicked();
    void on_copySHA1_clicked();
    void on_copySHA256_clicked();
    void on_copyCRC32_clicked();
};

#endif // HEXDUMPWIDGET_H
