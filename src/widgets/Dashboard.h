#ifndef DASHBOARD_H
#define DASHBOARD_H

#include "IaitoDockWidget.h"
#include <memory>
#include <QFormLayout>

QT_BEGIN_NAMESPACE
QT_FORWARD_DECLARE_CLASS(QLineEdit)
QT_FORWARD_DECLARE_CLASS(QJsonObject)
QT_END_NAMESPACE

class MainWindow;

namespace Ui {
class Dashboard;
}

class Dashboard : public IaitoDockWidget
{
    Q_OBJECT

public:
    explicit Dashboard(MainWindow *main);
    ~Dashboard();

private slots:
    void updateContents();
    void on_certificateButton_clicked();
    void on_versioninfoButton_clicked();

private:
    std::unique_ptr<Ui::Dashboard> ui;
    RefreshDeferrer *refreshDeferrer;
    void setPlainText(QLineEdit *textBox, const QString &text);
    void setBool(QLineEdit *textBox, const QJsonObject &jsonObject, const QString &key);

    QWidget *hashesWidget = nullptr;
};

#endif // DASHBOARD_H
