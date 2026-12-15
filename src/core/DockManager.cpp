#include "core/DockManager.h"
#include "common/theme/IaitoStyle.h"
#include "common/theme/TouchTabBarController.h"
#include "core/MainWindow.h"
#include "core/QtDockBackend.h"
#include "widgets/IaitoDockWidget.h"

#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDockWidget>
#include <QEvent>
#include <QEventLoop>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPoint>
#include <QRect>
#include <QScopedValueRollback>
#include <QSet>
#include <QSizeGrip>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVariant>
#include <QWidget>
#include <QtGlobal>

#include <algorithm>
#include <limits>
#include <memory>

namespace {

static const char *dockChromeConfiguredProperty = "iaitoDockChromeConfigured";
static const char *dockDragHandleTitleBarProperty = "iaitoDockDragHandleTitleBar";
static const char *dockHandleControlsProperty = "iaitoDockHandleControls";
static const char *dockHandleResizeGripProperty = "iaitoDockHandleResizeGrip";
static const char *dockTabCloseButtonIndexProperty = "iaitoDockTabCloseButtonIndex";
static const char *dockTabBarConfiguredProperty = "iaitoDockTabBarConfigured";

QWidget *dockTabComboBar(QTabBar *tabBar)
{
    const auto name = QStringLiteral("dockTabComboBar");
    return tabBar->findChild<QWidget *>(name, Qt::FindDirectChildrenOnly);
}

bool sharesDockTabGroup(const QSet<IaitoDockWidget *> &first, const QSet<IaitoDockWidget *> &second)
{
    // Qt can rebuild tab bars. Match panels so a single moved panel does
    // not carry the display mode into another group.
    return (first & second).size() >= 2;
}

bool touchTheme()
{
    const auto *style = IaitoStyle::instance();
    return style && style->theme().touch;
}

bool windowsTheme()
{
    const auto *style = IaitoStyle::instance();
    return style && style->theme().skin == Skin::Windows;
}

// Four opaque strips outline the active frame without changing its layout.
// Keeping them narrow avoids translucent child compositing artifacts on macOS.
class DockFocusBorder : public QWidget
{
public:
    explicit DockFocusBorder(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("activeFrameBorder"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto *style = IaitoStyle::instance();
        const bool native = style && style->theme().skin == Skin::Native;
        painter.fillRect(rect(), native ? palette().mid() : palette().highlight());
    }
};

// Translucent highlight, in accent color, of the region a dragged panel would
// occupy if dropped now. Transparent to mouse input so it never interferes with
// the drag. Has two modes (see updateDropOverlay):
// - child of the target panel, positioned in local coordinates (Wayland/X11/
//   Windows): top-level overlays can't be placed at absolute coordinates on
//   Wayland, and these platforms show the parent through the unpainted area.
// - frameless translucent top-level window, positioned in global coordinates
//   (macOS): an alien child that only paints a rounded rect leaves the rest of
//   its rect as uninitialized backing store, which macOS renders as grey; a real
//   translucent window wiped to transparent each paint avoids that.
class DockDropOverlay : public QWidget
{
public:
    DockDropOverlay(QWidget *parent, bool topLevel)
        : QWidget(parent)
        , topLevel(topLevel)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        if (topLevel) {
            setWindowFlags(
                Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint
                | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint);
            setAttribute(Qt::WA_TranslucentBackground);
            setAttribute(Qt::WA_NoSystemBackground);
            setAttribute(Qt::WA_ShowWithoutActivating);
        }
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        if (topLevel) {
            // Wipe the whole window to fully transparent before drawing, so the
            // unpainted corners never reveal opaque grey backing on macOS — the
            // source of the leftover grey rectangles.
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.fillRect(rect(), Qt::transparent);
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        }
        painter.setRenderHint(QPainter::Antialiasing, true);
        QColor fill = palette().highlight().color();
        fill.setAlpha(64);
        QColor border = palette().highlight().color();
        border.setAlpha(200);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        painter.setPen(QPen(border, 2));
        painter.setBrush(fill);
        painter.drawRoundedRect(r, 4, 4);
    }

private:
    bool topLevel;
};

// True on macOS, whose layer-backed/Cocoa compositing needs special handling:
// the drop overlay must be a real top-level window (see DockDropOverlay) and a
// dock relayout must be repainted explicitly (see clearDockDrag).
bool platformIsMacOS()
{
    return QGuiApplication::platformName() == QLatin1String("cocoa");
}

void flushNativeDockLayout()
{
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
    QApplication::processEvents(
        QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);
}

void updateDockHandleIcon(QWidget *titleBar, QDockWidget *dock)
{
    auto *iconLabel = titleBar ? titleBar->findChild<QLabel *>(QStringLiteral("dockDragHandleIcon"))
                               : nullptr;
    if (!iconLabel) {
        return;
    }
    const bool hasIcon = dock && dock->testAttribute(Qt::WA_SetWindowIcon);
    if (hasIcon) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        iconLabel->setPixmap(
            dock->windowIcon().pixmap(iconLabel->size(), iconLabel->devicePixelRatioF()));
#else
        iconLabel->setPixmap(
            dock->windowIcon().pixmap(iconLabel->window()->windowHandle(), iconLabel->size()));
#endif
    }
    iconLabel->setVisible(hasIcon);
}

QWidget *newDockDragHandleTitleBar(QWidget *parent, bool withControls, bool withResizeGrip)
{
    auto *dock = qobject_cast<QDockWidget *>(parent);
    auto *handle = new QWidget(parent);
    handle->setObjectName(QStringLiteral("dockDragHandleTitleBar"));
    handle->setProperty(dockDragHandleTitleBarProperty, true);
    handle->setProperty(dockHandleControlsProperty, withControls);
    handle->setProperty(dockHandleResizeGripProperty, withResizeGrip);
    handle->setProperty("touchDockHandle", touchTheme());
    const bool classic = windowsTheme();
    handle->setProperty("classicDockHandle", classic);
    const QSize chromeSize = IaitoStyle::panelButtonSize();
    handle->setProperty("dockChromeSize", chromeSize);
    handle->setCursor(Qt::SizeAllCursor);
    handle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    handle->setStyleSheet(
        QStringLiteral("QWidget#dockDragHandleTitleBar { border-top: 1px solid palette(mid); }"));

    if (!withControls) {
        // Tabbed panel: the tab already shows the title and the close-on-hover
        // button, so the bar is just a thin grip for dragging the panel around.
        const int height = chromeSize.width() / 2;
        handle->setFixedHeight(height);
        // Without a size hint the dock layout lays the content out under the grip
        auto *gripLayout = new QHBoxLayout(handle);
        gripLayout->setContentsMargins(0, 0, 0, 0);
        gripLayout->addSpacerItem(
            new QSpacerItem(0, height, QSizePolicy::Expanding, QSizePolicy::Fixed));
        return handle;
    }

    handle->setFixedHeight(chromeSize.height());
    auto *layout = new QHBoxLayout(handle);
    layout->setContentsMargins(6, 0, withResizeGrip ? 0 : 2, 0);
    layout->setSpacing(2);

    auto *iconLabel = new QLabel(handle);
    iconLabel->setObjectName(QStringLiteral("dockDragHandleIcon"));
    iconLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    const int iconSize = chromeSize.width();
    iconLabel->setFixedSize(iconSize, iconSize);
    layout->addWidget(iconLabel, 0, Qt::AlignVCenter);
    updateDockHandleIcon(handle, dock);

    // Transparent to mouse so dragging the title still drags the whole bar.
    auto *title = new QLabel(dock ? dock->windowTitle() : QString(), handle);
    title->setObjectName(QStringLiteral("dockDragHandleTitle"));
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    title->setMinimumHeight(iconSize);
    title->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(title, 1, Qt::AlignVCenter);

    auto *closeButton = new QToolButton(handle);
    closeButton->setObjectName(QStringLiteral("dockHandleCloseButton"));
    closeButton->setAutoRaise(!classic);
    closeButton->setCursor(Qt::ArrowCursor);
    closeButton->setFocusPolicy(Qt::NoFocus);
    closeButton->setText(classic ? QString(QChar(0x00d7)) : QStringLiteral("x"));
    const int closeSize = touchTheme() ? 48 : iconSize - 2;
    closeButton->setFixedSize(closeSize, closeSize);
    closeButton->setToolTip(QObject::tr("Close panel"));
    if (!classic) {
        closeButton->setStyleSheet(QStringLiteral(
            "QToolButton { border: 0px; background: transparent; font-weight: bold; padding: 0px; }"
            "QToolButton:hover { background: palette(window); }"));
    }
    if (dock) {
        QObject::connect(closeButton, &QToolButton::clicked, dock, [dock]() { dock->close(); });
    }
    layout->addWidget(closeButton, 0, Qt::AlignVCenter);

    if (withResizeGrip) {
        auto *grip = new QSizeGrip(handle);
        grip->setObjectName(QStringLiteral("dockFloatingResizeGrip"));
        grip->setCursor(Qt::SizeFDiagCursor);
        grip->setToolTip(QObject::tr("Resize panel"));
        layout->addWidget(grip, 0);
    }

    return handle;
}

void undockForRedock(DockBackend *backend, MainWindow *mainWindow, QDockWidget *dock)
{
    dock->hide();
    backend->removeDock(dock);
    dock->setParent(mainWindow);
    backend->setDockFloating(dock, false);
}

QString panelDisplayName(const IaitoDockWidget *dock)
{
    QString name = dock->windowTitle().trimmed();
    if (name.isEmpty() && dock->toggleViewAction()) {
        name = dock->toggleViewAction()->text().trimmed();
    }
    if (name.isEmpty()) {
        name = dock->objectName().trimmed();
    }
    name.remove(QLatin1Char('&'));
    while (name.endsWith(QStringLiteral("..."))) {
        name.chop(3);
        name = name.trimmed();
    }
    while (name.endsWith(QChar(0x2026))) {
        name.chop(1);
        name = name.trimmed();
    }
    return name;
}

QPoint mouseEventGlobalPos(const QMouseEvent *event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->globalPosition().toPoint();
#else
    return event->globalPos();
#endif
}

QPoint mouseEventLocalPos(const QMouseEvent *event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->position().toPoint();
#else
    return event->pos();
#endif
}

DockDropKind dockDropKindForPoint(const QPoint &pos, const QSize &size)
{
    if (size.isEmpty()) {
        return DockDropKind::Tabify;
    }

    const double edge = 0.25;
    const double fx = double(pos.x()) / size.width();
    const double fy = double(pos.y()) / size.height();

    // Use explicit 3x3 zones instead of "nearest edge". Nearest-edge selection
    // makes top/bottom splits feel almost impossible in narrow left/right docks,
    // because a side edge wins even when the cursor is clearly in the top band.
    if (fy < edge) {
        return DockDropKind::SplitTop;
    }
    if (fy > 1.0 - edge) {
        return DockDropKind::SplitBottom;
    }
    if (fx < edge) {
        return DockDropKind::SplitLeft;
    }
    if (fx > 1.0 - edge) {
        return DockDropKind::SplitRight;
    }
    return DockDropKind::Tabify;
}

