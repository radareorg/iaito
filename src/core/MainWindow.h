#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "MemoryDockWidget.h"
#include "common/Configuration.h"
#include "common/IOModesController.h"
#include "common/IaitoLayout.h"
#include "common/InitialOptions.h"
#include "core/Iaito.h" // only needed for ut64

#include <functional>
#include <memory>

#include <QEvent>
#include <QList>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>
#include <QToolButton>

class IaitoCore;
class NewFileDialog;
class Omnibar;
class ProgressIndicator;
class PreviewWidget;
class Highlighter;
class AsciiHighlighter;
class VisualNavbar;
class FunctionsWidget;
class ImportsWidget;
class InterfacesWidget;
class ExportsWidget;
class SymbolsWidget;
class RelocsWidget;
class CommentsWidget;
class StringsWidget;
class FlagsWidget;
class GlobalVariablesWidget;
class Dashboard;
class QLineEdit;
class QComboBox;
class QRubberBand;
class QTabBar;
class SdbWidget;
class QAction;
class SectionsWidget;
class SegmentsWidget;
class ConsoleWidget;
class EntrypointWidget;
class DisassemblerGraphView;
class ClassesWidget;
class ResourcesWidget;
class VTablesWidget;
class SwitchTablesWidget;
class TypesWidget;
class HeadersWidget;
class ZignaturesWidget;
class SearchWidget;
class QDockWidget;
class DisassemblyWidget;
class GraphWidget;
class HexdumpWidget;
class DecompilerWidget;
class OverviewWidget;
class R2GraphWidget;
class CallGraphWidget;
class MapsWidget;
class FilesWidget;
class FilesystemWidget;
class ForensicsWidget;
class BinaryComparisonWidget;
class BinariesWidget;
class ZoomWidget;
class DataAnalysisWidget;
class XrefsWidget;
class RefsWidget;
class CodeInfoWidget;
class DockManager;
class R2AIWidget;

namespace Ui {
class MainWindow;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    bool responsive;

    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Returns true after the MainWindow has finished initialization and the UI
    // is ready to run background jobs safely.
    bool isUiReady() const { return uiReadyFlag; }
    bool isMobileUI() const { return mobileUI; }

    void displayNewFileDialog();
    void displayWelcomeDialog();
    void closeNewFileDialog();

    void openNewFile(InitialOptions &options, bool skipOptionsDialog = false);
    bool openProject(const QString &project_name);
    void openCurrentCore(InitialOptions &options, bool skipOptionsDialog = false);
    void startBackgroundLoad(
        const QSharedPointer<InitialLoadTask> &task, std::function<void()> afterBin = {});

    /**
     * @param quit whether to show destructive button in dialog
     * @return if quit is true, false if the application should not close
     */
    bool saveProject(bool quit = false);

    /**
     * @param quit whether to show destructive button in dialog
     * @return false if the application should not close
     */
    bool saveProjectAs(bool quit = false);

    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

    QMenu *createPopupMenu() override;
    void readSettings();
    void saveSettings();
    void setFilename(const QString &fn);
    void refreshOmniBar(const QStringList &flags);

    void addWidget(IaitoDockWidget *widget);
    void addMemoryDockWidget(MemoryDockWidget *widget);
    void removeWidget(IaitoDockWidget *widget);
    void addExtraWidget(IaitoDockWidget *extraDock);
    MemoryDockWidget *addNewMemoryWidget(
        MemoryWidgetType type, RVA address, bool synchronized = true);

    IAITO_DEPRECATED(
        "Action will be ignored. Use "
        "addPluginDockWidget(IaitoDockWidget*) instead.")
    void addPluginDockWidget(IaitoDockWidget *dockWidget, QAction *)
    {
        addPluginDockWidget(dockWidget);
    }
    void addPluginDockWidget(IaitoDockWidget *dockWidget);
    QStringList getPanelNames() const;
    bool focusPanelByName(const QString &name);
    enum class MenuType { File, Edit, Code, View, Tools, Windows, Debug, Help, Plugins };
    /**
     * @brief Getter for MainWindow's different menus
     * @param type The type which represents the desired menu
     * @return The requested menu or nullptr if "type" is invalid
     */
    QMenu *getMenuByType(MenuType type);
    void addMenuFileAction(QAction *action);

