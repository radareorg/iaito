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

    const struct
    {
        Section section;
        QString title;
        QWidget *page;
        QString icon;
    } categories[]
        = {{Section::Appearance,
            tr("Appearance"),
            new AppearanceOptionsWidget(this),
            QStringLiteral("polar.svg")},
           {Section::Disassembly, tr("Disassembly"), asmOptions, QStringLiteral("disas.svg")},
           {Section::Metadata,
            tr("Metadata"),
            new MetadataOptionsWidget(this),
            QStringLiteral("cog_light.svg")},
           {Section::Graph, tr("Graph"), new GraphOptionsWidget(this), QStringLiteral("graph.svg")},
           {Section::Debug, tr("Debug"), new DebugOptionsWidget(this), QStringLiteral("bug.svg")},
           {Section::Plugins, tr("Plugins"), pluginsDialog, QStringLiteral("plugins.svg")},
           {Section::Scripts, tr("Scripts"), scripts, QStringLiteral("initialization.svg")},
           {Section::Analysis,
            tr("Analysis"),
            new AnalOptionsWidget(this),
            QStringLiteral("cog_light.svg")},
           {Section::Shortcuts,
            tr("Shortcuts"),
            shortcutsOptions,
            QStringLiteral("download_black.svg")},
           {Section::Webserver,
            tr("Webserver"),
            new WebserverOptionsWidget(this),
            QStringLiteral("cloud.svg")},
           {Section::Samples,
            tr("Samples"),
            new SamplesOptionsWidget(this),
            QStringLiteral("cog_light.svg")}};

    for (const auto &category : categories) {
        auto *item = new QTreeWidgetItem(ui->configCategories, QStringList{category.title});
        item->setData(0, Qt::UserRole, static_cast<int>(category.section));
        ui->configPanel->addWidget(category.page);
        ResponsiveDialog::makeScrollable(
            category.page, category.page->findChild<QDialogButtonBox *>());
        ui->categoryComboBox->addItem(category.title, category.icon);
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
    for (int i = 0; i < ui->configCategories->topLevelItemCount(); ++i) {
        auto *item = ui->configCategories->topLevelItem(i);
        if (item->data(0, Qt::UserRole).toInt() == static_cast<int>(section)) {
            ui->configCategories->setCurrentItem(item);
            return;
        }
    }
}

void SettingsDialog::changePage(QTreeWidgetItem *current, QTreeWidgetItem *previous)
{
    const int index = ui->configCategories->indexOfTopLevelItem(current ? current : previous);
    ui->configPanel->setCurrentIndex(index);
    ui->categoryComboBox->setCurrentIndex(index);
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
    QList<QPair<void *, QString>> icons;
    for (int i = 0; i < ui->categoryComboBox->count(); ++i) {
        icons.append(
            {ui->configCategories->topLevelItem(i), ui->categoryComboBox->itemData(i).toString()});
    }
    qhelpers::setThemeIcons(icons, [this](void *object, const QIcon &icon) {
        auto *item = static_cast<QTreeWidgetItem *>(object);
        item->setIcon(0, icon);
        const int index = ui->configCategories->indexOfTopLevelItem(item);
        ui->categoryComboBox->setItemIcon(index, icon);
    });
}
