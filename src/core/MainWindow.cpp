#include "core/MainWindow.h"
#include "core/DockManager.h"
#include "ui_MainWindow.h"

// Common Headers
#include "IaitoApplication.h"
#include "common/BinaryPatchTask.h"
#include "common/BugReporting.h"
#include "common/FilePaths.h"
#include "common/Helpers.h"
#include "common/InitialLoadTask.h"
#include "common/ProgressIndicator.h"
#include "common/RunScriptTask.h"
#include "common/SamplesDB.h"
#include "common/ShortcutManager.h"
#include "common/TempConfig.h"
#include "plugins/IaitoPlugin.h"
#include "plugins/PluginManager.h"

// Dialogs
#include "dialogs/AboutDialog.h"
#include "dialogs/AddressSpaceManagerDialog.h"
#include "dialogs/AssemblerDialog.h"
#include "dialogs/AsyncTaskDialog.h"
#include "dialogs/CommentsDialog.h"
#include "dialogs/DumpDialog.h"
#include "dialogs/EditInstructionDialog.h"
#include "dialogs/FlagDialog.h"
#include "dialogs/FortuneDialog.h"
#include "dialogs/InitialOptionsDialog.h"
#include "dialogs/LayoutManager.h"
#include "dialogs/MapFileDialog.h"
#include "dialogs/MobilePanelDialog.h"
#include "dialogs/NewFileDialog.h"
#include "dialogs/PackageManagerDialog.h"
#include "dialogs/SaveProjectDialog.h"
#include "dialogs/ScriptManagerDialog.h"
#include "dialogs/SwitchJumpTableDialog.h"
#include "dialogs/WelcomeDialog.h"
#include "dialogs/XrefsDialog.h"
#include "dialogs/settings/SettingsDialog.h"

// Widgets Headers
#include "widgets/BacktraceWidget.h"
#include "widgets/BinariesWidget.h"
#include "widgets/BinaryComparisonWidget.h"
#include "widgets/BreakpointWidget.h"
#include "widgets/CalculatorWidget.h"
#include "widgets/CallGraph.h"
#include "widgets/ClassesWidget.h"
#include "widgets/CodeInfoWidget.h"
#include "widgets/CommentsWidget.h"
#include "widgets/ConsoleWidget.h"
#include "widgets/CustomCommandWidget.h"
#include "widgets/Dashboard.h"
#include "widgets/DataAnalysisWidget.h"
#include "widgets/DebugActions.h"
#include "widgets/DecompilerWidget.h"
#include "widgets/DisassemblerGraphView.h"
#include "widgets/DisassemblyWidget.h"
#include "widgets/EntrypointWidget.h"
#include "widgets/ExportsWidget.h"
#include "widgets/FilesWidget.h"
#include "widgets/FilesystemWidget.h"
#include "widgets/FlagsWidget.h"
#include "widgets/ForensicsWidget.h"
#include "widgets/FunctionsWidget.h"
#include "widgets/GlobalVariablesWidget.h"
#include "widgets/GraphView.h"
#include "widgets/GraphWidget.h"
#include "widgets/HeadersWidget.h"
#include "widgets/HexPatWidget.h"
#include "widgets/HexdumpWidget.h"
#include "widgets/ImportsWidget.h"
#include "widgets/InterfacesWidget.h"
#include "widgets/MapsWidget.h"
#include "widgets/MemoryMapWidget.h"
#include "widgets/Omnibar.h"
#include "widgets/OverviewWidget.h"
#include "widgets/ProcessesWidget.h"
#include "widgets/R2AIWidget.h"
#include "widgets/R2GraphWidget.h"
#include "widgets/R2McpWidget.h"
#include "widgets/RefsWidget.h"
#include "widgets/RegisterRefsWidget.h"
#include "widgets/RegistersWidget.h"
#include "widgets/RelocsWidget.h"
#include "widgets/ResourcesWidget.h"
#include "widgets/SdbWidget.h"
#include "widgets/SearchWidget.h"
#include "widgets/SectionsWidget.h"
#include "widgets/SegmentsWidget.h"
#include "widgets/StackWidget.h"
#include "widgets/StringsWidget.h"
#include "widgets/SwitchTablesWidget.h"
#include "widgets/SymbolsWidget.h"
#include "widgets/SyscallsWidget.h"
#include "widgets/ThreadsWidget.h"
#include "widgets/TypesWidget.h"
#include "widgets/VTablesWidget.h"
#include "widgets/VisualNavbar.h"
#include "widgets/XrefsWidget.h"
#include "widgets/ZignaturesWidget.h"
#include "widgets/ZoomWidget.h"

// Qt Headers
#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QCryptographicHash>
#include <QCursor>
#include <QDebug>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontDialog>
#include <QGuiApplication>
#include <QInputDialog>
#include <QInputMethod>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPolygonF>
#include <QProcess>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRubberBand>
#include <QSysInfo>
#include <QTcpServer>
#include <QTextEdit>
#include <QVBoxLayout>

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPalette>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSizePolicy>
#include <QStringListModel>
#include <QStyle>
#include <QStyleFactory>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTabBar>
#include <QTextCursor>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTouchEvent>
#include <QTreeWidgetItem>
#include <QVector>
#include <QWidgetAction>
#include <QtGlobal>

#include <algorithm>
#include <cmath>

// Graphics
#include <QGraphicsEllipseItem>
#include <QGraphicsScene>
#include <QGraphicsView>

static void addHashData(QCryptographicHash &hash, const void *data, int size)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
    hash.addData(QByteArrayView(reinterpret_cast<const char *>(data), size));
#else
    hash.addData(reinterpret_cast<const char *>(data), size);
#endif
}

template<typename T>
static void addHashValue(QCryptographicHash &hash, const T &value)
{
    addHashData(hash, &value, static_cast<int>(sizeof(value)));
}

template<class T>
T *getNewInstance(MainWindow *m)
{
    return new T(m);
}

namespace {

struct AnalyzePluginCommandEntry
{
    QString name;
    QString args;
    QString description;
};

struct AnalyzePluginPlaceholder
{
    QString label;
    bool optional = false;
};

static const char *analyzePluginDynamicActionProperty = "analyzePluginDynamicAction";
static const char *recentScriptDynamicActionProperty = "recentScriptDynamicAction";
static const char *recentScriptsSettingsKey = "recentScriptList";
static constexpr int defaultSideDockWidth = 200;
static constexpr int maxRecentScripts = 8;

enum class AppMenuIcon {
    Open,
    Map,
    Manage,
    Save,
    Import,
    Export,
    Run,
    Script,
    Commit,
    Settings,
    Quit,
    NavigateBack,
    NavigateForward,
    Undo,
    Redo,
    Patch,
    IOMode,
    Highlight,
    View,
    Info,
    Storage,
    Extra,
    ZoomIn,
    ZoomOut,
    ZoomReset,
    Analysis,
    Function,
    Autoname,
    Plugin,
    Package,
    Calculator,
    Syscalls,
    Assembler,
    Web,
    Layout,
    Refresh,
    Reset,
    Issue,
    Website,
    Book,
    Fortune,
    Update,
    About,
    Debug,
    Profile,
    Search,
    Xrefs,
    Refs,
    Console,
    Dashboard,
    Graph,
    Disassembly,
    Hexdump,
    CustomCommand,
};

enum class PanelIconContent { List, Ring, Code, Graph, ImportArrow, ExportArrow, Symbol };

QIcon makeFramedPanelIcon(
    const QWidget *widget, PanelIconContent content, const QIcon &symbol = QIcon())
{
    const qreal ratio = widget ? qhelpers::devicePixelRatio(widget) : qreal(1.0);
    const int size = 16;
    QPixmap pixmap(qRound(size * ratio), qRound(size * ratio));
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor frameColor(0x70, 0x70, 0x70);
    const QColor titleColor(0xa0, 0xa0, 0xa0);
    const QColor inkColor(0x30, 0x30, 0x30);
    const QColor lineColor(0x60, 0x60, 0x60);
    const QColor arrowColor(0x70, 0x70, 0x70);

    painter.setPen(QPen(frameColor, 1));
    painter.setBrush(Qt::white);
    painter.drawRect(QRectF(1.5, 1.5, 13, 13));
    painter.fillRect(QRectF(2, 2, 12, 2.5), titleColor);

    auto drawLines = [&painter, &lineColor](qreal left, qreal right) {
        painter.setPen(QPen(lineColor, 1.1, Qt::SolidLine, Qt::FlatCap));
        for (qreal y : {6.5, 8.5, 10.5, 12.5}) {
            painter.drawLine(QPointF(left, y), QPointF(right, y));
        }
    };
    auto drawArrow = [&painter, &arrowColor, &inkColor](qreal tipX, qreal baseX) {
        painter.setPen(QPen(inkColor.lighter(160), 0.6));
        painter.setBrush(arrowColor);
        painter.drawPolygon(QPolygonF({QPointF(baseX, 6), QPointF(tipX, 9.5), QPointF(baseX, 13)}));
    };

    switch (content) {
    case PanelIconContent::List:
        for (qreal y : {6.5, 8.6, 10.7, 12.8}) {
            painter.fillRect(QRectF(3.5, y - 0.8, 1.6, 1.6), lineColor);
            painter.setPen(QPen(inkColor, 1.2, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(QPointF(6.5, y), QPointF(12.5, y));
        }
        break;
    case PanelIconContent::Ring:
        painter.setPen(QPen(inkColor, 1.3));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(8, 9.5), 3.8, 3.4);
        painter.setPen(QPen(inkColor, 0.8));
        painter.setBrush(arrowColor);
        painter.drawEllipse(QPointF(8, 10.6), 1.9, 1.9);
        break;
    case PanelIconContent::Code:
        painter.setPen(QPen(inkColor, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (qreal side : {-1.0, 1.0}) {
            painter.drawPolyline(QPolygonF(
                {QPointF(8 + side * 2.2, 6),
                 QPointF(8 + side * 3.5, 6.5),
                 QPointF(8 + side * 3.5, 8.3),
                 QPointF(8 + side * 4.5, 9.5),
                 QPointF(8 + side * 3.5, 10.7),
                 QPointF(8 + side * 3.5, 12.5),
                 QPointF(8 + side * 2.2, 13)}));
        }
        painter.setPen(QPen(lineColor, 1, Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(QPointF(6.5, 7.5), QPointF(9.5, 7.5));
        painter.drawLine(QPointF(7.5, 9.5), QPointF(9.5, 9.5));
        painter.drawLine(QPointF(6.5, 11.5), QPointF(9.5, 11.5));
        break;
    case PanelIconContent::Graph:
        painter.setPen(QPen(inkColor, 1, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(8, 8), QPointF(8, 9.5));
        painter.drawLine(QPointF(4.5, 9.5), QPointF(11.5, 9.5));
        painter.drawLine(QPointF(4.5, 9.5), QPointF(4.5, 11));
        painter.drawLine(QPointF(11.5, 9.5), QPointF(11.5, 11));
        painter.drawRect(QRectF(6, 5.5, 4, 2.5));
        painter.drawRect(QRectF(3, 11, 3, 2));
        painter.drawRect(QRectF(10, 11, 3, 2));
        break;
    case PanelIconContent::ImportArrow:
        drawArrow(6.8, 3);
        painter.setPen(QPen(QColor(0xa0, 0xa0, 0xa0), 1));
        painter.drawLine(QPointF(7.5, 4.5), QPointF(7.5, 14));
        drawLines(8.6, 12.8);
        break;
    case PanelIconContent::ExportArrow:
        drawLines(3.2, 7.4);
        painter.setPen(QPen(QColor(0xa0, 0xa0, 0xa0), 1));
        painter.drawLine(QPointF(8.5, 4.5), QPointF(8.5, 14));
        drawArrow(13, 9.2);
        break;
    case PanelIconContent::Symbol:
        symbol.paint(&painter, QRect(3, 4, 10, 10));
        break;
    }
    return QIcon(pixmap);
}

QIcon makeAppMenuIcon(const QWidget *widget, AppMenuIcon icon, const QColor &color)
{
    const qreal ratio = widget ? qhelpers::devicePixelRatio(widget) : qreal(1.0);
    const int size = 16;
    QPixmap pixmap(size * ratio, size * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);

    QColor accent = color;
    accent.setAlpha(215);
    QPen pen(accent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    auto drawDocument = [&painter]() {
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(4, 2.5),
                QPointF(10, 2.5),
                QPointF(12, 4.5),
                QPointF(12, 13.5),
                QPointF(4, 13.5),
                QPointF(4, 2.5)}));
        painter.drawLine(QPointF(10, 2.5), QPointF(10, 5));
        painter.drawLine(QPointF(10, 5), QPointF(12, 5));
    };
    auto drawTray = [&painter]() {
        painter.drawLine(QPointF(4, 11.5), QPointF(12, 11.5));
        painter.drawLine(QPointF(4, 11.5), QPointF(4, 9.5));
        painter.drawLine(QPointF(12, 11.5), QPointF(12, 9.5));
    };
    auto drawPlay = [&painter, &accent]() {
        painter.setBrush(accent);
        painter.drawPolygon(
            QPolygonF(QVector<QPointF>{QPointF(5, 3.5), QPointF(12, 8), QPointF(5, 12.5)}));
        painter.setBrush(Qt::NoBrush);
    };
    auto drawMagnifier = [&painter]() {
        painter.drawEllipse(QRectF(3.5, 3.5, 7, 7));
        painter.drawLine(QPointF(9.2, 9.2), QPointF(13, 13));
    };
    constexpr qreal pi = 3.14159265358979323846;

    switch (icon) {
    case AppMenuIcon::Open:
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(2.5, 6),
                QPointF(5.5, 6),
                QPointF(6.8, 4.2),
                QPointF(10.5, 4.2),
                QPointF(12.5, 6),
                QPointF(13.5, 6)}));
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(3, 6.5),
                QPointF(13, 6.5),
                QPointF(11.5, 12.5),
                QPointF(4.5, 12.5),
                QPointF(3, 6.5)}));
        break;
    case AppMenuIcon::Map:
        painter.drawLine(QPointF(4, 4), QPointF(4, 12));
        painter.drawLine(QPointF(8, 3), QPointF(8, 11));
        painter.drawLine(QPointF(12, 4), QPointF(12, 12));
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(4, 4),
                QPointF(8, 3),
                QPointF(12, 4),
                QPointF(12, 12),
                QPointF(8, 11),
                QPointF(4, 12),
                QPointF(4, 4)}));
        break;
    case AppMenuIcon::Manage:
        painter.drawRoundedRect(QRectF(3, 4, 10, 8), 1.5, 1.5);
        painter.drawLine(QPointF(6, 4), QPointF(6, 12));
        painter.drawLine(QPointF(10, 4), QPointF(10, 12));
        break;
    case AppMenuIcon::Save:
        painter.drawRoundedRect(QRectF(3.5, 3, 9, 10), 1.2, 1.2);
        painter.drawLine(QPointF(5, 4.5), QPointF(10.5, 4.5));
        painter.drawRect(QRectF(5, 9, 6, 3));
        break;
    case AppMenuIcon::Import:
        drawTray();
        painter.drawLine(QPointF(8, 3), QPointF(8, 9));
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(5.5, 6.8), QPointF(8, 9.2), QPointF(10.5, 6.8)}));
        break;
    case AppMenuIcon::Export:
        drawTray();
        painter.drawLine(QPointF(8, 9), QPointF(8, 3));
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(5.5, 5.2), QPointF(8, 2.8), QPointF(10.5, 5.2)}));
        break;
    case AppMenuIcon::Run:
        drawPlay();
        break;
    case AppMenuIcon::Script:
        drawDocument();
        painter.drawText(QRectF(5, 4, 7, 8), Qt::AlignCenter, QStringLiteral(">"));
        break;
    case AppMenuIcon::Commit:
        painter.drawEllipse(QRectF(4, 3, 8, 3));
        painter.drawLine(QPointF(4, 4.5), QPointF(4, 11.5));
        painter.drawLine(QPointF(12, 4.5), QPointF(12, 11.5));
        painter.drawEllipse(QRectF(4, 10, 8, 3));
        painter.drawLine(QPointF(6, 7.5), QPointF(7.5, 9));
        painter.drawLine(QPointF(7.5, 9), QPointF(10.5, 6));
        break;
    case AppMenuIcon::Settings:
        painter.drawEllipse(QPointF(8, 8), 2.3, 2.3);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * pi / 4.0;
            painter.drawLine(
                QPointF(8 + std::cos(a) * 4.1, 8 + std::sin(a) * 4.1),
                QPointF(8 + std::cos(a) * 5.2, 8 + std::sin(a) * 5.2));
        }
        break;
    case AppMenuIcon::Quit:
        painter.drawArc(QRectF(4, 4, 8, 8), 35 * 16, 290 * 16);
        painter.drawLine(QPointF(8, 3), QPointF(8, 8));
        break;
    case AppMenuIcon::NavigateBack:
        painter.drawLine(QPointF(4, 8), QPointF(12, 8));
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(7, 5), QPointF(4, 8), QPointF(7, 11)}));
        break;
    case AppMenuIcon::NavigateForward:
        painter.drawLine(QPointF(4, 8), QPointF(12, 8));
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(9, 5), QPointF(12, 8), QPointF(9, 11)}));
        break;
    case AppMenuIcon::Undo:
        painter.drawArc(QRectF(4, 4, 8, 8), 40 * 16, 250 * 16);
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(4.5, 6), QPointF(3.5, 9), QPointF(6.5, 8)}));
        break;
    case AppMenuIcon::Redo:
        painter.drawArc(QRectF(4, 4, 8, 8), -110 * 16, 250 * 16);
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(11.5, 6), QPointF(12.5, 9), QPointF(9.5, 8)}));
        break;
    case AppMenuIcon::Patch:
        painter.drawLine(QPointF(4, 12), QPointF(12, 4));
        painter.drawLine(QPointF(10, 4), QPointF(12, 6));
        painter.drawLine(QPointF(4, 12), QPointF(7, 11));
        break;
    case AppMenuIcon::IOMode:
        painter.drawRoundedRect(QRectF(4, 4, 8, 8), 1.5, 1.5);
        painter.drawLine(QPointF(6, 3), QPointF(6, 5));
        painter.drawLine(QPointF(10, 3), QPointF(10, 5));
        painter.drawLine(QPointF(8, 12), QPointF(8, 14));
        break;
    case AppMenuIcon::Highlight:
        painter.drawRoundedRect(QRectF(4, 4, 8, 8), 1.5, 1.5);
        painter.drawLine(QPointF(5.5, 8), QPointF(10.5, 8));
        painter.drawLine(QPointF(8, 5.5), QPointF(8, 10.5));
        break;
    case AppMenuIcon::View:
        painter.drawEllipse(QRectF(3, 5, 10, 6));
        painter.drawEllipse(QPointF(8, 8), 1.8, 1.8);
        break;
    case AppMenuIcon::Info:
        painter.drawLine(QPointF(4, 5), QPointF(12, 5));
        painter.drawLine(QPointF(4, 8), QPointF(12, 8));
        painter.drawLine(QPointF(4, 11), QPointF(10, 11));
        break;
    case AppMenuIcon::Storage:
        painter.drawEllipse(QRectF(4, 3, 8, 3));
        painter.drawLine(QPointF(4, 4.5), QPointF(4, 11.5));
        painter.drawLine(QPointF(12, 4.5), QPointF(12, 11.5));
        painter.drawEllipse(QRectF(4, 10, 8, 3));
        break;
    case AppMenuIcon::Extra:
        painter.drawRoundedRect(QRectF(3.5, 3.5, 9, 9), 1.5, 1.5);
        painter.drawLine(QPointF(8, 5.5), QPointF(8, 10.5));
        painter.drawLine(QPointF(5.5, 8), QPointF(10.5, 8));
        break;
    case AppMenuIcon::ZoomIn:
    case AppMenuIcon::ZoomOut:
    case AppMenuIcon::ZoomReset:
        drawMagnifier();
        if (icon == AppMenuIcon::ZoomReset) {
            painter.drawLine(QPointF(5.7, 8), QPointF(10, 8));
        } else {
            painter.drawLine(QPointF(5.7, 7), QPointF(9.3, 7));
            if (icon == AppMenuIcon::ZoomIn) {
                painter.drawLine(QPointF(7.5, 5.2), QPointF(7.5, 8.8));
            }
        }
        break;
    case AppMenuIcon::Analysis:
        drawMagnifier();
        break;
    case AppMenuIcon::Function:
        painter.drawText(QRectF(3, 2, 10, 12), Qt::AlignCenter, QStringLiteral("f"));
        break;
    case AppMenuIcon::Autoname:
        painter.drawPolyline(QPolygonF(
            {QPointF(4, 5),
             QPointF(8, 3),
             QPointF(13, 8),
             QPointF(8, 13),
             QPointF(3, 8),
             QPointF(4, 5)}));
        painter.drawEllipse(QPointF(7, 6.5), 0.8, 0.8);
        break;
    case AppMenuIcon::Plugin:
        painter.drawRoundedRect(QRectF(4, 3.5, 8, 9), 1.5, 1.5);
        painter.drawLine(QPointF(8, 3.5), QPointF(8, 12.5));
        painter.drawLine(QPointF(4, 8), QPointF(12, 8));
        break;
    case AppMenuIcon::Package:
        painter.drawPolyline(QPolygonF(
            {QPointF(4, 5),
             QPointF(8, 3),
             QPointF(12, 5),
             QPointF(12, 11),
             QPointF(8, 13),
             QPointF(4, 11),
             QPointF(4, 5)}));
        painter.drawLine(QPointF(4, 5), QPointF(8, 7));
        painter.drawLine(QPointF(12, 5), QPointF(8, 7));
        painter.drawLine(QPointF(8, 7), QPointF(8, 13));
        break;
    case AppMenuIcon::Calculator:
        painter.drawRoundedRect(QRectF(4, 3, 8, 10), 1.5, 1.5);
        painter.drawLine(QPointF(5.5, 6), QPointF(10.5, 6));
        painter.drawPoint(QPointF(6, 8.5));
        painter.drawPoint(QPointF(8, 8.5));
        painter.drawPoint(QPointF(10, 8.5));
        painter.drawPoint(QPointF(6, 10.5));
        painter.drawPoint(QPointF(8, 10.5));
        painter.drawPoint(QPointF(10, 10.5));
        break;
    case AppMenuIcon::Syscalls:
        painter.drawText(QRectF(2, 2, 12, 12), Qt::AlignCenter, QStringLiteral("#"));
        break;
    case AppMenuIcon::Assembler:
        painter.drawText(QRectF(1, 2, 14, 12), Qt::AlignCenter, QStringLiteral("asm"));
        break;
    case AppMenuIcon::Web:
        painter.drawArc(QRectF(3.5, 5, 5, 5), 75 * 16, 210 * 16);
        painter.drawArc(QRectF(6.5, 4, 6, 7), 10 * 16, 230 * 16);
        painter.drawLine(QPointF(5, 11), QPointF(12, 11));
        break;
    case AppMenuIcon::Layout:
        painter.drawRect(QRectF(3, 3, 10, 10));
        painter.drawLine(QPointF(3, 7), QPointF(13, 7));
        painter.drawLine(QPointF(7, 7), QPointF(7, 13));
        break;
    case AppMenuIcon::Refresh:
        painter.drawArc(QRectF(4, 4, 8, 8), 40 * 16, 280 * 16);
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(10.5, 3.8), QPointF(13, 5), QPointF(11.5, 7)}));
        break;
    case AppMenuIcon::Reset:
        painter.drawArc(QRectF(4, 4, 8, 8), 60 * 16, 260 * 16);
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(4.5, 5.2), QPointF(4, 8), QPointF(6.8, 7.2)}));
        painter.drawLine(QPointF(6, 10), QPointF(10, 6));
        break;
    case AppMenuIcon::Issue:
        painter.drawRoundedRect(QRectF(4, 4, 8, 8), 3, 3);
        painter.drawLine(QPointF(6, 6), QPointF(10, 10));
        painter.drawLine(QPointF(10, 6), QPointF(6, 10));
        break;
    case AppMenuIcon::Website:
        painter.drawEllipse(QRectF(3, 3, 10, 10));
        painter.drawLine(QPointF(3, 8), QPointF(13, 8));
        painter.drawArc(QRectF(5, 3, 6, 10), 90 * 16, 180 * 16);
        painter.drawArc(QRectF(5, 3, 6, 10), -90 * 16, 180 * 16);
        break;
    case AppMenuIcon::Book:
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(3.5, 4),
                QPointF(7.5, 5),
                QPointF(7.5, 13),
                QPointF(3.5, 12),
                QPointF(3.5, 4)}));
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(12.5, 4),
                QPointF(8.5, 5),
                QPointF(8.5, 13),
                QPointF(12.5, 12),
                QPointF(12.5, 4)}));
        break;
    case AppMenuIcon::Fortune:
        painter.drawPolyline(QPolygonF(
            QVector<QPointF>{
                QPointF(8, 3),
                QPointF(9.5, 6.5),
                QPointF(13, 8),
                QPointF(9.5, 9.5),
                QPointF(8, 13),
                QPointF(6.5, 9.5),
                QPointF(3, 8),
                QPointF(6.5, 6.5),
                QPointF(8, 3)}));
        break;
    case AppMenuIcon::Update:
        painter.drawLine(QPointF(8, 3), QPointF(8, 10));
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(5.5, 7.5), QPointF(8, 10), QPointF(10.5, 7.5)}));
        painter.drawLine(QPointF(5, 13), QPointF(11, 13));
        break;
    case AppMenuIcon::About:
        painter.drawEllipse(QRectF(3, 3, 10, 10));
        painter.drawLine(QPointF(8, 7), QPointF(8, 11));
        painter.drawPoint(QPointF(8, 5.3));
        break;
    case AppMenuIcon::Debug:
        painter.drawLine(QPointF(8, 3), QPointF(8, 13));
        painter.drawLine(QPointF(4, 5), QPointF(12, 5));
        painter.drawLine(QPointF(4, 11), QPointF(12, 11));
        painter.drawRoundedRect(QRectF(5, 4, 6, 8), 1.5, 1.5);
        break;
    case AppMenuIcon::Profile:
        drawDocument();
        painter.drawLine(QPointF(6, 7), QPointF(10, 7));
        painter.drawLine(QPointF(6, 9.5), QPointF(9, 9.5));
        break;
    case AppMenuIcon::Search:
        drawMagnifier();
        break;
    case AppMenuIcon::Xrefs:
        painter.drawEllipse(QPointF(5, 8), 2.0, 2.0);
        painter.drawEllipse(QPointF(11, 5), 2.0, 2.0);
        painter.drawEllipse(QPointF(11, 11), 2.0, 2.0);
        painter.drawLine(QPointF(6.7, 7), QPointF(9.3, 5.8));
        painter.drawLine(QPointF(6.7, 9), QPointF(9.3, 10.2));
        break;
    case AppMenuIcon::Refs:
        painter.drawLine(QPointF(4, 4), QPointF(12, 4));
        painter.drawLine(QPointF(4, 8), QPointF(10, 8));
        painter.drawLine(QPointF(4, 12), QPointF(12, 12));
        painter.drawLine(QPointF(10, 6), QPointF(12, 8));
        painter.drawLine(QPointF(12, 8), QPointF(10, 10));
        break;
    case AppMenuIcon::Console:
        painter.drawRoundedRect(QRectF(3, 4, 10, 8), 1.5, 1.5);
        painter.drawPolyline(
            QPolygonF(QVector<QPointF>{QPointF(5, 6), QPointF(7, 8), QPointF(5, 10)}));
        painter.drawLine(QPointF(8, 10), QPointF(11, 10));
        break;
    case AppMenuIcon::Dashboard:
        painter.drawRect(QRectF(3, 3, 4, 4));
        painter.drawRect(QRectF(9, 3, 4, 4));
        painter.drawRect(QRectF(3, 9, 4, 4));
        painter.drawRect(QRectF(9, 9, 4, 4));
        break;
    case AppMenuIcon::Graph:
        painter.drawEllipse(QPointF(5, 5), 1.8, 1.8);
        painter.drawEllipse(QPointF(11, 6.5), 1.8, 1.8);
        painter.drawEllipse(QPointF(7, 12), 1.8, 1.8);
        painter.drawLine(QPointF(6.6, 5.4), QPointF(9.4, 6.1));
        painter.drawLine(QPointF(10.1, 8), QPointF(8, 10.5));
        painter.drawLine(QPointF(5.5, 6.7), QPointF(6.4, 10.2));
        break;
    case AppMenuIcon::Disassembly:
        painter.drawText(QRectF(2, 2, 12, 12), Qt::AlignCenter, QStringLiteral("pd"));
        break;
    case AppMenuIcon::Hexdump:
        painter.drawText(QRectF(2, 2, 12, 12), Qt::AlignCenter, QStringLiteral("xx"));
        break;
    case AppMenuIcon::CustomCommand:
        painter.drawText(QRectF(2, 2, 12, 12), Qt::AlignCenter, QStringLiteral(":"));
        break;
    }

    return QIcon(pixmap);
}

