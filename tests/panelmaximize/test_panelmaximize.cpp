#include "common/Configuration.h"
#include "common/theme/TouchTabBarController.h"
#include "core/DockManager.h"
#include "core/MainWindow.h"
#include "widgets/IaitoDockWidget.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSettings>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>

class PanelMaximizeTests : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;

#ifdef Q_OS_MACOS
    const Qt::KeyboardModifier panelModifier = Qt::ControlModifier;
#else
    const Qt::KeyboardModifier panelModifier = Qt::MetaModifier;
#endif

    void hideBuiltinPanels(MainWindow &main)
    {
        main.setAnimated(false);
        main.resize(1100, 700);
        for (auto *dock : main.findChildren<IaitoDockWidget *>()) {
            dock->hide();
        }
    }

    IaitoDockWidget *addPanel(MainWindow &main, const QString &name)
    {
        auto *dock = new IaitoDockWidget(&main);
        dock->setObjectName(name);
        dock->setWindowTitle(name);
        dock->setWidget(new QLineEdit(dock));
        dock->widget()->setObjectName(name + "-input");
        main.addWidget(dock);
        main.addDockWidget(Qt::TopDockWidgetArea, dock);
        return dock;
    }

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName("iaito-tests");
        QCoreApplication::setApplicationName("panelmaximize");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Core()->initialize(false);
        qRegisterMetaType<RVA>("RVA");
        Config()->loadInitial();
        Config()->setOutputRedirectionEnabled(false);
        Config()->setDecompilerAutoRefreshEnabled(false);
    }

    void restoreTiledLayout_data()
    {
        QTest::addColumn<int>("key");
        QTest::newRow("return") << int(Qt::Key_Return);
        QTest::newRow("keypad-enter") << int(Qt::Key_Enter);
    }

    void defaultLayoutCanShrink()
    {
        MainWindow main;
        main.setAnimated(false);
        main.resize(1100, 700);
        QVERIFY(QMetaObject::invokeMethod(&main, "on_actionDefault_triggered"));
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        main.resize(1100, 200);
        QTRY_COMPARE(main.height(), 200);
        QVERIFY(main.minimumSizeHint().height() <= 200);

        // Resizing back must still give the views their normal share of space.
        main.resize(1100, 700);
        QTRY_COMPARE(main.height(), 700);
        auto *disassembly = main.findChild<IaitoDockWidget *>("Disassembly");
        QVERIFY(disassembly);
        QVERIFY(disassembly->height() > 400);
    }

    void forensicsStaysOutOfTheDefaultLayout()
    {
        MainWindow main;
        QVERIFY(QMetaObject::invokeMethod(&main, "on_actionDefault_triggered"));
        main.show();
        auto *forensics = main.findChild<IaitoDockWidget *>("ForensicsWidget");
        QVERIFY(forensics && forensics->isHidden());
        forensics->toggleViewAction()->trigger();
        QTRY_VERIFY(forensics->isVisibleToUser());
        main.saveSettings();
        main.hide();

        MainWindow reopened;
        reopened.readSettings();
        reopened.finalizeOpen();
        QTRY_VERIFY(reopened.isUiReady());
        auto *restored = reopened.findChild<IaitoDockWidget *>("ForensicsWidget");
        QVERIFY(restored && restored->isHidden());
        restored->toggleViewAction()->trigger();
        QTRY_VERIFY(restored->isVisibleToUser());
    }

    void defaultSidebarRestoresFunctionsTab()
    {
        {
            MainWindow main;
            QVERIFY(QMetaObject::invokeMethod(&main, "on_actionDefault_triggered"));
            main.show();
            auto *functions = main.findChild<IaitoDockWidget *>("FunctionsWidget");
            QVERIFY(functions);
            QTRY_VERIFY(functions->isVisibleToUser());
            functions->hide();
            main.saveSettings();
        }

        MainWindow reopened;
        reopened.finalizeOpen();
        QTRY_VERIFY(reopened.isUiReady());
        auto *functions = reopened.findChild<IaitoDockWidget *>("FunctionsWidget");
        QVERIFY(functions);
        QCOMPARE(reopened.dockWidgetArea(functions), Qt::LeftDockWidgetArea);
        const auto tabs = reopened.tabifiedDockWidgets(functions);
        for (const char *name : {"SymbolsWidget", "ImportsWidget", "ExportsWidget"}) {
            auto *dock = reopened.findChild<IaitoDockWidget *>(name);
            QVERIFY(dock);
            QVERIFY(tabs.contains(dock));
            QVERIFY(!dock->isHidden());
        }
        QTRY_VERIFY(functions->isVisibleToUser());
    }

    void explicitPanelContentMinimumIsPreserved()
    {
        MainWindow main;
        hideBuiltinPanels(main);
        auto *dock = new IaitoDockWidget(&main);
        dock->setObjectName("explicit-minimum");
        auto *view = new QPlainTextEdit(dock);
        view->setMinimumHeight(250);
        dock->setWidget(view);
        main.addWidget(dock);
        main.addDockWidget(Qt::TopDockWidgetArea, dock);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        main.resize(1100, 100);
        QCoreApplication::processEvents();
        QCOMPARE(view->minimumHeight(), 250);
        QVERIFY(view->height() >= 250);
        QVERIFY(main.height() > 250);
    }

    void restoreTiledLayout()
    {
        QFETCH(int, key);
        MainWindow main;
        hideBuiltinPanels(main);
        auto *target = addPanel(main, "target");
        auto *tab = addPanel(main, "tab");
        auto *side = addPanel(main, "side");
        auto *hidden = addPanel(main, "hidden");
        main.splitDockWidget(target, side, Qt::Horizontal);
        main.tabifyDockWidget(target, tab);
        hidden->hide();
        target->setMaximumSize(450, 500);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        target->raise();
        target->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), target->widget());
        QCoreApplication::processEvents();
        const QByteArray state = main.saveState();
        const QRect targetGeometry = target->geometry();
        const QRect sideGeometry = side->geometry();
        const QRect panelArea = targetGeometry.united(sideGeometry);
        const QSize maximumSize = target->maximumSize();

        const auto modifiers = Qt::KeyboardModifiers(panelModifier)
                               | (key == Qt::Key_Enter ? Qt::KeypadModifier : Qt::NoModifier);
        QTest::keyClick(target->widget(), Qt::Key(key), modifiers);
        QTRY_VERIFY(side->isHidden());
        QVERIFY(tab->isHidden());
        QVERIFY(hidden->isHidden());
        QTRY_COMPARE(target->x(), panelArea.x());
        QTRY_COMPARE(target->width(), panelArea.width());
        QVERIFY(target->height() > targetGeometry.height());
        QCOMPARE(QApplication::focusWidget(), target->widget());
        auto *manager = main.findChild<DockManager *>();
        QVERIFY(manager);
        QCOMPARE(manager->saveState(), state);

        // Saving while expanded must persist the original tiled layout.
        main.saveSettings();
        QSettings saved;
        const int count = saved.beginReadArray("layouts");
        QVERIFY(count > 0);
        saved.setArrayIndex(0);
        QCOMPARE(saved.value("state").toByteArray(), state);
        saved.endArray();

        QTest::keyClick(target->widget(), Qt::Key_Return, panelModifier);
        QTRY_VERIFY(!side->isHidden());
        QVERIFY(!tab->isHidden());
        QVERIFY(hidden->isHidden());
        QCOMPARE(target->maximumSize(), maximumSize);
        QTRY_COMPARE(target->geometry(), targetGeometry);
        QTRY_COMPARE(side->geometry(), sideGeometry);
        QVERIFY(main.tabifiedDockWidgets(target).contains(tab));
        QCOMPARE(QApplication::focusWidget(), target->widget());
    }

    void closingExpandedPanelRestoresOthers_data()
    {
        QTest::addColumn<bool>("transient");
        QTest::newRow("persistent") << false;
        QTest::newRow("transient") << true;
    }

    void closingExpandedPanelRestoresOthers()
    {
        QFETCH(bool, transient);
        MainWindow main;
        hideBuiltinPanels(main);
        auto *target = addPanel(main, "target");
        auto *side = addPanel(main, "side");
        main.splitDockWidget(target, side, Qt::Horizontal);
        target->setTransient(transient);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        target->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), target->widget());
        QTest::keyClick(target->widget(), Qt::Key_Return, panelModifier);
        QTRY_VERIFY(side->isHidden());
        QPointer<IaitoDockWidget> guardedTarget(target);
        target->close();
        QTRY_VERIFY(!side->isHidden());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (transient) {
            QVERIFY(!guardedTarget);
        } else {
            QVERIFY(guardedTarget && guardedTarget->isHidden());
        }
    }

    void floatingChangeRestoresLayout_data()
    {
        QTest::addColumn<bool>("redock");
        QTest::newRow("float-maximized") << false;
        QTest::newRow("redock-other") << true;
    }

    void floatingChangeRestoresLayout()
    {
        QFETCH(bool, redock);
        MainWindow main;
        hideBuiltinPanels(main);
        auto *target = addPanel(main, "target");
        auto *side = addPanel(main, "side");
        auto *floating = addPanel(main, "floating");
        main.splitDockWidget(target, side, Qt::Horizontal);
        floating->setAttribute(Qt::WA_ShowWithoutActivating);
        floating->setFloating(true);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        main.activateWindow();
        target->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), target->widget());
        auto *manager = main.findChild<DockManager *>();
        QVERIFY(manager && manager->toggleCurrentPanelMaximized());
        QVERIFY(side->isHidden());

        auto *changed = redock ? floating : target;
        changed->setFloating(!redock);
        QTRY_VERIFY(!side->isHidden());
        QCOMPARE(changed->isFloating(), !redock);
    }

    void openingAnotherPanelRestoresLayout()
    {
        MainWindow main;
        hideBuiltinPanels(main);
        auto *target = addPanel(main, "target");
        auto *side = addPanel(main, "side");
        auto *lower = addPanel(main, "lower");
        auto *hidden = addPanel(main, "hidden");
        main.splitDockWidget(target, side, Qt::Horizontal);
        main.splitDockWidget(side, lower, Qt::Vertical);
        main.tabifyDockWidget(side, hidden);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        side->raise();
        QTRY_VERIFY(hidden->visibleRegion().isEmpty());
        hidden->hide();
        QCoreApplication::processEvents();
        QTest::mouseClick(target->widget(), Qt::LeftButton);
        auto *manager = main.findChild<DockManager *>();
        QVERIFY(manager);
        QVERIFY(manager->toggleCurrentPanelMaximized());
        QTRY_VERIFY(side->isHidden());

        hidden->toggleViewAction()->trigger();
        QVERIFY(side->isHidden());
        QTRY_VERIFY(!side->isHidden());
        QVERIFY(!lower->isHidden());
        QVERIFY(!hidden->isHidden());
        QTRY_VERIFY(!hidden->visibleRegion().isEmpty());
        QVERIFY(target->width() < main.width());
    }

    void selectedTabsSurviveLayoutChanges_data()
    {
        QTest::addColumn<QString>("mutation");
        QTest::newRow("resize") << QString("resize");
        QTest::newRow("add-remove-panel") << QString("add-remove-panel");
        QTest::newRow("save-restore") << QString("save-restore");
        QTest::newRow("maximize-restore") << QString("maximize-restore");
    }

    void selectedTabsSurviveLayoutChanges()
    {
        QFETCH(QString, mutation);
        MainWindow main;
        hideBuiltinPanels(main);
        auto *first = addPanel(main, "first");
        auto *selected = addPanel(main, "selected");
        auto *last = addPanel(main, "last");
        auto *target = addPanel(main, "target");
        auto *otherFirst = addPanel(main, "other-first");
        auto *otherSelected = addPanel(main, "other-selected");
        auto *otherLast = addPanel(main, "other-last");
        main.splitDockWidget(first, target, Qt::Horizontal);
        main.splitDockWidget(target, otherFirst, Qt::Horizontal);
        main.tabifyDockWidget(first, selected);
        main.tabifyDockWidget(first, last);
        main.tabifyDockWidget(otherFirst, otherSelected);
        main.tabifyDockWidget(otherFirst, otherLast);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        selected->raise();
        otherSelected->raise();
        target->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), target->widget());
        QTRY_VERIFY(!selected->visibleRegion().isEmpty());
        QTRY_VERIFY(!otherSelected->visibleRegion().isEmpty());

        auto *manager = main.findChild<DockManager *>();
        QVERIFY(manager);
        // Chrome reconciliation must leave Qt's selected tab identities intact.
        manager->updateDockTabBars();
        if (mutation == "resize") {
            main.resize(1200, 750);
        } else if (mutation == "add-remove-panel") {
            auto *added = addPanel(main, "added");
            QCoreApplication::processEvents();
            added->setTransient(true);
            added->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        } else if (mutation == "save-restore") {
            const QByteArray state = main.saveState();
            QVERIFY(main.restoreState(state));
        } else {
            for (int i = 0; i < 3; ++i) {
                QTest::keyClick(target->widget(), Qt::Key_Return, panelModifier);
                QTRY_VERIFY(selected->isHidden());
                QTest::keyClick(target->widget(), Qt::Key_Return, panelModifier);
                QTRY_VERIFY(!selected->isHidden());
                QCoreApplication::processEvents();
            }
        }
        QTest::qWait(50);
        QTRY_VERIFY(!selected->visibleRegion().isEmpty());
        QTRY_VERIFY(!otherSelected->visibleRegion().isEmpty());
        QVERIFY(first->visibleRegion().isEmpty());
        QVERIFY(last->visibleRegion().isEmpty());
        QVERIFY(otherFirst->visibleRegion().isEmpty());
        QVERIFY(otherLast->visibleRegion().isEmpty());
    }

    void closeCorrectDockWithDuplicateTitles()
    {
        MainWindow main;
        hideBuiltinPanels(main);
        auto *first = addPanel(main, "first");
        auto *second = addPanel(main, "second");
        first->setWindowTitle("Shared panel");
        second->setWindowTitle("Shared panel");
        // Deliberately put the panels in the opposite order to their registration.
        main.tabifyDockWidget(second, first);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        first->raise();
        QTRY_VERIFY(!first->visibleRegion().isEmpty());

        auto *manager = main.findChild<DockManager *>();
        QVERIFY(manager);
        manager->updateDockTabBars();
        QTabBar *tabs = nullptr;
        for (auto *bar : main.findChildren<QTabBar *>()) {
            if (bar->isVisible() && bar->count() == 2 && bar->tabText(0) == "Shared panel"
                && bar->tabText(1) == "Shared panel") {
                tabs = bar;
                break;
            }
        }
        QVERIFY(tabs);
        tabs->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), tabs);
        QVERIFY(manager->closeCurrentTab());
        QTRY_VERIFY(first->isHidden());
        QVERIFY(!second->isHidden());
        QTRY_VERIFY(!second->visibleRegion().isEmpty());
    }

    void numberedTabShortcuts_data()
    {
        QTest::addColumn<bool>("maximized");
        QTest::newRow("tiled") << false;
        QTest::newRow("maximized") << true;
    }

    void numberedTabShortcuts()
    {
        QFETCH(bool, maximized);
        MainWindow main;
        hideBuiltinPanels(main);
        QList<IaitoDockWidget *> panels;
        for (int i = 0; i < 10; ++i) {
            panels.append(addPanel(main, QStringLiteral("tab-%1").arg(i + 1)));
        }
        auto *otherFirst = addPanel(main, "other-first");
        auto *otherSelected = addPanel(main, "other-selected");
        main.splitDockWidget(panels.first(), otherFirst, Qt::Horizontal);
        for (int i = 1; i < panels.size(); ++i) {
            main.tabifyDockWidget(panels.first(), panels.at(i));
        }
        main.tabifyDockWidget(otherFirst, otherSelected);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        otherSelected->raise();
        panels.last()->raise();
        panels.last()->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), panels.last()->widget());
        if (maximized) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return, panelModifier);
            QTRY_VERIFY(otherSelected->isHidden());
        }

        for (int i = 0; i < panels.size(); ++i) {
            const auto key = Qt::Key(Qt::Key_0 + (i + 1) % 10);
            QTest::keyClick(QApplication::focusWidget(), key, panelModifier);
            auto *selected = panels.at(i);
            QTRY_VERIFY(!selected->visibleRegion().isEmpty());
            QVERIFY(
                selected == QApplication::focusWidget()
                || selected->isAncestorOf(QApplication::focusWidget()));
            if (maximized) {
                QVERIFY(otherSelected->isHidden());
                for (auto *panel : panels) {
                    QCOMPARE(panel->isHidden(), panel != selected);
                }
            } else {
                QVERIFY(!otherSelected->visibleRegion().isEmpty());
            }
        }

        if (maximized) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return, panelModifier);
            QTRY_VERIFY(!otherSelected->isHidden());
        }
        // Moving focus to another group makes the same keys operate on that group.
        otherSelected->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), otherSelected->widget());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_1, panelModifier);
        QTRY_VERIFY(!otherFirst->visibleRegion().isEmpty());
        QVERIFY(!panels.last()->visibleRegion().isEmpty());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_2, panelModifier);
        QTRY_VERIFY(!otherSelected->visibleRegion().isEmpty());
        QVERIFY(!panels.last()->visibleRegion().isEmpty());
    }

    void resetZoomShortcut()
    {
        MainWindow main;
        hideBuiltinPanels(main);
        auto *panel = addPanel(main, "panel");
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        panel->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), panel->widget());
        auto *resetZoom = main.findChild<QAction *>("actionZoomReset");
        QVERIFY(resetZoom);
        QSignalSpy triggered(resetZoom, &QAction::triggered);
