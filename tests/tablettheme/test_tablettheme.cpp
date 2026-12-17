#include "common/Configuration.h"
#include "common/theme/IaitoStyle.h"
#include "common/theme/TouchScrollController.h"
#include "core/MainWindow.h"
#include "dialogs/settings/SettingsDialog.h"
#include "widgets/AddressScrollBar.h"
#include "widgets/DataAnalysisView.h"
#include "widgets/DecompilerTextEdit.h"
#include "widgets/DecompilerWidget.h"
#include "widgets/DisassemblyWidget.h"
#include "widgets/GraphView.h"
#include "widgets/HexWidget.h"
#include "widgets/HexdumpWidget.h"
#include "widgets/ZoomWidget.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QGestureEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLineF>
#include <QListWidget>
#include <QMenu>
#include <QNativeGestureEvent>
#include <QPinchGesture>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStyleOption>
#include <QTabBar>
#include <QTableWidget>
#include <QTapAndHoldGesture>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

#include <limits>

class TabletGraph : public GraphView
{
public:
    TabletGraph()
        : GraphView(nullptr)
    {
        width = height = 2000;
    }
    void drawBlock(QPainter &, GraphBlock &, bool) override {}
};

class TouchDisassembly : public DisassemblyWidget
{
public:
    TouchDisassembly()
        : DisassemblyWidget(nullptr)
    {}
    void showListing(const QList<DisassemblyLine> &listing)
    {
        cachedLines = listing;
        useCachedLines = true;
        refreshDisasm(listing.first().offset);
    }
};

class TabletThemeTests : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QPointingDevice *device = QTest::createTouchDevice();
#else
    QTouchDevice *device = QTest::createTouchDevice();