QIcon makeAppPanelIcon(const QWidget *widget, AppMenuIcon icon)
{
    return makeFramedPanelIcon(
        widget, PanelIconContent::Symbol, makeAppMenuIcon(widget, icon, QColor(0x30, 0x30, 0x30)));
}

QIcon makeMemoryPanelIcon(const QWidget *widget, MemoryWidgetType type)
{
    switch (type) {
    case MemoryWidgetType::Disassembly:
        return makeFramedPanelIcon(widget, PanelIconContent::List);
    case MemoryWidgetType::Hexdump:
        return makeFramedPanelIcon(widget, PanelIconContent::Ring);
    case MemoryWidgetType::Graph:
        return makeFramedPanelIcon(widget, PanelIconContent::Graph);
    case MemoryWidgetType::Decompiler:
        return makeFramedPanelIcon(widget, PanelIconContent::Code);
    }
    return {};
}

void setAppMenuIcon(const QWidget *widget, QAction *action, AppMenuIcon icon, const QColor &color)
{
    if (action) {
        action->setIcon(makeAppMenuIcon(widget, icon, color));
    }
}

void setAppMenuIcon(const QWidget *widget, QMenu *menu, AppMenuIcon icon, const QColor &color)
{
    if (menu) {
        setAppMenuIcon(widget, menu->menuAction(), icon, color);
    }
}

QIcon makeBlankAppMenuIcon(const QWidget *widget)
{
    const qreal ratio = widget ? qhelpers::devicePixelRatio(widget) : qreal(1.0);
    const int size = 16;
    QPixmap pixmap(size * ratio, size * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    return QIcon(pixmap);
}

void fillMenuIconGaps(const QWidget *widget, QMenu *menu, QSet<QMenu *> &visited)
{
    if (!menu || visited.contains(menu)) {
        return;
    }
    visited.insert(menu);

    const QIcon blankIcon = makeBlankAppMenuIcon(widget);
    for (QAction *action : menu->actions()) {
        if (!action || action->isSeparator()) {
            continue;
        }
        if (action->icon().isNull()) {
            action->setIcon(blankIcon);
            action->setIconVisibleInMenu(true);
        }
        if (QMenu *submenu = action->menu()) {
            fillMenuIconGaps(widget, submenu, visited);
        }
    }
}

QString r2QuotedFileArg(const QString &path)
{
    QString result = IaitoCore::sanitizeStringForCommand(path);
    result.replace(QLatin1Char('"'), QLatin1Char('_'));
    result.replace(QLatin1Char('\n'), QLatin1Char('_'));
    result.replace(QLatin1Char('\r'), QLatin1Char('_'));
    return QStringLiteral("\"%1\"").arg(result);
}

QString classdumpFileExtension(const QString &language)
{
    if (language == QLatin1String("java")) {
        return QStringLiteral("java");
    }
    if (language == QLatin1String("kotlin")) {
        return QStringLiteral("kt");
    }
    if (language == QLatin1String("swift")) {
        return QStringLiteral("swift");
    }
    if (language == QLatin1String("cxx") || language == QLatin1String("c++")
        || language == QLatin1String("objc") || language == QLatin1String("objective-c")
        || language == QLatin1String("c")) {
        return QStringLiteral("h");
    }
    return QStringLiteral("txt");
}

QString buildAnalyzePluginStatusText(
    const QString &name, const QString &args, const QString &description)
{
    if (!args.isEmpty() && !description.isEmpty()) {
        return QStringLiteral("%1 %2 - %3").arg(name, args, description);
    }
    if (!args.isEmpty()) {
        return QStringLiteral("%1 %2").arg(name, args);
    }
    if (!description.isEmpty()) {
        return QStringLiteral("%1: %2").arg(name, description);
    }
    return name;
}

void mergeAnalyzePluginCommandEntry(
    AnalyzePluginCommandEntry &entry, const QString &description, const QString &args)
{
    if (!args.isEmpty() && entry.args.isEmpty()) {
        entry.args = args;
    }
    const QString trimmedDescription = description.trimmed();
    if (trimmedDescription.isEmpty()) {
        return;
    }
    if (entry.description.isEmpty()) {
        entry.description = trimmedDescription;
        return;
    }
    if (!entry.description.contains(trimmedDescription)) {
        entry.description += QStringLiteral("; ") + trimmedDescription;
    }
}

void mergeAnalyzePluginCommandEntry(
    QMap<QString, AnalyzePluginCommandEntry> &entriesByName, AnalyzePluginCommandEntry entry)
{
    auto existing = entriesByName.find(entry.name);
    if (existing == entriesByName.end()) {
        entriesByName.insert(entry.name, std::move(entry));
        return;
    }
    mergeAnalyzePluginCommandEntry(existing.value(), entry.description, entry.args);
}

bool parseAnalyzePluginLine(const QString &line, AnalyzePluginCommandEntry &entry)
{
    entry = {};

    QString trimmed = line.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    if (trimmed.startsWith(QLatin1Char('|'))) {
        trimmed = trimmed.mid(1).trimmed();
    } else if (trimmed.startsWith(QStringLiteral("Usage:"))) {
        trimmed = trimmed.mid(QStringLiteral("Usage:").size()).trimmed();
    }
    if (!trimmed.startsWith(QLatin1Char('a'))) {
        return false;
    }

    int nameEnd = 0;
    while (nameEnd < trimmed.size() && !trimmed.at(nameEnd).isSpace()
           && trimmed.at(nameEnd) != QLatin1Char('[') && trimmed.at(nameEnd) != QLatin1Char('<')) {
        nameEnd++;
    }
    if (nameEnd <= 0) {
        return false;
    }

    entry.name = trimmed.left(nameEnd);
    QString rest = trimmed.mid(nameEnd);
    int descriptionStart = -1;
    for (int i = 0; i + 1 < rest.size(); ++i) {
        if (rest.at(i).isSpace() && rest.at(i + 1).isSpace()) {
            descriptionStart = i;
            break;
        }
    }

    QString argsText = descriptionStart >= 0 ? rest.left(descriptionStart).trimmed()
                                             : rest.trimmed();
    const QString descriptionText = descriptionStart >= 0 ? rest.mid(descriptionStart).trimmed()
                                                          : QString();
    QStringList argParts;
    while (!argsText.isEmpty()
           && (argsText.startsWith(QLatin1Char('[')) || argsText.startsWith(QLatin1Char('<')))) {
        const QChar open = argsText.at(0);
        const QChar close = open == QLatin1Char('[') ? QLatin1Char(']') : QLatin1Char('>');
        const int closeIndex = argsText.indexOf(close, 1);
        if (closeIndex < 0) {
            break;
        }
        argParts.append(argsText.left(closeIndex + 1));
        argsText = argsText.mid(closeIndex + 1).trimmed();
    }
    entry.args = argParts.join(QStringLiteral(" "));
    entry.description = descriptionText;
    return !entry.name.isEmpty();
}

QList<AnalyzePluginPlaceholder> extractAnalyzePluginPlaceholders(const QString &args)
{
    QList<AnalyzePluginPlaceholder> placeholders;
    int pos = 0;
    while (pos < args.size()) {
        while (pos < args.size() && args.at(pos).isSpace()) {
            pos++;
        }
        if (pos >= args.size()) {
            break;
        }
        const QChar open = args.at(pos);
        if (open != QLatin1Char('[') && open != QLatin1Char('<')) {
            break;
        }
        const QChar close = open == QLatin1Char('[') ? QLatin1Char(']') : QLatin1Char('>');
        const int closeIndex = args.indexOf(close, pos + 1);
        if (closeIndex < 0) {
            break;
        }
        placeholders.append(
            {args.mid(pos + 1, closeIndex - pos - 1).trimmed(), open == QLatin1Char('[')});
        pos = closeIndex + 1;
    }
    return placeholders;
}

} // namespace

static Qt::ToolBarArea toolBarAreaFromLocation(Configuration::VisualNavbarLocation location)
{
    switch (location) {
    case Configuration::VisualNavbarLocation::Top:
    case Configuration::VisualNavbarLocation::SuperTop:
        return Qt::TopToolBarArea;
    case Configuration::VisualNavbarLocation::Bottom:
    case Configuration::VisualNavbarLocation::SuperBottom:
        return Qt::BottomToolBarArea;
    case Configuration::VisualNavbarLocation::Left:
        return Qt::LeftToolBarArea;
    case Configuration::VisualNavbarLocation::Right:
        return Qt::RightToolBarArea;
    }
    return Qt::TopToolBarArea;
}

void MainWindow::updateStatusBar(RVA addr, const QString &name)
{
    QString msg = RAddressString(addr);
    if (!name.isEmpty()) {
        msg += " " + name;
    }
    statusBar()->showMessage(msg);
}

using namespace Iaito;

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , core(Core())
    , ui(new Ui::MainWindow)
{
    tabsOnTop = true; // default option
    configuration = Config();
    mobileUI = QGuiApplication::platformName() == QLatin1String("android")
               || QGuiApplication::platformName() == QLatin1String("ios")
               || qEnvironmentVariableIntValue("IAITO_MOBILE_UI") == 1;

    initUI();
}

MainWindow::~MainWindow()
{
    if (initialLoad) {
        initialLoad->interrupt();
        initialLoad->wait();
    }
}

void MainWindow::initUI()
{
    ui->setupUi(this);
#if !QT_CONFIG(process) || defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    ui->actionApplyBinaryPatch->setVisible(false);
#endif
#if !QT_CONFIG(process)
    ui->actionR2pm->setVisible(false);
    ui->actionPackageManagerPrefs->setVisible(false);
#endif
    if (mobileUI) {
        // Android's platform menu is not an in-window desktop menu bar.
        ui->menuBar->setNativeMenuBar(false);
    }
    // Mobile screens reserve their height for the active panel.
    statusBar()->setVisible(!mobileUI || QSettings().value("mobileStatusBar", false).toBool());

    m_dockManager = new DockManager(this);
    connect(m_dockManager, &DockManager::layoutMutated, this, [this]() {
        QTimer::singleShot(0, this, &MainWindow::ensureMainAreaNotEmpty);
    });

    // Install event filter to catch function key releases
    qApp->installEventFilter(this);

    // Initialize context menu extensions for plugins
    disassemblyContextMenuExtensions = new QMenu(tr("Plugins"), this);
    addressableContextMenuExtensions = new QMenu(tr("Plugins"), this); // XXX both plugins?

    connect(ui->actionExtraDecompiler, &QAction::triggered, this, &MainWindow::addExtraDecompiler);
    connect(ui->actionExtraGraph, &QAction::triggered, this, &MainWindow::addExtraGraph);
    connect(ui->actionExtraDisassembly, &QAction::triggered, this, &MainWindow::addExtraDisassembly);
    connect(ui->actionExtraHexdump, &QAction::triggered, this, &MainWindow::addExtraHexdump);
    connect(ui->actionAddCustomCommand, &QAction::triggered, this, &MainWindow::addExtraCustomCommand);
    QAction *calculatorAction = new QAction(tr("Calculator"), this);
    setAppMenuIcon(this, calculatorAction, AppMenuIcon::Calculator, QColor(191, 128, 32));
    calculatorAction->setToolTip(tr("Open the rax2 calculator shell"));
    calculatorAction->setStatusTip(tr("Evaluate rax2 expressions and keep a calculator history"));
    ui->menuTools->insertAction(ui->actionStart_Web_Server, calculatorAction);
    connect(calculatorAction, &QAction::triggered, this, [this]() {
        if (auto *widget = findChild<CalculatorWidget *>()) {
            widget->show();
            widget->raiseMemoryWidget();
            return;
        }

        auto *widget = new CalculatorWidget(this);
        widget->resize(560, 360);
        addExtraWidget(widget);
        widget->setFloating(!mobileUI);
        widget->raiseMemoryWidget();
    });
    QAction *syscallsAction = new QAction(tr("Syscalls"), this);
    setAppMenuIcon(this, syscallsAction, AppMenuIcon::Syscalls, QColor(0, 137, 190));
    syscallsAction->setToolTip(tr("Browse syscalls for the current analysis settings"));
    syscallsAction->setStatusTip(
        tr("List syscalls and inspect r2 as output for a selected syscall number"));
    ui->menuTools->insertAction(ui->actionStart_Web_Server, syscallsAction);
    connect(syscallsAction, &QAction::triggered, this, [this]() {
        if (auto *widget = findChild<SyscallsWidget *>()) {
            widget->show();
            widget->raiseMemoryWidget();
            return;
        }

        auto *widget = new SyscallsWidget(this);
        widget->resize(760, 520);
        addExtraWidget(widget);
        widget->setFloating(!mobileUI);
        widget->raiseMemoryWidget();
    });
    QAction *assemblerAction = new QAction(tr("Assembler"), this);
    setAppMenuIcon(this, assemblerAction, AppMenuIcon::Assembler, QColor(216, 88, 64));
    assemblerAction->setToolTip(tr("Assemble and disassemble bytes at an address"));
    assemblerAction->setStatusTip(
        tr("Assemble instructions into bytes, or disassemble edited bytes"));
    ui->menuTools->insertAction(ui->actionStart_Web_Server, assemblerAction);
    connect(assemblerAction, &QAction::triggered, this, [this]() {
        if (auto *dialog = findChild<AssemblerDialog *>()) {
            dialog->show();
            dialog->raise();
            dialog->activateWindow();
            return;
        }

        auto *dialog = new AssemblerDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
    });
    if (!Core()->cmd("Lc~^r2mcp").trimmed().isEmpty()) {
        QAction *r2mcpAction = new QAction(tr("r2mcp"), this);
        setAppMenuIcon(this, r2mcpAction, AppMenuIcon::Web, QColor(67, 160, 71));
        r2mcpAction->setToolTip(tr("Manage the r2mcp HTTP MCP server"));
        r2mcpAction->setStatusTip(tr("Start, stop, and configure the r2mcp HTTP MCP server"));
        ui->menuTools->insertAction(ui->actionStart_Web_Server, r2mcpAction);
        connect(r2mcpAction, &QAction::triggered, this, [this]() {
            if (auto *widget = findChild<R2McpWidget *>()) {
                widget->show();
                widget->raiseMemoryWidget();
                return;
            }

            auto *widget = new R2McpWidget(this);
            widget->resize(780, 680);
            addExtraWidget(widget);
            widget->setFloating(!mobileUI);
            widget->raiseMemoryWidget();
        });
    }
    connect(ui->actionCommitChanges, &QAction::triggered, this, [this]() {
        ioModesController.commitChanges(this);
    });
    ui->actionCommitChanges->setEnabled(false);
    connect(Core(), &IaitoCore::ioCacheChanged, ui->actionCommitChanges, &QAction::setEnabled);
    connect(ui->actionUndoWrite, &QAction::triggered, this, &MainWindow::undoWriteCache);
    connect(ui->actionRedoWrite, &QAction::triggered, this, &MainWindow::redoWriteCache);
    updateWriteUndoRedoActions();

    m_dockManager->constructorMap().insert(GraphWidget::getWidgetType(), getNewInstance<GraphWidget>);
    m_dockManager->constructorMap()
        .insert(DisassemblyWidget::getWidgetType(), getNewInstance<DisassemblyWidget>);
    m_dockManager->constructorMap()
        .insert(HexdumpWidget::getWidgetType(), getNewInstance<HexdumpWidget>);
    m_dockManager->constructorMap()
        .insert(DecompilerWidget::getWidgetType(), getNewInstance<DecompilerWidget>);

    initToolBar();
    initDocks();

    emptyState = saveState();
    /*
     *  Some global shortcuts
     */

    // Period goes to command entry
    QShortcut *cmd_shortcut = ShortcutMgr()->registerShortcut("global.focusConsole", this);
    connect(cmd_shortcut, &QShortcut::activated, consoleDock, &ConsoleWidget::focusInputLineEdit);

    QShortcut *seek_shortcut = ShortcutMgr()->registerShortcut("global.seekExpression", this);
    connect(seek_shortcut, &QShortcut::activated, this, &MainWindow::showAddressEntry);
    QShortcut *seek_to_func_end_shortcut
        = ShortcutMgr()->registerShortcut("global.seekFunctionEnd", this);
    connect(
        seek_to_func_end_shortcut,
        &QShortcut::activated,
        this,
        &MainWindow::seekToFunctionLastInstruction);
    QShortcut *seek_to_func_start_shortcut
        = ShortcutMgr()->registerShortcut("global.seekFunctionStart", this);
    connect(
        seek_to_func_start_shortcut, &QShortcut::activated, this, &MainWindow::seekToFunctionStart);

    QShortcut *refresh_shortcut = ShortcutMgr()->registerShortcut("global.refresh", this);
    connect(refresh_shortcut, &QShortcut::activated, this, &MainWindow::refreshAll);

    QShortcut *close_tab_shortcut
        = ShortcutMgr()->registerShortcut("global.closeTab", this, Qt::ApplicationShortcut);
    connect(close_tab_shortcut, &QShortcut::activated, this, [this]() {
        if (r2aiDock && r2aiDock->hasConversationFocus()) {
            r2aiDock->closeCurrentConversation();
        } else if (m_dockManager) {
            m_dockManager->closeCurrentTab();
        }
    });

    auto *maximizePanelAction = new QAction(tr("Maximize/restore current panel"), this);
    maximizePanelAction->setAutoRepeat(false);
    ShortcutMgr()->bindAction("global.maximizePanel", maximizePanelAction);
    ui->menuWindowLayout->insertAction(ui->actionDefault, maximizePanelAction);
    connect(maximizePanelAction, &QAction::triggered, m_dockManager, [this]() {
        m_dockManager->toggleCurrentPanelMaximized();
    });

    for (int index = 0; index < 10; ++index) {
        auto *shortcut = ShortcutMgr()->registerShortcut(
            QStringLiteral("global.selectPanelTab%1").arg(index + 1), this);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, m_dockManager, [this, index]() {
            if (r2aiDock && r2aiDock->hasConversationFocus()) {
                r2aiDock->selectConversation(index);
            } else {
                m_dockManager->selectCurrentPanelTab(index);
            }
        });
    }

    auto *nextFrameShortcut = ShortcutMgr()->registerShortcut("global.focusNextFrame", this);
    nextFrameShortcut->setAutoRepeat(false);
    connect(nextFrameShortcut, &QShortcut::activated, m_dockManager, [this]() {
        m_dockManager->focusNextFrame(true);
    });
    auto *previousFrameShortcut = ShortcutMgr()->registerShortcut("global.focusPreviousFrame", this);
    previousFrameShortcut->setAutoRepeat(false);
    connect(previousFrameShortcut, &QShortcut::activated, m_dockManager, [this]() {
        m_dockManager->focusNextFrame(false);
    });

    connect(ui->actionZoomIn, &QAction::triggered, this, &MainWindow::onZoomIn);
    connect(ui->actionZoomOut, &QAction::triggered, this, &MainWindow::onZoomOut);
    connect(ui->actionZoomReset, &QAction::triggered, this, &MainWindow::onZoomReset);

    ShortcutMgr()->bindAction("global.open", ui->actionNew);
    ShortcutMgr()->bindAction("global.mapFile", ui->actionMap);
    ShortcutMgr()->bindAction("global.saveProject", ui->actionSave);
    ShortcutMgr()->bindAction("global.quit", ui->actionQuit);
    ShortcutMgr()->bindAction("global.zoomIn", ui->actionZoomIn);
    ShortcutMgr()->bindAction("global.zoomOut", ui->actionZoomOut);
    ShortcutMgr()->bindAction("global.zoomReset", ui->actionZoomReset);

    connect(core, &IaitoCore::projectSaved, this, &MainWindow::projectSaved);
    connect(core, &IaitoCore::toggleDebugView, this, &MainWindow::toggleDebugView);
    connect(core, &IaitoCore::debugTaskStateChanged, this, &MainWindow::resumePendingClose);
    connect(core, &IaitoCore::newMessage, this->consoleDock, &ConsoleWidget::addOutput);
    connect(core, &IaitoCore::newDebugMessage, this->consoleDock, &ConsoleWidget::addDebugOutput);
    connect(
        core,
        &IaitoCore::showMemoryWidgetRequested,
        this,
        static_cast<void (MainWindow::*)()>(&MainWindow::showMemoryWidget));

    updateTasksIndicator();
    connect(
        core->getAsyncTaskManager(),
        &AsyncTaskManager::tasksChanged,
        this,
        &MainWindow::updateTasksIndicator);

    // Undo and redo seek
    ShortcutMgr()->bindAction("global.back", ui->actionBackward);
    ShortcutMgr()->bindAction("global.forward", ui->actionForward);

    initBackForwardMenu();

    connect(core, &IaitoCore::ioModeChanged, this, &MainWindow::setAvailableIOModeOptions);

    QActionGroup *ioModeActionGroup = new QActionGroup(this);

    ioModeActionGroup->addAction(ui->actionCacheMode);
    ioModeActionGroup->addAction(ui->actionWriteMode);
    ioModeActionGroup->addAction(ui->actionReadOnly);

    connect(ui->actionCacheMode, &QAction::triggered, this, [this]() {
        ioModesController.setIOMode(IOModesController::Mode::CACHE);
        setAvailableIOModeOptions();
    });

    connect(ui->actionWriteMode, &QAction::triggered, this, [this]() {
        ioModesController.setIOMode(IOModesController::Mode::WRITE);
        setAvailableIOModeOptions();
    });

    connect(ui->actionReadOnly, &QAction::triggered, this, [this]() {
        ioModesController.setIOMode(IOModesController::Mode::READ_ONLY);
        setAvailableIOModeOptions();
    });

    connect(ui->actionSaveLayout, &QAction::triggered, this, &MainWindow::saveNamedLayout);
    connect(ui->actionManageLayouts, &QAction::triggered, this, &MainWindow::manageLayouts);
    connect(ui->actionWebsite, &QAction::triggered, this, &MainWindow::websiteClicked);
    connect(ui->actionFortune, &QAction::triggered, this, &MainWindow::fortuneClicked);
    connect(ui->actionBook, &QAction::triggered, this, &MainWindow::bookClicked);
    connect(ui->actionCheckForUpdates, &QAction::triggered, this, &MainWindow::checkForUpdatesClicked);

    /* Setup plugins interfaces */
    const auto &plugins = Plugins()->getPlugins();
    for (auto &plugin : plugins) {
        plugin->setupInterface(this);
    }
    {
        r2aiDock = new R2AIWidget(this);
        addWidget(r2aiDock);
        auto *askAi = new QAction(tr("Ask AI…"), this);
        ShortcutMgr()->bindAction("global.askAi", askAi);
        connect(askAi, &QAction::triggered, this, [this]() { focusAiPrompt(); });
        ui->menuTools->insertAction(ui->actionStart_Web_Server, askAi);
        ui->menuTools->insertAction(ui->actionStart_Web_Server, r2aiDock->toggleViewAction());
        addDockWidget(Qt::DockWidgetArea::TopDockWidgetArea, r2aiDock);
        m_dockManager->addPluginDock(r2aiDock);
    }
    {
        auto *hexPatDock = new HexPatWidget(this);
        addWidget(hexPatDock);
        ui->menuTools->insertAction(ui->actionStart_Web_Server, hexPatDock->toggleViewAction());
        addDockWidget(Qt::DockWidgetArea::TopDockWidgetArea, hexPatDock);
        m_dockManager->addPluginDock(hexPatDock);
        connect(ui->menuTools, &QMenu::aboutToShow, hexPatDock, &HexPatWidget::updateAvailability);
    }

    // Check if plugins are loaded and display tooltips accordingly
    ui->menuWindows->setToolTipsVisible(true);
    ui->menuEdit->setToolTipsVisible(true);
    ui->menuPlugins->setToolTipsVisible(true);
    // Keep Code > Plugins for analysis/plugin-provided commands only.
    const bool hasIaitoPlugins = !plugins.empty();
    const bool hasAnalyzePluginCommands = !Core()->getAnalPluginNames().isEmpty();
    const bool hasDockEntries = !ui->menuPlugins->actions().isEmpty();
    if (!hasIaitoPlugins && !hasAnalyzePluginCommands && !hasDockEntries) {
        ui->menuPlugins->menuAction()->setToolTip(
            tr("No plugins installed. Check the plugins section on Iaito "
               "documentation to learn more."));
        ui->menuPlugins->setEnabled(false);
    } else if (!hasAnalyzePluginCommands && !hasDockEntries) {
        ui->menuPlugins->menuAction()->setToolTip(
            tr("The installed plugins didn't add entries to this menu."));
        ui->menuPlugins->setEnabled(false);
    }

