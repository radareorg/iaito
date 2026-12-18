#include "InitialOptionsDialog.h"
#include "common/InitialLoadTask.h"
#include "ui_InitialOptionsDialog.h"

#include "core/MainWindow.h"
#include "dialogs/NewFileDialog.h"

#include <QApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMetaProperty>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include "common/Helpers.h"
#include "common/ResponsiveDialog.h"
#include "core/Iaito.h"
#include <QScroller>

static QPlainTextEdit *s_analysisLogWidget = nullptr;

// Pump Qt events during r2 analysis. Throttled to 100ms, non-reentrant.
static void analysisBreakCallback(void *user)
{
    Q_UNUSED(user);
    static qint64 lastPump = 0;
    static bool pumping = false;
    if (pumping) {
        return;
    }
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - lastPump > 100) {
        lastPump = now;
        pumping = true;
        QApplication::processEvents();
        pumping = false;
    }
}

// Route r2 R_LOG messages into the progress dialog.
static bool analysisLogCallback(void *user, int type, const char *origin, const char *msg)
{
    Q_UNUSED(user);
    Q_UNUSED(type);
    Q_UNUSED(origin);
    if (s_analysisLogWidget && msg) {
        QString text = QString::fromUtf8(msg).trimmed();
        if (!text.isEmpty()) {
            s_analysisLogWidget->appendPlainText(text);
            QScrollBar *sb = s_analysisLogWidget->verticalScrollBar();
            sb->setValue(sb->maximum());
        }
    }
    return false;
}

// QScrollArea caps its size hint even when the screen can fit the whole form.
static void fitContents(QDialog *dialog, QScrollArea *scroll)
{
    const int extra = scroll->widget()->sizeHint().height() - scroll->sizeHint().height();
    dialog->resize(dialog->width(), dialog->sizeHint().height() + extra);
}

// Keep the controls alive between visits. Cancel only undoes edits made since opening the panel.
static QDialog *setupOptionsDialog(
    QPushButton *button, QWidget *panel, const QString &title, const QList<QWidget *> &fields)
{
    auto *dialog = new ResponsiveDialog(button->window());
    dialog->setWindowTitle(title);
    dialog->setAttribute(Qt::WA_WindowPropagation);
    dialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(panel);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(buttons);
    auto *scroll = ResponsiveDialog::makeScrollable(dialog, buttons);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    dialog->resize(520, dialog->height());

    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(button, &QPushButton::clicked, dialog, [dialog, scroll, fields]() {
        for (auto *field : fields) {
            field->setProperty("savedValue", field->metaObject()->userProperty().read(field));
        }
        fitContents(dialog, scroll);
        dialog->open();
    });
    QObject::connect(dialog, &QDialog::rejected, dialog, [fields]() {
        for (auto *field : fields) {
            field->metaObject()->userProperty().write(field, field->property("savedValue"));
        }
    });
    return dialog;
}