#endif

    static void selectTheme(const QString &name)
    {
        const auto &themes = Configuration::iaitoInterfaceThemesList();
        for (int i = 0; i < themes.size(); ++i) {
            if (themes.at(i).name == name) {
                Config()->setInterfaceTheme(i);
                return;
            }
        }
        QFAIL("Theme is missing from Appearance settings");
    }

    static void populate(QListWidget &list)
    {
        for (int i = 0; i < 100; ++i) {
            list.addItem(QStringLiteral("Function %1").arg(i));
        }
        list.resize(400, 400);
        list.show();
        QVERIFY(QTest::qWaitForWindowExposed(&list));
    }

    void swipe(QWidget *viewport, const QPoint &delta)
    {
        const QPoint start = viewport->rect().center();
        QTest::touchEvent(viewport, device).press(0, start, viewport);
        for (int step = 1; step <= 6; ++step) {
            QTest::qWait(20);
            QTest::touchEvent(viewport, device).move(0, start + delta * step / 6, viewport);
        }
        QTest::touchEvent(viewport, device).release(0, start + delta, viewport);
    }

    void pinch(QWidget *viewport, qreal scale, const QPoint &pan = QPoint())
    {
        const QPoint center = viewport->rect().center();
        const QPoint first = center - QPoint(40, 0);
        const QPoint second = center + QPoint(40, 0);
        QTest::touchEvent(viewport, device).press(0, first, viewport).press(1, second, viewport);
        for (int step = 1; step <= 8; ++step) {
            QTest::qWait(25);
            const int radius = qRound(40 * (1 + (scale - 1) * step / 8));
            const QPoint movingCenter = center + pan * step / 8;
            QTest::touchEvent(viewport, device)
                .move(0, movingCenter - QPoint(radius, 0), viewport)
                .move(1, movingCenter + QPoint(radius, 0), viewport);
        }
        const int radius = qRound(40 * scale);
        QTest::touchEvent(viewport, device)
            .release(0, center + pan - QPoint(radius, 0), viewport)
            .release(1, center + pan + QPoint(radius, 0), viewport);
    }

    static QWidget *prepareGutter(IaitoDockWidget *dock)
    {
        if (auto *edit = dock->findChild<DecompilerTextEdit *>()) {
            const QString code = QString(300, 'x');
            edit->setDecompiledCode(code, code, false, {QStringLiteral("0x00001000")});
            return edit->findChild<QWidget *>("decompilerFoldArea");
        }
        return dock->findChild<DisassemblyLeftPanel *>();
    }

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName("iaito-tests");
        QCoreApplication::setApplicationName("tablettheme");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        qApp->setStyle(new IaitoStyle);
        Core()->initialize(false);
        Config()->loadInitial();
        Config()->setOutputRedirectionEnabled(false);
    }

    void init() { selectTheme("Tablet"); }
    void cleanup()
    {
        qunsetenv("IAITO_MOBILE_UI");
        selectTheme("Dark");
    }

    void mobileTargetsAcrossThemes()
    {
        qputenv("IAITO_MOBILE_UI", "1");
        for (const QString &theme : {QString("Native"), QString("Dark")}) {
            selectTheme(theme);
            QLineEdit address;
            QComboBox selector;
            selector.addItem("Functions");
            QPushButton open("Open");
            for (QWidget *widget : QList<QWidget *>{&address, &selector, &open}) {
                widget->ensurePolished();
                QVERIFY(widget->sizeHint().height() >= 44);
            }
            QListWidget list;
            populate(list);
            QVERIFY(list.visualItemRect(list.item(0)).height() >= 44);
            QTableWidget table(2, 2);
            table.ensurePolished();
            QVERIFY(table.rowHeight(0) >= 44);
            QMenu menu;
            auto *action = menu.addAction("Analyze function");
            menu.show();
            QVERIFY(QTest::qWaitForWindowExposed(&menu));
            QVERIFY(menu.actionGeometry(action).height() >= 44);
        }
    }

    void touchTargets()
    {
        QVERIFY(IaitoStyle::instance()->theme().touch);
        QVERIFY(!Configuration::interfaceThemeIsDark("Tablet"));
        QPushButton button("Open");
        QToolButton tool;
        QCheckBox check("Enable analysis");
        QComboBox combo;
        combo.addItem("Automatic");
        QSpinBox spin;
        QTabBar tabs;
        tabs.addTab("Disassembly");
        for (QWidget *widget : QList<QWidget *>{&button, &tool, &check, &combo, &spin, &tabs}) {
            widget->ensurePolished();
            QVERIFY2(widget->sizeHint().height() >= 48, widget->metaObject()->className());
        }
        spin.resize(spin.sizeHint());
        QStyleOptionSpinBox option;
        option.initFrom(&spin);
        const QRect up
            = spin.style()->subControlRect(QStyle::CC_SpinBox, &option, QStyle::SC_SpinBoxUp, &spin);
        const QRect down
            = spin.style()
                  ->subControlRect(QStyle::CC_SpinBox, &option, QStyle::SC_SpinBoxDown, &spin);
        QVERIFY(up.width() >= 48 && up.height() >= 48);
        QVERIFY(down.width() >= 48 && down.height() >= 48);
        QVERIFY(!up.intersects(down));
        QTest::mouseClick(&spin, Qt::LeftButton, Qt::NoModifier, up.center());
        QCOMPARE(spin.value(), 1);
        QTest::mouseClick(&spin, Qt::LeftButton, Qt::NoModifier, down.center());
        QCOMPARE(spin.value(), 0);

        QListWidget list;
        populate(list);
        QVERIFY(list.visualItemRect(list.item(0)).height() >= 48);
        QTableWidget table(2, 2);
        table.ensurePolished();
        QVERIFY(table.rowHeight(0) >= 48);
        QMenu menu;
        auto *action = menu.addAction("Analyze function");
        menu.show();
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QVERIFY(menu.actionGeometry(action).height() >= 48);
    }

    void readableComboPopups()
    {
        qputenv("IAITO_MOBILE_UI", "1");
        for (const QString &theme : {QString("Native"), QString("Light"), QString("Tablet")}) {
            selectTheme(theme);
            for (bool editable : {false, true}) {
                QComboBox combo;
                combo.setEditable(editable);
                combo.addItems({"Light", "Dark", "A longer interface theme name"});
                combo.resize(65, 48);
                combo.show();
                QVERIFY(QTest::qWaitForWindowExposed(&combo));
                combo.showPopup();
                auto *view = combo.view();
                QVERIFY(QTest::qWaitForWindowExposed(view));
                const int textWidth = combo.fontMetrics().horizontalAdvance(combo.itemText(2));
                QVERIFY(view->viewport()->width() >= textWidth);
                QVERIFY(combo.screen()->availableGeometry().contains(view->window()->geometry()));
                QVERIFY(view->visualRect(view->model()->index(0, 0)).height() >= 44);
                QSignalSpy activated(&combo, QOverload<int>::of(&QComboBox::activated));
                const QPoint position = view->visualRect(view->model()->index(1, 0)).center();
                QTest::touchEvent(view->viewport(), device).press(0, position, view->viewport());
                QTest::touchEvent(view->viewport(), device).release(0, position, view->viewport());
                QTRY_COMPARE(combo.currentIndex(), 1);
                QCOMPARE(activated.size(), 1);
                QVERIFY(!view->isVisible());
            }
        }
    }

    void touchScrollingAcrossThemes()
    {
        selectTheme("Dark");
        QListWidget list;
        populate(list);
        const bool acceptsTouch = list.viewport()->testAttribute(Qt::WA_AcceptTouchEvents);
        const auto properties = QScroller::scroller(list.viewport())->scrollerProperties();
        QScrollArea existing;
        existing.ensurePolished();
        QScroller::grabGesture(existing.viewport(), QScroller::TouchGesture);
        const auto existingGesture = QScroller::grabbedGesture(existing.viewport());
        existing.resize(300, 200);
        existing.show();
        QVERIFY(QTest::qWaitForWindowExposed(&existing));
        const auto existingProperties
            = QScroller::scroller(existing.viewport())->scrollerProperties();
        for (const auto &theme : {"Tablet", "Dark", "Native", "Tablet", "Dark"}) {
            selectTheme(theme);
            QCOMPARE(list.verticalScrollMode(), QAbstractItemView::ScrollPerPixel);
            QVERIFY(list.findChild<TouchScrollController *>());
            QVERIFY(list.findChild<TouchTransformController *>());
            QCOMPARE(list.horizontalScrollMode(), QAbstractItemView::ScrollPerPixel);
            QCOMPARE(list.viewport()->testAttribute(Qt::WA_AcceptTouchEvents), acceptsTouch);
            QVERIFY(QScroller::scroller(list.viewport())->scrollerProperties() == properties);
            QCOMPARE(QScroller::grabbedGesture(existing.viewport()), existingGesture);
            QVERIFY(
                QScroller::scroller(existing.viewport())->scrollerProperties()
                == existingProperties);
        }
        existing.hide();
        QCoreApplication::processEvents();
        swipe(list.viewport(), QPoint(0, -100));
        QTRY_VERIFY(list.verticalScrollBar()->value() > 0);
    }

    void tapAndLongPress()
    {
        QListWidget list;
        populate(list);
        list.setContextMenuPolicy(Qt::CustomContextMenu);
        QSignalSpy menus(&list, &QWidget::customContextMenuRequested);
        QSignalSpy clicks(&list, &QAbstractItemView::clicked);
        QWidget *viewport = list.viewport();
        const QPoint tap = list.visualItemRect(list.item(1)).center();
        QTest::touchEvent(viewport, device).press(0, tap, viewport);
        QTest::qWait(40);
        QTest::touchEvent(viewport, device).release(0, tap, viewport);
        QTRY_COMPARE(clicks.size(), 1);
        QCOMPARE(list.currentRow(), 1);
        const QPoint hold = list.visualItemRect(list.item(3)).center();
        QTest::touchEvent(viewport, device).press(0, hold, viewport);
        QTRY_COMPARE_WITH_TIMEOUT(menus.size(), 1, 1800);
        QCOMPARE(menus.at(0).at(0).toPoint(), hold);
        QCOMPARE(list.currentRow(), 3);
        QTest::touchEvent(viewport, device).release(0, hold, viewport);
        QTest::qWait(100);
        QCOMPARE(clicks.size(), 1);
        QCOMPARE(menus.size(), 1);
    }

    void swipeDoesNotActivateOrOpenMenu()
    {
        QListWidget list;
        populate(list);
        list.setContextMenuPolicy(Qt::CustomContextMenu);
        QSignalSpy menus(&list, &QWidget::customContextMenuRequested);
        QSignalSpy clicks(&list, &QAbstractItemView::clicked);
        QWidget *viewport = list.viewport();
        QTest::touchEvent(viewport, device).press(0, QPoint(100, 300), viewport);
        for (int y = 280; y >= 100; y -= 20) {
            QTest::qWait(20);
            QTest::touchEvent(viewport, device).move(0, QPoint(100, y), viewport);
        }
        QTRY_VERIFY(list.verticalScrollBar()->value() > 0);
        QTest::qWait(800);
        QCOMPARE(menus.size(), 0);
        QTest::touchEvent(viewport, device).release(0, QPoint(100, 100), viewport);
        QTest::qWait(100);
        QCOMPARE(clicks.size(), 0);
    }

    void overshootReturnsToRest()
    {
        QScrollArea scroll;
        auto *content = new QLabel("Scroll down");
        content->setFixedSize(400, 2000);
        scroll.setWidget(content);
        scroll.resize(450, 400);
        scroll.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        QWidget *viewport = scroll.viewport();
        const QPoint rest = viewport->pos();
        QTest::touchEvent(viewport, device).press(0, QPoint(100, 100), viewport);
        for (int y = 120; y <= 260; y += 20) {
            QTest::qWait(20);
            QTest::touchEvent(viewport, device).move(0, QPoint(100, y), viewport);
        }
        QTRY_VERIFY(viewport->pos() != rest);
        QTest::touchEvent(viewport, device).release(0, QPoint(100, 260), viewport);
        QTRY_COMPARE_WITH_TIMEOUT(viewport->pos(), rest, 3000);
        QCOMPARE(scroll.verticalScrollBar()->value(), 0);
    }

    void savedThemeKeepsTouchBehavior()
    {
        const QString path = settings.filePath("tablet-copy.theme");
        IaitoStyle::instance()->theme().save(path);
        const Theme copy = Theme::load(path, true);
        QVERIFY(copy.touch);
        QCOMPARE(copy.metrics.controlHeight, 48);
        QVERIFY(!copy.dark);
    }

    void plainTextSwipeUsesPixels()
    {
        QPlainTextEdit edit;
        edit.setPlainText(QStringLiteral("A line of code\n").repeated(1000));
        edit.resize(500, 400);
        edit.show();
        QVERIFY(QTest::qWaitForWindowExposed(&edit));
        swipe(edit.viewport(), QPoint(0, -120));
        QScroller::scroller(edit.viewport())->stop();
        QVERIFY(edit.verticalScrollBar()->value() > 0);
        QVERIFY(edit.verticalScrollBar()->value() < 20);
    }

    void swipePreservesTextCursor()
    {
        QPlainTextEdit edit;
        edit.setPlainText(
            QStringLiteral("A long line of code with several selectable words\n").repeated(1000));
        edit.resize(500, 400);
        edit.show();
        QVERIFY(QTest::qWaitForWindowExposed(&edit));
        QSignalSpy cursorChanges(&edit, &QPlainTextEdit::cursorPositionChanged);
        const QPoint start(150, 200);
        QTest::touchEvent(edit.viewport(), device).press(0, start, edit.viewport());
        QCOMPARE(cursorChanges.size(), 0);
        QTest::touchEvent(edit.viewport(), device).move(0, start + QPoint(5, -3), edit.viewport());
        QVERIFY(!edit.textCursor().hasSelection());
        for (int step = 1; step <= 6; ++step) {
            QTest::qWait(20);
            QTest::touchEvent(edit.viewport(), device)
                .move(0, start + QPoint(5, -20 * step), edit.viewport());
            QVERIFY(!edit.textCursor().hasSelection());
        }
        QTest::touchEvent(edit.viewport(), device)
            .release(0, start + QPoint(5, -120), edit.viewport());
        QTRY_VERIFY(edit.verticalScrollBar()->value() > 0);
        QCOMPARE(cursorChanges.size(), 0);
    }

    void longPressDragSelectsText()
    {
        QPlainTextEdit edit;
        edit.setPlainText(
            QStringLiteral("A long line of code with several selectable words\n").repeated(1000));
        edit.resize(500, 400);
        edit.show();
        QVERIFY(QTest::qWaitForWindowExposed(&edit));
        const QPoint start(50, 60);
        const QPoint end(230, 90);
        QTest::touchEvent(edit.viewport(), device).press(0, start, edit.viewport());
        QTest::qWait(QTapAndHoldGesture::timeout() + 100);
        QTest::touchEvent(edit.viewport(), device).move(0, end, edit.viewport());
        QTest::touchEvent(edit.viewport(), device).release(0, end, edit.viewport());
        QVERIFY(edit.textCursor().hasSelection());
        QCOMPARE(edit.verticalScrollBar()->value(), 0);
        const QString selected = edit.textCursor().selectedText();
        swipe(edit.viewport(), QPoint(0, -120));
        QTRY_VERIFY(edit.verticalScrollBar()->value() > 0);
        QScroller::scroller(edit.viewport())->stop();
        QCOMPARE(edit.textCursor().selectedText(), selected);

        edit.setContextMenuPolicy(Qt::CustomContextMenu);
        QSignalSpy menus(&edit, &QWidget::customContextMenuRequested);
        QTest::touchEvent(edit.viewport(), device).press(0, start, edit.viewport());
        QTRY_COMPARE_WITH_TIMEOUT(menus.size(), 1, 1800);
        QTest::touchEvent(edit.viewport(), device).release(0, start, edit.viewport());
        QCOMPARE(edit.textCursor().selectedText(), selected);

        // A physical mouse still selects immediately, with no hold required.
        QTest::mousePress(edit.viewport(), Qt::LeftButton, Qt::NoModifier, start);
        QMouseEvent move(
            QEvent::MouseMove,
            end,
            edit.viewport()->mapToGlobal(end),
            Qt::NoButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QApplication::sendEvent(edit.viewport(), &move);
        QTest::mouseRelease(edit.viewport(), Qt::LeftButton, Qt::NoModifier, end);
        QVERIFY(edit.textCursor().hasSelection());
    }

    void longPressDragSelectsHex()
    {
        Core()->cmd("o+ malloc://4096");
        HexWidget hex;
        hex.resize(600, 400);
        hex.show();
        QVERIFY(QTest::qWaitForWindowExposed(&hex));
        const QPoint start(220, 70);
        const QPoint end(320, 140);
        QTest::touchEvent(hex.viewport(), device).press(0, start, hex.viewport());
        QTest::qWait(QTapAndHoldGesture::timeout() + 100);
        QTest::touchEvent(hex.viewport(), device).move(0, end, hex.viewport());
        QTest::touchEvent(hex.viewport(), device).release(0, end, hex.viewport());
        QVERIFY(!hex.getSelection().empty);
        const auto selected = hex.getSelection();
        swipe(hex.viewport(), QPoint(0, -120));
        QTRY_VERIFY(hex.findChild<AddressScrollBar *>()->value() > 0);
        QCOMPARE(hex.getSelection().startAddress, selected.startAddress);
        QCOMPARE(hex.getSelection().endAddress, selected.endAddress);
        QVERIFY(hex.property("iaitoHasTouchSelection").toBool());
    }

    void disassemblySwipesKeepContext_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("gutter");
        for (const auto &theme : {"Tablet", "Dark", "Native"}) {
            QTest::newRow(qPrintable(QString(theme) + "-listing")) << QString(theme) << false;
            QTest::newRow(qPrintable(QString(theme) + "-gutter")) << QString(theme) << true;
        }
    }

    void disassemblySwipesKeepContext()
    {
        QFETCH(QString, theme);
        QFETCH(bool, gutter);
        qputenv("IAITO_MOBILE_UI", "1");
        selectTheme(theme);
        Core()->cmd("o+ malloc://4096");
        Core()->setConfig("asm.arch", "arm");
        Core()->setConfig("asm.bits", 64);
        Config()->setConfig("asm.lines", true);
        Config()->setDisassemblyJumpLineWidth(80);
        TouchDisassembly disasm;
        disasm.getSeekable()->setSynchronization(false);
        disasm.resize(390, 650);
        disasm.show();
        QVERIFY(QTest::qWaitForWindowExposed(&disasm));
        QList<DisassemblyLine> listing;
        for (int i = 0; i < 500; ++i) {
            DisassemblyLine line;
            line.offset = 0x100 + i * 4;
            line.text = QStringLiteral("mov x0, 0x400 ; ")
                        + QStringLiteral("long comment ").repeated(30);
            listing.append(line);
        }
        disasm.showListing(listing);
        disasm.getSeekable()->seek(0x110);
        auto *edit = disasm.findChild<QPlainTextEdit *>();
        QVERIFY(edit);
        QWidget *surface = gutter ? disasm.findChild<DisassemblyLeftPanel *>() : edit->viewport();
        QVERIFY(surface && surface->isVisible());
        const RVA selected = disasm.getSeekable()->getOffset();
        edit->horizontalScrollBar()->setValue(0);
        for (const QPoint delta :
             {QPoint(3, -100), QPoint(-3, -120), QPoint(2, 100), QPoint(-2, 80)}) {
            const RVA first = disasm.getLines().first().offset;
            swipe(surface, delta);
            QScroller::scroller(surface)->stop();
            if (delta.y() < 0) {
                QVERIFY(disasm.getLines().first().offset > first);
            } else {
                QVERIFY(disasm.getLines().first().offset < first);
            }
            QCOMPARE(disasm.getSeekable()->getOffset(), selected);
            QCOMPARE(edit->horizontalScrollBar()->value(), 0);
            QVERIFY(!edit->textCursor().hasSelection());
        }
        // Switching between the gutter and text must interrupt the old flick.
        QWidget *other = gutter ? edit->viewport() : disasm.findChild<DisassemblyLeftPanel *>();
        swipe(surface, QPoint(0, -100));
        QVERIFY(QScroller::scroller(surface)->state() != QScroller::Inactive);
        const QPoint start = other->rect().center();
        QTest::touchEvent(other, device).press(0, start, other);
        QCOMPARE(QScroller::scroller(surface)->state(), QScroller::Inactive);
        QTest::touchEvent(other, device).move(0, start - QPoint(0, 40), other);
        QTest::touchEvent(other, device).release(0, start - QPoint(0, 40), other);
        QScroller::scroller(other)->stop();
        QCOMPARE(disasm.getSeekable()->getOffset(), selected);
        disasm.showListing(listing);
        QCOMPARE(edit->horizontalScrollBar()->value(), 0);
        const int tokenPosition = edit->toPlainText().indexOf("0x400");
        QVERIFY(tokenPosition >= 0);
        QTextCursor token(edit->document());
        token.setPosition(tokenPosition + 2);
        const QPoint tap = edit->cursorRect(token).center();
        QTest::touchEvent(edit->viewport(), device).press(0, tap, edit->viewport());
        QCOMPARE(disasm.getSeekable()->getOffset(), selected);
        QTest::touchEvent(edit->viewport(), device).release(0, tap, edit->viewport());
        QCOMPARE(disasm.getSeekable()->getOffset(), RVA(0x400));
    }

    void graphSwipe()
    {
        TabletGraph graph;
        graph.resize(500, 400);
        graph.show();
        QVERIFY(QTest::qWaitForWindowExposed(&graph));
        graph.setViewOffset(QPoint(500, 500));
        const QPoint before = graph.getViewOffset();
        swipe(graph.viewport(), QPoint(-120, -80));
        QTRY_VERIFY(graph.getViewOffset().x() > before.x());
        QTRY_VERIFY(graph.getViewOffset().y() > before.y());
    }

    void hexSwipe()
    {
        Core()->cmd("o+ malloc://4096");
        HexWidget hex;
        hex.resize(600, 400);
        hex.show();
        QVERIFY(QTest::qWaitForWindowExposed(&hex));
        auto *bar = hex.findChild<AddressScrollBar *>();
        QVERIFY(bar);
        const int before = bar->value();
        swipe(hex.viewport(), QPoint(0, -120));
        QTRY_VERIFY(bar->value() > before);
    }

    void swipeTabs()
    {
        QTabBar tabs;
        for (int i = 0; i < 12; ++i) {
            tabs.addTab(QString("Panel %1").arg(i));
        }
        tabs.setUsesScrollButtons(true);
        tabs.resize(500, 52);
        tabs.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        tabs.setCurrentIndex(0);
        QSignalSpy selections(&tabs, &QTabBar::currentChanged);
        const int first = tabs.tabRect(0).left();
        swipe(&tabs, QPoint(-180, 0));
        QCOMPARE(tabs.currentIndex(), 0);
        QTRY_VERIFY(tabs.tabRect(0).left() < first);
        const int scrolled = tabs.tabRect(0).left();
        swipe(&tabs, QPoint(120, 0));
        QTRY_VERIFY(tabs.tabRect(0).left() > scrolled);
        const int beforeVertical = tabs.tabRect(0).left();
        swipe(&tabs, QPoint(0, 100));
        QCOMPARE(tabs.tabRect(0).left(), beforeVertical);
        QCOMPARE(selections.size(), 0);
        QPoint target;
        for (int i = 1; i < tabs.count(); ++i) {
            if (tabs.rect().contains(tabs.tabRect(i))) {
                target = tabs.tabRect(i).center();
                break;
            }
        }
        QVERIFY(!target.isNull());
        const int tapped = tabs.tabAt(target);
        QTest::touchEvent(&tabs, device).press(0, target, &tabs);
        QTest::touchEvent(&tabs, device).release(0, target, &tabs);
        QTRY_COMPARE(tabs.currentIndex(), tapped);
    }

    void pinchTextViews()
    {
        Core()->cmd("o+ malloc://4096");
        Config()->setConfig("asm.lines", true);
        Config()->setDecompilerAutoRefreshEnabled(false);
        MainWindow main;
        main.finalizeOpen();
        QTRY_VERIFY(main.isUiReady());
        main.showNormal();
        main.resize(1024, 768);
        auto *disasm = main.findChild<DisassemblyWidget *>();
        auto *hex = main.findChild<HexdumpWidget *>();
        auto *decompiler = main.findChild<DecompilerWidget *>();
        QVERIFY(disasm && hex && decompiler);
        auto *strings = main.findChild<QAbstractItemView *>("stringsTreeView");
        QVERIFY(strings);
        const QFont listFont = strings->font();
        for (auto *dock : QList<IaitoDockWidget *>{disasm, hex, decompiler}) {
            dock->raiseMemoryWidget();
            QCoreApplication::processEvents();
            QAbstractScrollArea *area
                = dock == hex
                      ? static_cast<QAbstractScrollArea *>(hex->findChild<HexWidget *>())
                      : static_cast<QAbstractScrollArea *>(dock->findChild<QPlainTextEdit *>());
            QVERIFY(area);
            QTRY_VERIFY(area->viewport()->isVisible());
            QVERIFY(area->property("iaitoTextZoom").toBool());
            Config()->setZoomFactor(1.0);
            pinch(area->viewport(), 2.0);
            QTRY_VERIFY(Config()->getZoomFactor() > 1.3);
            QCOMPARE(strings->font(), listFont);
            const qreal enlarged = Config()->getZoomFactor();
            pinch(area->viewport(), 0.5);
            QTRY_VERIFY(Config()->getZoomFactor() < enlarged);
            QCOMPARE(QScroller::scroller(area->viewport())->state(), QScroller::Inactive);
            if (dock == hex) {
                continue;
            }
            Config()->setZoomFactor(1.0);
            QWidget *gutter = prepareGutter(dock);
            QVERIFY(gutter && gutter->isVisible());
            // Spread vertically so both fingers stay inside the narrow column.
            const QPoint center = gutter->rect().center();
            const QPoint radius(0, 30);
            QTest::touchEvent(gutter, device).press(0, center - radius, gutter);
            QTest::touchEvent(gutter, device)
                .move(0, center - radius, gutter)
                .press(1, center + radius, gutter);
            QTest::touchEvent(gutter, device)
                .move(0, center - radius * 2, gutter)
                .move(1, center + radius * 2, gutter);
            QTest::touchEvent(gutter, device)
                .release(0, center - radius * 2, gutter)
                .release(1, center + radius * 2, gutter);
            QCOMPARE(Config()->getZoomFactor(), 2.0);
            QCOMPARE(strings->font(), listFont);
        }
        Config()->setZoomFactor(1.0);
    }

    void trackpadTextViews_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("native");
        for (const auto &theme : {"Tablet", "Native", "Dark"}) {
            QTest::newRow(qPrintable(QString("%1-native").arg(theme))) << QString(theme) << true;
            QTest::newRow(qPrintable(QString("%1-pinch").arg(theme))) << QString(theme) << false;
        }
    }

    void trackpadTextViews()
    {
        QFETCH(QString, theme);
        QFETCH(bool, native);
        selectTheme(theme);
        Core()->cmd("o+ malloc://4096");
        Config()->setConfig("asm.lines", true);
        Config()->setDecompilerAutoRefreshEnabled(false);
        MainWindow main;
        main.finalizeOpen();
        QTRY_VERIFY(main.isUiReady());
        main.showNormal();
        main.resize(1024, 768);
        auto *disasm = main.findChild<DisassemblyWidget *>();
        auto *hex = main.findChild<HexdumpWidget *>();
        auto *decompiler = main.findChild<DecompilerWidget *>();
        QVERIFY(disasm && hex && decompiler);
        auto checkZoom = [&](QAbstractScrollArea *area, QWidget *viewport) {
            QVERIFY(viewport && viewport->isVisible());
            const QPointF center = viewport->rect().center();
            const QPointF global = viewport->mapToGlobal(center.toPoint());
            QPinchGesture gesture;
            gesture.setCenterPoint(global);
            qreal totalScale = 1;
            auto nativeGesture = [&](Qt::NativeGestureType type, qreal value) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 2, 0)
                QNativeGestureEvent event(
                    type,
                    QPointingDevice::primaryPointingDevice(),
                    2,
                    center,
                    center,
                    global,
                    value,
                    {});
#elif QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                QNativeGestureEvent event(
                    type,
                    QPointingDevice::primaryPointingDevice(),
                    center,
                    center,
                    global,
                    value,
                    0,
                    0);