QRect dockDropPreviewRegion(DockDropKind kind, const QSize &size)
{
    const int halfW = size.width() / 2;
    const int halfH = size.height() / 2;
    switch (kind) {
    case DockDropKind::SplitLeft:
        return QRect(0, 0, halfW, size.height());
    case DockDropKind::SplitRight:
        return QRect(size.width() - halfW, 0, halfW, size.height());
    case DockDropKind::SplitTop:
        return QRect(0, 0, size.width(), halfH);
    case DockDropKind::SplitBottom:
        return QRect(0, size.height() - halfH, size.width(), halfH);
    case DockDropKind::Tabify:
        return QRect(QPoint(0, 0), size);
    default:
        return QRect();
    }
}

QString normalizedPanelName(const QString &name)
{
    QString normalized;
    for (const QChar &ch : name) {
        if (ch.isLetterOrNumber()) {
            normalized.append(ch.toLower());
        }
    }
    if (normalized.endsWith(QStringLiteral("widget"))) {
        normalized.chop(6);
    }
    return normalized;
}

bool panelNameMatches(const IaitoDockWidget *dock, const QString &normalizedName)
{
    QStringList candidates = {
        panelDisplayName(dock),
        dock->windowTitle(),
        dock->objectName(),
        dock->objectName().split(QLatin1Char(';')).first(),
        QString::fromLatin1(dock->metaObject()->className()),
    };
    if (dock->toggleViewAction()) {
        candidates.append(dock->toggleViewAction()->text());
    }

    for (const QString &candidate : candidates) {
        if (normalizedPanelName(candidate) == normalizedName) {
            return true;
        }
    }
    return false;
}

} // namespace

DockManager::DockManager(MainWindow *mainWindow)
    : QObject(mainWindow)
    , mainWindow(mainWindow)
    , backend(new QtDockBackend(mainWindow))
{
    dockWidgets.reserve(20);
    connect(Config(), &Configuration::interfaceThemeChanged, this, &DockManager::applyDockPanelChrome);
    connect(Config(), &Configuration::interfaceFontChanged, this, &DockManager::applyDockPanelChrome);
    connect(mainWindow, &QMainWindow::tabifiedDockWidgetActivated, this, [this](QDockWidget *dock) {
        auto *panel = qobject_cast<IaitoDockWidget *>(dock);
        if (dockWidgets.contains(panel)) {
            setActiveDock(panel);
        }
    });
}

DockManager::~DockManager()
{
    for (auto border : activeFrameBorders) {
        delete border;
    }
    delete dropOverlay;
    delete backend;
}

void DockManager::addWidget(IaitoDockWidget *widget)
{
    restoreMaximizedPanel();
    // A small explicit minimum lets scrollable content shrink below Qt's generic
    // height hint while preserving its preferred size and expansion policy.
    for (auto *view : widget->findChildren<QAbstractScrollArea *>()) {
        if (mainWindow->isMobileUI() && view->minimumWidth() == 0
            && (view->sizePolicy().horizontalPolicy() & QSizePolicy::ShrinkFlag)) {
            view->setMinimumWidth(1);
        }
        if (view->minimumHeight() == 0 && view->window() == widget->window()
            && (view->sizePolicy().verticalPolicy() & QSizePolicy::ShrinkFlag)) {
            view->setMinimumHeight(1);
        }
    }
    dockWidgets.push_back(widget);
    connect(widget, &QDockWidget::visibilityChanged, this, [this, widget](bool) {
        if (!dockRelayoutInProgress) {
            if (maximizedPanelVisibilityChanged(widget)) {
                // Qt emits this signal while traversing the dock layout. Restoring
                // the saved state here would invalidate the layout it is applying.
                const QPointer<IaitoDockWidget> guardedDock(widget);
                QMetaObject::invokeMethod(
                    this,
                    [this, guardedDock]() {
                        if (!pendingMaximizedFloatingChanges && guardedDock
                            && maximizedPanelVisibilityChanged(guardedDock)) {
                            restoreMaximizedPanel();
                        }
                    },
                    Qt::QueuedConnection);
            }
            emit layoutMutated();
        }
        if (!compactDockTabGroups.isEmpty()) {
            requestUpdateTabBars();
        }
        requestUpdateActiveFrame();
    });
    connect(widget, &QWidget::windowTitleChanged, this, [this]() {
        if (!compactDockTabGroups.isEmpty()) {
            requestUpdateTabBars();
        }
    });
    connect(widget, &QDockWidget::topLevelChanged, this, [this, widget](bool floating) {
        if (!dockRelayoutInProgress) {
            if (!maximizedLayoutState.isEmpty()) {
                const QPointer<IaitoDockWidget> guardedDock(widget);
                ++pendingMaximizedFloatingChanges;
                QMetaObject::invokeMethod(
                    this,
                    [this, guardedDock, floating]() {
                        --pendingMaximizedFloatingChanges;
                        if (guardedDock && guardedDock->isFloating() == floating
                            && !maximizedLayoutState.isEmpty()) {
                            restoreMaximizedPanel();
                            if (guardedDock) {
                                guardedDock->setFloating(floating);
                            }
                        }
                    },
                    Qt::QueuedConnection);
            }
            emit layoutMutated();
        }
        requestUpdateActiveFrame();
    });
    requestUpdateTabBars();
    emit panelAdded(widget);
    emit layoutMutated();
}

void DockManager::removeWidget(IaitoDockWidget *widget)
{
    restoreMaximizedPanel();
    dockWidgets.removeAll(widget);
    pluginDocks.removeAll(widget);
    for (auto &group : compactDockTabGroups) {
        group.remove(widget);
    }
    compactDockTabGroups.erase(
        std::remove_if(
            compactDockTabGroups.begin(),
            compactDockTabGroups.end(),
            [](const auto &group) { return group.size() < 2; }),
        compactDockTabGroups.end());
    if (activeDock == widget) {
        setActiveDock(nullptr);
    }
    requestUpdateTabBars();
    emit panelRemoved(widget);
    emit layoutMutated();
}

QString DockManager::getUniqueObjectName(const QString &widgetType) const
{
    QStringList docks;
    docks.reserve(dockWidgets.size());
    QString name;
    for (const auto &it : dockWidgets) {
        name = it->objectName();
        if (name.split(';').at(0) == widgetType) {
            docks.push_back(name);
        }
    }

    if (docks.isEmpty()) {
        return widgetType;
    }

    int id = 0;
    while (docks.contains(widgetType + ";" + QString::number(id))) {
        id++;
    }

    return widgetType + ";" + QString::number(id);
}

QStringList DockManager::getPanelNames() const
{
    QStringList names;
    names.reserve(dockWidgets.size());
    for (const auto *dock : dockWidgets) {
        const QString name = panelDisplayName(dock);
        if (!name.isEmpty()) {
            names.append(name);
        }
    }
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        const int cmp = QString::compare(a, b, Qt::CaseInsensitive);
        return cmp == 0 ? a < b : cmp < 0;
    });
    return names;
}

bool DockManager::focusPanelByName(const QString &name)
{
    const QString normalizedName = normalizedPanelName(name);
    if (normalizedName.isEmpty()) {
        return false;
    }

    for (auto *dock : dockWidgets) {
        if (!panelNameMatches(dock, normalizedName)) {
            continue;
        }
        dock->raiseMemoryWidget();
        dock->activateWindow();
        return true;
    }

    return false;
}

void DockManager::requestUpdateTabBars()
{
    // Coalesce the many mutation sites (add/remove/close/drag/relayout) into a
    // single reconciliation per event-loop turn instead of one full pass each.
    if (updateScheduled) {
        return;
    }
    updateScheduled = true;
    QTimer::singleShot(0, this, [this]() {
        updateScheduled = false;
        updateDockTabBars();
    });
}

void DockManager::applyDockPanelChrome()
{
    for (auto *dockWidget : dockWidgets) {
        configureDockWidget(dockWidget);
    }
    requestUpdateTabBars();
}

void DockManager::configureDockWidget(QDockWidget *dock)
{
    if (!dock) {
        return;
    }
    if (mainWindow->isMobileUI()) {
        // Android has no desktop window manager for detached panels. Tabs and the
        // Panels menu provide navigation without tiny drag handles or hover controls.
        dock->setFeatures(QDockWidget::DockWidgetClosable);
        if (!dock->titleBarWidget()) {
            auto *titleBar = new QWidget(dock);
            titleBar->setFixedHeight(0);
            dock->setTitleBarWidget(titleBar);
        }
        return;
    }

    if (!dock->property(dockChromeConfiguredProperty).toBool()) {
        dock->setProperty(dockChromeConfiguredProperty, true);
        QPointer<QDockWidget> guardedDock(dock);
        connect(dock, &QDockWidget::topLevelChanged, this, [this, guardedDock]() {
            if (!guardedDock) {
                return;
            }
            configureDockWidget(guardedDock);
            requestUpdateTabBars();
        });
        connect(dock, &QWidget::windowIconChanged, this, [this]() { requestUpdateTabBars(); });
    }

    dock->setFeatures(
        QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable
        | QDockWidget::DockWidgetFloatable);

    // A tabbed docked panel gets a bare thin grip (its tab already carries the
    // title and close button). A standalone or floating panel gets title +
    // controls in the handle. Floating panels keep this handle so they can be
    // dragged back into the main window; a size grip provides resizing when the
    // platform suppresses native dock-window borders for custom title bars.
    QWidget *titleBar = dock->titleBarWidget();
    const bool floating = dock->isFloating();
    const bool tabbed = !floating && !backend->tabifiedWith(dock).isEmpty();
    // Tablet headers keep a full-size close button without requiring hover.
    const bool wantControls = floating || !tabbed || touchTheme();
    if (titleBar && titleBar->property(dockDragHandleTitleBarProperty).toBool()
        && titleBar->property(dockHandleControlsProperty).toBool() == wantControls
        && titleBar->property(dockHandleResizeGripProperty).toBool() == floating
        && titleBar->property("touchDockHandle").toBool() == touchTheme()
        && titleBar->property("classicDockHandle").toBool() == windowsTheme()
        && titleBar->property("dockChromeSize").toSize() == IaitoStyle::panelButtonSize()) {
        if (wantControls) {
            if (auto *label = titleBar->findChild<QLabel *>(QStringLiteral("dockDragHandleTitle"))) {
                label->setText(dock->windowTitle());
            }
            updateDockHandleIcon(titleBar, dock);
        }
        return;
    }
    dock->setTitleBarWidget(newDockDragHandleTitleBar(dock, wantControls, floating));
    if (titleBar) {
        titleBar->deleteLater();
    }
}

void DockManager::updateDockTabBars()
{
    for (auto *dockWidget : dockWidgets) {
        configureDockWidget(dockWidget);
    }
    for (auto *tabBar : backend->dockTabBars()) {
        if (updateEmptyDockTabBar(tabBar)) {
            continue;
        }
        configureDockTabBar(tabBar);
    }
    updateActiveFrame();
}

void DockManager::setActiveDock(IaitoDockWidget *dock)
{
    if (activeDock == dock) {
        return;
    }
    activeDock = dock;
    requestUpdateActiveFrame();
}

void DockManager::requestUpdateActiveFrame()
{
    if (activeFrameUpdateScheduled) {
        return;
    }
    activeFrameUpdateScheduled = true;
    QTimer::singleShot(0, this, [this]() {
        activeFrameUpdateScheduled = false;
        updateActiveFrame();
    });
}