#if QT_VERSION < QT_VERSION_CHECK(5, 7, 0)
    ui->actionGrouped_dock_dragging->setVisible(false);
#endif

    enableDebugWidgetsMenu(false);
    readSettings();

    // Display tooltip for the Analyze Program action
    ui->actionAnalyze->setToolTip("Run the analysis");
    ui->menuPlugins->menuAction()->setToolTip(
        tr("Browse plugin panels and analysis plugin commands"));
    ui->menuPlugins->menuAction()->setStatusTip(
        tr("Browse plugin panels and analysis plugin commands"));
    ui->menuFile->setToolTipsVisible(true);

    auto connectMenuStatusTips = [this](QMenu *menu) {
        connect(menu, &QMenu::hovered, this, [this](QAction *action) {
            if (action && !action->isSeparator() && !action->statusTip().isEmpty()) {
                statusBar()->showMessage(action->statusTip());
                return;
            }
            updateStatusBar(core->getOffset());
        });
        connect(menu, &QMenu::aboutToHide, this, [this]() { updateStatusBar(core->getOffset()); });
    };

    connect(ui->menuPlugins, &QMenu::aboutToShow, this, &MainWindow::rebuildAnalyzePluginsMenu);
    connect(ui->menuRun, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentScriptsMenu);
    connect(ui->menuFile, &QMenu::aboutToShow, this, &MainWindow::updateSaveProjectAction);
    connect(ui->menuEdit, &QMenu::aboutToShow, this, &MainWindow::updateWriteUndoRedoActions);
    connect(core, &IaitoCore::ioCacheChanged, this, &MainWindow::updateWriteUndoRedoActions);
    connect(core, &IaitoCore::refreshCodeViews, this, &MainWindow::updateWriteUndoRedoActions);
    connect(core, &IaitoCore::refreshAll, this, &MainWindow::updateWriteUndoRedoActions);
    connectMenuStatusTips(ui->menuFile);
    connectMenuStatusTips(ui->menuEdit);
    connectMenuStatusTips(ui->menuCode);
    connectMenuStatusTips(ui->menuAnalysis);
    connectMenuStatusTips(ui->menuData);
    connectMenuStatusTips(ui->menuTools);
    connectMenuStatusTips(ui->menuPlugins);

    updateSaveProjectAction();
    applyTopLevelMenuIcons();
    fillTopLevelMenuIconGaps();
    connect(configuration, &Configuration::interfaceThemeChanged, this, &MainWindow::applyPanelIcons);
    if (mobileUI) {
        initMobileUI();
    }
}

void MainWindow::initMobileUI()
{
    setAttribute(Qt::WA_AcceptTouchEvents);
    // The device determines the window size. A hidden panel's desktop size hint
    // must not leave the window wider than the screen after the layout settles.
    layout()->setSizeConstraint(QLayout::SetNoConstraint);
    setMinimumSize(0, 0);
    // Keep one command strip. The same QAction objects serve the desktop menubar
    // and the mobile menu, including dynamically populated plugin commands.
    for (auto *action : ui->mainToolBar->actions()) {
        ui->mainToolBar->removeAction(action);
    }
    auto *menuButton = new QToolButton(ui->mainToolBar);
    menuButton->setObjectName(QStringLiteral("mobileMenuButton"));
    menuButton->setText(tr("Menu"));
    menuButton->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(menuButton);
    menu->addActions(ui->menuBar->actions());
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() {
        menu->clear();
        menu->addActions(ui->menuBar->actions());
    });
    menuButton->setMenu(menu);
    ui->mainToolBar->addWidget(menuButton);

    auto *panelsButton = new QToolButton(ui->mainToolBar);
    panelsButton->setObjectName(QStringLiteral("mobilePanelsButton"));
    panelsButton->setText(tr("Panels"));
    connect(panelsButton, &QToolButton::clicked, this, &MainWindow::showMobilePanels);
    ui->mainToolBar->addWidget(panelsButton);
    ui->mainToolBar->addAction(ui->actionBackward);
    ui->mainToolBar->addAction(ui->actionForward);
    initBackForwardMenu();

    auto *go = new QAction(tr("Go to address…"), this);
    go->setObjectName(QStringLiteral("actionMobileGoTo"));
    go->setIconText(tr("Go to…"));
    connect(go, &QAction::triggered, this, &MainWindow::showAddressEntry);
    ui->menuView->insertAction(ui->menuView->actions().value(0), go);
    ui->mainToolBar->addWidget(tasksProgressIndicator);

    mobileAddressDialog = new ResponsiveDialog(this);
    mobileAddressDialog->setObjectName(QStringLiteral("mobileAddressDialog"));
    mobileAddressDialog->setWindowTitle(tr("Go to address"));
    mobileAddressDialog->setModal(true);
    auto *addressLayout = new QVBoxLayout(mobileAddressDialog);
    auto *label = new QLabel(tr("Address, expression or flag name"), mobileAddressDialog);
    label->setBuddy(omnibar);
    addressLayout->addWidget(label);
    omnibar->setMinimumWidth(0);
    omnibar->setFrame(true);
    omnibar->setObjectName(QStringLiteral("mobileAddressField"));
    omnibar->setAccessibleName(label->text());
    addressLayout->addWidget(omnibar);
    omnibar->show();
    auto *buttons
        = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, mobileAddressDialog);
    auto *submit = buttons->button(QDialogButtonBox::Ok);
    submit->setText(tr("Go"));
    submit->setEnabled(false);
    connect(omnibar, &QLineEdit::textChanged, submit, [submit](const QString &text) {
        submit->setEnabled(!text.trimmed().isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, omnibar, &QLineEdit::returnPressed);
    connect(buttons, &QDialogButtonBox::rejected, mobileAddressDialog, &QDialog::reject);
    connect(omnibar, &QLineEdit::returnPressed, mobileAddressDialog, &QDialog::accept);
    connect(mobileAddressDialog, &QDialog::finished, this, []() { qApp->inputMethod()->hide(); });
    addressLayout->addWidget(buttons);

    mobileSidebarDock = functionsDock;
    mobileSidebarAction = ui->menuView->addAction(tr("Sidebar in landscape"));
    mobileSidebarAction->setObjectName(QStringLiteral("actionMobileSidebar"));
    mobileSidebarAction->setCheckable(true);
    mobileSidebarAction->setChecked(QSettings().value("mobileSidebar", true).toBool());
    connect(mobileSidebarAction, &QAction::toggled, this, [this](bool checked) {
        QSettings().setValue("mobileSidebar", checked);
        updateMobileLayout();
    });
    mobileSidebarHeader = new QWidget(this);
    auto *sidebarLayout = new QHBoxLayout(mobileSidebarHeader);
    sidebarLayout->setContentsMargins(4, 0, 4, 0);
    mobileSidebarSelector = new QComboBox(mobileSidebarHeader);
    mobileSidebarSelector->setObjectName(QStringLiteral("mobileSidebarSelector"));
    mobileSidebarSelector->setAccessibleName(tr("Sidebar panel"));
    mobileSidebarSelector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mobileSidebarSelector->setMinimumContentsLength(1);
    mobileSidebarSelector->setMaxVisibleItems(8);
    mobileSidebarSelector->setStyleSheet(
        QStringLiteral("QComboBox QAbstractItemView::item { min-height: 44px; }"));
    sidebarLayout->addWidget(mobileSidebarSelector);
    const QString savedPanel
        = QSettings().value("mobileSidebarPanel", functionsDock->objectName()).toString();
    for (auto *dock : m_dockManager->docks()) {
        if (!qobject_cast<MemoryDockWidget *>(dock)) {
            mobileSidebarSelector->addItem(
                dock->windowIcon(),
                QString(dock->windowTitle()).remove(QLatin1Char('&')),
                dock->objectName());
            if (dock->objectName() == savedPanel) {
                mobileSidebarDock = dock;
                mobileSidebarSelector->setCurrentIndex(mobileSidebarSelector->count() - 1);
            }
        }
    }
    mobileSidebarSelector->setCurrentIndex(
        mobileSidebarSelector->findData(mobileSidebarDock->objectName()));
    connect(mobileSidebarSelector, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        const QString name = mobileSidebarSelector->itemData(index).toString();
        for (auto *dock : m_dockManager->docks()) {
            if (dock->objectName() == name && dock != mobileSidebarDock) {
                auto *old = mobileSidebarDock.data();
                if (old) {
                    old->hide();
                    old->setMaximumWidth(QWIDGETSIZE_MAX);
                    auto *emptyTitle = new QWidget(old);
                    emptyTitle->setFixedHeight(0);
                    old->setTitleBarWidget(emptyTitle);
                }
                mobileSidebarDock = dock;
                QSettings().setValue("mobileSidebarPanel", name);
                updateMobileLayout(true);
                if (!mobileSidebarVisible) {
                    dock->raiseMemoryWidget();
                }
                break;
            }
        }
    });
    auto *browse = new QAction(tr("Browse sidebar panel"), this);
    browse->setObjectName(QStringLiteral("actionMobileBrowse"));
    browse->setIconText(tr("Browse"));
    ui->menuView->addAction(browse);
    ui->mainToolBar->insertAction(ui->actionBackward, browse);
    connect(browse, &QAction::triggered, this, [this]() { toggleMobileSidebar(); });
    visualNavbar->setVisible(QSettings().value("mobileNavigationOverview", false).toBool());
    connect(visualNavbar->toggleViewAction(), &QAction::triggered, this, [](bool checked) {
        QSettings().setValue("mobileNavigationOverview", checked);
    });
    ui->mainToolBar->setIconSize(QSize(24, 24));
    ui->mainToolBar->setMovable(false);
    ui->mainToolBar->setFloatable(false);
    ui->mainToolBar->setContextMenuPolicy(Qt::PreventContextMenu);
    ui->mainToolBar->setStyleSheet(QStringLiteral("QToolButton { min-width: 32px; }"));
    ui->mainToolBar->toggleViewAction()->setEnabled(false);
    for (auto *popup : findChildren<QMenu *>()) {
        popup->setStyleSheet(QStringLiteral("QMenu::item { padding: 10px 14px; }"));
    }
    restoreMobileControls();
}

void MainWindow::showAddressEntry()
{
    if (mobileAddressDialog) {
        mobileAddressDialog
            ->resize(qMin(560, width() - 32), mobileAddressDialog->sizeHint().height());
        mobileAddressDialog->show();
        mobileAddressDialog->raise();
        mobileAddressDialog->activateWindow();
    }
    omnibar->setFocus(Qt::ShortcutFocusReason);
    omnibar->selectAll();
    if (mobileUI) {
        qApp->inputMethod()->show();
    }
}