    QString getFilename() const { return filename; }
    QAction *getOverviewAction() const { return actionOverview; }
    void messageBoxWarning(QString title, QString message);

    QString getUniqueObjectName(const QString &widgetType) const;
    void showMemoryWidget();
    void showMemoryWidget(MemoryWidgetType type);
    void showDataAnalysis(RVA start, RVA end);
    void focusAiPrompt(RVA address = RVA_INVALID);
    void gotoOffset(const QString &offset);
    bool seekFromMobileSidebar(const QWidget *source, RVA address);
    enum class AddressTypeHint { Function, Data, Unknown };
    QMenu *createShowInMenu(
        QWidget *parent, RVA address, AddressTypeHint addressType = AddressTypeHint::Unknown);
    void setCurrentMemoryWidget(MemoryDockWidget *memoryWidget);
    MemoryDockWidget *getLastMemoryWidget();
    void raiseDefaultMemoryWidget();

    /* Context menu plugins */
    enum class ContextMenuType { Disassembly, Addressable };
    /**
     * @brief Fetches the pointer to a context menu extension of type
     * @param type - the type of the context menu
     * @return plugins submenu of the selected context menu
     */
    QMenu *getContextMenuExtensions(ContextMenuType type);

signals:
    // Emitted once when the MainWindow has completed setup and is ready for
    // background decompilation tasks to run safely.
    void uiReady();

public slots:
    void finalizeOpen(bool loadingBin = false);
    /**
     * @brief Update the status bar with current address and optional name.
     * @param addr address to display
     * @param name optional name to append (e.g., function)
     */
    void updateStatusBar(RVA addr, const QString &name = QString());

    void refreshAll();
    void seekToFunctionLastInstruction();
    void seekToFunctionStart();
    void setTabLocation();

    void on_actionTabs_triggered();

    void on_actionAnalyze_triggered();
    void on_actionAnalyzeFunction_triggered();
    void on_actionAutonameAll_triggered();
    void on_actionSwitchJumpTable_triggered();
    void on_actionAnalysisSettings_triggered();
    void on_actionPatchInstruction_triggered();
    void on_actionPatchString_triggered();
    void on_actionPatchBytes_triggered();

    void lockDocks(bool lock);

    void on_actionRun_Script_triggered();
    void on_actionRunR2jsScript_triggered();
    void on_actionScripts_triggered();

    void toggleResponsive(bool maybe);

    void openNewFileFailed();

    void toggleOverview(bool visibility, GraphWidget *targetGraph);
private slots:
    void on_actionAbout_triggered();
    void on_actionIssue_triggered();
    void on_actionR2pm_triggered();
    void on_actionPackageManagerPrefs_triggered();
    void websiteClicked();
    void fortuneClicked();
    void bookClicked();
    void checkForUpdatesClicked();
    void addExtraGraph();
    void addExtraHexdump();
    void addExtraDisassembly();
    void addExtraDecompiler();
    void addExtraCustomCommand();

    void on_actionRefresh_Panels_triggered();

    void on_actionDisasAdd_comment_triggered();

    void on_actionDefault_triggered();

    void on_actionNew_triggered();
    void on_actionManageAddressSpace_triggered();

    void on_actionSave_triggered();
    void on_actionSaveAs_triggered();

    void on_actionBackward_triggered();
    void on_actionForward_triggered();

    void on_actionMap_triggered();

    void on_actionTabs_on_Top_triggered();

    void on_actionReset_settings_triggered();

    void on_actionQuit_triggered();

    void on_actionHighlight_triggered();
    void on_actionRefresh_contents_triggered();

    void on_actionSettings_triggered();
    void on_actionStart_Web_Server_triggered(bool checked);

    void on_actionImportPDB_triggered();
    void on_actionImportSymbols_triggered();
    void on_actionImportDWARF_triggered();
    void on_actionImportFLIRT_triggered();
    void on_actionApplyBinaryPatch_triggered();
    void on_actionImportProjectArchive_triggered();

    void on_actionExport_as_code_triggered();
    void on_actionDump_triggered();
    void on_actionExportClassdump_triggered();
    void on_actionExportDWARF_triggered();
    void on_actionExportProjectArchive_triggered();

    void on_actionGrouped_dock_dragging_triggered(bool checked);

    void projectSaved(bool successfully, const QString &name);

    void updateTasksIndicator();

