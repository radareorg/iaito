#ifndef TOUCHTABBARCONTROLLER_H
#define TOUCHTABBARCONTROLLER_H

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>

class QWidget;

class TouchTabBarController : public QObject
{
    Q_OBJECT
public:
    explicit TouchTabBarController(QWidget *selector);
    ~TouchTabBarController() override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void showContextMenu();

    QPointer<QWidget> selector;
    QTimer holdTimer;
    QPointF start;
    qreal lastStep = 0;
    bool moved = false;
    bool held = false;
    bool acceptedTouch = false;
};

#endif