void MainWindow::showMobilePanels()
{
    auto *dialog = findChild<QDialog *>(QStringLiteral("mobilePanelDialog"));
    if (!dialog) {
        dialog = new MobilePanelDialog(this);
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::restoreMobileControls()
{
    if (!mobileUI || !mobileAddressDialog) {
        return;
    }
    ui->menuBar->setNativeMenuBar(false);
    ui->menuBar->hide();
    removeToolBarBreak(ui->mainToolBar);
    addToolBar(Qt::TopToolBarArea, ui->mainToolBar);
    ui->mainToolBar->show();
    updateMobileLayout(true);
}

void MainWindow::updateMobileLayout(bool force)
{
    if (!mobileUI || !mobileSidebarDock || !mobileSidebarAction) {
        return;
    }
    const bool sidebar = mobileSidebarAction->isChecked() && width() >= 600 && width() > height()
                         && height() >= 280;
    if (!force && sidebar == mobileSidebarVisible) {
        return;
    }
    m_dockManager->restoreMaximizedPanel();
    // Preserve the foreground panel and open tabs across rotation and layout restore.
    IaitoDockWidget *current = nullptr;
    for (auto *dock : m_dockManager->docks()) {
        if (dock != mobileSidebarDock && !dock->isHidden()) {
            if (!current || !dock->visibleRegion().isEmpty()) {
                current = dock;
            }
        }
    }
    if (!current) {
        current = dashboardDock;
    }
    const bool animated = isAnimated();
    setAnimated(false);
    QList<IaitoDockWidget *> open;
    for (auto *dock : m_dockManager->docks()) {
        if (!dock->isHidden()) {
            open.append(dock);
        }
        dock->ignoreVisibilityStatus(true);
        removeDockWidget(dock);
        dock->setFloating(false);
    }
    mobileSidebarDock->setMaximumWidth(sidebar ? 340 : QWIDGETSIZE_MAX);
    if (mobileSidebarDock->titleBarWidget() != mobileSidebarHeader) {
        auto *oldTitle = mobileSidebarDock->titleBarWidget();
        mobileSidebarDock->setTitleBarWidget(mobileSidebarHeader);
        delete oldTitle;
    }
    mobileSidebarHeader->show();
    // Keep both columns in one dock area. With no central widget, Qt otherwise
    // gives the left dock area only its minimum width and ignores resizeDocks().
    if (sidebar) {
        addDockWidget(Qt::LeftDockWidgetArea, mobileSidebarDock);
        splitDockWidget(mobileSidebarDock, current, Qt::Horizontal);
    } else {
        addDockWidget(Qt::LeftDockWidgetArea, current);
    }
    for (auto *dock : m_dockManager->docks()) {
        if (dock != current && (!sidebar || dock != mobileSidebarDock)) {
            tabifyDockWidget(current, dock);
        }
        dock->setVisible(open.contains(dock) || dock == mobileSidebarDock || dock == current);
        dock->ignoreVisibilityStatus(false);
    }
    mobileSidebarVisible = sidebar;
    current->raise();
    if (sidebar) {
        QPointer<IaitoDockWidget> mainPanel(current);
        QTimer::singleShot(0, this, [this, mainPanel]() {
            if (mobileSidebarVisible && mobileSidebarDock && mainPanel) {
                const int sidebarWidth = qBound(180, width() / (width() < 900 ? 3 : 4), 340);
                resizeDocks(
                    {mobileSidebarDock, mainPanel},
                    {sidebarWidth, width() - sidebarWidth},
                    Qt::Horizontal);
            }
        });
    }
    setAnimated(animated);
    m_dockManager->requestUpdateTabBars();
}

void MainWindow::toggleMobileSidebar(bool open)
{
    if (!mobileSidebarDock) {
        return;
    }
    if (mobileSidebarVisible) {
        if (!open) {
            mobileSidebarAction->setChecked(false);
        }
        return;
    }
    if (!open && !mobileSidebarDock->visibleRegion().isEmpty() && mobilePreviousPanel) {
        mobilePreviousPanel->raiseMemoryWidget();
        return;
    }
    for (auto *dock : m_dockManager->docks()) {
        if (dock != mobileSidebarDock && !dock->isHidden() && !dock->visibleRegion().isEmpty()) {
            mobilePreviousPanel = dock;
            break;
        }
    }
    if (width() >= 900 && width() > height() && height() >= 480) {
        mobileSidebarAction->setChecked(true);
    } else {
        mobileSidebarDock->raiseMemoryWidget();
    }
}

void MainWindow::initToolBar()
{
    chooseThemeIcons();

    ui->mainToolBar->addSeparator();

    QToolButton *editBtn = new QToolButton(ui->mainToolBar);
    editBtn->setToolTip(tr("Edit (rename, flags, comment, write)"));
    editBtn->setPopupMode(QToolButton::InstantPopup);
    editBtn->setObjectName(QStringLiteral("toolbarEditButton"));
    auto refreshEditIcon = [editBtn]() {
        const QColor iconColor = editBtn->palette().color(QPalette::ButtonText);
        editBtn->setIcon(makeAppMenuIcon(editBtn, AppMenuIcon::Patch, iconColor));
    };
    refreshEditIcon();
    connect(Config(), &Configuration::interfaceThemeChanged, editBtn, refreshEditIcon);
    QMenu *editMenu = new QMenu(editBtn);
    editMenu->addAction(tr("Rename function…"), this, [this]() {
        const RVA off = Core()->getOffset();
        RAnalFunction *fcn = Core()->functionIn(off);
        if (!fcn) {
            QMessageBox::information(
                this, tr("Rename function"), tr("No function at current offset."));
            return;
        }
        bool ok = false;
        QString cur = QString::fromUtf8(fcn->name);
        QString newName = QInputDialog::getText(
            this,
            tr("Rename function %1").arg(cur),
            tr("Function name:"),
            QLineEdit::Normal,
            cur,
            &ok);
        if (ok && !newName.isEmpty()) {
            Core()->renameFunction(fcn->addr, newName);
        }
    });
    editMenu->addAction(tr("Rename / set flag…"), this, [this]() {
        FlagDialog dialog(Core()->getOffset(), 1, this);
        dialog.exec();
    });
    editMenu->addSeparator();
    editMenu->addAction(tr("Delete function"), this, [this]() {
        const RVA off = Core()->getOffset();
        RAnalFunction *fcn = Core()->functionIn(off);
        if (!fcn) {
            QMessageBox::information(
                this, tr("Delete function"), tr("No function at current offset."));
            return;
        }
        Core()->delFunction(fcn->addr);
    });
    editMenu->addAction(tr("Delete flag"), this, []() { Core()->delFlag(Core()->getOffset()); });
    editMenu->addSeparator();
    editMenu->addAction(tr("Add / edit comment…"), this, [this]() {
        CommentsDialog::addOrEditComment(Core()->getOffset(), this);
    });
    editMenu->addSeparator();
    editMenu->addAction(ui->actionUndoWrite);
    editMenu->addAction(ui->actionRedoWrite);
    editMenu->addSeparator();
    editMenu->addAction(ui->actionPatchInstruction);
    editMenu->addAction(ui->actionPatchString);
    editMenu->addAction(ui->actionPatchBytes);
    editBtn->setMenu(editMenu);
    ui->mainToolBar->addWidget(editBtn);

    QAction *actXrefs
        = new QAction(QIcon(QStringLiteral(":/img/icons/target.svg")), tr("X-Refs"), this);
    actXrefs->setToolTip(tr("Show X-Refs for current offset"));
    actXrefs->setObjectName(QStringLiteral("actionToolbarXrefs"));
    connect(actXrefs, &QAction::triggered, this, [this]() {
        const RVA off = Core()->getOffset();
        XrefsDialog dialog(this, nullptr);
        dialog.fillRefsForAddress(off, RAddressString(off), false);
        dialog.exec();
    });
    ui->mainToolBar->addAction(actXrefs);

    QAction *actCode
        = new QAction(QIcon(QStringLiteral(":/img/icons/disas.svg")), tr("Disassembly"), this);
    actCode->setToolTip(tr("Show Disassembly view at current offset"));
    ShortcutMgr()->bindAction("global.showCode", actCode);
    actCode->setObjectName(QStringLiteral("actionToolbarDisassembly"));
    connect(actCode, &QAction::triggered, this, [this]() {
        showMemoryWidget(MemoryWidgetType::Disassembly);
    });
    ui->mainToolBar->addAction(actCode);

    QAction *actGraph
        = new QAction(QIcon(QStringLiteral(":/img/icons/graph.svg")), tr("Graph"), this);
    actGraph->setToolTip(tr("Show Graph view at current offset"));
    ShortcutMgr()->bindAction("global.showGraph", actGraph);
    actGraph->setObjectName(QStringLiteral("actionToolbarGraph"));
    connect(actGraph, &QAction::triggered, this, [this]() {
        showMemoryWidget(MemoryWidgetType::Graph);
    });
    ui->mainToolBar->addAction(actGraph);

    QAction *actHex
        = new QAction(QIcon(QStringLiteral(":/img/icons/hexdump_light.svg")), tr("Hexdump"), this);
    actHex->setToolTip(tr("Show Hexdump view at current offset"));
    actHex->setObjectName(QStringLiteral("actionToolbarHexdump"));
    connect(actHex, &QAction::triggered, this, [this]() {
        showMemoryWidget(MemoryWidgetType::Hexdump);
    });
    ui->mainToolBar->addAction(actHex);

    auto *actDecompiler = new QAction(tr("Decompiler"), this);
    actDecompiler->setObjectName(QStringLiteral("actionViewDecompiler"));
    connect(actDecompiler, &QAction::triggered, this, [this]() {
        showMemoryWidget(MemoryWidgetType::Decompiler);
    });
    ui->menuView->insertActions(ui->actionHighlight, {actCode, actGraph, actHex, actDecompiler});
    ui->menuView->insertSeparator(ui->actionHighlight);

    QAction *actTypes
        = new QAction(QIcon(QStringLiteral(":/img/icons/list.svg")), tr("Types"), this);
    actTypes->setToolTip(tr("Toggle Types panel"));
    ShortcutMgr()->bindAction("global.showTypes", actTypes);
    actTypes->setObjectName(QStringLiteral("actionToolbarTypes"));
    connect(actTypes, &QAction::triggered, this, [this]() {
        if (typesDock) {
            bool v = typesDock->isVisible();
            typesDock->setVisible(!v);
            if (!v) {
                typesDock->raise();
            }
        }
    });
    ui->mainToolBar->addAction(actTypes);

    ui->mainToolBar->addSeparator();

    DebugActions *debugActions = new DebugActions(ui->mainToolBar, this);

    // Debug menu
    auto debugViewAction = ui->menuDebug->addAction(tr("Debug Panels"));
    setAppMenuIcon(this, debugViewAction, AppMenuIcon::View, QColor(126, 87, 194));
    debugViewAction->setMenu(ui->menuAddDebugWidgets);
    ui->menuDebug->addSeparator();
    setAppMenuIcon(this, debugActions->rarunProfile, AppMenuIcon::Profile, QColor(191, 128, 32));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilCall, AppMenuIcon::Debug, QColor(216, 88, 64));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilSyscall, AppMenuIcon::Syscalls, QColor(216, 88, 64));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilAddress, AppMenuIcon::Map, QColor(216, 88, 64));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilSignal, AppMenuIcon::Debug, QColor(216, 88, 64));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilProgram, AppMenuIcon::Run, QColor(216, 88, 64));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilRet, AppMenuIcon::NavigateBack, QColor(216, 88, 64));
    setAppMenuIcon(
        this, debugActions->actionContinueUntilMain, AppMenuIcon::Function, QColor(216, 88, 64));
    ui->menuDebug->addAction(debugActions->rarunProfile);
    ui->menuDebug->addSeparator();
    ui->menuDebug->addAction(debugActions->actionStart);
    ui->menuDebug->addAction(debugActions->actionStartEmul);
    ui->menuDebug->addAction(debugActions->actionAttach);
    ui->menuDebug->addAction(debugActions->actionStartRemote);
    ui->menuDebug->addSeparator();
    ui->menuDebug->addAction(debugActions->actionStep);
    ui->menuDebug->addAction(debugActions->actionStepOver);
    ui->menuDebug->addAction(debugActions->actionStepOut);
    ui->menuDebug->addSeparator();
    ui->menuDebug->addAction(debugActions->actionContinue);
    ui->menuDebug->addAction(debugActions->actionContinueUntilCall);
    ui->menuDebug->addAction(debugActions->actionContinueUntilSyscall);
    ui->menuDebug->addAction(debugActions->actionContinueUntilAddress);
    ui->menuDebug->addAction(debugActions->actionContinueUntilSignal);
    ui->menuDebug->addAction(debugActions->actionContinueUntilProgram);
    ui->menuDebug->addAction(debugActions->actionContinueUntilRet);

    // Sepparator between undo/redo and goto lineEdit
    QWidget *spacer4 = new QWidget();
    spacer4->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    spacer4->setStyleSheet("background-color: rgba(0,0,0,0)");
    spacer4->setMinimumSize(10, 10);
    spacer4->setMaximumWidth(10);
    ui->mainToolBar->addWidget(spacer4);

    // Omnibar LineEdit
    this->omnibar = new Omnibar(this);
    ui->mainToolBar->addWidget(this->omnibar);

    // Webserver status bar button — visible only while the server is running
    webserverButton = new QToolButton();
    webserverButton->setIcon(QIcon(":/img/icons/cloud.svg"));
    webserverButton->setToolTip(tr("Open web server in browser"));
    webserverButton->setStyleSheet("background-color: rgba(0,0,0,0)");
    webserverButton->setAutoRaise(true);
    webserverButton->hide();
    connect(webserverButton, &QToolButton::clicked, this, []() {
        QString port = Core()->getConfig("http.port");
        QString root = Core()->getConfig("http.ui");
        Core()->cmdRaw(QStringLiteral("open http://localhost:%1/%2").arg(port, root));
    });
    statusBar()->addPermanentWidget(webserverButton);

    tasksProgressIndicator = new ProgressIndicator();
    tasksProgressIndicator->setStyleSheet("background-color: rgba(0,0,0,0)");
    tasksProgressIndicator->hide();
    ui->mainToolBar->addWidget(tasksProgressIndicator);

    // Visual navigation tool bar
    this->visualNavbar = new VisualNavbar(this);
    this->visualNavbar->setMovable(false);
    this->visualNavbar->setAllowedAreas(Qt::AllToolBarAreas);
    auto navLoc = configuration->getVisualNavbarLocation();
    auto navArea = toolBarAreaFromLocation(navLoc);
    if (navLoc == Configuration::VisualNavbarLocation::SuperTop) {
        insertToolBar(ui->mainToolBar, visualNavbar);
        insertToolBarBreak(ui->mainToolBar);
    } else if (navLoc == Configuration::VisualNavbarLocation::SuperBottom) {
        // Will be positioned below status bar via repositionSuperBottomNavbar()
        visualNavbar->setParent(this);
        visualNavbar->show();
    } else if (navArea == Qt::TopToolBarArea) {
        addToolBarBreak(navArea);
        addToolBar(navArea, visualNavbar);
    } else {
        addToolBar(navArea, visualNavbar);
    }
    QObject::connect(configuration, &Configuration::colorsUpdated, this, [this]() {
        this->visualNavbar->updateGraphicsScene();
    });
    QObject::connect(
        configuration,
        &Configuration::visualNavbarLocationChanged,
        this,
        &MainWindow::updateVisualNavbarLocation);
    QObject::connect(
        configuration, &Configuration::interfaceThemeChanged, this, &MainWindow::chooseThemeIcons);

    // Expose toolbar visibility in the Windows menu so users can re-show a
    // toolbar they hid through its right-click context menu.
    QMenu *toolbarsMenu = new QMenu(tr("Toolbars"), this);
    setAppMenuIcon(this, toolbarsMenu, AppMenuIcon::View, QColor(126, 87, 194));
    QAction *mainToolBarToggle = ui->mainToolBar->toggleViewAction();
    mainToolBarToggle->setText(tr("Main toolbar"));
    toolbarsMenu->addAction(mainToolBarToggle);
    if (visualNavbar) {
        QAction *navbarToggle = visualNavbar->toggleViewAction();
        navbarToggle->setText(tr("Navigation bar"));
        toolbarsMenu->addAction(navbarToggle);
        connect(visualNavbar, &QToolBar::visibilityChanged, this, [this]() {
            repositionSuperBottomNavbar();
        });
    }
    QAction *statusBarToggle = new QAction(tr("Status bar"), toolbarsMenu);
    statusBarToggle->setCheckable(true);
    statusBarToggle->setObjectName(QStringLiteral("actionStatusBar"));
    statusBarToggle->setChecked(!statusBar()->isHidden());
    connect(statusBarToggle, &QAction::toggled, this, [this](bool checked) {
        statusBar()->setVisible(checked);
        if (mobileUI) {
            QSettings().setValue("mobileStatusBar", checked);
        }
    });
    toolbarsMenu->addAction(statusBarToggle);
    ui->menuWindows->insertMenu(ui->actionRefresh_contents, toolbarsMenu);
    ui->menuWindows->insertSeparator(ui->actionRefresh_contents);
}

QMenu *MainWindow::createPopupMenu()
{
    QMenu *menu = new QMenu(this);
    menu->setTitle(tr("Toolbar"));

    QMenu *buttonsMenu = menu->addMenu(tr("Toolbar buttons"));
    for (QAction *action : ui->mainToolBar->actions()) {
        if (action->isSeparator()) {
            buttonsMenu->addSeparator();
            continue;
        }
        QString label = action->text();
        if (label.isEmpty()) {
            label = action->toolTip();
        }
        if (label.isEmpty()) {
            continue;
        }
        QAction *toggle = new QAction(label, buttonsMenu);
        toggle->setCheckable(true);
        toggle->setChecked(action->isVisible());
        if (!action->toolTip().isEmpty()) {
            toggle->setToolTip(action->toolTip());
        }
        connect(toggle, &QAction::toggled, action, &QAction::setVisible);
        buttonsMenu->addAction(toggle);
    }
    buttonsMenu->setToolTipsVisible(true);

    menu->addSeparator();
    QAction *mainToggle = new QAction(tr("Main toolbar"), menu);
    mainToggle->setCheckable(true);
    mainToggle->setChecked(ui->mainToolBar->isVisible());
    connect(mainToggle, &QAction::toggled, ui->mainToolBar, &QWidget::setVisible);
    menu->addAction(mainToggle);
    if (visualNavbar) {
        QAction *navToggle = new QAction(tr("Navigation bar"), menu);
        navToggle->setCheckable(true);
        navToggle->setChecked(visualNavbar->isVisible());
        connect(navToggle, &QAction::toggled, visualNavbar, &QWidget::setVisible);
        menu->addAction(navToggle);
    }
    QAction *statusToggle = new QAction(tr("Status bar"), menu);
    statusToggle->setCheckable(true);
    statusToggle->setChecked(statusBar()->isVisible());
    connect(statusToggle, &QAction::toggled, statusBar(), &QWidget::setVisible);
    menu->addAction(statusToggle);

    return menu;
}

void MainWindow::initDocks()
{
    consoleDock = new ConsoleWidget(this);

    overviewDock = new OverviewWidget(this);
    overviewDock->hide();
    actionOverview = overviewDock->toggleViewAction();

    dashboardDock = new Dashboard(this);
    functionsDock = new FunctionsWidget(this);
    typesDock = new TypesWidget(this);
    searchDock = new SearchWidget(this);
    commentsDock = new CommentsWidget(this);
    stringsDock = new StringsWidget(this);

    QList<IaitoDockWidget *> debugDocks
        = {stackDock = new StackWidget(this),
           threadsDock = new ThreadsWidget(this),
           processesDock = new ProcessesWidget(this),
           backtraceDock = new BacktraceWidget(this),
           registersDock = new RegistersWidget(this),
           memoryMapDock = new MemoryMapWidget(this),
           breakpointDock = new BreakpointWidget(this),
           registerRefsDock = new RegisterRefsWidget(this)};

    forensicsDock = new ForensicsWidget(this);
    QList<IaitoDockWidget *> ioDocks
        = {filesDock = new FilesWidget(this),
           binariesDock = new BinariesWidget(this),
           filesystemDock = new FilesystemWidget(this),
           forensicsDock,
           mapsDock = new MapsWidget(this)};
    auto *openEvidence = new QAction(tr("Add Image to Forensics…"), this);
    ui->menuFile->insertAction(ui->actionManageAddressSpace, openEvidence);
    connect(openEvidence, &QAction::triggered, forensicsDock, [this]() {
        forensicsDock->show();
        forensicsDock->raise();
        forensicsDock->openImage();
    });
    connect(forensicsDock, &ForensicsWidget::sessionHexdumpRequested, this, [this]() {
        showMemoryWidget(MemoryWidgetType::Hexdump);
    });
#if QT_CONFIG(process) && !defined(Q_OS_IOS) && !defined(Q_OS_ANDROID)
    comparisonDock = new BinaryComparisonWidget(this);
    addWidget(comparisonDock);
    auto *compareBinaries = new QAction(tr("Compare Binary…"), this);
    auto *compareImages = new QAction(tr("Compare Disk Images…"), this);
    compareBinaries->setObjectName("compareBinaryAction");
    compareImages->setObjectName("compareDiskImagesAction");
    ui->menuFile->insertAction(ui->actionManageAddressSpace, compareBinaries);
    ui->menuFile->insertAction(ui->actionManageAddressSpace, compareImages);
    connect(compareBinaries, &QAction::triggered, comparisonDock, [this] {
        comparisonDock->openComparison(false);
    });
    connect(compareImages, &QAction::triggered, comparisonDock, [this] {
        comparisonDock->openComparison(true);
    });
#endif
    QList<IaitoDockWidget *> infoDocks = {
        classesDock = new ClassesWidget(this),
        entrypointDock = new EntrypointWidget(this),
        exportsDock = new ExportsWidget(this),
        headersDock = new HeadersWidget(this),
        importsDock = new ImportsWidget(this),
        interfacesDock = new InterfacesWidget(this),
        relocsDock = new RelocsWidget(this),
        resourcesDock = new ResourcesWidget(this),
        sdbDock = new SdbWidget(this),
        sectionsDock = new SectionsWidget(this),
        segmentsDock = new SegmentsWidget(this),
        stringsDock,
        symbolsDock = new SymbolsWidget(this),
        typesDock,
        commentsDock,
        nullptr,
        zignaturesDock = new ZignaturesWidget(this),
    };
    QList<IaitoDockWidget *> codeDocks = {
        xrefsDock = new XrefsWidget(this),
        refsDock = new RefsWidget(this),
    };
    codeInfoDock = new CodeInfoWidget(this);
    QList<IaitoDockWidget *> analysisDocks = {
        functionsDock,
        codeInfoDock,
        nullptr,
        vTablesDock = new VTablesWidget(this),
        switchTablesDock = new SwitchTablesWidget(this),
        nullptr,
        r2GraphDock = new R2GraphWidget(this),
        callGraphDock = new CallGraphWidget(this, false),
        globalCallGraphDock = new CallGraphWidget(this, true),
    };
    QList<IaitoDockWidget *> dataDocks = {
        flagsDock = new FlagsWidget(this),
#if R2_ABIVERSION >= 154
        // avgj and C type metadata require post-6.2.4 radare2.
        globalVariablesDock = new GlobalVariablesWidget(this),
#endif
        dataAnalysisDock = new DataAnalysisWidget(this),
        zoomDock = new ZoomWidget(this),
    };
    dataAnalysisDock->toggleViewAction()->setText(tr("Analysis"));
    connect(dataAnalysisDock, &QWidget::windowTitleChanged, this, [this]() {
        dataAnalysisDock->toggleViewAction()->setText(tr("Analysis"));
    });

    auto makeActionList = [this](QList<IaitoDockWidget *> docks) {
        QList<QAction *> result;
        for (auto dock : docks) {
            if (dock != nullptr) {
                result.push_back(dock->toggleViewAction());
            } else {
                auto separator = new QAction(this);
                separator->setSeparator(true);
                result.push_back(separator);
            }
        }
        return result;
    };

    searchDock->toggleViewAction()->setText(tr("Search"));
    ui->menuCode->addSeparator();
    ui->menuCode->addActions(makeActionList(codeDocks));
    ui->menuAnalysis->addActions(makeActionList(analysisDocks));
    ui->menuData->addActions(makeActionList(dataDocks));
    QList<IaitoDockWidget *> windowDocks2 = {
        consoleDock,
    };
    QList<IaitoDockWidget *> mainViewDocks = {
        dashboardDock,
        searchDock,
    };
    ui->menuView->insertSeparator(ui->menuZoom->menuAction());
    ui->menuView->insertActions(ui->menuZoom->menuAction(), makeActionList(windowDocks2));
    ui->menuView->insertActions(ui->menuZoom->menuAction(), makeActionList(mainViewDocks));
    ui->menuView->insertSeparator(ui->menuZoom->menuAction());
    ui->menuAddInfoWidgets->addActions(makeActionList(infoDocks));
    ui->menuAddIoWidgets->addActions(makeActionList(ioDocks));
    QAction *actionSourceFiles = new QAction(tr("Source Files"), this);
    connect(actionSourceFiles, &QAction::triggered, this, [this]() {
        filesystemDock->show();
        filesystemDock->raise();
        filesystemDock->showSourceFiles();
    });
    ui->menuCode->addAction(actionSourceFiles);
    ui->menuAddDebugWidgets->addActions(makeActionList(debugDocks));

    auto uniqueDocks = mainViewDocks + windowDocks2 + infoDocks + analysisDocks;
    uniqueDocks += codeDocks + ioDocks + debugDocks + dataDocks;
    uniqueDocks.append(overviewDock);
    for (auto dock : uniqueDocks) {
        if (dock) { // ignore nullptr used as separators
            addWidget(dock);
        }
    }
}

void MainWindow::applyTopLevelMenuIcons()
{
    const QColor fileColor(66, 133, 244);
    const QColor importColor(0, 150, 136);
    const QColor exportColor(245, 166, 35);
    const QColor runColor(67, 160, 71);
    const QColor editColor(216, 88, 64);
    const QColor viewColor(0, 150, 136);
    const QColor analysisColor(0, 137, 190);
    const QColor pluginColor(142, 36, 170);
    const QColor toolColor(191, 128, 32);
    const QColor windowColor(126, 87, 194);
    const QColor helpColor(56, 142, 60);

    // File: keep icons on the commands that change session/project state.
    setAppMenuIcon(this, ui->actionNew, AppMenuIcon::Open, fileColor);
    setAppMenuIcon(this, ui->actionMap, AppMenuIcon::Map, fileColor);
    setAppMenuIcon(this, ui->actionManageAddressSpace, AppMenuIcon::Manage, fileColor);
    setAppMenuIcon(this, ui->actionSave, AppMenuIcon::Save, fileColor);
    setAppMenuIcon(this, ui->actionSaveAs, AppMenuIcon::Save, fileColor);
    setAppMenuIcon(this, ui->menuImport, AppMenuIcon::Import, importColor);
    setAppMenuIcon(this, ui->menuExport, AppMenuIcon::Export, exportColor);
    setAppMenuIcon(this, ui->menuRun, AppMenuIcon::Run, runColor);
    setAppMenuIcon(this, ui->actionCommitChanges, AppMenuIcon::Commit, editColor);
    setAppMenuIcon(this, ui->actionSettings, AppMenuIcon::Settings, windowColor);
    setAppMenuIcon(this, ui->actionQuit, AppMenuIcon::Quit, editColor);

    setAppMenuIcon(this, ui->actionRun_Script, AppMenuIcon::Script, runColor);
    setAppMenuIcon(this, ui->actionRunR2jsScript, AppMenuIcon::Script, runColor);
    setAppMenuIcon(this, ui->actionScripts, AppMenuIcon::Script, runColor);

    // Edit: navigation already has toolbar icons, add write/edit semantics.
    setAppMenuIcon(this, ui->actionUndoWrite, AppMenuIcon::Undo, editColor);
    setAppMenuIcon(this, ui->actionRedoWrite, AppMenuIcon::Redo, editColor);
    setAppMenuIcon(this, ui->actionPatchInstruction, AppMenuIcon::Patch, editColor);
    setAppMenuIcon(this, ui->actionPatchString, AppMenuIcon::Patch, editColor);
    setAppMenuIcon(this, ui->actionPatchBytes, AppMenuIcon::Patch, editColor);
    setAppMenuIcon(this, ui->menuSetMode, AppMenuIcon::IOMode, editColor);

    // View: use the same content icons for panel tabs and their menu entries.
    setAppMenuIcon(this, ui->actionHighlight, AppMenuIcon::Highlight, viewColor);
    ShortcutMgr()->bindAction("global.highlightWord", ui->actionHighlight);
    setAppMenuIcon(this, ui->menuAddInfoWidgets, AppMenuIcon::Info, viewColor);
    setAppMenuIcon(this, ui->menuAddIoWidgets, AppMenuIcon::Storage, viewColor);
    setAppMenuIcon(this, ui->menuAnalysis, AppMenuIcon::Analysis, analysisColor);
    setAppMenuIcon(this, ui->menuData, AppMenuIcon::Storage, viewColor);
    setAppMenuIcon(this, ui->menuAddAnother, AppMenuIcon::Extra, viewColor);
    setAppMenuIcon(this, ui->menuZoom, AppMenuIcon::ZoomIn, viewColor);
    setAppMenuIcon(this, ui->actionZoomIn, AppMenuIcon::ZoomIn, viewColor);
    setAppMenuIcon(this, ui->actionZoomOut, AppMenuIcon::ZoomOut, viewColor);
    setAppMenuIcon(this, ui->actionZoomReset, AppMenuIcon::ZoomReset, viewColor);
    if (consoleDock) {
        setAppMenuIcon(this, consoleDock->toggleViewAction(), AppMenuIcon::Console, viewColor);
    }
    if (dashboardDock) {
        setAppMenuIcon(this, dashboardDock->toggleViewAction(), AppMenuIcon::Dashboard, viewColor);
    }
    if (searchDock) {
        setAppMenuIcon(this, searchDock->toggleViewAction(), AppMenuIcon::Search, viewColor);
    }

    // Code: analysis and cross-reference commands are the high-signal actions.
    setAppMenuIcon(this, ui->actionAnalyze, AppMenuIcon::Analysis, analysisColor);
    setAppMenuIcon(this, ui->actionAnalyzeFunction, AppMenuIcon::Function, analysisColor);
    setAppMenuIcon(this, ui->actionAutonameAll, AppMenuIcon::Autoname, analysisColor);
    setAppMenuIcon(this, ui->actionAnalysisSettings, AppMenuIcon::Settings, analysisColor);
    setAppMenuIcon(this, ui->menuPlugins, AppMenuIcon::Plugin, pluginColor);
    if (xrefsDock) {
        setAppMenuIcon(this, xrefsDock->toggleViewAction(), AppMenuIcon::Xrefs, analysisColor);
    }
    if (refsDock) {
        setAppMenuIcon(this, refsDock->toggleViewAction(), AppMenuIcon::Refs, analysisColor);
    }

    // Tools: the hand-launched utilities benefit from fast visual scanning.
    setAppMenuIcon(this, ui->actionStart_Web_Server, AppMenuIcon::Web, toolColor);
    setAppMenuIcon(this, ui->actionPackageManagerPrefs, AppMenuIcon::Package, pluginColor);

    // Window: layout/state actions only; dense panel lists stay quiet.
    setAppMenuIcon(this, ui->actionRefresh_contents, AppMenuIcon::Refresh, windowColor);
    setAppMenuIcon(this, ui->menuWindowLayout, AppMenuIcon::Layout, windowColor);
    setAppMenuIcon(this, ui->actionDefault, AppMenuIcon::Layout, windowColor);
    setAppMenuIcon(this, ui->actionSaveLayout, AppMenuIcon::Save, windowColor);
    setAppMenuIcon(this, ui->actionManageLayouts, AppMenuIcon::Manage, windowColor);
    setAppMenuIcon(this, ui->menuLayouts, AppMenuIcon::Layout, windowColor);
    setAppMenuIcon(this, ui->actionReset_settings, AppMenuIcon::Reset, editColor);

    setAppMenuIcon(this, ui->actionAddCustomCommand, AppMenuIcon::CustomCommand, viewColor);

    // Help: external destinations and app metadata.
    setAppMenuIcon(this, ui->actionIssue, AppMenuIcon::Issue, editColor);
    setAppMenuIcon(this, ui->actionWebsite, AppMenuIcon::Website, helpColor);
    setAppMenuIcon(this, ui->actionBook, AppMenuIcon::Book, helpColor);
    setAppMenuIcon(this, ui->actionFortune, AppMenuIcon::Fortune, exportColor);
    setAppMenuIcon(this, ui->actionCheckForUpdates, AppMenuIcon::Update, fileColor);
    setAppMenuIcon(this, ui->actionAbout, AppMenuIcon::About, helpColor);

    applyPanelIcons();
}

