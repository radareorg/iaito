#include "R2AiSettingsDialog.h"
#include "common/R2AiConnection.h"
#include "common/ResponsiveDialog.h"
#include "core/Iaito.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextDocument>
#include <QVBoxLayout>

#include <limits>

namespace {

QString r2aiFilePath(const char *relativePath)
{
    char *path = r_file_home(relativePath);
    const QString result = QString::fromUtf8(path);
    r_mem_free(path);
    return result;
}

void setConnectionOption(
    QStringList &lines, const QString &key, const QString &shortcut, const QString &value)
{
    QString pattern
        = QStringLiteral("-e\\s+(?:r2ai\\.)?%1\\s*=").arg(QRegularExpression::escape(key));
    if (!shortcut.isEmpty()) {
        pattern += QStringLiteral("|%1(?:\\s|$)").arg(shortcut);
    }
    const QRegularExpression option(QStringLiteral("^\\s*(?:r2ai\\s+)?(?:%1)").arg(pattern));
    const QString assignment = shortcut.isEmpty() || value.isEmpty()
                                   ? QStringLiteral("-e %1=%2").arg(key, value)
                                   : QStringLiteral("%1 %2").arg(shortcut, value);
    // Replace the last definition because r2ai processes the file in order.
    for (int i = lines.size() - 1; i >= 0; --i) {
        if (option.match(lines.at(i)).hasMatch()) {
            // Under ACP, -m prints a warning and discards the direct model override.
            if (key == QLatin1String("api") && value == QLatin1String("acp")) {
                static const QRegularExpression model(
                    QStringLiteral("^\\s*(?:r2ai\\s+)?-m(?:\\s.*)?$"));
                const int lastModel = lines.lastIndexOf(model);
                if (lastModel > i) {
                    lines.insert(lastModel + 1, assignment);
                    lines.removeAt(i);
                    return;
                }
            }
            lines[i] = assignment;
            return;
        }
    }
    if (!lines.isEmpty() && lines.last().isEmpty()) {
        lines.insert(lines.size() - 1, assignment);
    } else {
        lines.append(assignment);
        lines.append(QString());
    }
}

QLabel *description(const QString &text)
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    return label;
}

} // namespace

R2AiSettingsDialog::R2AiSettingsDialog(QWidget *parent, bool chooseAgent)
    : QDialog(parent)
{
    setWindowTitle(tr("AI Settings"));
    resize(620, 460);
    auto *layout = new QVBoxLayout(this);
    tabs = new QTabWidget(this);
    layout->addWidget(tabs);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    saveButton = buttons->button(QDialogButtonBox::Save);
    connect(buttons, &QDialogButtonBox::accepted, this, &R2AiSettingsDialog::save);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    addConnectionTab(chooseAgent);
    addFileTab(
        tr("Configuration"),
        ".config/r2ai/rc",
        tr("Startup options use -e key=value. r2ai reads this file when it starts."));
    addFileTab(
        tr("Identity"),
        ".config/r2ai/IDENTITY.md",
        tr("Name, voice, and style. Changes apply to new requests."));
    addFileTab(
        tr("Soul"),
        ".config/r2ai/SOUL.md",
        tr("Values and behavior. Changes apply to new requests."));
}

void R2AiSettingsDialog::addConnectionTab(bool chooseAgent)
{
    auto *page = new QWidget(tabs);
    auto *layout = new QVBoxLayout(page);
    auto *modes = new QHBoxLayout;
    modes->setContentsMargins(10, 4, 10, 4);
    modes->setSpacing(22);
    agentMode = new QRadioButton(tr("ACP agent"), page);
    agentMode->setObjectName("aiAgentMode");
    auto *directMode = new QRadioButton(tr("Direct model"), page);
    directMode->setObjectName("aiDirectMode");
    modes->addWidget(agentMode);
    modes->addWidget(directMode);
    modes->addStretch();
    layout->addLayout(modes);

    QStringList providers = Core()->cmdList("r2ai -e api=?");
    providers.removeAll(QStringLiteral("acp"));
    const bool currentAgent = Core()->getConfig("r2ai.api") == QLatin1String("acp");
    auto *pages = new QStackedWidget(page);
    pages->addWidget(createModelPage(providers));
    pages->addWidget(createAgentPage());
    connect(provider, &QComboBox::currentTextChanged, this, &R2AiSettingsDialog::updateAgentStatus);
    layout->addWidget(pages);
    layout->addWidget(description(
        tr("Changing the connection starts a new chat. "
           "Existing chats keep their connection.")));
    connect(agentMode, &QRadioButton::toggled, this, [this, pages](bool active) {
        pages->setCurrentIndex(active ? 1 : 0);
        updateAgentStatus();
    });
    const QString unavailable = R2AiConnection::agentUnavailableReason();
    agentMode->setEnabled(unavailable.isEmpty());
    if (!unavailable.isEmpty()) {
        layout->addWidget(description(unavailable));
    }
    if (currentAgent || (chooseAgent && agentMode->isEnabled())) {
        agentMode->setChecked(true);
    } else {
        directMode->setChecked(true);
    }
    updateAgentStatus();
    ResponsiveDialog::makeScrollable(page);
    tabs->addTab(page, tr("Connection"));
}