InitialOptionsDialog::InitialOptionsDialog(MainWindow *main)
    : QDialog(nullptr)
    , // parent must not be main
    ui(new Ui::InitialOptionsDialog)
    , main(main)
    , core(Core())
{
    ui->setupUi(this);
    // Keep the native style's optical margins consistent between individual rows and columns.
    ui->scrollArea->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    ui->writeCheckBox->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    ui->AdvOptButton->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    ui->scriptButton->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    const QString path = main->getFilename();
    const QString name = QFileInfo(path).fileName();
    auto font = ui->fileName->font();
    font.setBold(true);
    if (font.pointSizeF() > 0) {
        font.setPointSizeF(font.pointSizeF() * 1.35);
    }
    ui->fileName->setFont(font);
    ui->fileName->setText(name.isEmpty() ? path : name);
    ui->filePath->setText(path);
    ui->filePath->setVisible(path != ui->fileName->text());
    for (auto *field : {ui->fileName, ui->filePath}) {
        field->setCursorPosition(0);
        field->setToolTip(path);
    }
    QScroller::grabGesture(ui->scrollArea->viewport(), QScroller::TouchGesture);
    setWindowFlags(windowFlags() & (~Qt::WindowContextHelpButtonHint));
    if (ResponsiveDialog::prepareMobilePage(this)) {
        ui->logoSvgWidget->hide();
        auto *title = new QLabel(tr("Load options"), this);
        QFont font = title->font();
        font.setPointSize(24);
        font.setBold(true);
        title->setFont(font);
        ui->mainLayout->insertWidget(0, title);
        ui->mainLayout->setContentsMargins(20, 16, 20, 16);
    }
    ui->logoSvgWidget->load(Config()->getLogoFile());

    asmPlugins = core->getRAsmPluginDescriptions();
    for (const auto &plugin : asmPlugins) {
        ui->archComboBox->addItem(plugin.name, plugin.name);
    }
    auto analPlugins = core->getRAnalPluginDescriptions();
    for (const auto &plugin : analPlugins) {
        bool found = false;
        for (const auto &ap : asmPlugins) {
            if (ap.name == plugin.name) {
                found = true;
                break;
            }
        }
        if (!found) {
            ui->archComboBox->addItem(plugin.name, plugin.name);
        }
    }

    setTooltipWithConfigHelp(ui->archComboBox, "asm.arch");
    ui->archComboBox->model()->sort(0);

    ui->cpuComboBox->lineEdit()->setPlaceholderText(tr("Auto"));
    setTooltipWithConfigHelp(ui->cpuComboBox, "asm.cpu");

    updateCPUComboBox();

    for (const auto &plugin : core->cmdList("e asm.os=?")) {
        ui->kernelComboBox->addItem(plugin, plugin);
    }

    setTooltipWithConfigHelp(ui->kernelComboBox, "asm.os");
    setTooltipWithConfigHelp(ui->bitsComboBox, "asm.bits");

    for (const auto &plugin : core->getRBinPluginDescriptions("bin")) {
        ui->formatComboBox->addItem(plugin.name, QVariant::fromValue(plugin));
    }

    analysisCommands = {
        {{"aa", tr("Analyze all symbols")}, new QCheckBox(), true},
        {{"aar", tr("Analyze instructions for references")}, new QCheckBox(), true},
        {{"aac", tr("Analyze function calls")}, new QCheckBox(), true},
        {{"aab", tr("Analyze all basic blocks")}, new QCheckBox(), false},
        {{"aao", tr("Analyze all objc references")}, new QCheckBox(), false},
        {{"avrr", tr("Recover class information from RTTI")}, new QCheckBox(), false},
        {{"aan", tr("Autoname functions based on context")}, new QCheckBox(), false},
        {{"aae", tr("Linearly emulate code to find computed references")}, new QCheckBox(), false},
        {{"aaef", tr("Emulate all functions to find computed references")}, new QCheckBox(), false},
        {{"aafr", tr("Analyze all consecutive functions")}, new QCheckBox(), false},
        {{"aaft", tr("Type and Argument matching analysis")}, new QCheckBox(), false},
        {{"aaT", tr("Analyze code after trap-sleds")}, new QCheckBox(), false},
        {{"aap", tr("Analyze function preludes")}, new QCheckBox(), false},
        {{"aaw", tr("Analyze data accesses as dwords")}, new QCheckBox(), false},
        {{"e! anal.jmp.tbl", tr("Analyze jump tables in switch statements")},
         new QCheckBox(),
         false},
        {{"e! anal.pushret", tr("Analyze PUSH+RET as JMP")}, new QCheckBox(), false},
        {{"e! anal.hasnext", tr("Continue analysis after each function")}, new QCheckBox(), false}};

    QList<QWidget *> steps;
    AnalysisCommands item;
    foreach (item, analysisCommands) {
        item.checkbox->setText(item.commandDesc.description);
        item.checkbox->setToolTip(item.commandDesc.command);
        item.checkbox->setChecked(item.checked);
        ui->stepsLayout->addWidget(item.checkbox);
        steps.append(item.checkbox);
    }

    setupOptionsDialog(ui->stepsButton, ui->analysisSteps, tr("Custom Analysis Steps"), steps);
    auto policy = ui->stepsButton->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    ui->stepsButton->setSizePolicy(policy);
    setupOptionsDialog(
        ui->AdvOptButton, ui->advancedOptions, tr("Advanced Load Options"),
        {ui->archComboBox, ui->cpuComboBox, ui->bitsComboBox, ui->endiannessComboBox,
         ui->kernelComboBox, ui->formatComboBox, ui->entry_loadOffset, ui->entry_mapOffset,
         ui->pdbCheckBox, ui->pdbLineEdit});

    updatePDBLayout();

    connect(ui->pdbCheckBox, &QCheckBox::toggled, this, [this](bool) { updatePDBLayout(); });

    ui->scriptEditor->setFont(Config()->getFont());
    ui->scriptEditor->setMinimumHeight(100);
    auto *scriptDialog = setupOptionsDialog(
        ui->scriptButton, ui->scriptOptions, tr("Run Script on Open"),
        {ui->scriptCheckBox, ui->scriptLineEdit, ui->scriptEditor});
    connect(scriptDialog, &QDialog::accepted, this, &InitialOptionsDialog::updateScriptButton);
    connect(ui->scriptLineEdit, &QLineEdit::textEdited, this, [this](const QString &path) {
        ui->scriptCheckBox->setChecked(!path.isEmpty());
    });
    connect(ui->scriptLineEdit, &QLineEdit::textChanged, ui->scriptLineEdit, &QWidget::setToolTip);
    auto *ok = scriptDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    auto validate = [this, ok, hint = ui->scriptHint->text()]() {
        const QFileInfo file(ui->scriptLineEdit->text());
        const bool valid = !ui->scriptCheckBox->isChecked() || (file.isFile() && file.isReadable());
        ok->setEnabled(valid);
        ui->scriptHint->setText(
            valid ? hint : tr("Choose a readable file or uncheck “Run script file”."));
    };
    connect(ui->scriptCheckBox, &QCheckBox::toggled, this, validate);
    connect(ui->scriptLineEdit, &QLineEdit::textChanged, this, validate);
    connect(ui->scriptButton, &QPushButton::clicked, this, [this, validate]() {
        validate();
        ui->scriptEditor->setFocus();
    });

    connect(ui->cancelButton, &QPushButton::clicked, this, &InitialOptionsDialog::reject);

    for (auto *box : {ui->binCheckBox, ui->vaCheckBox, ui->backgroundBinCheckBox}) {
        connect(box, &QCheckBox::toggled, this, &InitialOptionsDialog::updateBackgroundOptions);
    }
    on_analSlider_valueChanged(ui->analSlider->value());
}

void InitialOptionsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!isFullScreen() && !isMaximized()) {
        fitContents(this, ui->scrollArea);
    }
}

InitialOptionsDialog::~InitialOptionsDialog() {}

void InitialOptionsDialog::updateCPUComboBox()
{
    QString currentText = ui->cpuComboBox->lineEdit()->text();
    ui->cpuComboBox->clear();

    QString arch = getSelectedArch();
    QStringList cpus;
    if (!arch.isEmpty()) {
        auto pluginDescr = std::find_if(
            asmPlugins.begin(), asmPlugins.end(), [&](const RAsmPluginDescription &plugin) {
                return plugin.name == arch;
            });
        if (pluginDescr != asmPlugins.end()) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
            cpus = pluginDescr->cpus.split(",", Qt::SkipEmptyParts);
#else
            cpus = pluginDescr->cpus.split(",", QString::SkipEmptyParts);
#endif
        }
    }

    ui->cpuComboBox->addItem("");
    ui->cpuComboBox->addItems(cpus);

    ui->cpuComboBox->lineEdit()->setText(currentText);
}

void InitialOptionsDialog::savePersistentOptions()
{
    QSettings settings;
    settings.beginGroup("InitialOptions");
    settings.setValue("analLevel", ui->analSlider->value());
    AnalysisCommands item;
    foreach (item, analysisCommands) {
        settings.setValue("anal/" + item.commandDesc.command, item.checkbox->isChecked());
    }
    settings.setValue("writeEnabled", ui->writeCheckBox->isChecked());
    settings.setValue("loadBinInfo", ui->binCheckBox->isChecked());
    settings.setValue("loadBinCache", ui->binCacheCheckBox->isChecked());
    settings.setValue("demangle", ui->demangleCheckBox->isChecked());
    settings.setValue("analVars", ui->varCheckBox->isChecked());
    settings.endGroup();
}

void InitialOptionsDialog::restorePersistentOptions()
{
    QSettings settings;
    settings.beginGroup("InitialOptions");
    if (!settings.contains("analLevel")) {
        settings.endGroup();
        return;
    }
    int level = settings.value("analLevel").toInt();
    if (level == 6) {
        AnalysisCommands item;
        foreach (item, analysisCommands) {
            item.checkbox->setChecked(
                settings.value("anal/" + item.commandDesc.command, item.checked).toBool());
        }
    }
    ui->analSlider->setValue(level);
    ui->writeCheckBox->setChecked(
        settings.value("writeEnabled", ui->writeCheckBox->isChecked()).toBool());
    ui->binCheckBox->setChecked(
        settings.value("loadBinInfo", ui->binCheckBox->isChecked()).toBool());
    ui->binCacheCheckBox->setChecked(
        settings.value("loadBinCache", ui->binCacheCheckBox->isChecked()).toBool());
    ui->demangleCheckBox->setChecked(
        settings.value("demangle", ui->demangleCheckBox->isChecked()).toBool());
    ui->varCheckBox->setChecked(settings.value("analVars", ui->varCheckBox->isChecked()).toBool());
    settings.endGroup();
}

QList<QString> InitialOptionsDialog::getAnalysisCommands(const InitialOptions &options)
{
    QList<QString> commands;
    for (auto &commandDesc : options.analCmd) {
        commands << commandDesc.command;
    }
    return commands;
}