void DockManager::updateActiveFrame()
{
    auto *dock = activeDock.data();
    if (mainWindow->isMobileUI() || !dock || dock->visibleRegion().isEmpty()) {
        for (auto border : activeFrameBorders) {
            if (border) {
                border->hide();
            }
        }
        return;
    }

    QWidget *owner = dock->window();
    QRect frame(dock->mapTo(owner, QPoint()), dock->size());
    for (auto *tabBar : backend->dockTabBars()) {
        if (isMainDockTabBar(tabBar) && tabBar->window() == owner
            && dockForDockTab(tabBar, tabBar->currentIndex()) == dock) {
            frame = frame.united(QRect(tabBar->mapTo(owner, QPoint()), tabBar->size()));
            break;
        }
    }

    const int width = 2;
    const QRect edges[] = {
        QRect(frame.left(), frame.top(), frame.width(), width),
        QRect(frame.left(), frame.bottom() - width + 1, frame.width(), width),
        QRect(frame.left(), frame.top(), width, frame.height()),
        QRect(frame.right() - width + 1, frame.top(), width, frame.height()),
    };
    while (activeFrameBorders.size() < 4) {
        activeFrameBorders.append(nullptr);
    }
    for (int i = 0; i < 4; ++i) {
        auto &border = activeFrameBorders[i];
        if (!border) {
            border = new DockFocusBorder(owner);
        } else if (border->parentWidget() != owner) {
            border->setParent(owner);
        }
        border->setGeometry(edges[i]);
        border->show();
        border->raise();
    }
}

bool DockManager::updateEmptyDockTabBar(QTabBar *tabBar)
{
    if (!tabBar) {
        return false;
    }

    const bool managedDockTabBar = tabBar->property(dockTabBarConfiguredProperty).toBool();
    if (tabBar->count() > 0) {
        if (managedDockTabBar && !tabBar->isVisible()) {
            tabBar->show();
        }
        return false;
    }

    if (!managedDockTabBar) {
        return false;
    }

    if (auto *button = tabBar->findChild<QToolButton *>(
            QStringLiteral("dockTabCloseButton"), Qt::FindDirectChildrenOnly)) {
        button->hide();
    }
    updateDockTabComboBox(tabBar);
    tabBar->hide();
    return true;
}

bool DockManager::configureDockTabBar(QTabBar *tabBar)
{
    if (updateEmptyDockTabBar(tabBar)) {
        return false;
    }

    if (!isMainDockTabBar(tabBar)) {
        return false;
    }

    if (mainWindow->isMobileUI()) {
        if (!tabBar->property("mobileDockTabs").toBool()) {
            tabBar->setProperty("mobileDockTabs", true);
            tabBar->setMovable(false);
            tabBar->setTabsClosable(false);
            tabBar->setUsesScrollButtons(true);
            tabBar->setExpanding(false);
            tabBar->setElideMode(Qt::ElideRight);
            tabBar->setStyleSheet(QStringLiteral(
                "QTabBar::tab { min-height: 32px; padding: 4px 8px; }"
                "QTabBar QToolButton { min-width: 32px; }"));
        }
        updateDockTabComboBox(tabBar);
        return true;
    }
    const bool configured = tabBar->property(dockTabBarConfiguredProperty).toBool();
    tabBar->setProperty(dockTabBarConfiguredProperty, true);
    IaitoStyle::stylePanelTabs(tabBar);
    tabBar->setMouseTracking(true);
    tabBar->setAttribute(Qt::WA_Hover, true);
    tabBar->setMovable(true);
    tabBar->setTabsClosable(false);
    tabBar->setExpanding(true);
    // The icon and hover close button share one slot; neither changes the tab width.
    for (int i = 0; i < tabBar->count(); ++i) {
        if (!qobject_cast<QLabel *>(tabBar->tabButton(i, QTabBar::LeftSide))) {
            auto *icon = new QLabel(tabBar);
            icon->setObjectName(QStringLiteral("dockTabIcon"));
            icon->setAlignment(Qt::AlignCenter);
            icon->setAttribute(Qt::WA_TransparentForMouseEvents);
            tabBar->setTabButton(i, QTabBar::LeftSide, icon);
        }
        const int iconSize = IaitoStyle::panelButtonSize().width();
        tabBar->tabButton(i, QTabBar::LeftSide)->setFixedSize(iconSize, iconSize);
        // Do not also let Qt reserve a separate icon next to the title.
        tabBar->setTabIcon(i, QIcon());
    }
    dockTabCloseButton(tabBar);

    if (!configured) {
        QPointer<QTabBar> guardedTabBar(tabBar);
        connect(tabBar, &QTabBar::currentChanged, this, [this, guardedTabBar]() {
            QTimer::singleShot(0, this, [this, guardedTabBar]() {
                if (guardedTabBar) {
                    updateDockTabCloseButtons(guardedTabBar);
                }
            });
        });
        connect(tabBar, &QTabBar::tabMoved, this, [this, guardedTabBar]() {
            QTimer::singleShot(0, this, [this, guardedTabBar]() {
                if (guardedTabBar) {
                    updateDockTabCloseButtons(guardedTabBar);
                }
            });
        });
    }

    updateDockTabComboBox(tabBar);
    updateDockTabCloseButtons(tabBar);
    return true;
}

bool DockManager::isMainDockTabBar(QTabBar *tabBar) const
{
    if (!tabBar || tabBar->count() == 0 || !tabBar->isVisible()) {
        return false;
    }
    auto *comboBar = dockTabComboBar(tabBar);
    if (tabBar->visibleRegion().isEmpty() && !(comboBar && comboBar->isVisible())) {
        return false;
    }

    for (int i = 0; i < tabBar->count(); i++) {
        if (!dockForDockTab(tabBar, i)) {
            return false;
        }
    }
    return true;
}

QSet<IaitoDockWidget *> DockManager::dockTabGroup(QTabBar *tabBar) const
{
    QSet<IaitoDockWidget *> group;
    for (int i = 0; i < tabBar->count(); ++i) {
        if (auto *dock = dockForDockTab(tabBar, i)) {
            group.insert(dock);
        }
    }
    return group;
}

void DockManager::updateDockTabComboBox(QTabBar *tabBar)
{
    auto *comboBar = dockTabComboBar(tabBar);
    if (!comboBar && compactDockTabGroups.isEmpty()) {
        return;
    }

    const auto group = dockTabGroup(tabBar);
    auto compactGroup = std::find_if(
        compactDockTabGroups.begin(), compactDockTabGroups.end(), [&group](const auto &candidate) {
            return sharesDockTabGroup(group, candidate);
        });
    if (compactGroup == compactDockTabGroups.end()) {
        if (comboBar && !comboBar->isHidden()) {
            const bool hadFocus = tabBar->hasFocus();
            tabBar->setFocusProxy(nullptr);
            comboBar->hide();
            if (hadFocus && tabBar->isVisible() && tabBar->count() > 1) {
                tabBar->setFocus(Qt::OtherFocusReason);
            }
        }
        return;
    }
    *compactGroup |= group;

    if (!comboBar) {
        // Qt owns the dock tab bar and uses it to lay out and activate panels.
        // Put the selector over the tab strip and retain Qt's dock layout.
        comboBar = new QWidget(tabBar);
        comboBar->setObjectName(QStringLiteral("dockTabComboBar"));
        comboBar->setAutoFillBackground(true);
        comboBar->setAttribute(Qt::WA_NoMousePropagation);
        auto *layout = new QHBoxLayout(comboBar);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSizeConstraint(QLayout::SetNoConstraint);
        auto *combo = new QComboBox(comboBar);
        combo->setObjectName(QStringLiteral("dockTabComboBox"));
        combo->setAccessibleName(tr("Dock panels"));
        combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        combo->setMinimumWidth(1);
        layout->addWidget(combo);
        connect(combo, qOverload<int>(&QComboBox::activated), this, [tabBar, combo](int index) {
            const QVariant dockId = combo->itemData(index);
            for (int i = 0; i < tabBar->count(); ++i) {
                if (tabBar->tabData(i) == dockId) {
                    tabBar->setCurrentIndex(i);
                    break;
                }
            }
        });
        connect(tabBar, &QTabBar::currentChanged, combo, [combo, tabBar](int index) {
            combo->setCurrentIndex(combo->findData(tabBar->tabData(index)));
        });
        connect(tabBar, &QTabBar::tabMoved, combo, [this]() { requestUpdateTabBars(); });
        combo->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(combo, &QWidget::customContextMenuRequested, this, [this, combo, tabBar](QPoint pos) {
            clearDockDrag();
            const int index = tabBar->currentIndex();
            const QPoint globalPos = combo->mapToGlobal(pos);
            if (mainWindow->isMobileUI() || touchTheme()) {
                showTouchDockTabMenu(tabBar, index, globalPos);
            } else {
                showDockContextMenu(tabBar, dockForDockTab(tabBar, index), globalPos);
            }
        });
    }

    auto *combo = comboBar->findChild<QComboBox *>();
    if ((mainWindow->isMobileUI() || touchTheme() || tabBar->findChild<TouchTabBarController *>())
        && !combo->findChild<TouchTabBarController *>()) {
        new TouchTabBarController(combo);
    }
    while (combo->count() > tabBar->count()) {
        combo->removeItem(combo->count() - 1);
    }
    for (int i = 0; i < tabBar->count(); ++i) {
        const auto id = tabBar->tabData(i);
        const QString title = tabBar->tabText(i);
        const auto *dock = dockForDockTab(tabBar, i);
        const QIcon icon = dock ? dock->windowIcon() : QIcon();
        if (i == combo->count()) {
            combo->addItem(icon, title, id);
        } else {
            combo->setItemData(i, id);
            combo->setItemText(i, title);
            if (combo->itemIcon(i).cacheKey() != icon.cacheKey()) {
                combo->setItemIcon(i, icon);
            }
        }
    }
    combo->setCurrentIndex(tabBar->currentIndex());
    comboBar->setGeometry(tabBar->rect());
    comboBar->show();
    comboBar->raise();
    tabBar->setFocusProxy(combo);
}

void DockManager::addDockTabModeAction(QMenu *menu, QTabBar *tabBar)
{
    if (!tabBar || tabBar->count() < 2) {
        return;
    }
    auto *comboBar = dockTabComboBar(tabBar);
    const bool compact = comboBar && comboBar->isVisible();
    const QPointer<QTabBar> guardedTabs(tabBar);
    menu->addSeparator();
    auto *action = menu->addAction(compact ? tr("Show as tabs") : tr("Show as combo box"));
    connect(action, &QAction::triggered, this, [this, guardedTabs, compact]() {
        QTimer::singleShot(0, this, [this, guardedTabs, compact]() {
            if (!isMainDockTabBar(guardedTabs) || guardedTabs->count() < 2) {
                return;
            }
            const auto group = dockTabGroup(guardedTabs);
            if (compact) {
                compactDockTabGroups.erase(
                    std::remove_if(
                        compactDockTabGroups.begin(),
                        compactDockTabGroups.end(),
                        [&group](const auto &candidate) {
                            return sharesDockTabGroup(group, candidate);
                        }),
                    compactDockTabGroups.end());
            } else {
                compactDockTabGroups.append(group);
            }
            updateDockTabBars();
        });
    });
}