QWidget *R2AiSettingsDialog::createModelPage(QStringList providers)
{
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    provider = new QComboBox(page);
    provider->setObjectName("aiProvider");
    const QString currentProvider = Core()->getConfig("r2ai.api");
    if (currentProvider != QLatin1String("acp") && !currentProvider.isEmpty()
        && !providers.contains(currentProvider)) {
        providers.append(currentProvider);
    }
    provider->addItems(providers);
    provider->setCurrentIndex(provider->findText(currentProvider));
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    provider->setPlaceholderText(tr("Choose a provider"));
#endif
    model = new QLineEdit(page);
    model->setObjectName("aiModel");
    model->setPlaceholderText(tr("Provider default"));
    baseUrl = new QLineEdit(page);
    baseUrl->setObjectName("aiBaseUrl");
    baseUrl->setPlaceholderText(tr("Provider default"));
    auto *apiKey = new QPushButton(tr("Set API Key…"), page);
    connect(apiKey, &QPushButton::clicked, this, &R2AiSettingsDialog::editApiKey);
    form->addRow(tr("Provider"), provider);
    form->addRow(tr("Model"), model);
    form->addRow(tr("Base URL"), baseUrl);
    form->addRow(apiKey);
    auto *hint = description(QString());
    form->addRow(hint);
    const auto updateProvider = [this, hint, apiKey]() {
        const auto connection = R2AiConnection::current();
        const bool current = provider->currentText() == connection.provider;
        model->setText(current ? connection.model : QString());
        baseUrl->setText(current ? connection.baseUrl : QString());
        apiKey->setEnabled(provider->currentIndex() >= 0);
        if (provider->currentIndex() < 0) {
            hint->setText(tr("Choose a provider to configure its model and credentials."));
            return;
        }
        hint->setText(tr("Leave the model blank for the provider default. For a custom server, "
                         "include the full API root, such as https://example.com/v1.\n\n"
                         "If required, set %1_API_KEY or save a key in r2ai’s keys file.")
                          .arg(provider->currentText().toUpper()));
    };
    connect(provider, &QComboBox::currentTextChanged, this, updateProvider);
    updateProvider();
    return page;
}