void InitialOptionsDialog::loadOptions(const InitialOptions &options)
{
    debugMode = options.debug;
    if (debugMode) {
        // Debug mode: user wants to attach, not wait for aaa.
        analLevel = 0;
    } else if (options.analCmd.isEmpty()) {
        analLevel = 0;
    } else if (options.analCmd.first().command == "aa") {
        analLevel = 1;
    } else if (options.analCmd.first().command == "aac") {
        analLevel = 2;
    } else if (options.analCmd.first().command == "aaa") {
        analLevel = 3;
    } else if (options.analCmd.first().command == "aaaa") {
        analLevel = 4;
    } else if (options.analCmd.first().command == "aaaaa") {
        analLevel = 5;
    } else {
        analLevel = 6;
        AnalysisCommands item;
        QList<QString> commands = getAnalysisCommands(options);
        foreach (item, analysisCommands) {
            qInfo() << item.commandDesc.command;
            item.checkbox->setChecked(commands.contains(item.commandDesc.command));
        }
    }

    // A companion file is a suggestion, never permission to execute its contents.
    const QString companion = main->getFilename() + QStringLiteral(".r2");
    const bool found = options.script.isEmpty() && !reuseCurrentFile
                       && !main->getFilename().isEmpty() && QFileInfo(companion).isFile();
    ui->scriptEditor->clear();
    ui->scriptCheckBox->setChecked(!options.script.isEmpty());
    ui->scriptLineEdit->setText(found ? companion : options.script);
    updateScriptButton();
    if (!options.script.isEmpty()) {
        analLevel = 0;
    }

    ui->analSlider->setValue(analLevel);

    shellcode = options.shellcode;

    if (!options.forceBinPlugin.isEmpty()) {
        ui->formatComboBox->setCurrentText(options.forceBinPlugin);
    } else {
        ui->formatComboBox->setCurrentIndex(0);
    }

    if (!options.arch.isEmpty()) {
        ui->archComboBox->setCurrentText(options.arch);
        updateCPUComboBox();
    }

    if (!options.cpu.isEmpty()) {
        ui->cpuComboBox->setCurrentText(options.cpu);
    } else {
        ui->cpuComboBox->setCurrentIndex(0);
    }

    ui->bitsComboBox->setCurrentText(options.bits > 0 ? QString::number(options.bits) : tr("Auto"));

    if (!options.os.isEmpty()) {
        ui->kernelComboBox->setCurrentText(options.os);
    }

    switch (options.endian) {
    case InitialOptions::Endianness::Little:
        ui->endiannessComboBox->setCurrentIndex(1);
        break;
    case InitialOptions::Endianness::Big:
        ui->endiannessComboBox->setCurrentIndex(2);
        break;
    default:
        ui->endiannessComboBox->setCurrentIndex(0);
        break;
    }

    if (options.binLoadAddr != RVA_INVALID) {
        ui->entry_loadOffset->setText(RAddressString(options.binLoadAddr));
    }

    if (options.mapAddr != RVA_INVALID) {
        ui->entry_mapOffset->setText(RAddressString(options.mapAddr));
    }

    ui->writeCheckBox->setChecked(options.writeEnabled);
    ui->vaCheckBox->setChecked(options.useVA);
    ui->binCheckBox->setChecked(options.loadBinInfo);
    ui->binCacheCheckBox->setChecked(options.loadBinCache);
    ui->demangleCheckBox->setChecked(options.demangle);
    ui->varCheckBox->setChecked(options.analVars);

    if (!debugMode && options.script.isEmpty()) {
        restorePersistentOptions();
    }
    if (reuseCurrentFile) {
        ui->okButton->setText(tr("Analyze"));
    }
    on_analSlider_valueChanged(ui->analSlider->value());
}

void InitialOptionsDialog::updateBackgroundOptions()
{
    const bool analyze = ui->analSlider->value() > 0;
    const bool canLoad = !reuseCurrentFile && !main->getFilename().startsWith("malloc:")
                         && ui->vaCheckBox->isChecked();
    ui->binCheckBox->setEnabled(canLoad);
    const bool backgroundAllowed = !debugMode && !core->currentlyDebugging;
    ui->backgroundOptions->setEnabled(backgroundAllowed);
    const bool canLoadBin = canLoad && ui->binCheckBox->isChecked() && backgroundAllowed;
    ui->backgroundBinCheckBox->setEnabled(canLoadBin);
    if (!canLoadBin) {
        ui->backgroundBinCheckBox->setChecked(false);
    }
    // As with r2 -t -A, analysis must wait for RBin, without blocking the GUI.
    const bool waitForBin = ui->backgroundBinCheckBox->isChecked();
    ui->backgroundAnalysisCheckBox->setEnabled(analyze && !waitForBin);
    if (!analyze || waitForBin) {
        ui->backgroundAnalysisCheckBox->setChecked(analyze);
    }
    ui->backgroundHint->setText(
        waitForBin && analyze
            ? tr("Analysis starts after loading. Editing or running commands may cause crashes.")
            : tr("Browse while loading. Editing or running commands may cause crashes."));
}

void InitialOptionsDialog::setTooltipWithConfigHelp(QWidget *w, const char *config)
{
    w->setToolTip(QStringLiteral("%1 (%2)").arg(core->getConfigDescription(config)).arg(config));
}