void DockManager::updateDockTabCloseButtons(QTabBar *tabBar, int hoveredIndex)
{
    if (!tabBar) {
        return;
    }

    QToolButton *button = dockTabCloseButton(tabBar);
    if (auto *comboBar = dockTabComboBar(tabBar); comboBar && comboBar->isVisible()) {
        button->hide();
        return;
    }

    if (hoveredIndex == -2) {
        const QPoint cursorPos = tabBar->mapFromGlobal(QCursor::pos());
        hoveredIndex = tabBar->rect().contains(cursorPos) ? tabBar->tabAt(cursorPos) : -1;
    }
    if (touchTheme()) {
        // The full-size close button in the panel header is always reachable by touch.
        hoveredIndex = -1;
    }

    for (int i = 0; i < tabBar->count(); ++i) {
        auto *icon = qobject_cast<QLabel *>(tabBar->tabButton(i, QTabBar::LeftSide));
        auto *dock = dockForDockTab(tabBar, i);
        if (icon && dock) {
            if (i == hoveredIndex) {
                icon->clear();
            } else {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                icon->setPixmap(
                    dock->windowIcon().pixmap(icon->size(), tabBar->devicePixelRatioF()));
#else
                icon->setPixmap(
                    dock->windowIcon().pixmap(tabBar->window()->windowHandle(), icon->size()));
#endif
            }
        }
    }

    if (hoveredIndex < 0 || !dockForDockTab(tabBar, hoveredIndex)) {
        button->hide();
        return;
    }

    auto *icon = tabBar->tabButton(hoveredIndex, QTabBar::LeftSide);
    if (!icon) {
        button->hide();
        return;
    }
    button->setProperty(dockTabCloseButtonIndexProperty, hoveredIndex);
    button->setGeometry(icon->geometry());
    button->show();
    button->raise();
}

QToolButton *DockManager::dockTabCloseButton(QTabBar *tabBar)
{
    if (!tabBar) {
        return nullptr;
    }

    auto *button = tabBar->findChild<QToolButton *>(
        QStringLiteral("dockTabCloseButton"), Qt::FindDirectChildrenOnly);
    if (button) {
        return button;
    }

    button = IaitoStyle::createPanelTabCloseButton(tabBar);
    button->setObjectName(QStringLiteral("dockTabCloseButton"));
    button->setToolTip(tr("Close panel"));
    button->hide();
    connect(button, &QToolButton::clicked, this, [this, button]() {
        auto *tabBar = qobject_cast<QTabBar *>(button->parentWidget());
        closeDockTab(tabBar, button->property(dockTabCloseButtonIndexProperty).toInt());
    });
    return button;
}

void DockManager::closeDockTab(QTabBar *tabBar, int index)
{
    if (auto *dock = dockForDockTab(tabBar, index)) {
        dock->hide();
    }
    if (auto *button = dockTabCloseButton(tabBar)) {
        button->hide();
    }
    requestUpdateTabBars();
}

bool DockManager::showTouchDockTabMenu(QTabBar *tabBar, int index, const QPoint &globalPos)
{
    if (!isMainDockTabBar(tabBar) || index < 0 || index >= tabBar->count()
        || !tabBar->isTabEnabled(index)) {
        return false;
    }
    QPointer<IaitoDockWidget> dock = dockForDockTab(tabBar, index);
    if (!dock) {
        return false;
    }

    clearDockDrag();
    auto *menu = new QMenu(tabBar);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("Close tab"))->setData(0);
    menu->addSeparator();
    const bool vertical = tabBar->shape() == QTabBar::RoundedWest
                          || tabBar->shape() == QTabBar::RoundedEast
                          || tabBar->shape() == QTabBar::TriangularWest
                          || tabBar->shape() == QTabBar::TriangularEast;
    const int previous = !vertical && tabBar->layoutDirection() == Qt::RightToLeft ? 1 : -1;
    auto addMove = [menu, tabBar, index](const QString &text, int step) {
        auto *action = menu->addAction(text);
        action->setData(step);
        action->setEnabled(index + step >= 0 && index + step < tabBar->count());
    };
    addMove(vertical ? tr("Move up") : tr("Move left"), previous);
    addMove(vertical ? tr("Move down") : tr("Move right"), -previous);
    addDockTabModeAction(menu, tabBar);

    QPointer<QTabBar> guardedTabs(tabBar);
    connect(menu, &QMenu::triggered, this, [this, dock, guardedTabs](QAction *action) {
        if (!action->data().isValid()) {
            return;
        }
        const int step = action->data().toInt();
        // Qt can rebuild its tab bar when a panel is hidden. Wait for the popup to close.
        QTimer::singleShot(0, this, [this, dock, guardedTabs, step]() {
            if (!dock) {
                return;
            }
            if (step == 0) {
                dock->hide();
            } else {
                if (!guardedTabs) {
                    return;
                }
                // Resolve the dock again in case another layout change shifted its tab.
                int index = 0;
                while (index < guardedTabs->count() && dockForDockTab(guardedTabs, index) != dock) {
                    ++index;
                }
                const int target = index + step;
                if (index >= guardedTabs->count() || target < 0 || target >= guardedTabs->count()) {
                    return;
                }
                guardedTabs->moveTab(index, target);
            }
            requestUpdateTabBars();
            emit layoutMutated();
        });
    });
    menu->popup(globalPos);
    return true;
}

void DockManager::showDockContextMenu(QWidget *parent, IaitoDockWidget *dock, const QPoint &globalPos)
{
    if (!parent || !dock) {
        return;
    }

    if (auto *tabBar = qobject_cast<QTabBar *>(parent)) {
        if (auto *button = dockTabCloseButton(tabBar)) {
            button->hide();
        }
    }

    auto *menu = new QMenu(parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const bool canPlace = dockSplitReference(dock) != nullptr;
    auto addAction = [menu](const QString &text, int command, bool enabled = true) {
        QAction *action = menu->addAction(text);
        action->setData(command);
        action->setEnabled(enabled);
    };
    addAction(tr("Close"), -1);
    addAction(tr("Detach"), -2);
    menu->addSeparator();
    addAction(tr("Place right"), int(DockDropKind::SplitRight), canPlace);
    addAction(tr("Place below"), int(DockDropKind::SplitBottom), canPlace);
    addAction(tr("Place left"), int(DockDropKind::SplitLeft), canPlace);
    addAction(tr("Place up"), int(DockDropKind::SplitTop), canPlace);
    addDockTabModeAction(menu, qobject_cast<QTabBar *>(parent));

    QPointer<QMenu> guardedMenu(menu);
    QPointer<IaitoDockWidget> guardedDock(dock);
    connect(
        menu, &QMenu::triggered, this, [this, guardedMenu, guardedDock, globalPos](QAction *action) {
            if (!action->data().isValid()) {
                return;
            }
            const int command = action->data().toInt();
            if (guardedMenu) {
                guardedMenu->close();
            }
            QTimer::singleShot(0, this, [this, guardedDock, globalPos, command]() {
                if (!guardedDock) {
                    return;
                }
                if (command == -1) {
                    guardedDock->hide();
                    requestUpdateTabBars();
                    emit layoutMutated();
                } else if (command == -2) {
                    detachDockTab(guardedDock, globalPos);
                } else {
                    placeDockTab(guardedDock, DockDropKind(command));
                }
            });
        });

    menu->popup(globalPos);
}

void DockManager::placeDockTab(IaitoDockWidget *dock, DockDropKind kind)
{
    restoreMaximizedPanel();
    IaitoDockWidget *targetDock = dockSplitReference(dock);
    if (!targetDock) {
        return;
    }

    const bool horizontal = kind == DockDropKind::SplitLeft || kind == DockDropKind::SplitRight;
    const Qt::Orientation orientation = horizontal ? Qt::Horizontal : Qt::Vertical;
    const bool placeBefore = kind == DockDropKind::SplitLeft || kind == DockDropKind::SplitTop;
    IaitoDockWidget *anchorDock = placeBefore ? dock : targetDock;
    IaitoDockWidget *movingDock = placeBefore ? targetDock : dock;
    if (!splitDockRelativeTo(movingDock, anchorDock, orientation, targetDock)) {
        QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);
        backend->tabifyDock(anchorDock, movingDock);
    }
    dock->show();
    dock->raise();
    configureDockWidget(dock);
    configureDockWidget(targetDock);
    refreshNativeDockLayout();
    requestUpdateTabBars();
    emit layoutMutated();
}

void DockManager::detachDockTab(IaitoDockWidget *dock, const QPoint &globalPos)
{
    if (!dock) {
        return;
    }

    restoreMaximizedPanel();
    backend->removeDock(dock);
    dock->setParent(mainWindow);
    backend->setDockFloating(dock, true);
    if (dock->size().isEmpty()) {
        dock->resize(480, 360);
    }
    dock->move(globalPos - QPoint(qMin(dock->width() / 2, 240), qMin(dock->height() / 2, 80)));
    configureDockWidget(dock);
    dock->show();
    dock->raise();
    dock->activateWindow();
    requestUpdateTabBars();
    emit layoutMutated();
}

void DockManager::refreshNativeDockLayout()
{
    if (!platformIsMacOS()) {
        return;
    }

    QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);
    const QByteArray state = backend->saveState();
    if (!state.isEmpty()) {
        backend->restoreState(state);
    }
    mainWindow->update();
}

IaitoDockWidget *DockManager::dockSplitReference(IaitoDockWidget *dock) const
{
    if (!dock || dock->isFloating()) {
        return nullptr;
    }

    for (auto *tabBar : backend->dockTabBars()) {
        if (!tabBar || !tabBar->isVisible()) {
            continue;
        }
        bool containsDock = false;
        for (int i = 0; i < tabBar->count(); i++) {
            if (dockForDockTab(tabBar, i) == dock) {
                containsDock = true;
                break;
            }
        }
        if (!containsDock) {
            continue;
        }

        auto *currentDock = dockForDockTab(tabBar, tabBar->currentIndex());
        if (currentDock && currentDock != dock && dockWidgets.contains(currentDock)
            && !currentDock->isFloating()) {
            return currentDock;
        }
        break;
    }

    // Prefer an open sibling: a hidden (closed) anchor has an empty/asymmetric tab
    // group in Qt, so splitting against it drops the moved panel out of sight.
    const QList<QDockWidget *> tabGroup = backend->tabifiedWith(dock);
    IaitoDockWidget *fallback = nullptr;
    for (auto *candidate : tabGroup) {
        auto *reference = qobject_cast<IaitoDockWidget *>(candidate);
        if (!reference || reference == dock || !dockWidgets.contains(reference)
            || reference->isFloating()) {
            continue;
        }
        if (dockHasOpenTab(reference)) {
            return reference;
        }
        if (!reference->isHidden()) {
            return reference;
        }
        if (!fallback) {
            fallback = reference;
        }
    }
    return fallback;
}

bool DockManager::dockHasOpenTab(IaitoDockWidget *dock) const
{
    if (!dock) {
        return false;
    }

    for (auto *tabBar : backend->dockTabBars()) {
        if (!tabBar || !tabBar->isVisible()) {
            continue;
        }
        for (int i = 0; i < tabBar->count(); i++) {
            if (dockForDockTab(tabBar, i) == dock) {
                return true;
            }
        }
    }
    return false;
}