#else
                QNativeGestureEvent event(type, nullptr, center, center, global, value, 0, 0);
#endif
                QApplication::sendEvent(viewport, &event);
                QVERIFY(event.isAccepted());
            };
            auto zoom = [&](qreal scale) {
                if (native) {
                    nativeGesture(Qt::ZoomNativeGesture, scale - 1);
                } else {
                    totalScale *= scale;
                    gesture.setTotalScaleFactor(totalScale);
                    gesture.setScaleFactor(scale);
                    gesture.setChangeFlags(QPinchGesture::ScaleFactorChanged);
                    QGestureEvent event({&gesture});
                    QApplication::sendEvent(viewport, &event);
                    QVERIFY(event.isAccepted(&gesture));
                }
            };
            Config()->setZoomFactor(1.0);
            if (native) {
                nativeGesture(Qt::BeginNativeGesture, 0);
            }
            const int lineHeight = area->fontMetrics().lineSpacing();
            area->horizontalScrollBar()->setValue(0);
            zoom(1.2);
            QVERIFY(qAbs(Config()->getZoomFactor() - 1.2) < 0.001);
            QVERIFY(area->fontMetrics().lineSpacing() > lineHeight);
            if (viewport != area->viewport()) {
                QCOMPARE(area->horizontalScrollBar()->value(), 0);
            }
            zoom(1.2);
            QVERIFY(qAbs(Config()->getZoomFactor() - 1.44) < 0.001);
            zoom(0.5);
            QVERIFY(qAbs(Config()->getZoomFactor() - 0.72) < 0.001);
            zoom(100);
            QCOMPARE(Config()->getZoomFactor(), 4.0);
            zoom(0.001);
            QCOMPARE(Config()->getZoomFactor(), 0.3);
            zoom(std::numeric_limits<qreal>::quiet_NaN());
            QCOMPARE(Config()->getZoomFactor(), 0.3);
            if (native) {
                nativeGesture(Qt::EndNativeGesture, 0);
            }
        };
        for (auto *dock : QList<IaitoDockWidget *>{disasm, hex, decompiler}) {
            dock->raiseMemoryWidget();
            QCoreApplication::processEvents();
            auto *area = dock == hex
                             ? static_cast<QAbstractScrollArea *>(hex->findChild<HexWidget *>())
                             : static_cast<QAbstractScrollArea *>(
                                   dock->findChild<QPlainTextEdit *>());
            QVERIFY(area);
            QTRY_VERIFY(area->viewport()->isVisible());
            // Desktop zoom must work without a style-owned touchscreen scroller.
            delete area->viewport()->findChild<TouchScrollController *>();
            checkZoom(area, area->viewport());
            Config()->setZoomFactor(1.0);
            if (dock != hex) {
                checkZoom(area, prepareGutter(dock));
            }
        }
        Config()->setZoomFactor(1.0);
    }

    void combinedGraphTransform_data()
    {
        QTest::addColumn<QString>("theme");
        for (const auto &theme : {"Tablet", "Native", "Dark"}) {
            QTest::newRow(theme) << QString(theme);
        }
    }

    void combinedGraphTransform()
    {
        QFETCH(QString, theme);
        selectTheme(theme);
        QVERIFY(!qEnvironmentVariableIsSet("IAITO_MOBILE_UI"));
        TabletGraph graph;
        graph.resize(600, 500);
        graph.move(137, 91);
        graph.show();
        QVERIFY(QTest::qWaitForWindowExposed(&graph));
        graph.setViewOffset(QPoint(500, 500));
        const QPoint center = graph.viewport()->rect().center();
        const QPointF anchor = QPointF(graph.getViewOffset()) + center;
        const QPoint pan(-60, -40);
        pinch(graph.viewport(), 2.0, pan);
        QVERIFY(graph.getViewScale() > 1.8);
        const QPointF movedAnchor = QPointF(graph.getViewOffset())
                                    + QPointF(center + pan) / graph.getViewScale();
        QVERIFY2(
            QLineF(anchor, movedAnchor).length() < 5,
            "The content under the moving pinch center must remain anchored");
        auto *transform = graph.viewport()->findChild<TouchTransformController *>();
        QVERIFY(transform && !transform->isActive());
        QCOMPARE(QScroller::scroller(graph.viewport())->state(), QScroller::Inactive);
    }

    void combinedTextTransform()
    {
        selectTheme("Native");
        QPlainTextEdit edit;
        edit.setLineWrapMode(QPlainTextEdit::NoWrap);
        edit.setPlainText((QString(200, QLatin1Char('x')) + '\n').repeated(1000));
        connect(Config(), &Configuration::fontsUpdated, &edit, [&edit]() {
            edit.setFont(Config()->getFont());
        });
        Config()->setZoomFactor(1.0);
        edit.setFont(Config()->getFont());
        TouchScrollController::enableTextZoom(&edit);
        edit.resize(650, 500);
        edit.show();
        QVERIFY(QTest::qWaitForWindowExposed(&edit));
        edit.verticalScrollBar()->setValue(100);
        edit.horizontalScrollBar()->setValue(300);
        const QPoint center = edit.viewport()->rect().center();
        const qreal line = edit.verticalScrollBar()->value()
                           + qreal(center.y()) / edit.fontMetrics().lineSpacing();
        const qreal column = qreal(edit.horizontalScrollBar()->value() + center.x())
                             / edit.fontMetrics().horizontalAdvance('M');
        const QPoint pan(-80, -100);
        pinch(edit.viewport(), 1.6, pan);
        QVERIFY(Config()->getZoomFactor() > 1.4);
        const qreal movedLine = edit.verticalScrollBar()->value()
                                + qreal((center + pan).y()) / edit.fontMetrics().lineSpacing();
        QVERIFY(qAbs(movedLine - line) < 2);
        const qreal movedColumn = qreal(edit.horizontalScrollBar()->value() + (center + pan).x())
                                  / edit.fontMetrics().horizontalAdvance('M');
        QVERIFY(qAbs(movedColumn - column) < 2);
        const int beforePan = edit.verticalScrollBar()->value();
        const qreal beforeZoom = Config()->getZoomFactor();
        pinch(edit.viewport(), 1.0, QPoint(0, -100));
        QCOMPARE(Config()->getZoomFactor(), beforeZoom);
        QVERIFY(edit.verticalScrollBar()->value() > beforePan);
        Config()->setZoomFactor(1.0);
    }

    void transformFingerTransitions()
    {
        QWidget target;
        target.resize(600, 500);
        auto *transform = TouchTransformController::install(&target);
        QSignalSpy transforms(transform, &TouchTransformController::transformed);
        target.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        QTest::touchEvent(&target, device).press(0, QPoint(200, 200), &target);
        QTest::touchEvent(&target, device)
            .move(0, QPoint(200, 200), &target)
            .press(1, QPoint(300, 200), &target);
        QTest::touchEvent(&target, device)
            .move(0, QPoint(170, 180), &target)
            .move(1, QPoint(330, 180), &target);
        QVERIFY(transform->isActive());
        QVERIFY(!transforms.isEmpty());
        const auto values = transforms.last();
        QVERIFY(values[0].toReal() > 1);
        QVERIFY(values[2].toPointF().y() < values[1].toPointF().y());
        QTest::touchEvent(&target, device)
            .release(0, QPoint(170, 180), &target)
            .move(1, QPoint(330, 180), &target);
        QVERIFY(transform->isActive());
        QTest::touchEvent(&target, device).move(1, QPoint(350, 210), &target);
        QCOMPARE(transforms.last()[0].toReal(), qreal(1));
        QCOMPARE(transforms.last()[2].toPointF() - transforms.last()[1].toPointF(), QPointF(20, 30));
        QTest::touchEvent(&target, device).release(1, QPoint(350, 210), &target);
        QVERIFY(!transform->isActive());
        QTest::touchEvent(&target, device)
            .press(0, QPoint(200, 200), &target)
            .press(1, QPoint(300, 200), &target);
        QTest::touchEvent(&target, device)
            .move(0, QPoint(180, 180), &target)
            .move(1, QPoint(320, 180), &target);
        QVERIFY(transform->isActive());
        QTouchEvent cancel(QEvent::TouchCancel, device);
        QApplication::sendEvent(&target, &cancel);
        QVERIFY(!transform->isActive());
        QTest::touchEvent(&target, device)
            .release(0, QPoint(180, 180), &target)
            .release(1, QPoint(320, 180), &target);
        pinch(&target, 1.0, QPoint(0, -40));
        QVERIFY(!transform->isActive());
        QCOMPARE(transforms.last()[0].toReal(), qreal(1));
    }

    void binaryZoomAndPan()
    {
        ZoomView view;
        QVector<ZoomView::BlockEntry> blocks;
        for (int i = 0; i < 4096; ++i) {
            blocks.append({RVA(i), i % 256});
        }
        view.setData(blocks);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy zooms(&view, &ZoomView::blocksChangeRequested);
        QSignalSpy pans(&view, &ZoomView::panRequested);
        pinch(&view, 2.0, QPoint(-60, -40));
        QVERIFY(!zooms.isEmpty());
        QPointF pan;
        for (const auto &values : pans) {
            pan += values[0].toPointF();
        }
        QCOMPARE(pan, QPointF(-60, -40));
    }

    void combinedDataTransform_data()
    {
        QTest::addColumn<bool>("overview");
        QTest::newRow("plot") << false;
        QTest::newRow("overview") << true;
    }

    void combinedDataTransform()
    {
        QFETCH(bool, overview);
        DataAnalysisView view(overview);
        view.domain = {RVA_MAX - 10000, RVA_MAX};
        const DataAnalysis::Range initial{RVA_MAX - 7000, RVA_MAX - 3000};
        view.visibleRange = initial;
        connect(&view, &DataAnalysisView::rangeRequested, &view, [&view](RVA start, RVA end) {
            view.visibleRange = {start, end};
        });
        view.resize(860, 400);
        view.move(137, 91);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        pinch(&view, 2.0);
        const auto zoomOnly = view.visibleRange;
        view.visibleRange = initial;
        pinch(&view, 2.0, QPoint(80, 0));
        QVERIFY(view.visibleRange.size() < initial.size() * 3 / 4);
        QVERIFY(qAbs(qint64(view.visibleRange.size()) - qint64(zoomOnly.size())) < 10);
        if (overview) {
            QVERIFY(view.visibleRange.start > zoomOnly.start + 100);
        } else {
            QVERIFY(view.visibleRange.start < zoomOnly.start - 100);
        }
        QVERIFY(view.visibleRange.start >= view.domain.start);
        QVERIFY(view.visibleRange.end <= view.domain.end);
    }

    void tabletWorkspace()
    {
        Core()->cmd("o+ malloc://4096");
        Core()->cmd("e asm.arch=x86");
        Core()->cmd("e asm.bits=64");
        Core()->cmd("wx " + QStringLiteral("90").repeated(4096));
        MainWindow main;
        main.finalizeOpen();
        main.showNormal();
        main.resize(1280, 800);
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        QTRY_COMPARE(main.width(), 1280);
        auto *disassembly = main.findChild<DisassemblyWidget *>();
        QVERIFY(disassembly);
        disassembly->raiseMemoryWidget();
        QCoreApplication::processEvents();
        main.resize(1280, 800);
        QTRY_COMPARE(main.height(), 800);
        auto *edit = disassembly->findChild<DisassemblyTextEdit *>();
        QVERIFY(edit);
        QVERIFY(edit->findChild<TouchScrollController *>());
        auto *titleBar = disassembly->titleBarWidget();
        QVERIFY(titleBar);
        auto *close = titleBar->findChild<QToolButton *>("dockHandleCloseButton");
        QVERIFY(close);
        QCOMPARE(close->size(), QSize(48, 48));
        QVERIFY(!disassembly->getLines().isEmpty());
        const RVA initial = disassembly->getLines().first().offset;
        QWidget *viewport = edit->viewport();
        QVERIFY(viewport->isVisible());
        swipe(viewport, QPoint(0, -120));
        if (qEnvironmentVariableIsSet("IAITO_TABLET_PREVIEW")) {
            main.grab().save(qEnvironmentVariable("IAITO_TABLET_PREVIEW"));
            SettingsDialog dialog(&main);
            dialog.showSection(SettingsDialog::Section::Appearance);
            dialog.show();
            QCoreApplication::processEvents();
            dialog.grab().save(qEnvironmentVariable("IAITO_TABLET_PREVIEW") + ".settings.png");
        }
        QTRY_VERIFY(disassembly->getLines().first().offset > initial);
        selectTheme("Dark");
        QCOMPARE(QScroller::scroller(viewport)->state(), QScroller::Inactive);
        QCOMPARE(disassembly->titleBarWidget()->height(), 8);
    }
};

QTEST_MAIN(TabletThemeTests)
#include "test_tablettheme.moc"