void MainWindow::applyPanelIcons()
{
    const QList<QPair<MemoryWidgetType, QString>> memoryActions = {
        {MemoryWidgetType::Disassembly, QStringLiteral("actionToolbarDisassembly")},
        {MemoryWidgetType::Graph, QStringLiteral("actionToolbarGraph")},
        {MemoryWidgetType::Hexdump, QStringLiteral("actionToolbarHexdump")},
        {MemoryWidgetType::Decompiler, QStringLiteral("actionViewDecompiler")},
    };
    for (const auto &entry : memoryActions) {
        auto *action = findChild<QAction *>(entry.second);
        action->setIcon(makeMemoryPanelIcon(this, entry.first));
        action->setIconVisibleInMenu(true);
    }
    const QList<QPair<QAction *, MemoryWidgetType>> extraActions = {
        {ui->actionExtraDecompiler, MemoryWidgetType::Decompiler},
        {ui->actionExtraDisassembly, MemoryWidgetType::Disassembly},
        {ui->actionExtraGraph, MemoryWidgetType::Graph},
        {ui->actionExtraHexdump, MemoryWidgetType::Hexdump},
    };
    for (const auto &entry : extraActions) {
        entry.first->setIcon(makeMemoryPanelIcon(this, entry.second));
        entry.first->setIconVisibleInMenu(true);
    }

    for (auto *dock : m_dockManager->docks()) {
        applyPanelIcon(dock);
    }
    m_dockManager->requestUpdateTabBars();
}

void MainWindow::fillTopLevelMenuIconGaps()
{
    QSet<QMenu *> visited;
    for (QAction *action : ui->menuBar->actions()) {
        fillMenuIconGaps(this, action ? action->menu() : nullptr, visited);
    }
}

void MainWindow::toggleOverview(bool visibility, GraphWidget *targetGraph)
{
    if (!overviewDock) {
        return;
    }
    if (visibility) {
        overviewDock->setTargetGraphWidget(targetGraph);
    }
}

void MainWindow::updateTasksIndicator()
{
    bool running = core->getAsyncTaskManager()->getTasksRunning();
    tasksProgressIndicator->setVisible(running);
    tasksProgressIndicator->setProgressIndicatorVisible(running);
}

void MainWindow::addExtraGraph()
{
    auto *extraDock = new GraphWidget(this);
    addExtraWidget(extraDock);
}

void MainWindow::addExtraHexdump()
{
    auto *extraDock = new HexdumpWidget(this);
    addExtraWidget(extraDock);
}

void MainWindow::addExtraDisassembly()
{
    auto *extraDock = new DisassemblyWidget(this);
    addExtraWidget(extraDock);
}

void MainWindow::addExtraDecompiler()
{
    auto *extraDock = new DecompilerWidget(this);
    addExtraWidget(extraDock);
}

void MainWindow::addExtraCustomCommand()
{
    auto *extraDock = new CustomCommandWidget(this);
    addExtraWidget(extraDock);
}

void MainWindow::rebuildAnalyzePluginsMenu()
{
    auto insertAction = [this](QAction *before, QAction *action) {
        if (before) {
            ui->menuPlugins->insertAction(before, action);
        } else {
            ui->menuPlugins->addAction(action);
        }
    };

    for (QAction *action : ui->menuPlugins->actions()) {
        if (action->property(analyzePluginDynamicActionProperty).toBool()) {
            delete action;
        }
    }

    QMap<QString, QString> pluginDescriptions;
    for (const auto &plugin : Core()->getRAnalPluginDescriptions()) {
        pluginDescriptions.insert(plugin.name, plugin.description);
    }

    QMap<QString, AnalyzePluginCommandEntry> entriesByName;
    for (const auto &pluginName : Core()->getAnalPluginNames()) {
        const QString pluginDescription = pluginDescriptions.value(pluginName);
        const QString help = Core()->cmdRaw(QStringLiteral("a:%1?").arg(pluginName));

        bool parsedAnyLine = false;
        const auto lines = help.split(QLatin1Char('\n'));
        for (const auto &line : lines) {
            AnalyzePluginCommandEntry parsedEntry;
            if (!parseAnalyzePluginLine(line, parsedEntry)) {
                continue;
            }
            if (parsedEntry.description.isEmpty()) {
                parsedEntry.description = pluginDescription;
            }
            mergeAnalyzePluginCommandEntry(entriesByName, std::move(parsedEntry));
            parsedAnyLine = true;
        }

        if (!parsedAnyLine) {
            mergeAnalyzePluginCommandEntry(
                entriesByName,
                {QStringLiteral("a:%1").arg(pluginName),
                 QString(),
                 pluginDescription.isEmpty() ? tr("analysis plugin command") : pluginDescription});
        }
    }

    QAction *insertBefore = nullptr;
    for (QAction *action : ui->menuPlugins->actions()) {
        if (!action->property(analyzePluginDynamicActionProperty).toBool()) {
            insertBefore = action;
            break;
        }
    }
    if (!entriesByName.isEmpty() && insertBefore) {
        insertBefore = ui->menuPlugins->insertSeparator(insertBefore);
        insertBefore->setProperty(analyzePluginDynamicActionProperty, true);
    }

    for (auto it = entriesByName.cbegin(); it != entriesByName.cend(); ++it) {
        const auto &entry = it.value();
        const QString actionText = entry.args.isEmpty()
                                       ? entry.name
                                       : QStringLiteral("%1 %2").arg(entry.name, entry.args);
        auto *action = new QAction(actionText, ui->menuPlugins);
        setAppMenuIcon(this, action, AppMenuIcon::Analysis, QColor(0, 137, 190));
        action->setToolTip(entry.description);
        action->setStatusTip(
            buildAnalyzePluginStatusText(entry.name, entry.args, entry.description));
        action->setProperty(analyzePluginDynamicActionProperty, true);
        connect(action, &QAction::triggered, this, [this, name = entry.name, args = entry.args]() {
            executeAnalyzePluginCommand(name, args);
        });
        insertAction(insertBefore, action);
    }

    if (entriesByName.isEmpty()) {
        auto *emptyAction = new QAction(tr("No analysis plugin commands"), ui->menuPlugins);
        emptyAction->setProperty(analyzePluginDynamicActionProperty, true);
        emptyAction->setEnabled(false);
        insertAction(insertBefore, emptyAction);
    }
    fillTopLevelMenuIconGaps();
}

QString MainWindow::promptForAnalyzePluginCommand(const QString &name, const QString &args)
{
    QStringList commandParts;
    commandParts.append(name);

    for (const auto &placeholder : extractAnalyzePluginPlaceholders(args)) {
        bool ok = false;
        const QString value = QInputDialog::getText(
                                  this,
                                  tr("Analysis Plugin"),
                                  tr("%1 %2:").arg(name, placeholder.label),
                                  QLineEdit::Normal,
                                  QString(),
                                  &ok)
                                  .trimmed();
        if (!ok) {
            return QString();
        }
        if (value.isEmpty() && !placeholder.optional) {
            return QString();
        }
        if (value.isEmpty()) {
            continue;
        }
        commandParts.append(value);
    }

    return commandParts.join(QStringLiteral(" "));
}

void MainWindow::executeAnalyzePluginCommand(const QString &name, const QString &args)
{
    if (name.isEmpty()) {
        return;
    }

    const QString command = args.isEmpty() ? name : promptForAnalyzePluginCommand(name, args);
    if (command.isEmpty()) {
        return;
    }

    auto *outputDock = new CustomCommandWidget(this);
    outputDock->setWindowTitle(tr("Analysis Plugin: %1").arg(command));
    addExtraWidget(outputDock);
    outputDock->executeCommand(command);
    refreshAll();
}

void MainWindow::addExtraWidget(IaitoDockWidget *extraDock)
{
    extraDock->setTransient(true);
    dockOnMainArea(extraDock);
    addWidget(extraDock);
    extraDock->show();
    extraDock->raise();
}

QMenu *MainWindow::getMenuByType(MenuType type)
{
    switch (type) {
    case MenuType::File:
        return ui->menuFile;
    case MenuType::Edit:
        return ui->menuEdit;
    case MenuType::Code:
        return ui->menuCode;
    case MenuType::View:
        return ui->menuView;
    case MenuType::Tools:
        return ui->menuTools;
    case MenuType::Windows:
        return ui->menuWindows;
    case MenuType::Debug:
        return ui->menuDebug;
    case MenuType::Help:
        return ui->menuHelp;
    case MenuType::Plugins:
        return ui->menuPlugins;
    default:
        return nullptr;
    }
}

void MainWindow::addPluginDockWidget(IaitoDockWidget *dockWidget)
{
    addWidget(dockWidget);
    ui->menuPlugins->addAction(dockWidget->toggleViewAction());
    addDockWidget(Qt::DockWidgetArea::TopDockWidgetArea, dockWidget);
    m_dockManager->addPluginDock(dockWidget);
}

void MainWindow::addMenuFileAction(QAction *action)
{
    ui->menuFile->addAction(action);
}

void MainWindow::openCurrentCore(InitialOptions &options, bool skipOptionsDialog)
{
    Q_UNUSED(skipOptionsDialog);
    RCore *core = iaitoPluginCore();
    if (core == nullptr) {
        return;
    }
    // filename taken from r_core
    options.filename = r_core_cmd_strf(core, "i~^file[1]");
    setFilename(options.filename);

    finalizeOpen();
    /* Show analysis options dialog */
    // displayInitialOptionsDialog(options, skipOptionsDialog);
}

void MainWindow::openNewFile(InitialOptions &options, bool skipOptionsDialog)
{
    if (initialLoad) {
        statusBar()->showMessage(tr("Stop the background task before opening another file."), 4000);
        return;
    }
    setFilename(options.filename);

    // Load Options offers the companion script without a separate prompt.
    if (skipOptionsDialog && options.script.isEmpty()) {
        QString script = QStringLiteral("%1.r2").arg(this->filename);
        if (r_file_exists(script.toStdString().data())) {
            QMessageBox mb;
            mb.setWindowTitle(tr("Script loading"));
            mb.setText(tr("Do you want to load the '%1' script?").arg(script));
            mb.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            if (mb.exec() == QMessageBox::Yes) {
                options.script = script;
            }
        }
    }

    /* Show analysis options dialog */
    displayInitialOptionsDialog(options, skipOptionsDialog);
}

void MainWindow::openNewFileFailed()
{
    displayNewFileDialog();
    QMessageBox mb(this);
    mb.setIcon(QMessageBox::Critical);
    mb.setStandardButtons(QMessageBox::Ok);
    mb.setWindowTitle(tr("Cannot open file!"));
    mb.setText(
        tr("Could not open the file! Make sure the file exists and that "
           "you have the correct permissions."));
    mb.exec();
}

/**
 * @brief displays the WelocmeDialog
 *
 * Upon first execution of Iaito, the WelcomeDialog would be showed to the user.
 * The Welcome dialog would be showed after a reset of Iaito's settings by
 * the user.
 */

void MainWindow::displayWelcomeDialog()
{
    WelcomeDialog w;
    w.exec();
}

void MainWindow::displayNewFileDialog()
{
    if (newFileDialog) {
        newFileDialog->show();
        newFileDialog->raise();
        newFileDialog->activateWindow();
        return;
    }
    NewFileDialog *n = new NewFileDialog(this);
    newFileDialog = n;
    n->setAttribute(Qt::WA_DeleteOnClose);
    n->show();
}

void MainWindow::closeNewFileDialog()
{
    if (newFileDialog) {
        newFileDialog->close();
    }
    newFileDialog = nullptr;
}

void MainWindow::displayInitialOptionsDialog(
    const InitialOptions &options, bool skipOptionsDialog, bool reuseCurrentFile)
{
    auto o = new InitialOptionsDialog(this);
    o->setAttribute(Qt::WA_DeleteOnClose);
    o->setReuseCurrentFile(reuseCurrentFile);
    o->loadOptions(options);

    if (skipOptionsDialog) {
        o->setupAndStartAnalysis();
    } else {
        o->show();
    }
}

bool MainWindow::openProject(const QString &project_name)
{
    if (initialLoad) {
        statusBar()->showMessage(tr("Stop the background task before opening a project."), 4000);
        return false;
    }
    if (!IaitoCore::isProjectNameValid(project_name)) {
        QMessageBox::critical(this, tr("Error"), tr("Invalid project name."));
        return false;
    }

    const QString filename = core->cmdRaw("Pi " + project_name).trimmed();
    if (!core->openProject(project_name)) {
        return false;
    }
    setFilename(filename);
    updateSaveProjectAction();
    finalizeOpen();
    return true;
}

void MainWindow::startBackgroundLoad(
    const QSharedPointer<InitialLoadTask> &task, std::function<void()> afterBin)
{
    if (initialLoad) {
        return;
    }
    initialLoad = task;
    ui->actionAnalyze->setEnabled(false);
    auto *stop = new QToolButton(this);
    stop->setObjectName("stopBackgroundLoad");
    stop->setText(tr("%1…  Stop").arg(task->getTitle()));
    statusBar()->addPermanentWidget(stop);
    connect(stop, &QToolButton::clicked, this, [this, stop]() {
        initialLoad->interrupt();
        stop->setText(tr("Stopping…"));
        stop->setEnabled(false);
    });
    connect(
        task.data(),
        &InitialLoadTask::functionsDiscovered,
        functionsDock,
        &FunctionsWidget::showAnalysisProgress,
        Qt::QueuedConnection);
    auto finish = [this, stop, afterBin]() {
        const auto finished = initialLoad;
        initialLoad.clear();
        stop->hide();
        stop->deleteLater();
        ui->actionAnalyze->setEnabled(true);
        if (closeAfterLoad) {
            closeAfterLoad = false;
            if (close()) {
                return;
            }
        }
        if (finished->isInterrupted()) {
            statusBar()->showMessage(tr("Background task stopped"), 5000);
        } else if (finished->failed()) {
            statusBar()->showMessage(tr("Could not load binary information"), 5000);
        } else if (afterBin) {
            afterBin();
            return;
        }
        core->updateSeek();
        refreshAll();
    };
    connect(task.data(), &AsyncTask::finished, this, finish);
    // Let the initial layout, seek and paint events settle before mutating RCore.
    QTimer::singleShot(0, this, [this, finish]() {
        if (initialLoad->isInterrupted()) {
            finish();
        } else {
            core->getAsyncTaskManager()->start(initialLoad);
        }
    });
}

void MainWindow::finalizeOpen(bool loadingBin)
{
    if (!loadingBin) {
        core->getOpcodes();
    }
    core->updateSeek();
    if (!loadingBin) {
        refreshAll();
    }
    // Add fortune message
    core->message("\n" + core->cmdRaw("fo"));

    // hide all docks before showing window to avoid false positive for
    // refreshDeferrer
    for (auto dockWidget : m_dockManager->docks()) {
        dockWidget->hide();
    }

    QSettings settings;
    auto geometry = mobileUI ? QByteArray() : settings.value("geometry").toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
        show();
    } else {
        showMaximized();
    }

    Config()->adjustColorThemeDarkness();
    setViewLayout(core->currentlyDebugging ? LAYOUT_DEBUG : LAYOUT_DEFAULT);

    // Raise the preferred left and memory views now and again after Qt's deferred layout
    // pass: restoreState() re-applies the saved active tabs on the next event loop turn,
    // so a synchronous raise alone gets overridden.
    functionsDock->raise();
    raiseDefaultMemoryWidget();
    QTimer::singleShot(0, this, [this]() {
        functionsDock->raise();
        raiseDefaultMemoryWidget();
    });
    consoleDock->hide();
    // Wire up status bar updates for all seekable views
    // Disassembly widgets
    for (auto disasm : findChildren<DisassemblyWidget *>()) {
        if (auto sk = disasm->getSeekable()) {
            connect(sk, &IaitoSeekable::seekableSeekChanged, this, [this](RVA addr) {
                updateStatusBar(addr);
            });
        }
    }
    // Graph widgets
    for (auto graphDock : findChildren<GraphWidget *>()) {
        // Seekable for graph
        if (auto sk = graphDock->getSeekable()) {
            connect(sk, &IaitoSeekable::seekableSeekChanged, this, [this](RVA addr) {
                updateStatusBar(addr);
            });
        }
        // Graph name changes (e.g., function)
        if (auto dg = qobject_cast<DisassemblerGraphView *>(graphDock->getGraphView())) {
            connect(dg, &DisassemblerGraphView::nameChanged, this, [this, dg](const QString &name) {
                updateStatusBar(dg->currentFcnAddr, name);
            });
        }
    }

    // Register the opened binary in the samples database (sha256 -> path) so it
    // can later be referenced via iaito://sha256/... Skip live debug sessions
    // and non-file URIs (malloc://, dbg://, ...). Hashing runs on a tracked
    // worker so the UI stays responsive and no thread outlives the process.
    if (!core->currentlyDebugging) {
        const QString openedPath = core->getFilePath();
        if (!openedPath.isEmpty() && !openedPath.contains(QStringLiteral("://"))) {
            const QFileInfo fi(openedPath);
            if (fi.exists() && fi.isFile()) {
                SamplesDB::registerFileAsync(fi.absoluteFilePath());
            }
        }
    }

    // Initial loading and analysis establish the session baseline. Only changes made after the
    // file is ready should require a project-save decision when closing.
    core->markProjectClean();

    // Signal that the UI is ready for background tasks to run safely.
    // Use a single-shot queued invocation so that uiReady is emitted after the
    // current initialization events are processed (avoids re-entrancy into
    // painting/layout while the window is still finalizing).
    QTimer::singleShot(0, this, [this]() {
        uiReadyFlag = true;
        updateMobileLayout();
        emit uiReady();
    });
}

bool MainWindow::saveProject(bool quit)
{
    QString projectName = core->getConfig("prj.name");
    if (projectName.isEmpty()) {
        return saveProjectAs(quit);
    }
    if (core->getConfigb("cfg.debug")) {
        QMessageBox::warning(this, tr("Error"), tr("You can't save a project while debugging"));
        return false;
    }
    return core->saveProject(projectName);
}

bool MainWindow::saveProjectAs(bool quit)
{
    if (core->getConfigb("cfg.debug")) {
        QMessageBox::warning(this, tr("Error"), tr("You can't save a project while debugging"));
        return false;
    }
    SaveProjectDialog dialog(quit, this);
    return SaveProjectDialog::Rejected != dialog.exec();
}

void MainWindow::refreshOmniBar(const QStringList &flags)
{
    omnibar->refresh(flags);
}