bool DockManager::rebuildMacDockLayoutForSplit(
    IaitoDockWidget *dock, IaitoDockWidget *targetDock, Qt::Orientation orientation)
{
    if (!platformIsMacOS() || !dock || !targetDock || dock == targetDock) {
        return false;
    }

    QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);

    // Cocoa keeps inactive dock tabs as visible QDockWidgets parked at negative
    // coordinates. Splitting such a tab group directly can create an offscreen
    // NSSplitView item and leave an empty grey cell behind. Rebuild the visible
    // dock tree from on-screen tab groups, split plain dock items, then restore
    // tab groups after the native split layout is stable.
    struct LayoutLeaf
    {
        QList<IaitoDockWidget *> docks;
        IaitoDockWidget *active = nullptr;
        QRect rect;
        Qt::DockWidgetArea area = Qt::LeftDockWidgetArea;
    };

    struct LayoutNode
    {
        QRect rect;
        int leaf = -1;
        Qt::Orientation orientation = Qt::Horizontal;
        std::unique_ptr<LayoutNode> first;
        std::unique_ptr<LayoutNode> second;
    };

    QList<LayoutLeaf> leaves;
    QSet<IaitoDockWidget *> claimed;
    const QRect windowRect = mainWindow->rect();

    for (auto *tabBar : backend->dockTabBars()) {
        if (!tabBar || !tabBar->isVisible() || tabBar->count() <= 0
            || !windowRect.intersects(tabBar->geometry())) {
            continue;
        }

        LayoutLeaf leaf;
        leaf.active = dockForDockTab(tabBar, tabBar->currentIndex());
        for (int i = 0; i < tabBar->count(); i++) {
            auto *tabDock = dockForDockTab(tabBar, i);
            if (!tabDock || claimed.contains(tabDock) || tabDock->isFloating()) {
                continue;
            }
            leaf.docks.append(tabDock);
            claimed.insert(tabDock);
        }
        if (leaf.docks.isEmpty()) {
            continue;
        }
        if (!leaf.active || !leaf.docks.contains(leaf.active)) {
            leaf.active = leaf.docks.constFirst();
        }

        leaf.rect = tabBar->geometry().united(leaf.active->geometry());
        leaf.area = backend->areaOf(leaf.active);
        leaves.append(leaf);
    }

    for (auto *candidate : dockWidgets) {
        if (!candidate || claimed.contains(candidate) || candidate->isFloating()
            || !candidate->isVisible() || backend->areaOf(candidate) == Qt::NoDockWidgetArea
            || !windowRect.intersects(candidate->geometry())) {
            continue;
        }

        LayoutLeaf leaf;
        leaf.docks.append(candidate);
        leaf.active = candidate;
        leaf.rect = candidate->geometry();
        leaf.area = backend->areaOf(candidate);
        leaves.append(leaf);
        claimed.insert(candidate);
    }

    int targetLeafIndex = -1;
    for (int i = 0; i < leaves.size(); i++) {
        if (leaves.at(i).docks.contains(targetDock)) {
            targetLeafIndex = i;
            break;
        }
    }
    if (targetLeafIndex < 0) {
        return false;
    }

    for (int i = 0; i < leaves.size(); i++) {
        if (i == targetLeafIndex) {
            continue;
        }
        leaves[i].docks.removeAll(dock);
        if (leaves[i].active == dock) {
            leaves[i].active = leaves[i].docks.isEmpty() ? nullptr : leaves[i].docks.constFirst();
        }
    }

    LayoutLeaf movingLeaf;
    movingLeaf.docks.append(dock);
    movingLeaf.active = dock;
    movingLeaf.area = leaves.at(targetLeafIndex).area;

    LayoutLeaf &targetLeaf = leaves[targetLeafIndex];
    const QRect originalTargetRect = targetLeaf.rect;
    targetLeaf.docks.removeAll(dock);
    if (targetLeaf.docks.isEmpty()) {
        return false;
    }
    targetLeaf.active = targetLeaf.docks.contains(targetDock) ? targetDock
                                                              : targetLeaf.docks.constFirst();

    if (orientation == Qt::Horizontal) {
        const int firstWidth = qMax(80, originalTargetRect.width() / 2);
        targetLeaf.rect
            = QRect(originalTargetRect.topLeft(), QSize(firstWidth, originalTargetRect.height()));
        movingLeaf.rect = QRect(
            originalTargetRect.left() + firstWidth,
            originalTargetRect.top(),
            qMax(80, originalTargetRect.width() - firstWidth),
            originalTargetRect.height());
    } else {
        const int firstHeight = qMax(80, originalTargetRect.height() / 2);
        targetLeaf.rect
            = QRect(originalTargetRect.topLeft(), QSize(originalTargetRect.width(), firstHeight));
        movingLeaf.rect = QRect(
            originalTargetRect.left(),
            originalTargetRect.top() + firstHeight,
            originalTargetRect.width(),
            qMax(80, originalTargetRect.height() - firstHeight));
    }
    leaves.append(movingLeaf);

    for (int i = leaves.size() - 1; i >= 0; i--) {
        if (leaves.at(i).docks.isEmpty() || leaves.at(i).rect.isEmpty()) {
            leaves.removeAt(i);
        }
    }
    if (leaves.isEmpty()) {
        return false;
    }

    auto buildTree =
        [&leaves](const QList<int> &indices, auto &&buildTreeRef) -> std::unique_ptr<LayoutNode> {
        auto node = std::make_unique<LayoutNode>();
        QRect bounds;
        for (int index : indices) {
            bounds = bounds.isNull() ? leaves.at(index).rect : bounds.united(leaves.at(index).rect);
        }
        node->rect = bounds;
        if (indices.size() == 1) {
            node->leaf = indices.constFirst();
            return node;
        }

        struct CandidateCut
        {
            Qt::Orientation orientation = Qt::Horizontal;
            QList<int> first;
            QList<int> second;
            int gap = -0x3fffffff;
        };

        auto bestCut = CandidateCut{};
        auto consider = [&](Qt::Orientation splitOrientation) {
            QList<int> sorted = indices;
            std::sort(sorted.begin(), sorted.end(), [&](int a, int b) {
                const QRect ar = leaves.at(a).rect;
                const QRect br = leaves.at(b).rect;
                return splitOrientation == Qt::Horizontal ? ar.center().x() < br.center().x()
                                                          : ar.center().y() < br.center().y();
            });

            for (int split = 1; split < sorted.size(); split++) {
                QList<int> first = sorted.mid(0, split);
                QList<int> second = sorted.mid(split);
                int firstMax = std::numeric_limits<int>::min();
                int secondMin = std::numeric_limits<int>::max();
                for (int index : first) {
                    const QRect rect = leaves.at(index).rect;
                    firstMax = qMax(
                        firstMax, splitOrientation == Qt::Horizontal ? rect.right() : rect.bottom());
                }
                for (int index : second) {
                    const QRect rect = leaves.at(index).rect;
                    secondMin = qMin(
                        secondMin, splitOrientation == Qt::Horizontal ? rect.left() : rect.top());
                }

                const int gap = secondMin - firstMax;
                if (gap > bestCut.gap) {
                    bestCut.orientation = splitOrientation;
                    bestCut.first = first;
                    bestCut.second = second;
                    bestCut.gap = gap;
                }
            }
        };
        consider(Qt::Horizontal);
        consider(Qt::Vertical);

        if (bestCut.first.isEmpty() || bestCut.second.isEmpty()) {
            node->leaf = indices.constFirst();
            return node;
        }

        node->orientation = bestCut.orientation;
        node->first = buildTreeRef(bestCut.first, buildTreeRef);
        node->second = buildTreeRef(bestCut.second, buildTreeRef);
        return node;
    };

    QList<int> indices;
    indices.reserve(leaves.size());
    for (int i = 0; i < leaves.size(); i++) {
        indices.append(i);
    }
    auto root = buildTree(indices, buildTree);
    if (!root) {
        return false;
    }

    auto firstLeafIndex = [](const LayoutNode *node) -> int {
        while (node && node->leaf < 0) {
            node = node->first.get();
        }
        return node ? node->leaf : -1;
    };

    QHash<int, IaitoDockWidget *> primaryByLeaf;
    auto primaryForLeaf = [&leaves](int leafIndex) -> IaitoDockWidget * {
        if (leafIndex < 0 || leafIndex >= leaves.size()) {
            return nullptr;
        }
        const LayoutLeaf &leaf = leaves.at(leafIndex);
        return leaf.active ? leaf.active
                           : (leaf.docks.isEmpty() ? nullptr : leaf.docks.constFirst());
    };

    QSet<IaitoDockWidget *> rebuildDocks;
    for (const auto &leaf : std::as_const(leaves)) {
        for (auto *leafDock : leaf.docks) {
            if (leafDock) {
                rebuildDocks.insert(leafDock);
            }
        }
    }
    if (!rebuildDocks.contains(dock) || !rebuildDocks.contains(targetDock)) {
        return false;
    }

    for (auto *leafDock : std::as_const(rebuildDocks)) {
        undockForRedock(backend, mainWindow, leafDock);
    }
    flushNativeDockLayout();

    const int rootLeaf = firstLeafIndex(root.get());
    auto *rootDock = primaryForLeaf(rootLeaf);
    if (!rootDock) {
        return false;
    }

    const Qt::DockWidgetArea rootArea = leaves.at(rootLeaf).area == Qt::NoDockWidgetArea
                                            ? Qt::LeftDockWidgetArea
                                            : leaves.at(rootLeaf).area;
    backend->addDock(rootDock, rootArea);
    rootDock->show();
    primaryByLeaf.insert(rootLeaf, rootDock);

    auto buildStructure = [&](const LayoutNode *node, auto &&buildStructureRef) -> void {
        if (!node || node->leaf >= 0) {
            return;
        }

        const int firstIndex = firstLeafIndex(node->first.get());
        const int secondIndex = firstLeafIndex(node->second.get());
        auto *firstDock = primaryByLeaf.value(firstIndex, nullptr);
        auto *secondDock = primaryForLeaf(secondIndex);
        if (!firstDock || !secondDock) {
            return;
        }

        backend->splitDock(firstDock, secondDock, node->orientation);
        secondDock->show();
        primaryByLeaf.insert(secondIndex, secondDock);
        buildStructureRef(node->first.get(), buildStructureRef);
        buildStructureRef(node->second.get(), buildStructureRef);
    };
    buildStructure(root.get(), buildStructure);
    flushNativeDockLayout();

    for (int i = 0; i < leaves.size(); i++) {
        auto *primary = primaryByLeaf.value(i, nullptr);
        if (!primary) {
            continue;
        }
        for (auto *leafDock : leaves.at(i).docks) {
            if (!leafDock || leafDock == primary) {
                continue;
            }
            backend->tabifyDock(primary, leafDock);
            leafDock->show();
        }
        if (leaves.at(i).active) {
            leaves.at(i).active->show();
            leaves.at(i).active->raise();
        }
    }
    flushNativeDockLayout();

    auto applySizes = [&](const LayoutNode *node, auto &&applySizesRef) -> void {
        if (!node || node->leaf >= 0) {
            return;
        }
        const int firstIndex = firstLeafIndex(node->first.get());
        const int secondIndex = firstLeafIndex(node->second.get());
        auto *firstDock = primaryByLeaf.value(firstIndex, nullptr);
        auto *secondDock = primaryByLeaf.value(secondIndex, nullptr);
        if (firstDock && secondDock) {
            const int firstExtent = node->orientation == Qt::Horizontal
                                        ? node->first->rect.width()
                                        : node->first->rect.height();
            const int secondExtent = node->orientation == Qt::Horizontal
                                         ? node->second->rect.width()
                                         : node->second->rect.height();
            backend->resizeDocksTo(
                {firstDock, secondDock}, {firstExtent, secondExtent}, node->orientation);
        }
        applySizesRef(node->first.get(), applySizesRef);
        applySizesRef(node->second.get(), applySizesRef);
    };
    applySizes(root.get(), applySizes);
    flushNativeDockLayout();

    for (auto *leafDock : std::as_const(rebuildDocks)) {
        configureDockWidget(leafDock);
    }

    dock->show();
    dock->raise();
    return !dock->isFloating() && backend->areaOf(dock) != Qt::NoDockWidgetArea;
}