    void mousePressEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    bool event(QEvent *event) override;
    void toggleDebugView();
    void chooseThemeIcons();

    void onZoomIn();
    void onZoomOut();
    void onZoomReset();

    void setAvailableIOModeOptions();
    void updateVisualNavbarLocation(Configuration::VisualNavbarLocation location);
    void repositionSuperBottomNavbar();

private:
    enum class PendingCloseAction { None, Save, Discard };

    struct WriteRedoEntry
    {
        RVA address;
        QByteArray data;
    };

    IaitoCore *core;

    void runCommandShortcut(const QString &command, bool needsInput);
    void undoWriteCache();
    void redoWriteCache();
    QByteArray currentWriteCacheFingerprint(bool *hasUndo = nullptr);
    bool completePendingClose();
    void resumePendingClose();

    bool tabsOnTop;
    ut64 hexdumpTopOffset;
    ut64 hexdumpBottomOffset;
    QString filename;
    R2AIWidget *r2aiDock = nullptr;
    std::unique_ptr<Ui::MainWindow> ui;
    Highlighter *highlighter;
    VisualNavbar *visualNavbar = nullptr;
    Omnibar *omnibar = nullptr;
    ProgressIndicator *tasksProgressIndicator;
    QSharedPointer<InitialLoadTask> initialLoad;
    bool closeAfterLoad = false;
    QToolButton *webserverButton = nullptr;
    bool webserverRunning = false;
    QByteArray emptyState;
    QList<WriteRedoEntry> writeRedoStack;
    QByteArray writeRedoCacheFingerprint;
    IOModesController ioModesController;
    PendingCloseAction pendingCloseAction = PendingCloseAction::None;
    bool pendingProjectSave = false;
    bool pendingCloseScheduled = false;

    Configuration *configuration;

    DockManager *m_dockManager = nullptr;
    bool mobileUI = false;
    QDialog *mobileAddressDialog = nullptr;
    QAction *mobileSidebarAction = nullptr;
    QPointer<IaitoDockWidget> mobileSidebarDock;
    QPointer<IaitoDockWidget> mobilePreviousPanel;
    QWidget *mobileSidebarHeader = nullptr;
    QComboBox *mobileSidebarSelector = nullptr;
    QPointer<QWidget> mobileEdgeTarget;
    QPointF mobileEdgeStart;
    bool mobileEdgeOpened = false;
    bool mobileSidebarVisible = false;
    OverviewWidget *overviewDock = nullptr;
    QAction *actionOverview = nullptr;
    EntrypointWidget *entrypointDock = nullptr;
    FunctionsWidget *functionsDock = nullptr;
    ImportsWidget *importsDock = nullptr;
    InterfacesWidget *interfacesDock = nullptr;
    ExportsWidget *exportsDock = nullptr;
    HeadersWidget *headersDock = nullptr;
    TypesWidget *typesDock = nullptr;
    SearchWidget *searchDock = nullptr;
    SymbolsWidget *symbolsDock = nullptr;
    RelocsWidget *relocsDock = nullptr;
    CommentsWidget *commentsDock = nullptr;
    StringsWidget *stringsDock = nullptr;
    FlagsWidget *flagsDock = nullptr;
    GlobalVariablesWidget *globalVariablesDock = nullptr;
    Dashboard *dashboardDock = nullptr;
    SdbWidget *sdbDock = nullptr;
    SectionsWidget *sectionsDock = nullptr;
    SegmentsWidget *segmentsDock = nullptr;
    ZignaturesWidget *zignaturesDock = nullptr;
    ConsoleWidget *consoleDock = nullptr;
    ClassesWidget *classesDock = nullptr;
    ResourcesWidget *resourcesDock = nullptr;
    VTablesWidget *vTablesDock = nullptr;
    SwitchTablesWidget *switchTablesDock = nullptr;
    IaitoDockWidget *stackDock = nullptr;
    IaitoDockWidget *threadsDock = nullptr;
    IaitoDockWidget *processesDock = nullptr;
    IaitoDockWidget *registersDock = nullptr;
    IaitoDockWidget *backtraceDock = nullptr;
    IaitoDockWidget *memoryMapDock = nullptr;
    QPointer<NewFileDialog> newFileDialog;
    IaitoDockWidget *breakpointDock = nullptr;
    IaitoDockWidget *registerRefsDock = nullptr;
    MapsWidget *mapsDock = nullptr;             // RIO map manager
    FilesWidget *filesDock = nullptr;           // IO files manager
    FilesystemWidget *filesystemDock = nullptr; // Filesystem mount manager
    BinariesWidget *binariesDock = nullptr;     // IO binaries manager
    R2GraphWidget *r2GraphDock = nullptr;
    CallGraphWidget *callGraphDock = nullptr;
    CallGraphWidget *globalCallGraphDock = nullptr;
    ZoomWidget *zoomDock = nullptr;
    DataAnalysisWidget *dataAnalysisDock = nullptr;
    ForensicsWidget *forensicsDock = nullptr;
    BinaryComparisonWidget *comparisonDock = nullptr;
    XrefsWidget *xrefsDock = nullptr;
    RefsWidget *refsDock = nullptr;
    CodeInfoWidget *codeInfoDock = nullptr;