QString InitialOptionsDialog::getSelectedArch() const
{
    QVariant archValue = ui->archComboBox->currentData();
    return archValue.isValid() ? archValue.toString() : nullptr;
}

QString InitialOptionsDialog::getSelectedCPU() const
{
    QString cpu = ui->cpuComboBox->currentText();
    if (cpu.isNull() || cpu.isEmpty()) {
        return nullptr;
    }
    return cpu;
}

int InitialOptionsDialog::getSelectedBits() const
{
    QString sel_bits = ui->bitsComboBox->currentText();
    if (sel_bits != "Auto") {
        return sel_bits.toInt();
    }

    return 0;
}

InitialOptions::Endianness InitialOptionsDialog::getSelectedEndianness() const
{
    switch (ui->endiannessComboBox->currentIndex()) {
    case 1:
        return InitialOptions::Endianness::Little;
    case 2:
        return InitialOptions::Endianness::Big;
    default:
        return InitialOptions::Endianness::Auto;
    }
}

QString InitialOptionsDialog::getSelectedOS() const
{
    QVariant os = ui->kernelComboBox->currentData();
    return os.isValid() ? os.toString() : nullptr;
}

QList<CommandDescription> InitialOptionsDialog::getSelectedAdvancedAnalCmds() const
{
    QList<CommandDescription> advanced = QList<CommandDescription>();
    if (ui->analSlider->value() == 6) {
        AnalysisCommands item;
        foreach (item, analysisCommands) {
            if (item.checkbox->isChecked()) {
                advanced << item.commandDesc;
            }
        }
    }
    return advanced;
}

static void applyFileOptions(
    const InitialOptions &options,
    const QString &scriptText,
    const std::function<void(const QString &)> &appendLog)
{
    auto *iaito = Core();
    iaito->setCPU(options.arch, options.cpu, options.bits);
    iaito->setConfig("anal.vars", options.analVars);
    if (!options.os.isNull()) {
        iaito->setConfig("asm.os", options.os);
    }
    if (!options.pdbFile.isNull()) {
        appendLog(InitialOptionsDialog::tr("Loading PDB file..."));
        iaito->loadPDB(options.pdbFile);
    }
    if (!options.shellcode.isNull() && options.shellcode.size() / 2 > 0) {
        appendLog(InitialOptionsDialog::tr("Loading shellcode..."));
        iaito->cmdRaw("wx " + options.shellcode);
    }
    if (options.endian != InitialOptions::Endianness::Auto) {
        iaito->setEndianness(options.endian == InitialOptions::Endianness::Big);
    }
    iaito->cmdRaw("fs *");
    if (!options.script.isEmpty()) {
        appendLog(InitialOptionsDialog::tr("Executing script..."));
        iaito->loadScript(options.script);
    }
    if (!scriptText.trimmed().isEmpty()) {
        appendLog(InitialOptionsDialog::tr("Running pasted commands..."));
        r_core_cmd_lines(iaito->core(), scriptText.toUtf8().constData());
    }
}