void MainWindow::setFilename(const QString &fn)
{
    // Add file name to window title
    this->filename = fn;
    this->setWindowTitle(APPNAME " – " + fn);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (initialLoad) {
        closeAfterLoad = true;
        initialLoad->interrupt();
        event->ignore();
        return;
    }
    RCore *kore = iaitoPluginCore();
    if (kore != nullptr) {
        // TODO: restore configs :)
        consoleDock->unredirectOutput();
        // qApp->quit();
        r_config_set_i(kore->config, "scr.color", 2);
        r_config_set_i(kore->config, "scr.html", 0);
        QMainWindow::closeEvent(event);
        return;
    }
    if (this->filename == "") {
        saveSettings();
        QMainWindow::closeEvent(event);
        return;
    }

    if (pendingCloseAction != PendingCloseAction::None) {
        if (core->currentlyDebugging) {
            event->ignore();
            return;
        }
        if (!completePendingClose()) {
            event->ignore();
            return;
        }
        QMainWindow::closeEvent(event);
        return;
    }

    const bool projectDirty = core->isProjectDirty();
    const bool cachedWrites = !ioModesController.allChangesComitted();
    const bool debugging = core->currentlyDebugging;
    const bool hasSavableChanges = projectDirty || cachedWrites;

    if (!hasSavableChanges && !debugging) {
        saveSettings();
        QMainWindow::closeEvent(event);
        return;
    }

    QStringList sessionState;
    if (projectDirty) {
        sessionState << tr("- Project changes have not been saved.");
    }
    if (cachedWrites) {
        sessionState << tr("- Cached writes have not been committed to the file.");
    }
    if (debugging) {
        sessionState << tr("- A debugging session is active and will be stopped.");
    }

    QMessageBox messageBox(this);
    messageBox.setIcon(QMessageBox::Question);
    messageBox.setWindowTitle(APPNAME);
    messageBox.setText(
        hasSavableChanges ? tr("Save session changes before closing?")
                          : tr("Stop debugging and close?"));
    messageBox.setInformativeText(
        tr("The current session contains:\n%1").arg(sessionState.join(QLatin1Char('\n'))));
    if (hasSavableChanges) {
        messageBox.setStandardButtons(
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        messageBox.setDefaultButton(QMessageBox::Save);
    } else {
        messageBox.setStandardButtons(QMessageBox::Close | QMessageBox::Cancel);
        messageBox.setDefaultButton(QMessageBox::Close);
    }

    const auto choice = static_cast<QMessageBox::StandardButton>(messageBox.exec());
    if (choice == QMessageBox::Cancel) {
        event->ignore();
        return;
    }

    if (choice == QMessageBox::Save && cachedWrites) {
        if (!ioModesController.commitChanges(this)) {
            event->ignore();
            return;
        }
    } else if (choice == QMessageBox::Discard && cachedWrites) {
        core->cmdRaw("wcr");
        emit core->refreshCodeViews();
    }

    pendingCloseAction = choice == QMessageBox::Save ? PendingCloseAction::Save
                                                     : PendingCloseAction::Discard;
    pendingProjectSave = choice == QMessageBox::Save && projectDirty;

    if (debugging) {
        core->stopDebug();
        event->ignore();
        resumePendingClose();
        return;
    }

    if (!completePendingClose()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

bool MainWindow::completePendingClose()
{
    const PendingCloseAction action = pendingCloseAction;
    const bool saveProjectChanges = pendingProjectSave;
    pendingCloseAction = PendingCloseAction::None;
    pendingProjectSave = false;

    if (action == PendingCloseAction::Save && saveProjectChanges && !saveProject()) {
        return false;
    }

    saveSettings();
    return true;
}

void MainWindow::resumePendingClose()
{
    if (pendingCloseAction == PendingCloseAction::None || core->currentlyDebugging
        || pendingCloseScheduled) {
        return;
    }

    pendingCloseScheduled = true;
    QTimer::singleShot(0, this, [this]() {
        pendingCloseScheduled = false;
        close();
    });
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    QMainWindow::paintEvent(event);
    /*
     * Dirty hack
     * Just to adjust the width of Functions Widget to fixed size.
     * After everything is drawn, restore the max width limit.
     */
    if (functionsDock && functionDockWidthToRestore) {
        functionsDock->setMaximumWidth(functionDockWidthToRestore);
        functionDockWidthToRestore = 0;
    }
}

void MainWindow::readSettings()
{
    QSettings settings;

    responsive = settings.value("responsive").toBool();
    tabsOnTop = settings.value("tabsOnTop", true).toBool();
    setTabLocation();
    bool dockGroupedDragging = settings.value("docksGroupedDragging", false).toBool();
    ui->actionGrouped_dock_dragging->setChecked(dockGroupedDragging);
    on_actionGrouped_dock_dragging_triggered(dockGroupedDragging);

    loadLayouts(settings);
    m_dockManager->applyDockPanelChrome();
}

void MainWindow::saveSettings()
{
    QSettings settings;

    settings.remove("panelLock");
    settings.setValue("tabsOnTop", tabsOnTop);
    settings.setValue("docksGroupedDragging", ui->actionGrouped_dock_dragging->isChecked());
    if (!mobileUI) {
        settings.setValue("geometry", saveGeometry());
    }

    layouts[Core()->currentlyDebugging ? LAYOUT_DEBUG : LAYOUT_DEFAULT] = getViewLayout();
    saveLayouts(settings);
}

void MainWindow::setTabLocation()
{
    if (tabsOnTop) {
        this->setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
        ui->actionTabs_on_Top->setChecked(true);
    } else {
        this->setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::South);
        ui->actionTabs_on_Top->setChecked(false);
    }
    m_dockManager->requestUpdateTabBars();
}

void MainWindow::refreshAll()
{
    core->triggerRefreshAll();
}

void MainWindow::lockDocks(bool lock)
{
    Q_UNUSED(lock);
    m_dockManager->applyDockPanelChrome();
}

void MainWindow::restoreDocks()
{
    if (mobileUI) {
        // One tabbed workspace avoids desktop side panels squeezing the active view off-screen.
        addDockWidget(Qt::RightDockWidgetArea, dashboardDock);
        for (auto *dock : m_dockManager->docks()) {
            if (dock != dashboardDock) {
                tabifyDockWidget(dashboardDock, dock);
            }
        }
        m_dockManager->applyDockPanelChrome();
        return;
    }
    // Initial structure
    // func | main area | refs/xrefs
    //      |___________| overview
    //      | console   |
    addDockWidget(Qt::LeftDockWidgetArea, functionsDock);
    splitDockWidget(functionsDock, dashboardDock, Qt::Horizontal);
    splitDockWidget(dashboardDock, stackDock, Qt::Horizontal);
    splitDockWidget(dashboardDock, consoleDock, Qt::Vertical);

    // right side: refs/xrefs tabs above the graph overview
    splitDockWidget(stackDock, overviewDock, Qt::Vertical);
    tabifyDockWidget(stackDock, refsDock);
    tabifyDockWidget(refsDock, xrefsDock);
    tabifyDockWidget(xrefsDock, codeInfoDock);

    // tabs next to functions on the left side
    tabifyDockWidget(functionsDock, symbolsDock);
    tabifyDockWidget(functionsDock, importsDock);
    tabifyDockWidget(functionsDock, exportsDock);
    if (globalVariablesDock) {
        tabifyDockWidget(functionsDock, globalVariablesDock);
        globalVariablesDock->hide();
    }

    // main area
    tabifyDockWidget(dashboardDock, entrypointDock);
    tabifyDockWidget(dashboardDock, flagsDock);
    tabifyDockWidget(dashboardDock, stringsDock);
    tabifyDockWidget(dashboardDock, relocsDock);
    tabifyDockWidget(dashboardDock, typesDock);
    tabifyDockWidget(dashboardDock, searchDock);
    tabifyDockWidget(dashboardDock, headersDock);
    tabifyDockWidget(dashboardDock, zignaturesDock);
    tabifyDockWidget(dashboardDock, classesDock);
    tabifyDockWidget(dashboardDock, resourcesDock);
    tabifyDockWidget(dashboardDock, vTablesDock);
    tabifyDockWidget(functionsDock, switchTablesDock);
    switchTablesDock->hide();
    tabifyDockWidget(dashboardDock, sdbDock);
    tabifyDockWidget(dashboardDock, memoryMapDock);
    tabifyDockWidget(dashboardDock, breakpointDock);
    tabifyDockWidget(dashboardDock, registerRefsDock);
    tabifyDockWidget(dashboardDock, r2GraphDock);
    tabifyDockWidget(dashboardDock, callGraphDock);
    tabifyDockWidget(dashboardDock, globalCallGraphDock);
    tabifyDockWidget(dashboardDock, mapsDock);
    tabifyDockWidget(dashboardDock, filesDock);
    tabifyDockWidget(dashboardDock, binariesDock);
    mapsDock->hide();
    filesDock->hide();
    binariesDock->hide();
    tabifyDockWidget(dashboardDock, zoomDock);
    tabifyDockWidget(dashboardDock, dataAnalysisDock);
    dataAnalysisDock->hide();
    tabifyDockWidget(dashboardDock, forensicsDock);
    forensicsDock->hide();
#if QT_CONFIG(process)
    if (comparisonDock) {
        tabifyDockWidget(dashboardDock, comparisonDock);
        comparisonDock->hide();
    }
#endif
    for (const auto &it : m_dockManager->docks()) {
        // Check whether or not current widgets is graph, hexdump or disasm
        if (isExtraMemoryWidget(it)) {
            tabifyDockWidget(dashboardDock, it);
        }
    }

    // Console | Sections/segments/comments
    splitDockWidget(consoleDock, sectionsDock, Qt::Horizontal);
    tabifyDockWidget(sectionsDock, segmentsDock);
    tabifyDockWidget(sectionsDock, commentsDock);

    // Add Stack, Registers, Threads and Backtrace vertically stacked
    splitDockWidget(stackDock, registersDock, Qt::Vertical);
    tabifyDockWidget(stackDock, backtraceDock);
    tabifyDockWidget(backtraceDock, threadsDock);
    tabifyDockWidget(threadsDock, processesDock);

    for (auto dock : m_dockManager->pluginDockWidgets()) {
        tabifyDockWidget(dashboardDock, dock);
    }
    m_dockManager->applyDockPanelChrome();
}

bool MainWindow::isDebugWidget(QDockWidget *dock) const
{
    return dock == stackDock || dock == registersDock || dock == backtraceDock
           || dock == threadsDock || dock == memoryMapDock || dock == breakpointDock
           || dock == processesDock || dock == registerRefsDock;
}

bool MainWindow::isExtraMemoryWidget(QDockWidget *dock) const
{
    return qobject_cast<GraphWidget *>(dock) || qobject_cast<HexdumpWidget *>(dock)
           || qobject_cast<DisassemblyWidget *>(dock) || qobject_cast<DecompilerWidget *>(dock);
}

void MainWindow::applyDefaultSideDockWidths(QDockWidget *mainDock)
{
    if (!mainDock) {
        return;
    }
    const int sideWidth = defaultSideDockWidth;
    const int centerWidth = qMax(sideWidth, width() - 2 * sideWidth);
    resizeDocks(
        {functionsDock, mainDock, refsDock}, {sideWidth, centerWidth, sideWidth}, Qt::Horizontal);
}

void MainWindow::clearDefaultSideDockWidths() {}

MemoryWidgetType MainWindow::getMemoryWidgetTypeToRestore()
{
    if (lastSyncMemoryWidget) {
        return lastSyncMemoryWidget->getType();
    }
    return MemoryWidgetType::Disassembly;
}

QString MainWindow::getUniqueObjectName(const QString &widgetType) const
{
    return m_dockManager->getUniqueObjectName(widgetType);
}

void MainWindow::showMemoryWidget()
{
    if (lastSyncMemoryWidget) {
        if (lastSyncMemoryWidget->tryRaiseMemoryWidget()) {
            return;
        }
    }
    showMemoryWidget(MemoryWidgetType::Disassembly);
}

void MainWindow::focusAiPrompt(RVA address)
{
    if (r2aiDock) {
        r2aiDock->focusPrompt(address);
    }
}

void MainWindow::showMemoryWidget(MemoryWidgetType type)
{
    for (auto &dock : m_dockManager->docks()) {
        if (auto memoryWidget = qobject_cast<MemoryDockWidget *>(dock)) {
            if (memoryWidget->getType() == type && memoryWidget->getSeekable()->isSynchronized()) {
                // Explicit view requests should also open an empty graph.
                memoryWidget->raiseMemoryWidget();
                return;
            }
        }
    }
    auto memoryDockWidget = addNewMemoryWidget(type, Core()->getOffset());
    memoryDockWidget->raiseMemoryWidget();
}

void MainWindow::showDataAnalysis(RVA start, RVA end)
{
    dataAnalysisDock->showRange(start, end);
}

void MainWindow::gotoOffset(const QString &offset)
{
    ut64 address;
    if (!core->tryMath(offset, address)) {
        return;
    }
    if (auto memoryWidget = getLastMemoryWidget()) {
        memoryWidget->getSeekable()->seek(address);
        memoryWidget->raiseMemoryWidget();
        return;
    }
    Core()->seekAndShow(address);
}

bool MainWindow::seekFromMobileSidebar(const QWidget *source, RVA address)
{
    if (!mobileUI || !mobileSidebarDock || !mobileSidebarDock->isAncestorOf(source)
        || address == RVA_INVALID) {
        return false;
    }
    if (auto *memoryWidget = getLastMemoryWidget()) {
        auto *seekable = memoryWidget->getSeekable();
        if (seekable->getOffset() != address) {
            seekable->seek(address);
        }
        memoryWidget->raiseMemoryWidget();
    } else {
        Core()->seekAndShow(address);
    }
    return true;
}

QMenu *MainWindow::createShowInMenu(QWidget *parent, RVA address, AddressTypeHint addressType)
{
    QMenu *menu = new QMenu(parent);
    // Memory dock widgets
    for (auto &dock : m_dockManager->docks()) {
        if (auto memoryWidget = qobject_cast<MemoryDockWidget *>(dock)) {
            if (memoryWidget->getType() == MemoryWidgetType::Graph
                || memoryWidget->getType() == MemoryWidgetType::Decompiler) {
                if (addressType == AddressTypeHint::Data) {
                    continue;
                }
            }
            QAction *action
                = new QAction(memoryWidget->windowIcon(), memoryWidget->windowTitle(), menu);
            action->setIconVisibleInMenu(true);
            connect(action, &QAction::triggered, this, [memoryWidget, address]() {
                memoryWidget->getSeekable()->seek(address);
                memoryWidget->raiseMemoryWidget();
            });
            menu->addAction(action);
        }
    }
    menu->addSeparator();
    // Rest of the AddressableDockWidgets that weren't added already
    for (auto &dock : m_dockManager->docks()) {
        if (auto memoryWidget = qobject_cast<AddressableDockWidget *>(dock)) {
            if (qobject_cast<MemoryDockWidget *>(dock)) {
                continue;
            }
            QAction *action
                = new QAction(memoryWidget->windowIcon(), memoryWidget->windowTitle(), menu);
            action->setIconVisibleInMenu(true);
            connect(action, &QAction::triggered, this, [memoryWidget, address]() {
                if (auto *analysis = qobject_cast<DataAnalysisWidget *>(memoryWidget)) {
                    if (Core()->hasAddressRangeSelection()
                        && Core()->getAddressRangeSelectionStart() <= address
                        && address <= Core()->getAddressRangeSelectionEnd()) {
                        analysis->showRange(
                            Core()->getAddressRangeSelectionStart(),
                            Core()->getAddressRangeSelectionEnd());
                        return;
                    }
                }
                memoryWidget->getSeekable()->seek(address);
                memoryWidget->raiseMemoryWidget();
            });
            menu->addAction(action);
        }
    }
    menu->addSeparator();
    auto createAddNewWidgetAction = [this, menu, address](QString label, MemoryWidgetType type) {
        QAction *action = new QAction(makeMemoryPanelIcon(this, type), label, menu);
        action->setIconVisibleInMenu(true);
        connect(action, &QAction::triggered, this, [this, address, type]() {
            addNewMemoryWidget(type, address, false);
        });
        menu->addAction(action);
    };
    createAddNewWidgetAction(tr("New disassembly"), MemoryWidgetType::Disassembly);
    if (addressType != AddressTypeHint::Data) {
        createAddNewWidgetAction(tr("New graph"), MemoryWidgetType::Graph);
    }
    createAddNewWidgetAction(tr("New hexdump"), MemoryWidgetType::Hexdump);
    createAddNewWidgetAction(tr("New Decompiler"), MemoryWidgetType::Decompiler);
    return menu;
}

void MainWindow::setCurrentMemoryWidget(MemoryDockWidget *memoryWidget)
{
    if (memoryWidget->getSeekable()->isSynchronized()) {
        lastSyncMemoryWidget = memoryWidget;
    }
    lastMemoryWidget = memoryWidget;
}

MemoryDockWidget *MainWindow::getLastMemoryWidget()
{
    return lastMemoryWidget;
}

void MainWindow::raiseDefaultMemoryWidget()
{
    // Pick the main-area memory view to show after loading a file, preferring
    // disassembly, then hexdump, graph and decompiler in that order.
    MemoryDockWidget *disasm = nullptr, *hexdump = nullptr, *graph = nullptr, *decompiler = nullptr;
    for (auto dockWidget : m_dockManager->docks()) {
        if (dockWidget->isHidden() || dockWidget->isFloating()) {
            continue;
        }
        if (!disasm && qobject_cast<DisassemblyWidget *>(dockWidget)) {
            disasm = qobject_cast<MemoryDockWidget *>(dockWidget);
        } else if (!hexdump && qobject_cast<HexdumpWidget *>(dockWidget)) {
            hexdump = qobject_cast<MemoryDockWidget *>(dockWidget);
        } else if (!graph && qobject_cast<GraphWidget *>(dockWidget)) {
            graph = qobject_cast<MemoryDockWidget *>(dockWidget);
        } else if (!decompiler && qobject_cast<DecompilerWidget *>(dockWidget)) {
            decompiler = qobject_cast<MemoryDockWidget *>(dockWidget);
        }
    }
    MemoryDockWidget *target = disasm ? disasm : hexdump ? hexdump : graph ? graph : decompiler;
    if (!target) {
        setFocus();
        return;
    }
    target->raiseMemoryWidget();
    target->setFocus(Qt::FocusReason::TabFocusReason);
    setCurrentMemoryWidget(target);
}

MemoryDockWidget *MainWindow::addNewMemoryWidget(
    MemoryWidgetType type, RVA address, bool synchronized)
{
    MemoryDockWidget *memoryWidget = nullptr;
    switch (type) {
    case MemoryWidgetType::Graph:
        memoryWidget = new GraphWidget(this);
        break;
    case MemoryWidgetType::Hexdump:
        memoryWidget = new HexdumpWidget(this);
        break;
    case MemoryWidgetType::Disassembly:
        memoryWidget = new DisassemblyWidget(this);
        break;
    case MemoryWidgetType::Decompiler:
        memoryWidget = new DecompilerWidget(this);
        break;
    }
    auto seekable = memoryWidget->getSeekable();
    seekable->setSynchronization(synchronized);
    seekable->seek(address);
    addExtraWidget(memoryWidget);
    return memoryWidget;
}

void MainWindow::initBackForwardMenu()
{
    auto prepareButtonMenu = [this](QAction *action) -> QMenu * {
        QToolButton *button = qobject_cast<QToolButton *>(ui->mainToolBar->widgetForAction(action));
        if (!button) {
            return nullptr;
        }
        QMenu *menu = new QMenu(button);
        button->setMenu(menu);
        button->setPopupMode(QToolButton::DelayedPopup);
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(
            button, &QWidget::customContextMenuRequested, button, [menu, button](const QPoint &pos) {
                menu->exec(button->mapToGlobal(pos));
            });

        QFontMetrics metrics(fontMetrics());
        // Roughly 10-16 lines depending on padding size, no need to calculate
        // more precisely
        menu->setMaximumHeight(metrics.lineSpacing() * 20);

        menu->setToolTipsVisible(true);
        return menu;
    };

    if (auto menu = prepareButtonMenu(ui->actionBackward)) {
        menu->setObjectName("historyMenu");
        connect(menu, &QMenu::aboutToShow, menu, [this, menu]() { updateHistoryMenu(menu, false); });
    }
    if (auto menu = prepareButtonMenu(ui->actionForward)) {
        menu->setObjectName("forwardHistoryMenu");
        connect(menu, &QMenu::aboutToShow, menu, [this, menu]() { updateHistoryMenu(menu, true); });
    }
}

void MainWindow::updateHistoryMenu(QMenu *menu, bool redo)
{
    QPointer<IaitoSeekable> seekable = navigationSeekable();
    if (seekable && !seekable->isSynchronized()) {
        menu->clear();
        int steps = 0;
        for (RVA address : seekable->localHistory(redo)) {
            const QString label = steps == 0
                                      ? tr("Current position (%1)").arg(RAddressString(address))
                                      : RAddressString(address);
            QAction *action = menu->addAction(label);
            action->setEnabled(steps != 0);
            connect(action, &QAction::triggered, menu, [seekable, steps, redo]() {
                if (!seekable) {
                    return;
                }
                for (int i = 0; i < steps; ++i) {
                    if (redo) {
                        seekable->seekNext();
                    } else {
                        seekable->seekPrev();
                    }
                }
            });
            ++steps;
        }
        return;
    }
    // Not too long so that whole screen doesn't get covered,
    // not too short so that reasonable length c++ names can be seen most of the
    // time
    const int MAX_NAME_LENGTH = 64;

    bool history = true;
    QList<QAction *> actions;
    for (auto item : Core()->cmdj("sj").array()) {
        QJsonObject obj = item.toObject();
        QString name = obj["name"].toString();
        RVA offset = obj["offset"].toVariant().toULongLong();
        bool current = obj["current"].toBool(false);
        if (current) {
            history = false;
        }
        if (history != redo || current) { // Include current in both directions
            QString addressString = RAddressString(offset);

            QString toolTip = QStringLiteral("%1 %2")
                                  .arg(addressString, name); // show non truncated name in tooltip

            name.truncate(MAX_NAME_LENGTH); // TODO:#1904 use common name
                                            // shortening function
            QString label = QStringLiteral("%1 (%2)").arg(name, addressString);
            if (current) {
                label = QStringLiteral("current position (%1)").arg(addressString);
            }
            QAction *action = new QAction(label, menu);
            action->setToolTip(toolTip);
            actions.push_back(action);
            if (current) {
                QFont font;
                font.setBold(true);
                action->setFont(font);
                action->setEnabled(false);
            }
        }
    }
    if (!redo) {
        std::reverse(actions.begin(), actions.end());
    }
    menu->clear();
    menu->addActions(actions);
    int steps = 0;
    for (QAction *item : menu->actions()) {
        if (redo) {
            connect(item, &QAction::triggered, item, [steps]() {
                for (int i = 0; i < steps; i++) {
                    Core()->seekNext();
                }
            });
        } else {
            connect(item, &QAction::triggered, item, [steps]() {
                for (int i = 0; i < steps; i++) {
                    Core()->seekPrev();
                }
            });
        }
        ++steps;
    }
}

void MainWindow::updateLayoutsMenu()
{
    ui->menuLayouts->clear();
    for (auto it = layouts.begin(), end = layouts.end(); it != end; ++it) {
        QString name = it.key();
        if (isBuiltinLayoutName(name)) {
            continue;
        }
        auto action = new QAction(it.key(), ui->menuLayouts);
        connect(action, &QAction::triggered, this, [this, name]() { setViewLayout(name); });
        ui->menuLayouts->addAction(action);
    }
    fillTopLevelMenuIconGaps();
}

void MainWindow::saveNamedLayout()
{
    bool ok = false;
    QString name;
    QStringList names = layouts.keys();
    names.removeAll(LAYOUT_DEBUG);
    names.removeAll(LAYOUT_DEFAULT);
    while (name.isEmpty() || isBuiltinLayoutName(name)) {
        if (ok) {
            QMessageBox::warning(
                this, tr("Save layout error"), tr("'%1' is not a valid name.").arg(name));
        }
        name = QInputDialog::getItem(this, tr("Save layout"), tr("Enter name"), names, -1, true, &ok);
        if (!ok) {
            return;
        }
    }
    layouts[name] = getViewLayout();
    updateLayoutsMenu();
    saveSettings();
}

void MainWindow::manageLayouts()
{
    LayoutManager layoutManger(layouts, this);
    layoutManger.exec();
    updateLayoutsMenu();
}

void MainWindow::addWidget(IaitoDockWidget *widget)
{
    applyPanelIcon(widget);
    m_dockManager->addWidget(widget);
}

void MainWindow::applyPanelIcon(IaitoDockWidget *dock)
{
    QIcon icon;
    if (auto *memory = qobject_cast<MemoryDockWidget *>(dock)) {
        icon = makeMemoryPanelIcon(this, memory->getType());
    } else if (qobject_cast<ImportsWidget *>(dock)) {
        icon = makeFramedPanelIcon(this, PanelIconContent::ImportArrow);
    } else if (qobject_cast<ExportsWidget *>(dock)) {
        icon = makeFramedPanelIcon(this, PanelIconContent::ExportArrow);
    } else if (qobject_cast<FunctionsWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Function);
    } else if (qobject_cast<ConsoleWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Console);
    } else if (qobject_cast<Dashboard *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Dashboard);
    } else if (qobject_cast<SearchWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Search);
    } else if (qobject_cast<XrefsWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Xrefs);
    } else if (qobject_cast<RefsWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Refs);
    } else if (qobject_cast<CustomCommandWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::CustomCommand);
    } else if (qobject_cast<SymbolsWidget *>(dock) || qobject_cast<CodeInfoWidget *>(dock)) {
        icon = makeAppPanelIcon(this, AppMenuIcon::Info);
    } else if (dock->testAttribute(Qt::WA_SetWindowIcon)) {
        icon = dock->windowIcon();
    } else {
        icon = makeFramedPanelIcon(this, PanelIconContent::List);
    }
    dock->setWindowIcon(icon);
    dock->toggleViewAction()->setIcon(icon);
    dock->toggleViewAction()->setIconVisibleInMenu(true);
}

QStringList MainWindow::getPanelNames() const
{
    return m_dockManager->getPanelNames();
}

bool MainWindow::focusPanelByName(const QString &name)
{
    return m_dockManager->focusPanelByName(name);
}

void MainWindow::addMemoryDockWidget(MemoryDockWidget *widget)
{
    connect(widget, &QDockWidget::visibilityChanged, this, [this, widget](bool visibility) {
        if (visibility) {
            setCurrentMemoryWidget(widget);
        }
    });
}

void MainWindow::removeWidget(IaitoDockWidget *widget)
{
    if (lastSyncMemoryWidget == widget) {
        lastSyncMemoryWidget = nullptr;
    }
    if (lastMemoryWidget == widget) {
        lastMemoryWidget = nullptr;
    }
    m_dockManager->removeWidget(widget);
}

void MainWindow::showZenDocks()
{
    if (mobileUI) {
        for (auto *dock : m_dockManager->docks()) {
            dock->setVisible(
                dock == functionsDock || qobject_cast<DisassemblyWidget *>(dock)
                || qobject_cast<HexdumpWidget *>(dock));
        }
        raiseDefaultMemoryWidget();
        return;
    }
    const QList<QDockWidget *> zenDocks
        = {functionsDock, symbolsDock, importsDock, exportsDock, refsDock, xrefsDock, overviewDock};
    QDockWidget *widgetToFocus = nullptr;
    for (auto w : m_dockManager->docks()) {
        if (zenDocks.contains(w) || isExtraMemoryWidget(w)) {
            w->show();
        }
        if (qobject_cast<DisassemblyWidget *>(w)) {
            widgetToFocus = w;
        }
    }
    functionsDock->raise();
    refsDock->raise();
    applyDefaultSideDockWidths(widgetToFocus);
    if (widgetToFocus) {
        widgetToFocus->raise();
    }
}

void MainWindow::showDebugDocks()
{
    if (mobileUI) {
        showZenDocks();
        registersDock->show();
        stackDock->show();
        raiseDefaultMemoryWidget();
        return;
    }
    const QList<QDockWidget *> debugDocks
        = {functionsDock,
           stringsDock,
           searchDock,
           stackDock,
           registersDock,
           backtraceDock,
           threadsDock,
           memoryMapDock,
           breakpointDock};
    functionDockWidthToRestore = functionsDock->maximumWidth();
    functionsDock->setMaximumWidth(200);
    auto registerWidth = qhelpers::forceWidth(registersDock, std::min(500, this->width() / 4));
    auto registerHeight = qhelpers::forceHeight(registersDock, std::max(100, height() / 2));
    QDockWidget *widgetToFocus = nullptr;
    for (auto w : m_dockManager->docks()) {
        if (debugDocks.contains(w) || isExtraMemoryWidget(w)) {
            w->show();
        }
        if (qobject_cast<DisassemblyWidget *>(w)) {
            widgetToFocus = w;
        }
    }
    registerHeight.restoreHeight(registersDock);
    registerWidth.restoreWidth(registersDock);
    if (widgetToFocus) {
        widgetToFocus->raise();
    }
}