bool DockManager::splitDockRelativeTo(
    IaitoDockWidget *dock,
    IaitoDockWidget *targetDock,
    Qt::Orientation orientation,
    IaitoDockWidget *restoreTabHost)
{
    if (!dock || !targetDock || !restoreTabHost || dock == targetDock) {
        return false;
    }

    if (platformIsMacOS()) {
        return rebuildMacDockLayoutForSplit(dock, targetDock, orientation);
    }

    QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);
    const bool horizontalSplit = orientation == Qt::Horizontal;
    QHash<QDockWidget *, int> preSplitExtent;
    for (auto *sized : dockWidgets) {
        if (sized && !sized->isFloating() && sized->isVisible()
            && backend->areaOf(sized) != Qt::NoDockWidgetArea) {
            preSplitExtent.insert(sized, horizontalSplit ? sized->width() : sized->height());
        }
    }
    const int anchorExtent
        = preSplitExtent
              .value(targetDock, horizontalSplit ? targetDock->width() : targetDock->height());

    // splitDockWidget() tabifies instead of splitting when the anchor is in a
    // tab group, so temporarily park the other tabs before the split and restore
    // them afterwards.
    QList<QDockWidget *> targetTabGroup;
    QList<bool> targetTabWasVisible;
    const QList<QDockWidget *> targetTabSiblings = backend->tabifiedWith(targetDock);
    targetTabGroup.reserve(targetTabSiblings.size());
    targetTabWasVisible.reserve(targetTabSiblings.size());
    for (auto *tab : targetTabSiblings) {
        if (!tab || tab == dock || tab == targetDock) {
            continue;
        }
        targetTabGroup.append(tab);
        targetTabWasVisible.append(tab->isVisible());
        undockForRedock(backend, mainWindow, tab);
    }

    undockForRedock(backend, mainWindow, dock);
    dock->show();

    if (!targetDock->isVisible()) {
        targetDock->show();
    }
    targetDock->raise();
    backend->splitDock(targetDock, dock, orientation);

    if (backend->tabifiedWith(targetDock).contains(dock)) {
        const Qt::Orientation cross = orientation == Qt::Horizontal ? Qt::Vertical : Qt::Horizontal;
        undockForRedock(backend, mainWindow, dock);
        backend->splitDock(targetDock, dock, cross);
        undockForRedock(backend, mainWindow, dock);
        backend->splitDock(targetDock, dock, orientation);
    }
    dock->show();

    const bool splitDegradedToTab = backend->tabifiedWith(targetDock).contains(dock);
    if (splitDegradedToTab) {
        undockForRedock(backend, mainWindow, dock);
    }

    for (int i = 0; i < targetTabGroup.size(); i++) {
        auto *tab = targetTabGroup.at(i);
        backend->tabifyDock(restoreTabHost, tab);
        if (targetTabWasVisible.value(i)) {
            tab->show();
        } else {
            tab->hide();
        }
    }
    targetDock->show();
    targetDock->raise();

    if (splitDegradedToTab) {
        dock->show();
        return false;
    }

    QList<QDockWidget *> resizeTargets;
    QList<int> resizeExtents;
    const int splitShare = qMax(50, anchorExtent / 2);
    for (auto *sized : dockWidgets) {
        if (!sized || sized->isFloating() || !sized->isVisible()
            || backend->areaOf(sized) == Qt::NoDockWidgetArea) {
            continue;
        }
        resizeTargets.append(sized);
        resizeExtents.append(
            sized == targetDock || sized == dock
                ? splitShare
                : preSplitExtent.value(sized, horizontalSplit ? sized->width() : sized->height()));
    }
    if (!resizeTargets.isEmpty()) {
        backend->resizeDocksTo(resizeTargets, resizeExtents, orientation);
    }
    return !dock->isFloating() && backend->areaOf(dock) != Qt::NoDockWidgetArea;
}

bool DockManager::closeCurrentTab()
{
    for (QWidget *widget = QApplication::focusWidget(); widget; widget = widget->parentWidget()) {
        if (auto *tabBar = qobject_cast<QTabBar *>(widget)) {
            if (!isMainDockTabBar(tabBar)) {
                continue;
            }
            closeDockTab(tabBar, tabBar->currentIndex());
            return true;
        }
        if (auto *dock = qobject_cast<IaitoDockWidget *>(widget)) {
            if (!dockWidgets.contains(dock)) {
                continue;
            }
            dock->hide();
            requestUpdateTabBars();
            return true;
        }
    }
    return false;
}

bool DockManager::selectCurrentPanelTab(int index)
{
    if (index < 0 || dockTabDragActive) {
        return false;
    }
    // Expanded panels temporarily hide their sibling tabs. Restore the group
    // to resolve its visual order, then expand the newly selected panel again.
    const bool wasMaximized = !maximizedLayoutState.isEmpty();
    restoreMaximizedPanel();
    QPointer<IaitoDockWidget> dock = activeDock;
    if (!dock || dock->isHidden()) {
        dock = dockForWidget(QApplication::focusWidget());
    }

    if (wasMaximized) {
        flushNativeDockLayout();
    }
    IaitoDockWidget *target = nullptr;
    if (dock && !dock->isHidden()) {
        for (auto *tabBar : backend->dockTabBars()) {
            if (!isMainDockTabBar(tabBar) || index >= tabBar->count()) {
                continue;
            }
            for (int i = 0; i < tabBar->count(); ++i) {
                if (dockForDockTab(tabBar, i) == dock) {
                    target = dockForDockTab(tabBar, index);
                    break;
                }
            }
            if (target) {
                target->raiseMemoryWidget();
                setActiveDock(target);
                break;
            }
        }
    }
    if (wasMaximized) {
        toggleCurrentPanelMaximized();
    }
    return target != nullptr;
}

bool DockManager::focusNextFrame(bool forward)
{
    if (dockTabDragActive) {
        return false;
    }
    const bool wasMaximized = !maximizedLayoutState.isEmpty();
    restoreMaximizedPanel();
    QPointer<IaitoDockWidget> current = activeDock;
    if (!current || current->isHidden()) {
        current = dockForWidget(QApplication::focusWidget());
    }
    if (wasMaximized) {
        flushNativeDockLayout();
    }

    struct Frame
    {
        IaitoDockWidget *panel;
        QRect rect;
    };
    QList<Frame> frames;
    for (auto *dock : dockWidgets) {
        // Inactive tabs are parked offscreen by Qt. Only the selected panel
        // represents a frame; floating windows are outside the main layout.
        if (dock->isFloating() || dock->parentWidget() != mainWindow || !dock->isEnabled()
            || dock->visibleRegion().isEmpty()) {
            continue;
        }
        QRect rect = dock->geometry();
        for (auto *tabBar : backend->dockTabBars()) {
            if (isMainDockTabBar(tabBar) && dockForDockTab(tabBar, tabBar->currentIndex()) == dock) {
                // Include the tab bar so tabbed and standalone frames in the
                // same row sort together regardless of their content offset.
                rect = rect.united(tabBar->geometry());
                break;
            }
        }
        frames.append({dock, rect});
    }
    std::stable_sort(frames.begin(), frames.end(), [](const Frame &a, const Frame &b) {
        return a.rect.top() == b.rect.top() ? a.rect.left() < b.rect.left()
                                            : a.rect.top() < b.rect.top();
    });

    QPointer<IaitoDockWidget> target;
    QPointer<QWidget> focus;
    if (!frames.isEmpty()) {
        int index = -1;
        for (int i = 0; i < frames.size(); ++i) {
            if (frames.at(i).panel == current) {
                index = i;
                break;
            }
        }
        const int next = index < 0 ? (forward ? 0 : frames.size() - 1)
                                   : (index + (forward ? 1 : frames.size() - 1)) % frames.size();
        target = frames.at(next).panel;
        focus = target->focusWidget();
        target->raiseMemoryWidget();
        setActiveDock(target);
    }
    if (wasMaximized) {
        toggleCurrentPanelMaximized();
    }
    if (target) {
        target->activateWindow();
        if (focus && focus->isEnabled() && focus->isVisibleTo(target)) {
            focus->setFocus(Qt::ShortcutFocusReason);
            if (maximizedDock == target) {
                maximizedFocusWidget = focus;
            }
        }
    }
    return target != nullptr;
}

IaitoDockWidget *DockManager::dockForWidget(QWidget *widget) const
{
    for (; widget; widget = widget->parentWidget()) {
        if (auto *tabBar = qobject_cast<QTabBar *>(widget)) {
            if (isMainDockTabBar(tabBar)) {
                return dockForDockTab(tabBar, tabBar->currentIndex());
            }
        }
        if (auto *dock = qobject_cast<IaitoDockWidget *>(widget)) {
            if (dockWidgets.contains(dock)) {
                return dock;
            }
        }
    }
    return nullptr;
}

QByteArray DockManager::saveState() const
{
    // Maximization is temporary: saved layouts retain the tiled arrangement.
    return maximizedLayoutState.isEmpty() ? backend->saveState() : maximizedLayoutState;
}

bool DockManager::toggleCurrentPanelMaximized()
{
    if (!maximizedLayoutState.isEmpty()) {
        restoreMaximizedPanel();
        return true;
    }
    if (dockTabDragActive) {
        return false;
    }
    IaitoDockWidget *dock = activeDock;
    if (!dock || dock->isHidden()) {
        dock = dockForWidget(QApplication::focusWidget());
    }
    if (!dock || dock->isHidden()) {
        return false;
    }

    QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);
    maximizedLayoutState = backend->saveState();
    maximizedDock = dock;
    QWidget *focus = QApplication::focusWidget();
    maximizedFocusWidget = focus && (focus == dock || dock->isAncestorOf(focus)) ? focus : nullptr;
    maximizedDockMaximumSize = dock->maximumSize();
    dock->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);

    const bool wasAnimated = mainWindow->isAnimated();
    mainWindow->setAnimated(false);
    if (dock->isFloating()) {
        backend->setDockFloating(dock, false);
    }
    if (backend->areaOf(dock) == Qt::NoDockWidgetArea) {
        backend->addDock(dock, Qt::TopDockWidgetArea);
    }
    for (auto *other : dockWidgets) {
        if (other != dock && !other->isFloating()) {
            other->hide();
        }
    }
    dock->raiseMemoryWidget();
    if (maximizedFocusWidget) {
        maximizedFocusWidget->setFocus(Qt::ShortcutFocusReason);
    }
    setActiveDock(dock);
    mainWindow->setAnimated(wasAnimated);
    requestUpdateTabBars();
    return true;
}

bool DockManager::maximizedPanelVisibilityChanged(const IaitoDockWidget *dock) const
{
    return !maximizedLayoutState.isEmpty()
           && (dock == maximizedDock.data() ? dock->isHidden()
                                            : !dock->isHidden() && !dock->isFloating());
}