void InitialOptionsDialog::setupAndStartAnalysis()
{
    InitialOptions options;

    options.filename = main->getFilename();
    if (!options.filename.isEmpty()) {
        main->setWindowTitle("iaito – " + options.filename);
    }
    options.shellcode = this->shellcode;

    // -B: bin header offset in file.
    if (ui->entry_loadOffset->text().length() > 0) {
        options.binLoadAddr = Core()->math(ui->entry_loadOffset->text());
    }

    // -m: map address once loaded.
    options.mapAddr = Core()->math(ui->entry_mapOffset->text());
    options.arch = getSelectedArch();
    options.cpu = getSelectedCPU();
    options.bits = getSelectedBits();
    options.os = getSelectedOS();
    options.analVars = ui->varCheckBox->isChecked();
    options.writeEnabled = ui->writeCheckBox->isChecked();
    options.useVA = ui->vaCheckBox->isChecked();
    options.loadBinInfo = ui->binCheckBox->isChecked();
    options.loadBinCache = ui->binCacheCheckBox->isChecked();
    QVariant forceBinPluginData = ui->formatComboBox->currentData();
    if (!forceBinPluginData.isNull()) {
        RBinPluginDescription pluginDesc = forceBinPluginData.value<RBinPluginDescription>();
        options.forceBinPlugin = pluginDesc.name;
    }
    options.demangle = ui->demangleCheckBox->isChecked();
    if (ui->pdbCheckBox->isChecked()) {
        options.pdbFile = ui->pdbLineEdit->text();
    }
    if (ui->scriptCheckBox->isChecked()) {
        options.script = ui->scriptLineEdit->text();
    }
    const QString scriptText = ui->scriptEditor->toPlainText();

    options.endian = getSelectedEndianness();
    options.debug = debugMode;

    int level = ui->analSlider->value();
    switch (level) {
    case 0:
        options.analCmd = {};
        break;
    case 1:
        options.analCmd = {{"aa", "Auto analysis"}};
        break;
    case 2:
        options.analCmd = {{"aac", "Analyse function calls"}};
        break;
    case 3:
        options.analCmd = {{"aaa", "Advanced Auto analysis"}};
        break;
    case 4:
        options.analCmd = {{"aaaa", "Experimental analysis"}};
        break;
    case 5:
        options.analCmd = {{"aaaaa", "Unstable analysis"}};
        break;
    case 6:
        options.analCmd = getSelectedAdvancedAnalCmds();
        break;
    default:
        options.analCmd = {};
        break;
    }

    if (options.filename.endsWith("://") || options.filename.isEmpty()) {
        QMessageBox::warning(this, tr("Error"), tr("Please select a file"));
        return;
    }
    if (options.filename.startsWith("malloc:")) {
        options.loadBinInfo = false;
    }

    MainWindow *main = this->main;
    IaitoCore *iaito = Core();
    bool reuseFile = this->reuseCurrentFile;
    const bool backgroundBin = ui->backgroundBinCheckBox->isEnabled()
                               && ui->backgroundBinCheckBox->isChecked();
    const bool backgroundAnalysis = !options.analCmd.isEmpty()
                                    && ui->backgroundAnalysisCheckBox->isEnabled()
                                    && ui->backgroundAnalysisCheckBox->isChecked();
    QSharedPointer<InitialLoadTask> binTask;

    ResponsiveDialog progressDialog;
    progressDialog.setWindowTitle(tr("Analyzing Program"));
    progressDialog.resize(500, 350);
    progressDialog.setWindowFlags(
        progressDialog.windowFlags() & ~Qt::WindowContextHelpButtonHint
        & ~Qt::WindowCloseButtonHint);

    QVBoxLayout layout(&progressDialog);

    QLabel timeLabel(tr("Running..."));
    layout.addWidget(&timeLabel);

    QProgressBar progressBar;
    progressBar.setRange(0, 0);
    progressBar.setTextVisible(false);
    layout.addWidget(&progressBar);

    QPlainTextEdit logText;
    logText.setReadOnly(true);
    logText.setFont(qhelpers::logFont());
    layout.addWidget(&logText);

    QDialogButtonBox progressButtons;
    QPushButton interruptBtn(tr("Interrupt"));
    progressButtons.addButton(&interruptBtn, QDialogButtonBox::ActionRole);
    layout.addWidget(&progressButtons);

    // Don't processEvents() here: analysisBreakCallback already pumps, re-entry would recurse.
    auto appendLog = [&logText](const QString &msg) {
        logText.appendPlainText(msg);
        QScrollBar *sb = logText.verticalScrollBar();
        sb->setValue(sb->maximum());
    };

    // Timer re-asserts breaked flag: r2 phases clear it via break_push/pop.
    bool interrupted = false;
    RCore *rcore = iaito->core_;
    QTimer interruptTimer;
    interruptTimer.setInterval(100);
    interruptTimer.setSingleShot(false);
    QObject::connect(&interruptTimer, &QTimer::timeout, &progressDialog, [&]() {
        iaito->setConsBreaked();
    });
    QObject::connect(&interruptBtn, &QPushButton::clicked, &progressDialog, [&]() {
        iaito->setConsBreaked();
        interrupted = true;
        interruptTimer.start();
        interruptBtn.setEnabled(false);
        interruptBtn.setText(tr("Interrupting..."));
    });

    QElapsedTimer elapsed;
    elapsed.start();
    QTimer timeLabelTimer;
    QObject::connect(&timeLabelTimer, &QTimer::timeout, &progressDialog, [&]() {
        int secs = (elapsed.elapsed() + 500) / 1000;
        int mins = secs / 60;
        int hrs = mins / 60;
        QString label = tr("Running for") + " ";
        if (hrs) {
            label += QString::number(hrs) + "h ";
        }
        if (mins) {
            label += QString::number(mins % 60) + "m ";
        }
        label += QString::number(secs % 60) + "s";
        timeLabel.setText(label);
    });
    timeLabelTimer.start(1000);

    s_analysisLogWidget = &logText;

    // ESC on the progress dialog asks to interrupt instead of closing it.
    class ProgressCloseFilter : public QObject
    {
    public:
        bool *interrupted;
        QTimer *interruptTimer;
        QPushButton *interruptBtn;
        IaitoCore *iaito;
        ProgressCloseFilter(
            QObject *parent,
            bool *interrupted,
            QTimer *interruptTimer,
            QPushButton *interruptBtn,
            IaitoCore *iaito)
            : QObject(parent)
            , interrupted(interrupted)
            , interruptTimer(interruptTimer)
            , interruptBtn(interruptBtn)
            , iaito(iaito)
        {}

    protected:
        bool eventFilter(QObject *obj, QEvent *event) override
        {
            if (event->type() == QEvent::KeyPress) {
                QKeyEvent *ke = static_cast<QKeyEvent *>(event);
                if (ke->key() == Qt::Key_Escape) {
                    if (*interrupted) {
                        return true;
                    }
                    auto ret = QMessageBox::question(
                        qobject_cast<QWidget *>(obj),
                        tr("Stop Analysis"),
                        tr("Do you want to interrupt the current analysis?"),
                        QMessageBox::Yes | QMessageBox::No,
                        QMessageBox::No);
                    if (ret == QMessageBox::Yes) {
                        iaito->setConsBreaked();
                        *interrupted = true;
                        interruptTimer->start();
                        interruptBtn->setEnabled(false);
                        interruptBtn->setText(tr("Interrupting..."));
                    }
                    return true;
                }
            }
            return QObject::eventFilter(obj, event);
        }
    };
    progressDialog.installEventFilter(
        new ProgressCloseFilter(&progressDialog, &interrupted, &interruptTimer, &interruptBtn, iaito));

    // Keep 'this' alive through processEvents() below (done() would free it).
    // Disable quitOnLastWindowClosed: a pumped quit between here and finalizeOpen() kills the app mid-aaa.
    const bool prevQuitOnLastClosed = QApplication::quitOnLastWindowClosed();
    QApplication::setQuitOnLastWindowClosed(false);
    setAttribute(Qt::WA_DeleteOnClose, false);
    done(0);
    if (!backgroundBin && !(reuseFile && backgroundAnalysis)) {
        progressDialog.show();
        QApplication::processEvents();
    }

    // Install break + log callbacks BEFORE loadFile so r2's internal
    // r_cons_is_breaked() calls pump Qt events during file loading.
    // Without this, the dialog is mapped but never painted until analysis starts.
    RConsBreak oldCbBreak = rcore->cons->cb_break;
    void *oldCbBreakUser = rcore->cons->user;
    rcore->cons->cb_break = analysisBreakCallback;
    rcore->cons->user = nullptr;
    r_log_add_callback(analysisLogCallback, nullptr);

    auto restoreAnalysisCallbacks = [&]() {
        r_log_del_callback(analysisLogCallback);
        s_analysisLogWidget = nullptr;
        rcore->cons->cb_break = oldCbBreak;
        rcore->cons->user = oldCbBreakUser;
        // Clear stale breaked state so it doesn't leak into the UI phase.
        r_cons_break_clear(rcore->cons);
        interruptTimer.stop();
        timeLabelTimer.stop();
    };

    int perms = R_PERM_RX;
    if (options.writeEnabled) {
        perms |= R_PERM_W;
        emit iaito->ioModeChanged();
    }
    iaito->setConfig("bin.demangle", options.demangle);
    if (options.debug) {
        // Must be set before loadFile so r2 treats the session as debug from the first call.
        iaito->setConfig("cfg.debug", true);
    }

    if (!reuseFile && options.filename.length()) {
        appendLog(tr("Loading the file..."));
        bool fileLoaded = iaito->loadFile(
            options.filename,
            options.binLoadAddr,
            options.mapAddr,
            perms,
            options.useVA,
            options.loadBinCache,
            options.loadBinInfo,
            options.forceBinPlugin,
            backgroundBin ? &binTask : nullptr);
        if (!fileLoaded) {
            restoreAnalysisCallbacks();
            progressDialog.hide();
            QApplication::processEvents();
            QApplication::setQuitOnLastWindowClosed(prevQuitOnLastClosed);
            main->openNewFileFailed();
            deleteLater();
            return;
        }
    }

    if (!binTask) {
        applyFileOptions(options, scriptText, appendLog);
    }

    if (binTask || backgroundAnalysis) {
        // The progress widgets and their r2 callbacks belong to the GUI thread.
        restoreAnalysisCallbacks();
        progressDialog.hide();
        if (!reuseFile) {
            main->finalizeOpen(bool(binTask));
        }
        QApplication::setQuitOnLastWindowClosed(prevQuitOnLastClosed);
        auto startAnalysis = [main, commands = options.analCmd]() {
            if (!commands.isEmpty()) {
                main->startBackgroundLoad(QSharedPointer<InitialLoadTask>::create(commands));
            }
        };
        if (binTask) {
            main->startBackgroundLoad(binTask, [main, options, scriptText, iaito, startAnalysis]() {
                applyFileOptions(
                    options, scriptText, [iaito](const QString &msg) { iaito->message(msg); });
                iaito->getOpcodes();
                iaito->updateSeek();
                main->refreshAll();
                startAnalysis();
            });
        } else if (!interrupted) {
            startAnalysis();
        }
        deleteLater();
        return;
    }

    if (!options.analCmd.empty()) {
        const bool boi = iaito->getConfigb("esil.breakoninvalid");
        iaito->setConfig("esil.breakoninvalid", false);
        for (const CommandDescription &cmd : options.analCmd) {
            if (interrupted) {
                break;
            }
            appendLog(cmd.command + " : " + cmd.description);
            iaito->cmd(cmd.command);
        }
        iaito->setConfig("esil.breakoninvalid", boi);
        if (!interrupted) {
            appendLog(tr("Analysis complete!"));
        }
    } else {
        appendLog(tr("Skipping Analysis."));
    }

    restoreAnalysisCallbacks();

    if (options.debug) {
        // Load native backend and flag session as debug so finalizeOpen picks LAYOUT_DEBUG.
        iaito->cmdRaw("dL native");
        iaito->currentlyDebugging = true;
        iaito->setConfig("asm.flags", false);
        iaito->currentlyOpenFile = iaito->getFilePath();
        if (options.filename.startsWith("dbg://")) {
            bool ok;
            int pid = options.filename.mid(6).toInt(&ok);
            if (ok && pid > 0) {
                iaito->currentlyAttachedToPID = pid;
            }
        }
        iaito->syncAndSeekProgramCounter();
        emit iaito->toggleDebugView();
    }

    progressDialog.hide();
    main->finalizeOpen();
    QApplication::setQuitOnLastWindowClosed(prevQuitOnLastClosed);
    deleteLater();
}