void MainWindow::ensureMainAreaNotEmpty()
{
    if (!uiReadyFlag) {
        return;
    }
    for (auto *dock : m_dockManager->docks()) {
        if (dock && dock->isVisible() && !dock->isFloating()
            && !(mobileSidebarVisible && dock == mobileSidebarDock)) {
            return;
        }
    }
    // Nothing is docked and visible: recover so the window can never be blank.
    // Prefer re-showing a main (memory) view, then the dashboard, else create a
    // disassembly.
    IaitoDockWidget *recover = nullptr;
    for (auto *dock : m_dockManager->docks()) {
        if (qobject_cast<MemoryDockWidget *>(dock)) {
            recover = dock;
            break;
        }
    }
    if (!recover) {
        recover = dashboardDock;
    }
    if (recover) {
        recover->setFloating(false);
        dockOnMainArea(recover);
        recover->show();
        recover->raise();
    } else {
        showMemoryWidget(MemoryWidgetType::Disassembly);
    }
}

void MainWindow::dockOnMainArea(QDockWidget *widget)
{
    QDockWidget *best = nullptr;
    float bestScore = 1;
    // choose best existing area for placing the new widget
    for (auto dock : m_dockManager->docks()) {
        if (dock->isHidden() || dock == widget || dock->isFloating()
            ||                              // tabifying onto floating dock using code
                                            // doesn't work well
            dock->parentWidget() != this) { // floating group isn't considered floating
            continue;
        }
        float newScore = 0;
        if (isExtraMemoryWidget(dock)) {
            newScore += 10000000; // prefer existing disssasembly and graph widgets
        }
        newScore += dock->width() * dock->height(); // the bigger the better

        if (newScore > bestScore) {
            bestScore = newScore;
            best = dock;
        }
    }
    if (best) {
        tabifyDockWidget(best, widget);
    } else {
        addDockWidget(Qt::TopDockWidgetArea, widget, Qt::Orientation::Horizontal);
    }
    m_dockManager->requestUpdateTabBars();
}

void MainWindow::updateSaveProjectAction()
{
    ui->actionSave->setEnabled(!core->cmdRaw("P.").trimmed().isEmpty());
}

void MainWindow::updateWriteUndoRedoActions()
{
    const bool cacheEnabled = core->isIOCacheEnabled();
    bool hasUndo = false;
    const QByteArray fingerprint = currentWriteCacheFingerprint(&hasUndo);
    if (!writeRedoStack.isEmpty() && (!cacheEnabled || fingerprint != writeRedoCacheFingerprint)) {
        writeRedoStack.clear();
        writeRedoCacheFingerprint.clear();
    }
    ui->actionUndoWrite->setEnabled(cacheEnabled && hasUndo);
    ui->actionRedoWrite->setEnabled(cacheEnabled && !writeRedoStack.isEmpty());
}

QByteArray MainWindow::currentWriteCacheFingerprint(bool *hasUndo)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    RCoreLocked locked = core->core();
    RIO *io = locked->io;
    quintptr descriptor = reinterpret_cast<quintptr>(io->desc);
    addHashValue(hash, descriptor);
    addHashValue(hash, io->cache.mode);
    int layerCount = r_list_length(io->cache.layers);
    addHashValue(hash, layerCount);

    RIOCacheLayer *activeLayer = static_cast<RIOCacheLayer *>(r_list_last(io->cache.layers));
    if (hasUndo) {
        *hasUndo = activeLayer && RVecRIOCacheItemPtr_length(activeLayer->vec) > 0;
    }
    RListIter *layerIterator;
    void *layerData;
    r_list_foreach(io->cache.layers, layerIterator, layerData)
    {
        RIOCacheLayer *layer = static_cast<RIOCacheLayer *>(layerData);
        size_t itemCount = RVecRIOCacheItemPtr_length(layer->vec);
        addHashValue(hash, itemCount);
        RIOCacheItem **itemIterator;
        R_VEC_FOREACH(layer->vec, itemIterator)
        {
            RIOCacheItem *item = *itemIterator;
            quint64 address = r_itv_begin(item->itv);
            quint64 size = r_itv_size(item->itv);
            addHashValue(hash, address);
            addHashValue(hash, size);
            addHashValue(hash, item->written);
            addHashData(hash, item->data, static_cast<int>(size));
            addHashData(hash, item->odata, static_cast<int>(size));
        }
    }
    return hash.result();
}

void MainWindow::undoWriteCache()
{
    updateWriteUndoRedoActions();
    if (!ui->actionUndoWrite->isEnabled()) {
        return;
    }

    WriteRedoEntry entry;
    bool undone = false;
    {
        RCoreLocked locked = core->core();
        RIOCacheLayer *layer = static_cast<RIOCacheLayer *>(r_list_last(locked->io->cache.layers));
        if (layer && R_VEC_START_ITER(layer->vec) != R_VEC_END_ITER(layer->vec)) {
            RIOCacheItem *item = *(R_VEC_END_ITER(layer->vec) - 1);
            const int size = static_cast<int>(r_itv_size(item->itv));
            entry.address = r_itv_begin(item->itv);
            entry.data = QByteArray(reinterpret_cast<const char *>(item->data), size);
            undone = r_io_cache_undo(locked->io);
            if (undone) {
                r_core_block_read(locked);
            }
        }
    }
    if (!undone) {
        return;
    }

    writeRedoStack.append(entry);
    writeRedoCacheFingerprint = currentWriteCacheFingerprint();
    emit core->refreshCodeViews();
    updateWriteUndoRedoActions();
}

void MainWindow::redoWriteCache()
{
    updateWriteUndoRedoActions();
    if (!ui->actionRedoWrite->isEnabled()) {
        return;
    }

    const WriteRedoEntry &entry = writeRedoStack.constLast();
    bool redone = false;
    {
        RCoreLocked locked = core->core();
        redone = r_io_write_at(
            locked->io,
            entry.address,
            reinterpret_cast<const ut8 *>(entry.data.constData()),
            entry.data.size());
        if (redone) {
            r_core_block_read(locked);
        }
    }
    if (!redone) {
        QMessageBox::warning(this, tr("Redo Write"), tr("The cached write could not be restored."));
        return;
    }

    writeRedoStack.removeLast();
    writeRedoCacheFingerprint = currentWriteCacheFingerprint();
    emit core->refreshCodeViews();
    updateWriteUndoRedoActions();
}

void MainWindow::enableDebugWidgetsMenu(bool enable)
{
    for (QAction *action : ui->menuAddDebugWidgets->actions()) {
        // The breakpoints menu should be available outside of debug
        if (!action->text().contains("Breakpoints")) {
            action->setEnabled(enable);
        }
    }
}

IaitoLayout MainWindow::getViewLayout()
{
    IaitoLayout layout;
    layout.geometry = saveGeometry();
    layout.state = m_dockManager->saveState();

    for (auto dock : m_dockManager->docks()) {
        QVariantMap properties;
        if (auto iaitoDock = qobject_cast<IaitoDockWidget *>(dock)) {
            properties = iaitoDock->serializeViewProprties();
        }
        layout.viewProperties.insert(dock->objectName(), std::move(properties));
    }
    return layout;
}

void MainWindow::setViewLayout(const QString &name)
{
    const auto layout = layouts.value(name);
    m_dockManager->restoreMaximizedPanel();
    bool isDefault = layout.state.isEmpty() || layout.geometry.isEmpty();
    bool isDebug = Core()->currentlyDebugging;
    bool wasAnimated = isAnimated();

    setAnimated(false);
    clearDefaultSideDockWidths();

    // make a copy to avoid iterating over container from which items are being
    // removed
    auto widgetsToClose = m_dockManager->docks();

    for (auto dock : widgetsToClose) {
        dock->hide();
        dock->setFloating(false); // tabifyDockWidget doesn't work if dock is floating
        removeDockWidget(dock);
        dock->close();
    }

    QStringList docksToCreate;
    if (isDefault) {
        docksToCreate = QStringList{
            DisassemblyWidget::getWidgetType(),
            GraphWidget::getWidgetType(),
            HexdumpWidget::getWidgetType(),
            DecompilerWidget::getWidgetType()};
    } else {
        docksToCreate = layout.viewProperties.keys();
    }

    for (const auto &it : docksToCreate) {
        if (std::none_of(
                m_dockManager->docks().constBegin(),
                m_dockManager->docks().constEnd(),
                [&it](QDockWidget *w) { return w->objectName() == it; })) {
            auto className = it.split(';').at(0);
            if (m_dockManager->constructorMap().contains(className)) {
                auto widget = m_dockManager->constructorMap()[className](this);
                widget->setObjectName(it);
                widget->setTransient(true);
                addWidget(widget);
            }
        }
    }

    restoreDocks();

    QList<QDockWidget *> newDocks;

    for (auto dock : m_dockManager->docks()) {
        auto properties = layout.viewProperties.find(dock->objectName());
        if (properties != layout.viewProperties.end()) {
            dock->deserializeViewProperties(*properties);
        } else {
            dock->deserializeViewProperties({}); // call with empty properties to reset the widget
            newDocks.push_back(dock);
        }
        dock->ignoreVisibilityStatus(true);
    }

    if (!isDefault) {
        restoreState(layout.state);

        for (auto dock : newDocks) {
            dock->hide(); // hide to prevent dockOnMainArea putting them on each
                          // other
        }
        for (auto dock : newDocks) {
            if (dock == dataAnalysisDock || dock == forensicsDock) {
                continue;
            }
#if QT_CONFIG(process)
            if (dock == comparisonDock) {
                continue;
            }
#endif
            dockOnMainArea(dock);
            // Show any new docks by default.
            // Showing new builtin docks helps discovering features added in
            // latest release. Installing a new plugin hints that usre will
            // likely want to use it.
            dock->show();
        }
        // A saved layout can hide the Functions tab in the default desktop sidebar.
        if (name == LAYOUT_DEFAULT && !mobileUI && !functionsDock->isFloating()
            && dockWidgetArea(functionsDock) == Qt::LeftDockWidgetArea) {
            functionsDock->show();
        }
    } else {
        if (isDebug) {
            showDebugDocks();
        } else {
            showZenDocks();
        }
    }

    if (name == LAYOUT_DEFAULT || name == LAYOUT_DEBUG) {
        forensicsDock->hide();
#if QT_CONFIG(process)
        if (comparisonDock) {
            comparisonDock->hide();
        }
#endif
    }
    for (auto dock : m_dockManager->docks()) {
        dock->ignoreVisibilityStatus(false);
    }
    if (overviewDock && !overviewDock->getTargetGraphWidget()) {
        for (auto dock : m_dockManager->docks()) {
            auto graphDock = qobject_cast<GraphWidget *>(dock);
            if (graphDock && !graphDock->isHidden() && graphDock->getSeekable()->isSynchronized()) {
                overviewDock->setTargetGraphWidget(graphDock);
                break;
            }
        }
    }
    updateVisualNavbarLocation(configuration->getVisualNavbarLocation());
    lastSyncMemoryWidget = nullptr;
    lastMemoryWidget = nullptr;
    m_dockManager->applyDockPanelChrome();
    setAnimated(wasAnimated);
    restoreMobileControls();
}

void MainWindow::updateVisualNavbarLocation(Configuration::VisualNavbarLocation location)
{
    if (!visualNavbar) {
        return;
    }
    if (mobileUI) {
        // Keep the navigation overview away from the persistent touch controls.
        location = Configuration::VisualNavbarLocation::Bottom;
    }

    bool isSuperTop = (location == Configuration::VisualNavbarLocation::SuperTop);
    bool isSuperBottom = (location == Configuration::VisualNavbarLocation::SuperBottom);
    auto area = toolBarAreaFromLocation(location);

    QTimer::singleShot(0, this, [this, area, isSuperTop, isSuperBottom]() {
        if (!visualNavbar) {
            return;
        }

        const bool visible = !visualNavbar->isHidden();
        removeToolBarBreak(visualNavbar);
        removeToolBar(visualNavbar);
        setContentsMargins(0, 0, 0, 0);

        if (isSuperTop) {
            insertToolBar(ui->mainToolBar, visualNavbar);
            insertToolBarBreak(ui->mainToolBar);
        } else if (!isSuperBottom && area == Qt::TopToolBarArea) {
            addToolBarBreak(area);
            addToolBar(area, visualNavbar);
        } else if (!isSuperBottom) {
            addToolBar(area, visualNavbar);
        }

        visualNavbar->setVisible(visible);
        if (isSuperBottom) {
            repositionSuperBottomNavbar();
        }
        visualNavbar->updateGeometry();
        visualNavbar->updateGraphicsScene();
    });
}

void MainWindow::loadLayouts(QSettings &settings)
{
    this->layouts.clear();
    int size = settings.beginReadArray(mobileUI ? "mobileLayouts" : "layouts");
    for (int i = 0; i < size; i++) {
        IaitoLayout layout;
        settings.setArrayIndex(i);
        QString name = settings.value("name", "layout").toString();
        layout.geometry = settings.value("geometry").toByteArray();
        layout.state = settings.value("state").toByteArray();

        auto docks = settings.value("docks").toMap();
        for (auto it = docks.begin(), end = docks.end(); it != end; it++) {
            layout.viewProperties.insert(it.key(), it.value().toMap());
        }

        layouts.insert(name, std::move(layout));
    }
    settings.endArray();
    updateLayoutsMenu();
}

void MainWindow::saveLayouts(QSettings &settings)
{
    settings.beginWriteArray(mobileUI ? "mobileLayouts" : "layouts", layouts.size());
    int arrayIndex = 0;
    for (auto it = layouts.begin(), end = layouts.end(); it != end; ++it, ++arrayIndex) {
        settings.setArrayIndex(arrayIndex);
        settings.setValue("name", it.key());
        auto &layout = it.value();
        settings.setValue("state", layout.state);
        settings.setValue("geometry", layout.geometry);
        QVariantMap properties;
        for (auto it = layout.viewProperties.begin(), end = layout.viewProperties.end(); it != end;
             ++it) {
            properties.insert(it.key(), it.value());
        }
        settings.setValue("docks", properties);
    }
    settings.endArray();
}

void MainWindow::on_actionDefault_triggered()
{
    // Ensure toolbars come back — otherwise a layout reset would leave a
    // toolbar the user hid via its context menu still hidden.
    ui->mainToolBar->show();
    if (visualNavbar) {
        visualNavbar->show();
    }
    if (core->currentlyDebugging) {
        layouts[LAYOUT_DEBUG] = {};
        setViewLayout(LAYOUT_DEBUG);
    } else {
        layouts[LAYOUT_DEFAULT] = {};
        setViewLayout(LAYOUT_DEFAULT);
    }
}

/**
 * @brief MainWindow::on_actionNew_triggered
 * Open a new Iaito session.
 */
void MainWindow::on_actionNew_triggered()
{
    if (mobileUI) {
        displayNewFileDialog();
        return;
    }
    // Create a new Iaito process
    static_cast<IaitoApplication *>(qApp)->launchNewInstance();
}

