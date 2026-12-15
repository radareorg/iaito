#ifndef IAITO_STYLE_H
#define IAITO_STYLE_H

#include "Theme.h"

#include <QList>
#include <QPointer>
#include <QProxyStyle>

class QTabBar;
class QTimer;
class QToolButton;

class IaitoStyle : public QProxyStyle
{
    Q_OBJECT

public:
    explicit IaitoStyle();

    static IaitoStyle *instance();
    static void stylePanelTabs(QTabBar *tabBar);
    static QSize panelButtonSize();
    static QToolButton *createPanelTabCloseButton(QWidget *parent);

    void setTheme(const Theme &theme, const QPalette &palette);
    const Theme &theme() const { return m_theme; }

    int styleHint(
        StyleHint hint,
        const QStyleOption *option = nullptr,
        const QWidget *widget = nullptr,
        QStyleHintReturn *returnData = nullptr) const override;

    void drawPrimitive(
        PrimitiveElement element,
        const QStyleOption *option,
        QPainter *painter,
        const QWidget *widget = nullptr) const override;

    void drawControl(
        ControlElement element,
        const QStyleOption *option,
        QPainter *painter,
        const QWidget *widget = nullptr) const override;

    void drawComplexControl(
        ComplexControl control,
        const QStyleOptionComplex *option,
        QPainter *painter,
        const QWidget *widget = nullptr) const override;

    int pixelMetric(
        PixelMetric metric,
        const QStyleOption *option = nullptr,
        const QWidget *widget = nullptr) const override;

    QRect subElementRect(
        SubElement element,
        const QStyleOption *option,
        const QWidget *widget = nullptr) const override;

    QRect subControlRect(
        ComplexControl control,
        const QStyleOptionComplex *option,
        SubControl subControl,
        const QWidget *widget = nullptr) const override;

    QSize sizeFromContents(
        ContentsType type,
        const QStyleOption *option,
        const QSize &contentsSize,
        const QWidget *widget = nullptr) const override;

    void polish(QWidget *widget) override;
    void unpolish(QWidget *widget) override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    static IaitoStyle *s_instance;
    Theme m_theme;
    QString m_nativeStyleName;
    QTimer *m_busyTimer;
    mutable QList<QPointer<QWidget>> m_busyBars;
    int m_busyPhase = 0;
};

#endif