QWidget *R2AiSettingsDialog::createAgentPage()
{
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    agent = new QComboBox(page);
    agent->setObjectName("aiAgent");
    for (const auto &preset : R2AiConnection::agents()) {
        agent->addItem(preset.name, preset.command);
        agent->setItemData(agent->count() - 1, preset.setup, Qt::ToolTipRole);
    }
    const int custom = agent->count();
    agent->addItem(tr("Custom"), QString());
    agent->setItemData(
        custom,
        tr("Enter a trusted ACP stdio command. Quote paths containing "
           "spaces. Use the agent’s own sign-in flow."),
        Qt::ToolTipRole);
    command = new QLineEdit(Core()->getConfig("r2ai.acp.command"), page);
    command->setObjectName("aiAgentCommand");
    command->setPlaceholderText(tr("Executable and arguments"));
    auto *commandRow = new QHBoxLayout;
    commandRow->addWidget(command, 1);
    auto *browse = new QPushButton(tr("Browse…"), page);
    commandRow->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getOpenFileName(this, tr("Choose an ACP executable"));
        if (!path.isEmpty()) {
            const QString preset = agent->currentData().toString();
            const QString args = preset.mid(R2AiConnection::executable(preset).size());
            if (path.contains(QLatin1Char(' '))) {
                path = QStringLiteral("\"%1\"").arg(path);
            }
            command->setText(path + args);
        }
    });
    agentStatus = description(QString());
    agentStatus->setObjectName("aiAgentStatus");
    timeout = new QSpinBox(page);
    timeout->setObjectName("aiAgentTimeout");
    timeout->setRange(1, std::numeric_limits<int>::max());
    timeout->setValue(Core()->getConfigi("r2ai.acp.timeout"));
    timeout->setSuffix(tr(" s"));
    timeout->setToolTip(tr("Time limit for starting the agent and for each prompt."));
    form->addRow(tr("Agent"), agent);
    form->addRow(tr("Command"), commandRow);
    form->addRow(QString(), agentStatus);
    form->addRow(tr("Timeout"), timeout);
    timeout->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto *setup = description(QString());
    setup->setStyleSheet(QStringLiteral(
        "QLabel { background: palette(base); color: palette(text); border-radius: 8px;"
        " padding: 10px 12px; }"));
    form->addRow(tr("Terminal setup"), setup);
    form->addRow(description(
        tr("Choose the model and configure permissions in your agent. "
           "Agents with MCP over HTTP can request radare2 commands.")));

    const auto syncPreset = [this, setup, custom]() {
        const QSignalBlocker blocker(agent);
        const int index = agent->findData(command->text().trimmed());
        agent->setCurrentIndex(index < 0 ? custom : index);
        setup->setText(agent->currentData(Qt::ToolTipRole).toString());
        updateAgentStatus();
    };
    connect(command, &QLineEdit::textChanged, this, syncPreset);
    connect(
        agent,
        QOverload<int>::of(&QComboBox::currentIndexChanged),
        this,
        [this, custom, setup](int index) {
            if (index == custom) {
                setup->setText(agent->currentData(Qt::ToolTipRole).toString());
                command->setFocus();
                command->selectAll();
            } else {
                command->setText(agent->currentData().toString());
            }
        });
    syncPreset();
    return page;
}

void R2AiSettingsDialog::updateAgentStatus()
{
    const QString value = command->text().trimmed();
    const QString program = R2AiConnection::executable(value);
    // r2ai loads -e assignments through the radare2 command parser.
    static const QRegularExpression operators(QStringLiteral("[\\r\\n;|<>~@#$`&]"));
    const bool valid = !program.isEmpty() && !value.contains(operators);
    saveButton->setEnabled(agentMode->isChecked() ? valid : provider->currentIndex() >= 0);
    if (program.isEmpty()) {
        agentStatus->setText(tr("Enter an ACP agent command."));
    } else if (!valid) {
        agentStatus->setText(tr("Use a single command without radare2 operators."));
    } else {
        const QString path = QStandardPaths::findExecutable(program);
        agentStatus->setToolTip(path.toHtmlEscaped());
        agentStatus->setText(
            path.isEmpty() ? tr("Executable not found. Install it or enter its full path.")
                           : tr("Found %1").arg(QDir::toNativeSeparators(path)));
    }
}

void R2AiSettingsDialog::addFileTab(
    const QString &title, const char *path, const QString &description)
{
    auto *page = new QWidget(tabs);
    auto *layout = new QVBoxLayout(page);
    auto *label = new QLabel(description, page);
    label->setWordWrap(true);
    auto *editor = new QPlainTextEdit(page);
    editor->setAccessibleName(title);
    const QString filePath = r2aiFilePath(path);
    QString contents;
    editor->setReadOnly(!readFile(filePath, contents));
    editor->setPlainText(contents);
    editor->setToolTip(filePath);
    layout->addWidget(label);
    layout->addWidget(editor);
    tabs->addTab(page, title);
    fileEditors.append({filePath, editor});
}

bool R2AiSettingsDialog::readFile(const QString &path, QString &contents)
{
    if (!path.isEmpty() && !QFileInfo::exists(path)) {
        return true;
    }
    QFile file(path);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QByteArray bytes = file.readAll();
        if (file.error() == QFileDevice::NoError) {
            contents = QString::fromUtf8(bytes);
            return true;
        }
    }
    QMessageBox::warning(this, tr("AI Settings"), tr("Could not read %1.").arg(path));
    return false;
}

