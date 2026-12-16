#ifndef CUSTOMCOMMANDWIDGET_H
#define CUSTOMCOMMANDWIDGET_H

#include "widgets/IaitoDockWidget.h"
#include <memory>
#include <QString>
#include <QTimer>

namespace Ui {
class CustomCommandWidget;
}
class MainWindow;

class CustomCommandWidget : public IaitoDockWidget
{
    Q_OBJECT

public:
    explicit CustomCommandWidget(MainWindow *main);
    ~CustomCommandWidget() override;
    void executeCommand(const QString &command);

private slots:
    void runCommand();
    void setWrap(bool wrap);
    void onIntervalChanged();

private:
    int intervalMs() const;

    std::unique_ptr<Ui::CustomCommandWidget> ui;
    QTimer *autoRunTimer;
};

#endif // CUSTOMCOMMANDWIDGET_H