void DockManager::restoreMaximizedPanel()
{
    if (maximizedLayoutState.isEmpty()) {
        return;
    }
    QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);
    const QByteArray state = maximizedLayoutState;
    const QPointer<IaitoDockWidget> dock = maximizedDock;
    const QPointer<QWidget> focus = maximizedFocusWidget;
    const bool closedMaximizedDock = dock && dock->isHidden();
    QList<QPointer<IaitoDockWidget>> openedDocks;
    for (auto *other : dockWidgets) {
        if (other != dock && maximizedPanelVisibilityChanged(other)) {
            openedDocks.append(other);
        }
    }

    maximizedLayoutState.clear();
    maximizedDock.clear();
    maximizedFocusWidget.clear();
    if (dock) {
        dock->setMaximumSize(maximizedDockMaximumSize);
    }
    const bool wasAnimated = mainWindow->isAnimated();
    mainWindow->setAnimated(false);
    backend->restoreState(state);
    mainWindow->setAnimated(wasAnimated);
    if (dock) {
        if (closedMaximizedDock) {
            dock->hide();
        } else if (!dock->isHidden()) {
            dock->raiseMemoryWidget();
            if (focus) {
                focus->setFocus(Qt::ShortcutFocusReason);
            }
            setActiveDock(dock);
        }
    }
    for (const auto &opened : openedDocks) {
        if (opened) {
            opened->show();
            opened->raise();
        }
    }
    requestUpdateTabBars();
}

IaitoDockWidget *DockManager::dockForDockTab(QTabBar *tabBar, int index) const
{
    if (!tabBar || index < 0 || index >= tabBar->count()) {
        return nullptr;
    }

    // QMainWindow owns tabData: Qt 5/6 store the dock's QWidget address as a
    // quintptr and use it to preserve the active tab during layout changes and
    // saveState(). Read it without overwriting it or guessing from tab titles.
    const quintptr dockId = tabBar->tabData(index).value<quintptr>();
    for (auto *dock : dockWidgets) {
        if (reinterpret_cast<quintptr>(static_cast<QWidget *>(dock)) == dockId) {
            return dock;
        }
    }
    return nullptr;
}

IaitoDockWidget *DockManager::dockForDockDragHandle(QWidget *handle) const
{
    if (!handle || !handle->property(dockDragHandleTitleBarProperty).toBool()) {
        return nullptr;
    }

    for (QWidget *widget = handle; widget; widget = widget->parentWidget()) {
        if (auto *dock = qobject_cast<IaitoDockWidget *>(widget)) {
            return dockWidgets.contains(dock) ? dock : nullptr;
        }
    }
    return nullptr;
}

bool DockManager::showDockHandleContextMenu(QWidget *handle, const QPoint &globalPos)
{
    auto *dock = dockForDockDragHandle(handle);
    if (!dock || (!dock->isFloating() && !backend->tabifiedWith(dock).isEmpty())) {
        return false;
    }
    clearDockDrag();
    showDockContextMenu(handle, dock, globalPos);
    return true;
}

bool DockManager::maybeStartDockHandleDrag(QWidget *handle, QMouseEvent *event)
{
    if (!handle || !event || !dockDragWidget || dockDragTabBar) {
        return false;
    }
    if (!(event->buttons() & Qt::LeftButton)) {
        return false;
    }

    const QPoint globalPos = mouseEventGlobalPos(event);
    const int dragDistance = (globalPos - dockDragStartGlobalPos).manhattanLength();
    if (dragDistance < QApplication::startDragDistance()) {
        return false;
    }

    if (dockDragWidget != dockForDockDragHandle(handle)) {
        return false;
    }

    startDockWidgetDrag(dockDragWidget, globalPos, dockDragOffset);
    return true;
}

bool DockManager::maybeStartDockTabDrag(QTabBar *tabBar, QMouseEvent *event)
{
    if (!tabBar || !event || dockDragTabBar != tabBar || !dockDragWidget) {
        return false;
    }
    if (!(event->buttons() & Qt::LeftButton)) {
        return false;
    }

    const QPoint globalPos = mouseEventGlobalPos(event);
    const int dragDistance = (globalPos - dockDragStartGlobalPos).manhattanLength();
    if (dragDistance < QApplication::startDragDistance()) {
        return false;
    }

    const QPoint localPos = tabBar->mapFromGlobal(globalPos);
    const QPoint delta = globalPos - dockDragStartGlobalPos;
    if (tabBar->rect().contains(localPos) && qAbs(delta.x()) >= qAbs(delta.y())) {
        return false;
    }

    IaitoDockWidget *dock = dockDragWidget.data();
    if (!dock) {
        return false;
    }

    if (auto *button = dockTabCloseButton(tabBar)) {
        button->hide();
    }

    startDockWidgetDrag(
        dock, globalPos, QPoint(qMin(dock->width() / 2, 120), qMin(tabBar->height(), 24)));
    return true;
}

void DockManager::startDockWidgetDrag(
    IaitoDockWidget *dock, const QPoint &globalPos, const QPoint &offset)
{
    if (!dock) {
        return;
    }

    restoreMaximizedPanel();
    dockTabDragActive = true;
    dockDragOffset = offset;
    updateDropOverlay(globalPos);
}

bool DockManager::updateDockTabDrag(QMouseEvent *event)
{
    if (!dockTabDragActive || !event || !dockDragWidget) {
        return false;
    }

    const QPoint globalPos = mouseEventGlobalPos(event);
    // The real window is never moved during the drag: only the colored overlay
    // tracks the cursor. Wayland forbids apps from repositioning top-level
    // windows, so moving a floating dock to follow the cursor silently fails;
    // the drop is computed from the cursor position regardless.
    updateDropOverlay(globalPos);

    if (!(event->buttons() & Qt::LeftButton)) {
        finishDockTabDrag(globalPos);
    }
    return true;
}

DockDropPlan DockManager::computeDropPlan(const QPoint &globalPos) const
{
    DockDropPlan plan;
    IaitoDockWidget *draggedDock = dockDragWidget.data();

    // Hit-test in main-window-local coordinates via Qt's own childAt(): absolute
    // (global) coordinates are unreliable on Wayland because the app doesn't know
    // its window's screen position, which made the central panel un-hittable and
    // drops land unpredictably. The preview region is in preview-host-local
    // coordinates for the same reason (the overlay is a child of that panel).
    const QPoint mainLocal = mainWindow->mapFromGlobal(globalPos);
    const bool insideWindow = mainWindow->rect().contains(mainLocal);

    IaitoDockWidget *hoverDock = nullptr;
    IaitoDockWidget *currentTabDock = nullptr;
    IaitoDockWidget *target = nullptr;
    bool viaTabBar = false;
    if (insideWindow) {
        for (QWidget *w = mainWindow->childAt(mainLocal); w; w = w->parentWidget()) {
            if (auto *tabBar = qobject_cast<QTabBar *>(w)) {
                if (isMainDockTabBar(tabBar)) {
                    int index = tabBar->currentIndex();
                    auto *comboBar = dockTabComboBar(tabBar);
                    if (!(comboBar && comboBar->isVisible())) {
                        const int hovered = tabBar->tabAt(tabBar->mapFromGlobal(globalPos));
                        if (hovered >= 0) {
                            index = hovered;
                        }
                    }
                    currentTabDock = dockForDockTab(tabBar, tabBar->currentIndex());
                    hoverDock = dockForDockTab(tabBar, index);
                    target = hoverDock;
                    viaTabBar = true;
                }
                break;
            }
            if (auto *dock = qobject_cast<IaitoDockWidget *>(w)) {
                if (dockWidgets.contains(dock)) {
                    hoverDock = dock;
                    target = dock;
                }
                break;
            }
        }
    }

    IaitoDockWidget *visibleTabHost = currentTabDock && currentTabDock->isVisible() ? currentTabDock
                                                                                    : nullptr;
    if (target && (target->isVisible() || (viaTabBar && visibleTabHost))) {
        IaitoDockWidget *previewHost = target->isVisible() ? target : visibleTabHost;
        const int w = previewHost->width();
        const int h = previewHost->height();
        plan.previewHost = previewHost;
        if (viaTabBar) {
            const bool sameGroup = draggedDock
                                   && (target == draggedDock
                                       || (!draggedDock->isFloating()
                                           && backend->tabifiedWith(draggedDock).contains(target)));
            if (!sameGroup) {
                plan.target = target;
                plan.kind = DockDropKind::Tabify;
                plan.region = QRect(0, 0, w, h);
            }
            return plan;
        }

        const QPoint tl = previewHost->mapFrom(mainWindow, mainLocal);
        plan.kind = dockDropKindForPoint(tl, previewHost->size());
        plan.region = dockDropPreviewRegion(plan.kind, previewHost->size());

        const bool isSplit = plan.kind == DockDropKind::SplitLeft
                             || plan.kind == DockDropKind::SplitRight
                             || plan.kind == DockDropKind::SplitTop
                             || plan.kind == DockDropKind::SplitBottom;
        if (!draggedDock) {
            plan.target = target;
            return plan;
        }

        const QList<QDockWidget *> tabGroup = backend->tabifiedWith(draggedDock);
        const bool sameGroup = target == draggedDock
                               || (!draggedDock->isFloating() && tabGroup.contains(target));
        if (!sameGroup) {
            plan.target = target;
            return plan;
        }

        if (!isSplit) {
            plan.kind = DockDropKind::None;
            plan.region = QRect();
            return plan;
        }

        for (auto *candidate : tabGroup) {
            auto *dock = qobject_cast<IaitoDockWidget *>(candidate);
            if (dock && dock != draggedDock && dockWidgets.contains(dock) && !dock->isFloating()) {
                plan.target = dock;
                return plan;
            }
        }

        plan.kind = DockDropKind::None;
        plan.region = QRect();
        return plan;
    }

    // Inside the window but over no panel (e.g. a gap): tabify into the largest
    // visible docked panel so the layout stays one connected tree.
    if (insideWindow) {
        IaitoDockWidget *largest = nullptr;
        qint64 bestArea = 0;
        for (auto *dock : dockWidgets) {
            if (!dock || dock == draggedDock || !dock->isVisible() || dock->isFloating()) {
                continue;
            }
            const qint64 area = qint64(dock->width()) * dock->height();
            if (area > bestArea) {
                bestArea = area;
                largest = dock;
            }
        }
        if (largest) {
            plan.target = largest;
            plan.previewHost = largest;
            plan.kind = DockDropKind::Tabify;
            plan.region = QRect(0, 0, largest->width(), largest->height());
            return plan;
        }
    }

    // Dropped outside the window entirely: tear off as a floating window.
    plan.kind = DockDropKind::Float;
    return plan;
}