bool R2AiSettingsDialog::saveFile(const QString &path, const QString &contents, bool privateFile)
{
    QSaveFile file(path);
    const QByteArray bytes = contents.toUtf8();
    if (!path.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath())
        && file.open(QIODevice::WriteOnly)
        && (!privateFile || file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        && file.write(bytes) == bytes.size() && file.commit()) {
        return true;
    }
    QMessageBox::warning(this, tr("AI Settings"), tr("Could not save %1.").arg(path));
    return false;
}

void R2AiSettingsDialog::editApiKey()
{
    const QString name = provider->currentText();
    if (name.isEmpty()) {
        return;
    }
    QInputDialog dialog(this);
    dialog.setWindowTitle(tr("API Key"));
    dialog.setLabelText(tr("API key for %1").arg(name));
    dialog.setTextEchoMode(QLineEdit::Password);
    dialog.setOkButtonText(tr("Save Key"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString key = dialog.textValue().trimmed();
    if (key.isEmpty()) {
        return;
    }
    const QString path = r2aiFilePath(".config/r2ai/apikeys.txt");
    QString contents;
    if (!readFile(path, contents)) {
        return;
    }
    QStringList lines = contents.split(QLatin1Char('\n'));
    const QRegularExpression existing(
        QStringLiteral("^\\s*%1(?:_api_key)?=").arg(QRegularExpression::escape(name)),
        QRegularExpression::CaseInsensitiveOption);
    const auto entry = QStringLiteral("%1=%2").arg(name, key);
    for (QString &line : lines) {
        if (existing.match(line).hasMatch()) {
            line = entry;
            saveFile(path, lines.join(QLatin1Char('\n')), true);
            return;
        }
    }
    lines.prepend(entry);
    saveFile(path, lines.join(QLatin1Char('\n')), true);
}

void R2AiSettingsDialog::save()
{
    struct Option
    {
        const char *key;
        const char *shortcut;
        QString value;
    };
    const bool acp = agentMode->isChecked();
    const QString api = acp ? QStringLiteral("acp") : provider->currentText();
    QList<Option> options{{"api", "-p", api}};
    if (acp) {
        options.append(Option{"acp.command", "", command->text().trimmed()});
        options.append(Option{"acp.timeout", "", QString::number(timeout->value())});
    } else {
        options.append(Option{"model", "-m", model->text().trimmed()});
        options.append(Option{"baseurl", "-b", baseUrl->text().trimmed()});
    }
    const FileEditor &configuration = fileEditors.first();
    QStringList lines = configuration.editor->toPlainText().split(QLatin1Char('\n'));
    const bool switching = Core()->getConfig("r2ai.api") != api;
    const bool persistAgent = acp && tabs->currentIndex() == 0
                              && !configuration.editor->document()->isModified();
    for (const Option &option : options) {
        if (switching || persistAgent
            || option.value != Core()->getConfig(QStringLiteral("r2ai.") + option.key)) {
            setConnectionOption(
                lines,
                QString::fromLatin1(option.key),
                QString::fromLatin1(option.shortcut),
                option.value);
        }
    }
    const QString config = lines.join(QLatin1Char('\n'));
    const bool configChanged = configuration.editor->document()->isModified()
                               || config != configuration.editor->toPlainText();
    if (configChanged) {
        if (configuration.editor->isReadOnly()) {
            QMessageBox::warning(
                this, tr("AI Settings"), tr("The existing configuration could not be read."));
            return;
        }
        if (!saveFile(configuration.path, config)) {
            return;
        }
        configuration.editor->setPlainText(config);
    }
    for (const Option &option : options) {
        const QString key = QStringLiteral("r2ai.") + option.key;
        if (Core()->getConfig(key) != option.value) {
            Core()->setConfig(key, option.value);
        }
    }
    for (const FileEditor &file : fileEditors) {
        if (file.editor->document()->isModified()) {
            if (!saveFile(file.path, file.editor->toPlainText())) {
                return;
            }
            file.editor->document()->setModified(false);
        }
    }
    accept();
}
