#ifndef OPTIONSDIALOG_H
#define OPTIONSDIALOG_H

#include "common/InitialOptions.h"
#include "core/IaitoDescriptions.h"
#include <memory>
#include <QCheckBox>
#include <QDialog>

namespace Ui {
class InitialOptionsDialog;
}

class IaitoCore;
class MainWindow;
class InitialOptionsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit InitialOptionsDialog(MainWindow *main);
    ~InitialOptionsDialog();

    void setReuseCurrentFile(bool reuse) { reuseCurrentFile = reuse; }
    void setupAndStartAnalysis(/*int level, QList<QString> advanced*/);

protected:
    void showEvent(QShowEvent *event) override;

private slots:
    void on_okButton_clicked();
    void on_analSlider_valueChanged(int value);
    void on_analCheckBox_clicked(bool checked);
    void on_archComboBox_currentIndexChanged(int index);
    void on_pdbSelectButton_clicked();
    void on_scriptSelectButton_clicked();

    void updatePDBLayout();

private:
    std::unique_ptr<Ui::InitialOptionsDialog> ui;

    MainWindow *main;
    IaitoCore *core;

    QString analysisDescription(int level);
    QString shellcode;
    int analLevel = 3;
    bool reuseCurrentFile = false;
    bool debugMode = false;
    QList<RAsmPluginDescription> asmPlugins;

    void updateCPUComboBox();
    void updateBackgroundOptions();
    void updateScriptButton();
    void savePersistentOptions();
    void restorePersistentOptions();
    struct AnalysisCommands
    {
        CommandDescription commandDesc;
        QCheckBox *checkbox;
        bool checked;
    };
    QList<AnalysisCommands> analysisCommands;

    QList<QString> getAnalysisCommands(const InitialOptions &options);
    QString getSelectedArch() const;
    QString getSelectedCPU() const;
    int getSelectedBits() const;
    InitialOptions::Endianness getSelectedEndianness() const;
    QString getSelectedOS() const;
    QList<CommandDescription> getSelectedAdvancedAnalCmds() const;

    /**
     * @brief setTooltipWithConfigHelp is an helper function that add a tolltip
     * to a widget with a description of a given radare2 eval config.
     * @param w - a widget to which to add the tooltip
     * @param config - name of a configuration variable such as "asm.bits".
     */
    void setTooltipWithConfigHelp(QWidget *w, const char *config);

public:
    void loadOptions(const InitialOptions &options);

    void reject() override;
};

#endif // OPTIONSDIALOG_H