void DockManager::updateDropOverlay(const QPoint &globalPos)
{
    const DockDropPlan plan = computeDropPlan(globalPos);
    if (!plan.previewHost || plan.region.isEmpty() || plan.kind == DockDropKind::None
        || plan.kind == DockDropKind::Float) {
        if (dropOverlay) {
            dropOverlay->hide();
        }
        return;
    }
    const bool topLevel = platformIsMacOS();
    if (!dropOverlay) {
        // In top-level mode the Qt::Tool flags make it a real window; the main
        // window is its owner only (for cleanup), not its visual parent.
        QWidget *owner = topLevel ? static_cast<QWidget *>(mainWindow)
                                  : static_cast<QWidget *>(plan.previewHost);
        dropOverlay = new DockDropOverlay(owner, topLevel);
    }

    if (topLevel) {
        // Position the frameless overlay window in global coordinates over the
        // target region (see DockDropOverlay for why macOS needs a real window).
        const QRect region(plan.previewHost->mapToGlobal(plan.region.topLeft()), plan.region.size());
        dropOverlay->setGeometry(region);
    } else {
        // Child of the preview host; the region is already in that panel's local
        // coordinates, so there is no global-coordinate math (unreliable on
        // Wayland). Repaint the old host when moving to scrub any residue.
        QWidget *prevHost = dropOverlay->parentWidget();
        if (prevHost != plan.previewHost) {
            dropOverlay->setParent(plan.previewHost);
            if (prevHost) {
                prevHost->update();
            }
        }
        dropOverlay->setGeometry(plan.region);
    }
    dropOverlay->show();
    dropOverlay->raise();
}

void DockManager::finishDockTabDrag(const QPoint &globalPos)
{
    IaitoDockWidget *dock = dockDragWidget.data();
    if (dropOverlay) {
        dropOverlay->hide();
    }
    if (!dock) {
        clearDockDrag();
        return;
    }

    const DockDropPlan plan = computeDropPlan(globalPos);
    IaitoDockWidget *targetDock = plan.target;

    // Dropped on its own area or nothing actionable: leave the panel as it is.
    if (plan.kind == DockDropKind::None) {
        configureDockWidget(dock);
        dock->show();
        dock->raise();
        clearDockDrag();
        requestUpdateTabBars();
        return;
    }

    const bool isSplit = plan.kind == DockDropKind::SplitLeft
                         || plan.kind == DockDropKind::SplitRight
                         || plan.kind == DockDropKind::SplitTop
                         || plan.kind == DockDropKind::SplitBottom;
    bool dockPlaced = false;

    if (targetDock && targetDock != dock && (plan.kind == DockDropKind::Tabify || isSplit)) {
        if (!targetDock->isVisible()) {
            targetDock->show();
            targetDock->raise();
        }
        if (plan.kind == DockDropKind::Tabify) {
            QScopedValueRollback<bool> relayoutGuard(dockRelayoutInProgress, true);
            undockForRedock(backend, mainWindow, dock);
            backend->tabifyDock(targetDock, dock);
            dockPlaced = !dock->isFloating() && backend->areaOf(dock) != Qt::NoDockWidgetArea;
        } else {
            const Qt::Orientation orientation = (plan.kind == DockDropKind::SplitLeft
                                                 || plan.kind == DockDropKind::SplitRight)
                                                    ? Qt::Horizontal
                                                    : Qt::Vertical;
            dockPlaced = splitDockRelativeTo(dock, targetDock, orientation, targetDock);
        }
    }

    if (!dockPlaced) {
        // Tear off (or recover a failed placement) as a floating window, and make
        // sure it is actually visible so the panel is never lost.
        backend->setDockFloating(dock, true);
        if (dock->size().isEmpty()) {
            dock->resize(480, 360);
        }
        dock->move(globalPos - dockDragOffset);
    }
    configureDockWidget(dock);
    if (targetDock && targetDock != dock) {
        configureDockWidget(targetDock);
    }
    dock->show();
    dock->raise();
    if (dock->isFloating()) {
        dock->activateWindow();
    }

    clearDockDrag();
    refreshNativeDockLayout();
    requestUpdateTabBars();
    emit layoutMutated();
}

void DockManager::clearDockDrag()
{
    const bool wasDragging = dockTabDragActive;
    if (dropOverlay) {
        dropOverlay->hide();
    }
    if (dockDragHandle && QWidget::mouseGrabber() == dockDragHandle) {
        dockDragHandle->releaseMouse();
    }
    dockDragTabBar.clear();
    dockDragHandle.clear();
    dockDragWidget.clear();
    dockDragStartGlobalPos = QPoint();
    dockDragOffset = QPoint();
    dockTabDragActive = false;
    // macOS doesn't always repaint the regions a drop just reshuffled (panels
    // reparented and shown/hidden), leaving grey holes. Force a repaint once the
    // drag concludes; harmless on the no-op (cancel) paths.
    if (wasDragging && platformIsMacOS() && mainWindow) {
        mainWindow->update();
    }
}

bool DockManager::handleEvent(QObject *watched, QEvent *event)
{
    if ((mainWindow->isMobileUI() || touchTheme()) && event->type() == QEvent::ContextMenu) {
        if (auto *tabBar = qobject_cast<QTabBar *>(watched)) {
            auto *context = static_cast<QContextMenuEvent *>(event);
            if (showTouchDockTabMenu(tabBar, tabBar->tabAt(context->pos()), context->globalPos())) {
                context->accept();
                return true;
            }
        }
    }
    if (mainWindow->isMobileUI()) {
        if ((watched == mainWindow || qobject_cast<QTabBar *>(watched))
            && (event->type() == QEvent::Show || event->type() == QEvent::Resize
                || event->type() == QEvent::LayoutRequest)) {
            requestUpdateTabBars();
        }
        return false;
    }
    if (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress) {
        if (auto *dock = dockForWidget(qobject_cast<QWidget *>(watched))) {
            setActiveDock(dock);
        }
    }
    if (watched == activeDock || watched == mainWindow) {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::LayoutRequest:
            requestUpdateActiveFrame();
            break;
        default:
            break;
        }
    }
    if (dockTabDragActive) {
        if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            // Cancel the drag and leave the panel exactly where it was.
            clearDockDrag();
            return true;
        }
        if (event->type() == QEvent::MouseMove) {
            if (updateDockTabDrag(static_cast<QMouseEvent *>(event))) {
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            finishDockTabDrag(mouseEventGlobalPos(static_cast<QMouseEvent *>(event)));
            return true;
        }
    }

    if (event->type() == QEvent::ContextMenu) {
        auto *contextEvent = static_cast<QContextMenuEvent *>(event);
        if (auto *widget = qobject_cast<QWidget *>(watched)) {
            for (QWidget *candidate = widget; candidate; candidate = candidate->parentWidget()) {
                if (!candidate->property(dockDragHandleTitleBarProperty).toBool()) {
                    continue;
                }
                if (showDockHandleContextMenu(candidate, contextEvent->globalPos())) {
                    contextEvent->accept();
                    return true;
                }
                break;
            }
        }

        if (auto *dock = qobject_cast<IaitoDockWidget *>(watched)) {
            if (QWidget *titleBar = dock->titleBarWidget()) {
                const QRect titleRect(titleBar->mapToGlobal(QPoint(0, 0)), titleBar->size());
                if (titleRect.contains(contextEvent->globalPos())
                    && (dock->isFloating() || backend->tabifiedWith(dock).isEmpty())) {
                    clearDockDrag();
                    showDockContextMenu(titleBar, dock, contextEvent->globalPos());
                    contextEvent->accept();
                    return true;
                }
            }
        }
    }

    if (auto *tabBar = qobject_cast<QTabBar *>(watched)) {
        auto canHandleDockTabBar = [this, tabBar]() {
            return tabBar->property(dockTabBarConfiguredProperty).toBool()
                   && isMainDockTabBar(tabBar);
        };
        switch (event->type()) {
        case QEvent::Enter:
        case QEvent::HoverEnter:
        case QEvent::HoverMove:
            if (configureDockTabBar(tabBar)) {
                updateDockTabCloseButtons(tabBar);
            }
            break;
        case QEvent::MouseButtonPress: {
            if (!canHandleDockTabBar()) {
                break;
            }
            auto *mouseEvent = static_cast<QMouseEvent *>(event);
            const int index = tabBar->tabAt(mouseEventLocalPos(mouseEvent));
            updateDockTabCloseButtons(tabBar, index);
            if (mouseEvent->button() == Qt::RightButton) {
                clearDockDrag();
                const int menuIndex = index >= 0 ? index : tabBar->currentIndex();
                showDockContextMenu(
                    tabBar, dockForDockTab(tabBar, menuIndex), mouseEventGlobalPos(mouseEvent));
                return true;
            }
            if (mouseEvent->button() == Qt::LeftButton && index >= 0) {
                clearDockDrag();
                dockDragTabBar = tabBar;
                dockDragWidget = dockForDockTab(tabBar, index);
                setActiveDock(dockDragWidget);
                dockDragStartGlobalPos = mouseEventGlobalPos(mouseEvent);
            }
            break;
        }
        case QEvent::MouseMove: {
            // Tabs only switch (click), reorder (native), and reveal the close
            // button on hover until the pointer leaves the tab strip. Then the
            // same custom placement path used by the title-bar grip takes over.
            if (!canHandleDockTabBar()) {
                break;
            }
            auto *mouseEvent = static_cast<QMouseEvent *>(event);
            updateDockTabCloseButtons(tabBar, tabBar->tabAt(mouseEventLocalPos(mouseEvent)));
            if (maybeStartDockTabDrag(tabBar, mouseEvent)) {
                return true;
            }
            break;
        }
        case QEvent::Leave:
            if (canHandleDockTabBar()) {
                updateDockTabCloseButtons(tabBar, -1);
            }
            break;
        case QEvent::MouseButtonRelease:
            if (!canHandleDockTabBar()) {
                break;
            }
            if (dockTabDragActive) {
                finishDockTabDrag(mouseEventGlobalPos(static_cast<QMouseEvent *>(event)));
                return true;
            }
            clearDockDrag();
            updateDockTabCloseButtons(tabBar);
            break;
        case QEvent::Show:
        case QEvent::Resize:
        case QEvent::LayoutRequest: {
            requestUpdateActiveFrame();
            QPointer<QTabBar> guardedTabBar(tabBar);
            QTimer::singleShot(0, this, [this, guardedTabBar]() {
                if (guardedTabBar) {
                    if (updateEmptyDockTabBar(guardedTabBar)) {
                        return;
                    }
                    configureDockTabBar(guardedTabBar);
                }
            });
        } break;
        default:
            break;
        }
    }

    if (auto *handle = qobject_cast<QWidget *>(watched)) {
        if (handle->property(dockDragHandleTitleBarProperty).toBool()) {
            switch (event->type()) {
            case QEvent::MouseButtonPress: {
                auto *mouseEvent = static_cast<QMouseEvent *>(event);
                if (mouseEvent->button() == Qt::RightButton) {
                    if (showDockHandleContextMenu(handle, mouseEventGlobalPos(mouseEvent))) {
                        return true;
                    }
                    break;
                }
                if (mouseEvent->button() == Qt::LeftButton) {
                    clearDockDrag();
                    dockDragWidget = dockForDockDragHandle(handle);
                    dockDragHandle = handle;
                    dockDragStartGlobalPos = mouseEventGlobalPos(mouseEvent);
                    if (dockDragWidget) {
                        dockDragOffset = dockDragStartGlobalPos
                                         - dockDragWidget->mapToGlobal(QPoint(0, 0));
                        handle->grabMouse();
                    } else {
                        dockDragOffset = QPoint();
                    }
                    return dockDragWidget != nullptr;
                }
                break;
            }
            case QEvent::MouseMove:
                if (maybeStartDockHandleDrag(handle, static_cast<QMouseEvent *>(event))) {
                    return true;
                }
                break;
            case QEvent::MouseButtonRelease:
                clearDockDrag();
                break;
            default:
                break;
            }
        }
    }

    return false;
}
