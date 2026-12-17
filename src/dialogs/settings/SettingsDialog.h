
#ifndef SETTINGSDIALOG_H
#define SETTINGSDIALOG_H

#include <QDialog>

#include <memory>

class QPushButton;
class R2PluginsDialog;
class ScriptManagerWidget;
class QTreeWidgetItem;

namespace Ui {
class SettingsDialog;
}

class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    enum class Section {
        Appearance,
        Disassembly,
        Analysis,
        Metadata,
        Graph,
        Debug,
        Plugins,
        Scripts,
        Shortcuts,
        Webserver,
        Samples
    };

    explicit SettingsDialog(QWidget *parent = nullptr);
    ~SettingsDialog();

    void showSection(Section section);

protected:
    void resizeEvent(QResizeEvent *event) override;

public slots:
    void done(int result) override;
    void changePage(QTreeWidgetItem *current, QTreeWidgetItem *previous);

private:
    std::unique_ptr<Ui::SettingsDialog> ui;
    ScriptManagerWidget *scripts;
    R2PluginsDialog *pluginsDialog = nullptr;
    QPushButton *loadPluginButton = nullptr;
    QPushButton *restoreDefaultsButton = nullptr;
    QPushButton *resetShortcutsButton = nullptr;

    void chooseThemeIcons();
    void updatePageButtons();
};

#endif // SETTINGSDIALOG_H
