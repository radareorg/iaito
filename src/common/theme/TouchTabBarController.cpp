#include "TouchTabBarController.h"

#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QStyleHints>
#include <QTabBar>
#include <QToolButton>
#include <QTouchEvent>

TouchTabBarController::TouchTabBarController(QWidget *selector)
    : QObject(selector)
    , selector(selector)
    , acceptedTouch(selector->testAttribute(Qt::WA_AcceptTouchEvents))
{
    selector->setAttribute(Qt::WA_AcceptTouchEvents);
    selector->installEventFilter(this);
    holdTimer.setSingleShot(true);
    connect(&holdTimer, &QTimer::timeout, this, [this]() {
        if (!this->selector || !this->selector->isVisible() || moved) {
            return;
        }
        held = true;
        if (qobject_cast<QTabBar *>(this->selector.data())) {
            showContextMenu();
        }
    });
}

TouchTabBarController::~TouchTabBarController()
{
    if (selector) {
        selector->setAttribute(Qt::WA_AcceptTouchEvents, acceptedTouch);
    }
}

void TouchTabBarController::showContextMenu()
{
    const QPoint position = start.toPoint();
    QContextMenuEvent context(QContextMenuEvent::Mouse, position, selector->mapToGlobal(position));
    QApplication::sendEvent(selector, &context);
}

bool TouchTabBarController::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::Hide || event->type() == QEvent::WindowDeactivate) {
        holdTimer.stop();
        moved = true;
    }
    if (!selector
        || (event->type() != QEvent::TouchBegin && event->type() != QEvent::TouchUpdate
            && event->type() != QEvent::TouchEnd && event->type() != QEvent::TouchCancel)) {
        return false;
    }
    auto *tabs = qobject_cast<QTabBar *>(selector.data());
    auto *touch = static_cast<QTouchEvent *>(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const auto points = touch->points();
    const QPointF position = points.isEmpty() ? start : points.first().position();
#else
    const auto points = touch->touchPoints();
    const QPointF position = points.isEmpty() ? start : points.first().pos();
#endif
    if (event->type() == QEvent::TouchBegin) {
        holdTimer.stop();
        start = position;
        lastStep = 0;
        moved = points.size() != 1;
        held = false;
        const int index = tabs ? tabs->tabAt(start.toPoint()) : -1;
        if (!moved && (!tabs || (index >= 0 && tabs->isTabEnabled(index)))) {
            holdTimer.start(QGuiApplication::styleHints()->mousePressAndHoldInterval());
        }
    } else if (event->type() == QEvent::TouchUpdate) {
        const QPointF delta = position - start;
        moved |= points.size() != 1 || delta.manhattanLength() > QApplication::startDragDistance();
        if (moved) {
            holdTimer.stop();
        }
        if (tabs && !held && points.size() == 1) {
            const bool vertical = tabs->shape() == QTabBar::RoundedWest
                                  || tabs->shape() == QTabBar::RoundedEast
                                  || tabs->shape() == QTabBar::TriangularWest
                                  || tabs->shape() == QTabBar::TriangularEast;
            const qreal distance = vertical ? delta.y() : delta.x();
            const qreal crossDistance = vertical ? delta.x() : delta.y();
            const int threshold = qMax(32, tabs->fontMetrics().height() * 2);
            const int steps = qAbs(distance) > qAbs(crossDistance)
                                  ? int((distance - lastStep) / threshold)
                                  : 0;
            const auto arrow = vertical ? (steps < 0 ? Qt::DownArrow : Qt::UpArrow)
                                        : (steps < 0 ? Qt::RightArrow : Qt::LeftArrow);
            for (int step = 0; step < qAbs(steps); ++step) {
                // QTabBar's scroll buttons move the strip without selecting a tab.
                for (auto *button :
                     tabs->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly)) {
                    if (button->isVisible() && button->isEnabled() && button->arrowType() == arrow) {
                        button->click();
                        break;
                    }
                }
            }
            lastStep += steps * threshold;
        }
    } else {
        holdTimer.stop();
        if (event->type() == QEvent::TouchEnd && !moved) {
            if (tabs && !held) {
                const int index = tabs->tabAt(position.toPoint());
                if (index >= 0 && tabs->isTabEnabled(index)) {
                    tabs->setCurrentIndex(index);
                }
            } else if (auto *combo = qobject_cast<QComboBox *>(selector.data())) {
                // Open after the finger is lifted so the release can't dismiss the menu.
                if (held) {
                    showContextMenu();
                } else {
                    combo->showPopup();
                }
            }
        }
    }
    event->accept();
    return true;
}