void InitialOptionsDialog::on_okButton_clicked()
{
    ui->okButton->setEnabled(false);
    savePersistentOptions();
    setupAndStartAnalysis();
}

QString InitialOptionsDialog::analysisDescription(int level)
{
    switch (level) {
    case 0:
        return tr("No analysis");
    case 1:
        return tr("Analyze symbols (aa)");
    case 2:
        return tr("Analyze function calls (aac)");
    case 3:
        return tr("Advanced analysis (aaa)");
    case 4:
        return tr("Experimental analysis (aaaa)");
    case 5:
        return tr("Unstable analysis (aaaaa)");
    case 6:
        return tr("Custom analysis steps");
    default:
        return {};
    }
}

void InitialOptionsDialog::on_analSlider_valueChanged(int value)
{
    ui->analDescription->setText(analysisDescription(value));
    ui->analCheckBox->setChecked(value != 0);
    ui->varCheckBox->setEnabled(value != 0);
    ui->stepsButton->setVisible(value == 6);
    updateBackgroundOptions();
}

void InitialOptionsDialog::on_analCheckBox_clicked(bool checked)
{
    if (!checked) {
        analLevel = ui->analSlider->value();
    }
    ui->analSlider->setValue(checked ? (analLevel > 0 ? analLevel : 3) : 0);
}