    QMenu *disassemblyContextMenuExtensions = nullptr;
    QMenu *addressableContextMenuExtensions = nullptr;

    QMap<QString, Iaito::IaitoLayout> layouts;

    void initUI();
    void initToolBar();
    void initMobileUI();
    void restoreMobileControls();
    void showAddressEntry();
    void showMobilePanels();
    void updateMobileLayout(bool force = false);
    void toggleMobileSidebar(bool open = false);
    void initDocks();
    void applyTopLevelMenuIcons();
    void applyPanelIcon(IaitoDockWidget *dock);
    void applyPanelIcons();
    void fillTopLevelMenuIconGaps();
    void initBackForwardMenu();
    void displayInitialOptionsDialog(
        const InitialOptions &options = InitialOptions(),
        bool skipOptionsDialog = false,
        bool reuseCurrentFile = false);

    Iaito::IaitoLayout getViewLayout();

    void setViewLayout(const QString &name);
    void loadLayouts(QSettings &settings);
    void saveLayouts(QSettings &settings);

    void updateMemberPointers();
    void restoreDocks();
    void showZenDocks();
    void showDebugDocks();
    /**
     * @brief Try to guess which is the "main" section of layout and dock there.
     * @param widget that needs to be docked
     */
    void dockOnMainArea(QDockWidget *widget);
    /**
     * @brief Layout invariant guard: guarantees at least one panel is always
     * visible and docked, recovering a main view if the user closed/tore off
     * everything. Prevents a blank main window or empty centre.
     */
    void ensureMainAreaNotEmpty();
    void enableDebugWidgetsMenu(bool enable);
    /**
     * @brief Fill menu with seek history entries.
     * @param menu
     * @param redo set to false for undo history, true for redo.
     */
    void updateHistoryMenu(QMenu *menu, bool redo = false);
    IaitoSeekable *navigationSeekable(QWidget *origin = nullptr) const;
    void updateSaveProjectAction();
    void updateWriteUndoRedoActions();
    void rebuildRecentScriptsMenu();
    void updateLayoutsMenu();
    void saveNamedLayout();
    void manageLayouts();
    void runScriptFromDialog(const QString &caption, const QString &filter);
    void runScriptFile(const QString &fileName);
    void addRecentScript(const QString &fileName);

    void setOverviewData();
    bool isOverviewActive();
    void rebuildAnalyzePluginsMenu();
    QString promptForAnalyzePluginCommand(const QString &name, const QString &args);
    void executeAnalyzePluginCommand(const QString &name, const QString &args);
    /**
     * @brief Check if a widget is one of debug specific dock widgets.
     * @param dock
     * @return true for debug specific widgets, false for all other including
     * common dock widgets.
     */
    bool isDebugWidget(QDockWidget *dock) const;
    bool isExtraMemoryWidget(QDockWidget *dock) const;
    void applyDefaultSideDockWidths(QDockWidget *mainDock);
    void clearDefaultSideDockWidths();

    MemoryWidgetType getMemoryWidgetTypeToRestore();

    MemoryDockWidget *lastSyncMemoryWidget = nullptr;
    MemoryDockWidget *lastMemoryWidget = nullptr;
    QPointer<AddressableDockWidget> navigationDock;
    int functionDockWidthToRestore = 0;

    // True when the main window UI has been fully initialized and it's safe to
    // run background tasks that may interact with radare2.
    bool uiReadyFlag = false;
};

#endif // MAINWINDOW_H