void MainWindow::on_actionManageAddressSpace_triggered()
{
    if (auto *dialog = findChild<AddressSpaceManagerDialog *>()) {
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
        return;
    }

    auto *dialog = new AddressSpaceManagerDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::on_actionSave_triggered()
{
    saveProject();
}

void MainWindow::on_actionSaveAs_triggered()
{
    saveProjectAs();
}

void MainWindow::on_actionRun_Script_triggered()
{
    runScriptFromDialog(tr("Select radare2 script"), tr("Radare scripts (*.r2);;All files (*)"));
}

void MainWindow::on_actionRunR2jsScript_triggered()
{
    runScriptFromDialog(tr("Select r2js script"), tr("r2js scripts (*.r2.js);;All files (*)"));
}

void MainWindow::on_actionScripts_triggered()
{
    if (auto *dialog = findChild<ScriptManagerDialog *>()) {
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
        return;
    }

    auto *dialog = new ScriptManagerDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::runScriptFromDialog(const QString &caption, const QString &filter)
{
    const QString fileName = QFileDialog::getOpenFileName(
        this, caption, Config()->getRecentFolder(), filter, nullptr, QFILEDIALOG_FLAGS);
    if (fileName.isEmpty()) {
        return;
    }

    Config()->setRecentFolder(QFileInfo(fileName).absolutePath());
    runScriptFile(fileName);
}

void MainWindow::runScriptFile(const QString &fileName)
{
    if (fileName.isEmpty()) {
        return;
    }

    addRecentScript(fileName);

    RunScriptTask *runScriptTask = new RunScriptTask();
    runScriptTask->setFileName(QDir::toNativeSeparators(fileName));

    AsyncTask::Ptr runScriptTaskPtr(runScriptTask);

    AsyncTaskDialog *taskDialog = new AsyncTaskDialog(runScriptTaskPtr, this);
    taskDialog->setInterruptOnClose(true);
    taskDialog->setAttribute(Qt::WA_DeleteOnClose);
    taskDialog->show();

    Core()->getAsyncTaskManager()->start(runScriptTaskPtr);
}

void MainWindow::addRecentScript(const QString &fileName)
{
    QStringList files = QSettings().value(recentScriptsSettingsKey).toStringList();
    files.removeAll(fileName);
    files.prepend(fileName);
    while (files.size() > maxRecentScripts) {
        files.removeLast();
    }
    QSettings().setValue(recentScriptsSettingsKey, files);
}

void MainWindow::rebuildRecentScriptsMenu()
{
    for (QAction *action : ui->menuRun->actions()) {
        if (action->property(recentScriptDynamicActionProperty).toBool()) {
            ui->menuRun->removeAction(action);
            action->deleteLater();
        }
    }

    const QStringList files = QSettings().value(recentScriptsSettingsKey).toStringList();
    for (const QString &fileName : files) {
        QFileInfo fileInfo(fileName);
        QAction *action = new QAction(fileInfo.fileName(), ui->menuRun);
        setAppMenuIcon(this, action, AppMenuIcon::Script, QColor(67, 160, 71));
        action->setToolTip(QDir::toNativeSeparators(fileName));
        action->setStatusTip(QDir::toNativeSeparators(fileName));
        action->setProperty(recentScriptDynamicActionProperty, true);
        action->setEnabled(fileInfo.exists());
        connect(action, &QAction::triggered, this, [this, fileName]() { runScriptFile(fileName); });
        ui->menuRun->insertAction(ui->actionScripts, action);
    }
    fillTopLevelMenuIconGaps();
}

/**
 * @brief MainWindow::on_actionOpen_triggered
 * Open a file as in "load (add) a file in current session".
 */
void MainWindow::on_actionMap_triggered()
{
    MapFileDialog dialog(this);
    dialog.exec();
}

void MainWindow::toggleResponsive(bool maybe)
{
    this->responsive = maybe;
    // Save options in settings
    QSettings settings;
    settings.setValue("responsive", this->responsive);
}

void MainWindow::on_actionTabs_on_Top_triggered()
{
    this->on_actionTabs_triggered();
}

void MainWindow::on_actionReset_settings_triggered()
{
    QMessageBox::StandardButton ret = (QMessageBox::StandardButton) QMessageBox::question(
        this,
        APPNAME,
        tr("Do you really want to clear all settings?"),
        QMessageBox::Ok | QMessageBox::Cancel);
    if (ret == QMessageBox::Ok) {
        Config()->resetAll();
        readSettings();
        setViewLayout(Core()->currentlyDebugging ? LAYOUT_DEBUG : LAYOUT_DEFAULT);
    }
}

void MainWindow::on_actionQuit_triggered()
{
    close();
}

void MainWindow::on_actionBackward_triggered()
{
    if (auto *seekable = navigationSeekable()) {
        seekable->seekPrev();
    } else {
        core->seekPrev();
    }
}

void MainWindow::on_actionForward_triggered()
{
    if (auto *seekable = navigationSeekable()) {
        seekable->seekNext();
    } else {
        core->seekNext();
    }
}

IaitoSeekable *MainWindow::navigationSeekable(QWidget *origin) const
{
    for (QWidget *widget = origin ? origin : QApplication::focusWidget(); widget;
         widget = widget->parentWidget()) {
        if (auto *dock = qobject_cast<AddressableDockWidget *>(widget)) {
            return dock->getSeekable();
        }
    }
    return navigationDock && navigationDock->isVisible() ? navigationDock->getSeekable() : nullptr;
}

void MainWindow::on_actionDisasAdd_comment_triggered()
{
    CommentsDialog c(this);
    c.exec();
}

void MainWindow::on_actionHighlight_triggered()
{
    bool ok;
    QString current = Core()->getConfig("scr.highlight");
    QString text = QInputDialog::getText(
        this,
        tr("Highlight"),
        tr("Text to highlight (leave empty to clear):"),
        QLineEdit::Normal,
        current,
        &ok);
    if (ok) {
        Core()->setConfig("scr.highlight", text);
        refreshAll();
    }
}

void MainWindow::on_actionRefresh_contents_triggered()
{
    refreshAll();
}

void MainWindow::on_actionSettings_triggered()
{
    if (!findChild<SettingsDialog *>()) {
        auto dialog = new SettingsDialog(this);
        dialog->show();
    }
}

void MainWindow::on_actionAnalysisSettings_triggered()
{
    auto *dialog = findChild<SettingsDialog *>();
    if (!dialog) {
        dialog = new SettingsDialog(this);
    }
    dialog->showSection(SettingsDialog::Section::Analysis);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::on_actionStart_Web_Server_triggered(bool checked)
{
    if (checked) {
        // Start the webserver using r2's background server mode
        QString port = Core()->getConfig("http.port");
        QString bind = Core()->getConfig("http.bind");

        // Probe the port first: r2's `=h&` spawns a background task that
        // retries on bind failures, so we can't rely on its return value and
        // a port-in-use condition would spam errors indefinitely.
        {
            QTcpServer probe;
            QHostAddress addr = (bind == QLatin1String("public")) ? QHostAddress::Any
                                                                  : QHostAddress(bind);
            if (addr.isNull()) {
                addr = QHostAddress::LocalHost;
            }
            if (!probe.listen(addr, port.toUShort())) {
                ui->actionStart_Web_Server->setChecked(false);
                QMessageBox::warning(
                    this,
                    tr("Web Server"),
                    tr("Cannot bind web server to %1:%2\n%3").arg(bind, port, probe.errorString()));
                return;
            }
            probe.close();
        }

        QString result = Core()->cmd("=h&");
        if (result.contains("error") || result.contains("Cannot")) {
            webserverRunning = false;
            ui->actionStart_Web_Server->setChecked(false);
            QMessageBox::warning(
                this,
                tr("Web Server"),
                tr("Failed to start web server on %1:%2\n%3").arg(bind, port, result.trimmed()));
            return;
        }
        webserverRunning = true;
        ui->actionStart_Web_Server->setText(tr("Stop web server"));
        if (webserverButton) {
            webserverButton->setToolTip(
                tr("Web server running on %1:%2 (click to open browser)").arg(bind, port));
            webserverButton->show();
        }
        statusBar()->showMessage(tr("Web server started on %1:%2").arg(bind, port), 5000);
    } else {
        // Stop the webserver: send a dummy request to unblock accept(),
        // then tell r2 to tear down the listener.
        QString port = Core()->getConfig("http.port");
        QString bind = Core()->getConfig("http.bind");
        auto *kick = new QNetworkAccessManager(this);
        QNetworkRequest req(QUrl(QStringLiteral("http://%1:%2/").arg(bind, port)));
        auto *reply = kick->get(req);
        connect(reply, &QNetworkReply::finished, kick, &QObject::deleteLater);

        Core()->cmd("=h-");
        webserverRunning = false;
        ui->actionStart_Web_Server->setText(tr("Start web server"));
        if (webserverButton) {
            webserverButton->setToolTip(tr("Open web server in browser"));
            webserverButton->hide();
        }
    }
}

void MainWindow::on_actionTabs_triggered()
{
    tabsOnTop = !tabsOnTop;
    setTabLocation();
}

void MainWindow::on_actionAbout_triggered()
{
    AboutDialog *a = new AboutDialog(this);
    a->setAttribute(Qt::WA_DeleteOnClose);
    a->open();
}

void MainWindow::on_actionIssue_triggered()
{
    openIssue();
}

void MainWindow::on_actionR2pm_triggered()
{
#if QT_CONFIG(process)
    PackageManagerDialog dlg(this);
    dlg.exec();
#endif
}
// Launch via Settings menu
void MainWindow::on_actionPackageManagerPrefs_triggered()
{
#if QT_CONFIG(process)
    PackageManagerDialog dlg(this);
    dlg.exec();
#endif
}

void MainWindow::websiteClicked()
{
    QDesktopServices::openUrl(QUrl("https://www.radare.org"));
}

void MainWindow::fortuneClicked()
{
    FortuneDialog dialog;
    dialog.setWindowTitle("Fortune Message");
    dialog.resize(300, 150);
    dialog.exec();
}

void MainWindow::bookClicked()
{
    QDesktopServices::openUrl(QUrl("https://book.rada.re"));
}

void MainWindow::checkForUpdatesClicked()
{
    QDesktopServices::openUrl(QUrl("https://github.com/radareorg/iaito/releases"));
}

void MainWindow::on_actionRefresh_Panels_triggered()
{
    this->refreshAll();
}

/**
 * @brief Show analysis options for the currently opened file and re-run the selected analysis.
 */
void MainWindow::on_actionAnalyze_triggered()
{
    if (initialLoad) {
        return;
    }
    InitialOptions options;
    options.filename = getFilename();
    options.arch = core->getConfig("asm.arch");
    options.cpu = core->getConfig("asm.cpu");
    options.bits = core->getConfig("asm.bits").toInt();
    options.os = core->getConfig("asm.os");
    options.analVars = core->getConfigb("anal.vars");
    options.endian = core->getConfigb("cfg.bigendian") ? InitialOptions::Endianness::Big
                                                       : InitialOptions::Endianness::Little;
    options.writeEnabled = ioModesController.getIOMode() == IOModesController::Mode::WRITE;
    options.loadBinCache = core->getConfigb("bin.cache");
    options.demangle = core->getConfigb("bin.demangle");

    displayInitialOptionsDialog(options, false, true);
}

void MainWindow::on_actionAnalyzeFunction_triggered()
{
    core->cmdRaw("af");
    refreshAll();
}

void MainWindow::on_actionAutonameAll_triggered()
{
    core->cmdRaw("aan");
    refreshAll();
}

void MainWindow::on_actionSwitchJumpTable_triggered()
{
    SwitchJumpTableDialog dialog(this);
    dialog.exec();
}

void MainWindow::on_actionPatchInstruction_triggered()
{
    if (!ioModesController.prepareForWriting()) {
        return;
    }

    const RVA off = core->getOffset();
    EditInstructionDialog dialog(EDIT_TEXT, this);
    dialog.setWindowTitle(tr("Patch Instruction at %1").arg(RAddressString(off)));

    const QString oldInstructionOpcode = core->getInstructionOpcode(off);
    dialog.setInstruction(oldInstructionOpcode);

    if (dialog.exec()) {
        const QString newInstructionOpcode = dialog.getInstruction();
        if (newInstructionOpcode != oldInstructionOpcode) {
            core->editInstruction(off, newInstructionOpcode);
        }
    }
}

void MainWindow::on_actionPatchString_triggered()
{
    if (!ioModesController.prepareForWriting()) {
        return;
    }

    const RVA off = core->getOffset();
    QString oldString = core->getString(off);
    while (oldString.endsWith(QLatin1Char('\n')) || oldString.endsWith(QLatin1Char('\r'))) {
        oldString.chop(1);
    }

    bool ok = false;
    const QString newString = QInputDialog::getText(
        this,
        tr("Patch String at %1").arg(RAddressString(off)),
        tr("String:"),
        QLineEdit::Normal,
        oldString,
        &ok);
    if (ok && !newString.isEmpty() && newString != oldString) {
        core->editBytes(off, QString::fromLatin1(newString.toUtf8().toHex()));
    }
}

void MainWindow::on_actionPatchBytes_triggered()
{
    if (!ioModesController.prepareForWriting()) {
        return;
    }

    const RVA off = core->getOffset();
    EditInstructionDialog dialog(EDIT_BYTES, this);
    dialog.setWindowTitle(tr("Patch Bytes at %1").arg(RAddressString(off)));

    const QString oldBytes = core->getInstructionBytes(off);
    dialog.setInstruction(oldBytes);

    if (dialog.exec()) {
        const QString bytes = dialog.getInstruction();
        if (bytes != oldBytes) {
            core->editBytes(off, bytes);
        }
    }
}

void MainWindow::on_actionImportPDB_triggered()
{
    QFileDialog dialog(this);
    dialog.setWindowTitle(tr("Select PDB file"));
    dialog.setNameFilters({tr("PDB file (*.pdb)"), tr("All files (*)")});

    if (!dialog.exec()) {
        return;
    }

    const QString &pdbFile = QDir::toNativeSeparators(dialog.selectedFiles().first());

    if (!pdbFile.isEmpty()) {
        core->loadPDB(pdbFile);
        core->message(tr("%1 loaded.").arg(pdbFile));
        this->refreshAll();
    }
}

void MainWindow::on_actionImportSymbols_triggered()
{
    QFileDialog dialog(this);
    dialog.setWindowTitle(tr("Select binary object file"));
    dialog.setNameFilter(tr("All files (*)"));

    if (!dialog.exec()) {
        return;
    }

    const QString objectFile = dialog.selectedFiles().first();

    if (!objectFile.isEmpty()) {
        core->cmdRaw(QStringLiteral("obf %1").arg(r2QuotedFileArg(objectFile)));
        core->message(tr("%1 imported.").arg(QDir::toNativeSeparators(objectFile)));
        refreshAll();
    }
}

void MainWindow::on_actionImportDWARF_triggered()
{
    QFileDialog dialog(this);
    dialog.setWindowTitle(tr("Select DWARF information file"));
    dialog.setNameFilter(tr("All files (*)"));

    if (!dialog.exec()) {
        return;
    }

    const QString objectFile = dialog.selectedFiles().first();
    if (!objectFile.isEmpty()) {
        core->cmdRaw(QStringLiteral("obf %1").arg(r2QuotedFileArg(objectFile)));
        core->message(tr("%1 imported.").arg(QDir::toNativeSeparators(objectFile)));
        refreshAll();
    }
}

void MainWindow::on_actionImportFLIRT_triggered()
{
    QFileDialog dialog(this);
    dialog.setWindowTitle(tr("Select FLIRT signature file"));
    dialog.setNameFilters({tr("FLIRT signature files (*.sig)"), tr("All files (*)")});

    if (!dialog.exec()) {
        return;
    }

    const QString signatureFile = dialog.selectedFiles().first();
    if (!signatureFile.isEmpty()) {
        core->cmdRaw(QStringLiteral("zfs %1").arg(r2QuotedFileArg(signatureFile)));
        core->message(tr("%1 imported.").arg(QDir::toNativeSeparators(signatureFile)));
        refreshAll();
    }
}

void MainWindow::on_actionApplyBinaryPatch_triggered()
{
#if QT_CONFIG(process)
    const QString tool = Iaito::findRadareTool(QStringLiteral("rapatch2"));
    if (tool.isEmpty()) {
        QMessageBox::warning(
            this,
            tr("Apply Binary Patch"),
            tr("rapatch2 was not found. Install the radare2 command-line tools."));
        return;
    }
    const QString patch = QFileDialog::getOpenFileName(
        this,
        tr("Select Binary Patch"),
        Config()->getRecentFolder(),
        tr("Binary patches (*.patch *.r2 *.r2patch);;All files (*)"),
        nullptr,
        QFILEDIALOG_FLAGS);
    if (patch.isEmpty()) {
        return;
    }
    const QFileInfo current(Iaito::fileNameForIO(getFilename(), QStringLiteral("file://")));
    const QString source = QFileDialog::getOpenFileName(
        this,
        tr("Select Source Binary"),
        current.isFile() ? current.absoluteFilePath() : Config()->getRecentFolder(),
        QString(),
        nullptr,
        QFILEDIALOG_FLAGS);
    if (source.isEmpty()) {
        return;
    }
    const QString target = QFileDialog::getSaveFileName(
        this,
        tr("Save Patched Copy"),
        source + QStringLiteral(".patched"),
        QString(),
        nullptr,
        QFILEDIALOG_FLAGS);
    if (target.isEmpty()) {
        return;
    }
    const QFileInfo output(target);
    if (output == QFileInfo(source) || output == QFileInfo(patch)) {
        QMessageBox::warning(
            this,
            tr("Apply Binary Patch"),
            tr("Choose a different output path from the source and patch files."));
        return;
    }
    Config()->setRecentFolder(output.absolutePath());
    const auto task = QSharedPointer<BinaryPatchTask>::create(tool, patch, source, target);
    auto *progress = new AsyncTaskDialog(task, this);
    progress->setInterruptOnClose(true);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    connect(task.data(), &AsyncTask::finished, this, [this, job = task.toWeakRef(), target] {
        const auto completed = job.toStrongRef();
        if (!completed || completed->wasCancelled()) {
            return;
        }
        if (completed->errorString().isEmpty()) {
            statusBar()->showMessage(tr("Patched copy saved to %1").arg(target), 7000);
        } else {
            QMessageBox::warning(this, tr("Apply Binary Patch"), completed->errorString());
        }
    });
    progress->show();
    Core()->getAsyncTaskManager()->start(task);
#endif
}

void MainWindow::on_actionImportProjectArchive_triggered()
{
    QFileDialog dialog(this, tr("Import project archive"));
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilters({tr("Project archives (*.zrp *.zip)"), tr("All files (*)")});

    if (!dialog.exec()) {
        return;
    }

    const QString archiveFile = dialog.selectedFiles().first();
    if (!archiveFile.isEmpty()) {
        core->cmdRaw(QStringLiteral("Pzi %1").arg(r2QuotedFileArg(archiveFile)));
        core->message(tr("%1 imported.").arg(QDir::toNativeSeparators(archiveFile)));
    }
}

void MainWindow::on_actionExport_as_code_triggered()
{
    QStringList filters;
    QMap<QString, QString> cmdMap;

    filters << tr("C uin8_t array (*.c)");
    cmdMap[filters.last()] = "pc";
    filters << tr("C uin16_t array (*.c)");
    cmdMap[filters.last()] = "pch";
    filters << tr("C uin32_t array (*.c)");
    cmdMap[filters.last()] = "pcw";
    filters << tr("C uin64_t array (*.c)");
    cmdMap[filters.last()] = "pcd";
    filters << tr("C string (*.c)");
    cmdMap[filters.last()] = "pcs";
    filters << tr("Shell-script that reconstructs the bin (*.sh)");
    cmdMap[filters.last()] = "pcS";
    filters << tr("JSON array (*.json)");
    cmdMap[filters.last()] = "pcj";
    filters << tr("JavaScript array (*.js)");
    cmdMap[filters.last()] = "pcJ";
    filters << tr("Python array (*.py)");
    cmdMap[filters.last()] = "pcp";
    filters << tr("Print 'wx' r2 commands (*.r2)");
    cmdMap[filters.last()] = "pc*";
    filters << tr("GAS .byte blob (*.asm, *.s)");
    cmdMap[filters.last()] = "pca";
    filters << tr(".bytes with instructions in comments (*.txt)");
    cmdMap[filters.last()] = "pcA";
    filters << tr("Disassembly of the current Section (*.asm)");
    cmdMap[filters.last()] = "pD $SS@e:asm.lines=0@$$@e:emu.str=true@e:scr.color=0";

    QFileDialog dialog(this, tr("Export as code"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilters(filters);
    dialog.selectFile("dump");
    dialog.setDefaultSuffix("c");
    if (!dialog.exec())
        return;

    QFile file(dialog.selectedFiles()[0]);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "Can't open file";
        return;
    }
    bool pamode = true;
    QTextStream fileOut(&file);
    QString &cmd = cmdMap[dialog.selectedNameFilter()];
    if (cmd.contains("@")) {
        pamode = false;
    }
    if (pamode) {
        TempConfig tempConfig; // TODO Use RConfigHold
        tempConfig.set("io.va", false);
        QString &cmd = cmdMap[dialog.selectedNameFilter()];
        // Use cmd because cmdRaw would not handle such input
        fileOut << Core()->cmd(cmd + " $s @ 0");
    } else {
        // Use cmd because cmdRaw would not handle such input
        fileOut << Core()->cmd(cmd);
    }
}

void MainWindow::on_actionDump_triggered()
{
    DumpDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString filePath = dialog.getFilePath();
    RVA address = dialog.getAddress();
    ut64 length = dialog.getLength();
    bool useVa = dialog.useVirtualAddressing();

    TempConfig tempConfig;
    tempConfig.set("io.va", useVa);
    Core()->cmdRawAt(QStringLiteral("wtf %1 %2").arg(filePath).arg(length), address);
    Core()->message(tr("Dumped %1 bytes from %2 to %3")
                        .arg(length)
                        .arg(RAddressString(address))
                        .arg(QDir::toNativeSeparators(filePath)));
}

void MainWindow::on_actionExportClassdump_triggered()
{
    QStringList filters;
    QMap<QString, QString> languageByFilter;
    for (const QString &language : Core()->classdumpLanguages()) {
        const QString extension = classdumpFileExtension(language);
        const QString filter = tr("%1 class dump (*.%2)").arg(language, extension);
        filters << filter;
        languageByFilter[filter] = language;
    }
    filters << tr("All files (*)");

    QFileDialog dialog(this, tr("Export class dump"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilters(filters);
    dialog.selectFile(QStringLiteral("classdump.%1")
                          .arg(classdumpFileExtension(languageByFilter.value(filters.first()))));
    dialog.setDefaultSuffix(classdumpFileExtension(languageByFilter.value(filters.first())));

    if (!dialog.exec()) {
        return;
    }

    const QString selectedFilter = dialog.selectedNameFilter();
    const QString language
        = languageByFilter.value(selectedFilter, languageByFilter.value(filters.first()));
    QFile file(dialog.selectedFiles().first());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Error"), tr("Cannot open file for writing."));
        return;
    }

    QTextStream fileOut(&file);
    fileOut << Core()->cmd(QStringLiteral("icc %1").arg(language));
}

void MainWindow::on_actionExportDWARF_triggered()
{
    QFileDialog dialog(this, tr("Export DWARF information"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilters({tr("Text files (*.txt)"), tr("All files (*)")});
    dialog.selectFile("dwarf-info.txt");
    dialog.setDefaultSuffix("txt");

    if (!dialog.exec()) {
        return;
    }

    QFile file(dialog.selectedFiles().first());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Error"), tr("Cannot open file for writing."));
        return;
    }

    QTextStream fileOut(&file);
    fileOut << Core()->cmd("id");
}

void MainWindow::on_actionExportProjectArchive_triggered()
{
    QString projectName = core->getConfig("prj.name");
    if (projectName.isEmpty()) {
        if (!saveProjectAs()) {
            return;
        }
        projectName = core->getConfig("prj.name");
    }
    if (projectName.isEmpty()) {
        return;
    }

    QFileDialog dialog(this, tr("Export project archive"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilters({tr("Project archives (*.zrp)"), tr("All files (*)")});
    dialog.selectFile(projectName + QStringLiteral(".zrp"));
    dialog.setDefaultSuffix("zrp");

    if (!dialog.exec()) {
        return;
    }

    const QString archiveFile = dialog.selectedFiles().first();
    if (!archiveFile.isEmpty()) {
        core->cmdRaw(QStringLiteral("Pze %1 %2")
                         .arg(IaitoCore::sanitizeStringForCommand(projectName))
                         .arg(r2QuotedFileArg(archiveFile)));
        core->message(tr("Project exported to %1").arg(QDir::toNativeSeparators(archiveFile)));
    }
}

void MainWindow::on_actionGrouped_dock_dragging_triggered(bool checked)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
    auto options = dockOptions();
    options.setFlag(QMainWindow::DockOption::GroupedDragging, checked);
    setDockOptions(options);
#else
    Q_UNUSED(checked);
#endif
}

void MainWindow::seekToFunctionLastInstruction()
{
    Core()->seek(Core()->getLastFunctionInstruction(Core()->getOffset()));
}

void MainWindow::seekToFunctionStart()
{
    Core()->seek(Core()->getFunctionStart(Core()->getOffset()));
}

void MainWindow::projectSaved(bool successfully, const QString &name)
{
    updateSaveProjectAction();
    if (successfully)
        core->message(tr("Project saved: %1").arg(name));
    else
        core->message(tr("Failed to save project: %1").arg(name));
}

void MainWindow::toggleDebugView()
{
    MemoryWidgetType memType = getMemoryWidgetTypeToRestore();
    if (Core()->currentlyDebugging) {
        layouts[LAYOUT_DEFAULT] = getViewLayout();
        setViewLayout(LAYOUT_DEBUG);
        enableDebugWidgetsMenu(true);
    } else {
        layouts[LAYOUT_DEBUG] = getViewLayout();
        setViewLayout(LAYOUT_DEFAULT);
        enableDebugWidgetsMenu(false);
    }
    showMemoryWidget(memType);
}

void MainWindow::mousePressEvent(QMouseEvent *event)
{
    switch (event->button()) {
    case Qt::BackButton:
        on_actionBackward_triggered();
        break;
    case Qt::ForwardButton:
        on_actionForward_triggered();
        break;
    default:
        break;
    }
}

static bool isTextInputFocused()
{
    QWidget *w = qApp->focusWidget();
    if (!w) {
        return false;
    }
    if (auto *le = qobject_cast<QLineEdit *>(w)) {
        return !le->isReadOnly();
    }
    if (auto *pte = qobject_cast<QPlainTextEdit *>(w)) {
        return !pte->isReadOnly();
    }
    if (auto *te = qobject_cast<QTextEdit *>(w)) {
        return !te->isReadOnly();
    }
    if (auto *sb = qobject_cast<QAbstractSpinBox *>(w)) {
        return !sb->isReadOnly();
    }
    return false;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (mobileUI && uiReadyFlag
        && (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate
            || event->type() == QEvent::TouchEnd || event->type() == QEvent::TouchCancel)) {
        auto *widget = qobject_cast<QWidget *>(watched);
        auto *touch = static_cast<QTouchEvent *>(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto points = touch->points();
        const QPointF global = points.isEmpty() ? mobileEdgeStart : points.first().globalPosition();
#else
        const auto points = touch->touchPoints();
        const QPointF global = points.isEmpty() ? mobileEdgeStart : points.first().screenPos();
#endif
        if (event->type() == QEvent::TouchBegin && widget && widget->window() == this
            && !mobileSidebarVisible && points.size() == 1) {
            const QPoint position = mapFromGlobal(global.toPoint());
            if (position.x() >= 0 && position.x() < 20
                && position.y() > ui->mainToolBar->geometry().bottom()) {
                mobileEdgeTarget = widget;
                mobileEdgeStart = global;
                mobileEdgeOpened = false;
            }
        }
        if (mobileEdgeTarget && watched == mobileEdgeTarget) {
            const QPointF delta = global - mobileEdgeStart;
            if (!mobileEdgeOpened && points.size() == 1 && delta.x() > 64
                && delta.x() > qAbs(delta.y())) {
                mobileEdgeOpened = true;
                toggleMobileSidebar(true);
            }
            if (event->type() == QEvent::TouchEnd || event->type() == QEvent::TouchCancel) {
                mobileEdgeTarget.clear();
            }
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::FocusIn) {
        for (QWidget *widget = qobject_cast<QWidget *>(watched); widget;
             widget = widget->parentWidget()) {
            if (auto *dock = qobject_cast<AddressableDockWidget *>(widget)) {
                navigationDock = dock;
                break;
            }
        }
    }
    if (m_dockManager && m_dockManager->handleEvent(watched, event)) {
        return true;
    }

    if (event->type() == QEvent::KeyPress) {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
        const QString typed = keyEvent->text();
        const bool producesText = !typed.isEmpty() && typed.at(0).isPrint();
        if (!(producesText && isTextInputFocused())) {
            int idx = ShortcutMgr()->matchCommandShortcut(keyEvent);
            if (idx >= 0) {
                const CommandShortcut cs = ShortcutMgr()->commandShortcuts().at(idx);
                runCommandShortcut(cs.command, cs.needsInput);
                return true;
            }
        }
    }
    if (event->type() == QEvent::MouseButtonPress) {
        QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::ForwardButton || mouseEvent->button() == Qt::BackButton) {
            if (auto *seekable = navigationSeekable(qobject_cast<QWidget *>(watched))) {
                if (mouseEvent->button() == Qt::BackButton) {
                    seekable->seekPrev();
                } else {
                    seekable->seekNext();
                }
            } else {
                mousePressEvent(mouseEvent);
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::runCommandShortcut(const QString &command, bool needsInput)
{
    QString cmd = command;
    if (needsInput) {
        bool ok = false;
        const QString args = QInputDialog::getText(
            this,
            tr("Command arguments"),
            tr("Arguments for: %1").arg(command),
            QLineEdit::Normal,
            QString(),
            &ok);
        if (!ok) {
            return;
        }
        if (!args.isEmpty()) {
            cmd += QLatin1Char(' ') + args;
        }
    }
    core->cmd(cmd);
    QTimer::singleShot(0, this, &MainWindow::refreshAll);
}

bool MainWindow::event(QEvent *event)
{
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
        || event->type() == QEvent::PaletteChange) {
#if QT_VERSION < QT_VERSION_CHECK(5, 10, 0)
        QMetaObject::invokeMethod(Config(), "refreshFont", Qt::ConnectionType::QueuedConnection);
#else
        QMetaObject::invokeMethod(
            Config(), &Configuration::refreshFont, Qt::ConnectionType::QueuedConnection);
#endif
    }
    if (event->type() == QEvent::Resize) {
        if (mobileUI && uiReadyFlag) {
            QTimer::singleShot(0, this, [this]() { updateMobileLayout(); });
        } else {
            repositionSuperBottomNavbar();
        }
    }
    return QMainWindow::event(event);
}

void MainWindow::repositionSuperBottomNavbar()
{
    if (!visualNavbar || mobileUI) {
        return;
    }
    if (Config()->getVisualNavbarLocation() != Configuration::VisualNavbarLocation::SuperBottom) {
        return;
    }
    if (visualNavbar->isHidden()) {
        setContentsMargins(0, 0, 0, 0);
        return;
    }
    int h = visualNavbar->sizeHint().height();
    if (h <= 0) {
        h = 20;
    }
    setContentsMargins(0, 0, 0, h);
    visualNavbar->setGeometry(0, height() - h, width(), h);
    visualNavbar->raise();
}

/**
 * @brief Show a warning message box.
 */
void MainWindow::messageBoxWarning(QString title, QString message)
{
    QMessageBox mb(this);
    mb.setIcon(QMessageBox::Warning);
    mb.setStandardButtons(QMessageBox::Ok);
    mb.setWindowTitle(title);
    mb.setText(message);
    mb.exec();
}

/**
 * @brief When theme changed, change icons which have a special version for the
 * theme.
 */
void MainWindow::chooseThemeIcons()
{
    auto standardIcon = [this](QStyle::StandardPixmap pixmap, const QString &fallbackName) {
        QIcon icon = style()->standardIcon(pixmap, nullptr, this);
        if (!icon.isNull()) {
            return icon;
        }
        return QIcon(QStringLiteral(":/img/icons/") + fallbackName);
    };

    ui->actionBackward->setIcon(
        standardIcon(QStyle::SP_ArrowBack, QStringLiteral("arrow_left.svg")));
    ui->actionForward->setIcon(
        standardIcon(QStyle::SP_ArrowForward, QStringLiteral("arrow_right.svg")));
}

void MainWindow::onZoomIn()
{
    Config()->setZoomFactor(Config()->getZoomFactor() + 0.1);
}

void MainWindow::onZoomOut()
{
    Config()->setZoomFactor(Config()->getZoomFactor() - 0.1);
}

void MainWindow::onZoomReset()
{
    Config()->setZoomFactor(1.0);
}

QMenu *MainWindow::getContextMenuExtensions(ContextMenuType type)
{
    switch (type) {
    case ContextMenuType::Disassembly:
        return disassemblyContextMenuExtensions;
    case ContextMenuType::Addressable:
        return addressableContextMenuExtensions;
    default:
        return nullptr;
    }
}

void MainWindow::setAvailableIOModeOptions()
{
    switch (ioModesController.getIOMode()) {
    case IOModesController::Mode::WRITE:
        ui->actionWriteMode->setChecked(true);
        break;
    case IOModesController::Mode::CACHE:
        ui->actionCacheMode->setChecked(true);
        break;
    default:
        ui->actionReadOnly->setChecked(true);
    }
}
