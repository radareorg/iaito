#include "SettingsDialog.h"
#include "ui_SettingsDialog.h"

#include "../R2PluginsDialog.h"
#include "AnalOptionsWidget.h"
#include "AppearanceOptionsWidget.h"
#include "AsmOptionsWidget.h"
#include "DebugOptionsWidget.h"
#include "GraphOptionsWidget.h"
#include "MetadataOptionsWidget.h"
#include "SamplesOptionsWidget.h"
#include "ShortcutsOptionsWidget.h"
#include "WebserverOptionsWidget.h"

#include "../ScriptManagerWidget.h"
#include "PluginsOptionsWidget.h"

#include "SettingCategory.h"

#include "common/Configuration.h"
#include "common/Helpers.h"
#include "common/ResponsiveDialog.h"

#include <QDialogButtonBox>
#include <QPushButton>

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::SettingsDialog)
{
    setAttribute(Qt::WA_DeleteOnClose);
    ui->setupUi(this);
    setWindowFlags(windowFlags() & (~Qt::WindowContextHelpButtonHint));
    ui->logoSvgWidget->load(Config()->getLogoFile());
    scripts = new ScriptManagerWidget(this);
    pluginsDialog = new R2PluginsDialog(this, false);
    auto *asmOptions = new AsmOptionsWidget(this);
    auto *shortcutsOptions = new ShortcutsOptionsWidget(this);

    QList<SettingCategory> prefs{
        {tr("Appearance"), new AppearanceOptionsWidget(this), QIcon(":/img/icons/polar.svg")},
        {tr("Disassembly"), asmOptions, QIcon(":/img/icons/disas.svg")},
        {tr("Metadata"), new MetadataOptionsWidget(this), QIcon(":/img/icons/cog_light.svg")},
        {tr("Graph"), new GraphOptionsWidget(this), QIcon(":/img/icons/graph.svg")},
        {tr("Debug"), new DebugOptionsWidget(this), QIcon(":/img/icons/bug.svg")},
        {// we must deprecate all the iaito plugins, just use r2 ones
         tr("Plugins"),
         // new PluginsOptionsWidget(this),
         pluginsDialog,
         QIcon(":/img/icons/plugins.svg")},
        {tr("Scripts"), scripts, QIcon(":/img/icons/initialization.svg")},
        {tr("Analysis"), new AnalOptionsWidget(this), QIcon(":/img/icons/cog_light.svg")},
        {tr("Shortcuts"), shortcutsOptions, QIcon(":/img/icons/download_black.svg")},
        {tr("Webserver"), new WebserverOptionsWidget(this), QIcon(":/img/icons/cloud.svg")},
        {tr("Samples"), new SamplesOptionsWidget(this), QIcon(":/img/icons/cog_light.svg")}};

    for (auto &c : prefs) {
        c.addItem(*ui->configCategories, *ui->configPanel);
    }
    for (int i = 0; i < ui->configPanel->count(); ++i) {
        auto *page = ui->configPanel->widget(i);
        ResponsiveDialog::makeScrollable(page, page->findChild<QDialogButtonBox *>());
        auto *category = ui->configCategories->topLevelItem(i);
        ui->categoryComboBox->addItem(category->icon(0), category->text(0));
    }
    ui->categoryComboBox->setAccessibleName(tr("Settings category"));
    connect(
        ui->categoryComboBox,
        QOverload<int>::of(&QComboBox::currentIndexChanged),
        this,
        [this](int index) {
            ui->configCategories->setCurrentItem(ui->configCategories->topLevelItem(index));
        });

    connect(ui->configCategories, &QTreeWidget::currentItemChanged, this, &SettingsDialog::changePage);
    connect(ui->saveButtons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    loadPluginButton = ui->saveButtons->addButton(tr("Load plugin"), QDialogButtonBox::ActionRole);
    connect(loadPluginButton, &QPushButton::clicked, pluginsDialog, &R2PluginsDialog::loadPlugin);
    restoreDefaultsButton = ui->saveButtons->addButton(QDialogButtonBox::RestoreDefaults);
    connect(
        restoreDefaultsButton, &QPushButton::clicked, asmOptions, &AsmOptionsWidget::resetToDefault);
    resetShortcutsButton
        = ui->saveButtons->addButton(tr("Reset all to defaults"), QDialogButtonBox::ResetRole);
    connect(
        resetShortcutsButton,
        &QPushButton::clicked,
        shortcutsOptions,
        &ShortcutsOptionsWidget::resetToDefaults);

    QTreeWidgetItem *defitem = ui->configCategories->topLevelItem(0);
    ui->configCategories->setCurrentItem(defitem, 0);
    updatePageButtons();

    connect(Config(), &Configuration::interfaceThemeChanged, this, &SettingsDialog::chooseThemeIcons);
    chooseThemeIcons();
}

SettingsDialog::~SettingsDialog() {}

void SettingsDialog::done(int result)
{
    if (scripts->prepareToClose()) {
        QDialog::done(result);
    }
}

void SettingsDialog::resizeEvent(QResizeEvent *event)
{
    const bool compact = width() < 700 && height() * 2 > width();
    ui->logoSvgWidget->setVisible(!compact);
    ui->configCategories->setVisible(!compact);
    ui->categoryComboBox->setVisible(compact);
    ui->horizontalLayout->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    QDialog::resizeEvent(event);
}

void SettingsDialog::showSection(SettingsDialog::Section section)
{
    QString sectionName;
    switch (section) {
    case Section::Disassembly:
        sectionName = tr("Disassembly");
        break;
    case Section::Metadata:
        sectionName = tr("Metadata");
        break;
    case Section::Appearance:
        sectionName = tr("Appearance");
        break;
    case Section::Analysis:
        sectionName = tr("Analysis");
        break;
    }

    const QList<QTreeWidgetItem *> items
        = ui->configCategories->findItems(sectionName, Qt::MatchExactly | Qt::MatchRecursive, 0);
    if (!items.isEmpty()) {
        ui->configCategories->setCurrentItem(items.first(), 0);
    }
}

void SettingsDialog::changePage(QTreeWidgetItem *current, QTreeWidgetItem *previous)
{
    if (!current)
        current = previous;

    int index = current->data(0, Qt::UserRole).toInt();

    if (index)
        ui->configPanel->setCurrentIndex(index - 1);
    ui->categoryComboBox->setCurrentIndex(ui->configCategories->indexOfTopLevelItem(current));
    updatePageButtons();
}

void SettingsDialog::updatePageButtons()
{
    if (loadPluginButton) {
        loadPluginButton->setVisible(ui->configPanel->currentWidget() == pluginsDialog);
    }
    if (restoreDefaultsButton) {
        restoreDefaultsButton->setVisible(
            qobject_cast<AsmOptionsWidget *>(ui->configPanel->currentWidget()) != nullptr);
    }
    if (resetShortcutsButton) {
        resetShortcutsButton->setVisible(
            qobject_cast<ShortcutsOptionsWidget *>(ui->configPanel->currentWidget()) != nullptr);
    }
}

void SettingsDialog::chooseThemeIcons()
{
    // List of QActions which have alternative icons in different themes
    const QList<QPair<QString, QString>> kCategoryIconsNames{
        {QStringLiteral("Debug"), QStringLiteral("bug.svg")},
        {QStringLiteral("Disassembly"), QStringLiteral("disas.svg")},
        {QStringLiteral("Metadata"), QStringLiteral("cog_light.svg")},
        {QStringLiteral("Graph"), QStringLiteral("graph.svg")},
        {QStringLiteral("Appearance"), QStringLiteral("polar.svg")},
        {QStringLiteral("Plugins"), QStringLiteral("plugins.svg")},
        {QStringLiteral("Initialization Script"), QStringLiteral("initialization.svg")},
        {QStringLiteral("Analysis"), QStringLiteral("cog_light.svg")},
    };
    QList<QPair<void *, QString>> supportedIconsNames;

    foreach (const auto &p, kCategoryIconsNames) {
        QList<QTreeWidgetItem *> items
            = ui->configCategories->findItems(p.first, Qt::MatchContains | Qt::MatchRecursive, 0);
        if (items.isEmpty()) {
            continue;
        }
        supportedIconsNames.append({items.first(), p.second});
    }

    // Set the correct icon for the QAction
    qhelpers::setThemeIcons(supportedIconsNames, [](void *obj, const QIcon &icon) {
        // here we have our setter functor, in this case it is almost
        // "unique" because it specified the column in `setIcon` call
        static_cast<QTreeWidgetItem *>(obj)->setIcon(0, icon);
    });
}