void InitialOptionsDialog::on_archComboBox_currentIndexChanged(int)
{
    updateCPUComboBox();
}

void InitialOptionsDialog::updatePDBLayout()
{
    ui->pdbWidget->setEnabled(ui->pdbCheckBox->isChecked());
}

void InitialOptionsDialog::on_pdbSelectButton_clicked()
{
    QFileDialog dialog(ui->pdbSelectButton->window());
    dialog.setWindowTitle(tr("Select PDB file"));
    dialog.setNameFilters({tr("PDB file (*.pdb)"), tr("All files (*)")});

    if (!dialog.exec()) {
        return;
    }

    const QString &fileName = QDir::toNativeSeparators(dialog.selectedFiles().first());

    if (!fileName.isEmpty()) {
        ui->pdbLineEdit->setText(fileName);
    }
}

void InitialOptionsDialog::updateScriptButton()
{
    if (ui->scriptCheckBox->isChecked() || !ui->scriptEditor->toPlainText().trimmed().isEmpty()) {
        ui->scriptButton->setText(tr("Edit script…"));
    } else if (ui->scriptLineEdit->text() == main->getFilename() + QStringLiteral(".r2")) {
        ui->scriptButton->setText(tr("Script (.r2 found)…"));
    } else {
        ui->scriptButton->setText(tr("Script…"));
    }
}

void InitialOptionsDialog::on_scriptSelectButton_clicked()
{
    QFileDialog dialog(ui->scriptSelectButton->window());
    dialog.setWindowTitle(tr("Select radare2 script file"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setDirectory(QFileInfo(main->getFilename()).absolutePath());
    dialog.setNameFilters({tr("Script file (*.r2)"), tr("All files (*)")});

    if (!dialog.exec()) {
        return;
    }

    const QString &fileName = QDir::toNativeSeparators(dialog.selectedFiles().first());

    if (!fileName.isEmpty()) {
        ui->scriptLineEdit->setText(fileName);
        ui->scriptCheckBox->setChecked(true);
    }
}

void InitialOptionsDialog::reject()
{
    done(0);
    if (!reuseCurrentFile) {
        main->displayNewFileDialog();
    }
}