#ifdef Q_OS_MACOS
        const auto modifiers = Qt::ControlModifier | Qt::AltModifier;
#else
        const auto modifiers = Qt::ControlModifier;
#endif
        QTest::keyClick(panel->widget(), Qt::Key_0, modifiers);
        QCOMPARE(triggered.count(), 1);
    }

    void numberedShortcutsFollowVisibleTabOrder()
    {
        MainWindow main;
        hideBuiltinPanels(main);
        QList<IaitoDockWidget *> panels;
        for (int i = 0; i < 5; ++i) {
            panels.append(addPanel(main, QStringLiteral("tab-%1").arg(i + 1)));
        }
        auto *standalone = addPanel(main, "standalone");
        main.splitDockWidget(panels.first(), standalone, Qt::Horizontal);
        for (int i = 1; i < panels.size(); ++i) {
            main.tabifyDockWidget(panels.first(), panels.at(i));
        }
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        panels.last()->raise();
        panels.last()->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), panels.last()->widget());
        QTest::qWait(50);
        QTabBar *tabs = nullptr;
        for (auto *bar : main.findChildren<QTabBar *>()) {
            if (!bar->visibleRegion().isEmpty() && bar->count() == 5 && bar->tabText(0) == "tab-1") {
                tabs = bar;
                break;
            }
        }
        QVERIFY(tabs);
        tabs->moveTab(4, 3);
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_4, panelModifier);
        QTRY_VERIFY(!panels.last()->visibleRegion().isEmpty());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_5, panelModifier);
        QTRY_VERIFY(!panels.at(3)->visibleRegion().isEmpty());

        panels.at(1)->hide();
        QTRY_COMPARE(tabs->count(), 4);
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_3, panelModifier);
        QTRY_VERIFY(!panels.last()->visibleRegion().isEmpty());
        // Missing tab numbers and standalone panels leave the current view alone.
        QWidget *focus = QApplication::focusWidget();
        QTest::keyClick(focus, Qt::Key_5, panelModifier);
        QCOMPARE(QApplication::focusWidget(), focus);
        QVERIFY(!panels.last()->visibleRegion().isEmpty());
        standalone->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), standalone->widget());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_2, panelModifier);
        QCOMPARE(QApplication::focusWidget(), standalone->widget());
        QVERIFY(!panels.last()->visibleRegion().isEmpty());
    }

    void frameShortcutsPreserveSelectedTabs_data()
    {
        QTest::addColumn<bool>("maximized");
        QTest::newRow("tiled") << false;
        QTest::newRow("maximized") << true;
    }

    void frameShortcutsPreserveSelectedTabs()
    {
        QFETCH(bool, maximized);
        MainWindow main;
        hideBuiltinPanels(main);
        // Registration order deliberately differs from the frame order on screen.
        auto *bottomRight = addPanel(main, "bottom-right");
        auto *rightFirst = addPanel(main, "right-first");
        auto *rightSelected = addPanel(main, "right-selected");
        auto *rightLast = addPanel(main, "right-last");
        auto *bottomLeft = addPanel(main, "bottom-left");
        auto *leftFirst = addPanel(main, "left-first");
        auto *leftSelected = addPanel(main, "left-selected");
        auto *leftLast = addPanel(main, "left-last");
        auto *hidden = addPanel(main, "hidden");
        auto *floating = addPanel(main, "floating");
        main.splitDockWidget(leftFirst, rightFirst, Qt::Horizontal);
        main.splitDockWidget(leftFirst, bottomLeft, Qt::Vertical);
        main.splitDockWidget(rightFirst, bottomRight, Qt::Vertical);
        main.tabifyDockWidget(leftFirst, leftSelected);
        main.tabifyDockWidget(leftFirst, leftLast);
        main.tabifyDockWidget(rightFirst, rightSelected);
        main.tabifyDockWidget(rightFirst, rightLast);
        hidden->hide();
        floating->setAttribute(Qt::WA_ShowWithoutActivating);
        floating->setFloating(true);
        main.show();
        main.activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        QTest::qWait(50);
        QApplication::setActiveWindow(&main);
        leftSelected->raise();
        rightSelected->raise();
        const QList<IaitoDockWidget *> frames
            = {leftSelected, rightSelected, bottomLeft, bottomRight};
        for (auto *frame : frames) {
            frame->raiseMemoryWidget();
            frame->widget()->setFocus();
            QTRY_COMPARE(QApplication::focusWidget(), frame->widget());
        }
        leftSelected->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), leftSelected->widget());
        QTest::qWait(50);
        QVERIFY(leftSelected->geometry().left() < rightSelected->geometry().left());
        QVERIFY(leftSelected->geometry().top() < bottomLeft->geometry().top());
        QVERIFY(bottomLeft->geometry().left() < bottomRight->geometry().left());
        if (maximized) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return, panelModifier);
            QTRY_VERIFY(rightSelected->isHidden());
        }

        int current = 0;
        for (Qt::Key key : {Qt::Key_J, Qt::Key_K}) {
            // Traverse twice in each direction to verify wraparound and stable selection.
            for (int step = 0; step < frames.size() * 2; ++step) {
                current = (current + (key == Qt::Key_J ? 1 : frames.size() - 1)) % frames.size();
                QTest::keyClick(QApplication::focusWidget(), key, panelModifier);
                QTRY_COMPARE(QApplication::focusWidget(), frames.at(current)->widget());
                QVERIFY(!frames.at(current)->visibleRegion().isEmpty());
                QVERIFY(leftFirst->visibleRegion().isEmpty());
                QVERIFY(leftLast->visibleRegion().isEmpty());
                QVERIFY(rightFirst->visibleRegion().isEmpty());
                QVERIFY(rightLast->visibleRegion().isEmpty());
                QVERIFY(hidden->isHidden());
                QVERIFY(floating->isFloating());
                if (maximized) {
                    for (int i = 0; i < frames.size(); ++i) {
                        QCOMPARE(frames.at(i)->isHidden(), i != current);
                    }
                }
            }
        }
        if (maximized) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return, panelModifier);
            QTRY_VERIFY(!rightSelected->isHidden());
        }
        QVERIFY(!leftSelected->visibleRegion().isEmpty());
        QVERIFY(!rightSelected->visibleRegion().isEmpty());
    }

    void frameShortcutsSkipClosedFrames()
    {
        MainWindow main;
        hideBuiltinPanels(main);
        auto *left = addPanel(main, "left");
        auto *rightFirst = addPanel(main, "right-first");
        auto *rightSelected = addPanel(main, "right-selected");
        main.splitDockWidget(left, rightFirst, Qt::Horizontal);
        main.tabifyDockWidget(rightFirst, rightSelected);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        rightSelected->raise();
        rightSelected->widget()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), rightSelected->widget());
        left->setTransient(true);
        left->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTest::qWait(50);
        for (Qt::Key key : {Qt::Key_J, Qt::Key_K}) {
            QTest::keyClick(QApplication::focusWidget(), key, panelModifier);
            QCOMPARE(QApplication::focusWidget(), rightSelected->widget());
            QVERIFY(!rightSelected->visibleRegion().isEmpty());
            QVERIFY(rightFirst->visibleRegion().isEmpty());
        }
    }

    void dockTabGroupsCanUseComboBoxes_data()
    {
        QTest::addColumn<bool>("touch");
        QTest::newRow("right-click") << false;
        QTest::newRow("press-and-hold") << true;
    }

    void dockTabGroupsCanUseComboBoxes()
    {
        QFETCH(bool, touch);
        MainWindow main;
        hideBuiltinPanels(main);
        auto *first = addPanel(main, "First dock");
        auto *second = addPanel(main, "Second dock");
        auto *third = addPanel(main, "Third dock");
        auto *other = addPanel(main, "Other dock");
        auto *otherTab = addPanel(main, "Other tab");
        main.tabifyDockWidget(first, second);
        main.tabifyDockWidget(first, third);
        main.tabifyDockWidget(other, otherTab);
        main.show();
        QVERIFY(QTest::qWaitForWindowExposed(&main));
        third->raiseMemoryWidget();

        auto findAction = [](const QString &text) -> QAction * {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (menu) {
                for (auto *action : menu->actions()) {
                    if (action->text() == text) {
                        return action;
                    }
                }
            }
            return nullptr;
        };
        auto triggerMenuAction = [](QAction *action) {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QTest::mouseClick(
                menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
        };
        auto findBar = [&main](const QString &firstTitle) -> QTabBar * {
            for (auto *bar : main.findChildren<QTabBar *>()) {
                if (bar->isVisible() && bar->tabText(0) == firstTitle) {
                    return bar;
                }
            }
            return nullptr;
        };
        auto *bar = findBar(first->windowTitle());
        QVERIFY(bar);
        QVERIFY(findBar(other->windowTitle()));
        if (touch) {
            new TouchTabBarController(bar);
        }
        QTest::mouseClick(bar, Qt::RightButton, Qt::NoModifier, bar->tabRect(0).center());
        QTRY_VERIFY(findAction("Show as combo box"));
        triggerMenuAction(findAction("Show as combo box"));

        QTRY_VERIFY(main.findChild<QComboBox *>("dockTabComboBox"));
        auto *combo = main.findChild<QComboBox *>("dockTabComboBox");
        QVERIFY(combo->isVisible());
        QCOMPARE(combo->width(), bar->width());
        const int initialWidth = bar->width();
        main.resize(main.width() + 100, main.height());
        QTRY_VERIFY(bar->width() != initialWidth);
        QTRY_COMPARE(combo->width(), bar->width());
        QCOMPARE(main.findChildren<QComboBox *>("dockTabComboBox").size(), 1);
        QCOMPARE(combo->count(), 3);
        QCOMPARE(combo->currentText(), third->windowTitle());
        const QPoint pos = combo->rect().center();
        QCOMPARE(main.childAt(combo->mapTo(&main, pos)), combo);
        combo->setFocus();
        QTest::keyClick(combo, Qt::Key_Home);
        QTRY_COMPARE(combo->currentText(), first->windowTitle());
        QTRY_VERIFY(!first->visibleRegion().isEmpty());

        second->raiseMemoryWidget();
        QTRY_COMPARE(combo->currentText(), second->windowTitle());
        third->hide();
        QTRY_COMPARE(combo->count(), 2);
        third->show();
        QTRY_COMPARE(combo->count(), 3);

        const QString activeTitle = combo->currentText();
        if (touch) {
            auto *device = QTest::createTouchDevice();
            QTest::touchEvent(combo, device).press(0, pos, combo);
            QTest::qWait(QApplication::styleHints()->mousePressAndHoldInterval() + 50);
            QTest::touchEvent(combo, device).release(0, pos, combo);
        } else {
            QContextMenuEvent context(QContextMenuEvent::Mouse, pos, combo->mapToGlobal(pos));
            QApplication::sendEvent(combo, &context);
        }
        QTRY_VERIFY(findAction("Show as tabs"));
        triggerMenuAction(findAction("Show as tabs"));
        QTRY_VERIFY(!combo->isVisible());
        QCOMPARE(bar->tabText(bar->currentIndex()), activeTitle);
        QVERIFY(findBar(other->windowTitle()));
    }
};

QTEST_MAIN(PanelMaximizeTests)
#include "test_panelmaximize.moc"
