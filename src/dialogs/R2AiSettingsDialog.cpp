#include "R2AiSettingsDialog.h"
#include "core/Iaito.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTabWidget>
#include <QTextDocument>
#include <QVBoxLayout>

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
    const QRegularExpression option(
        QStringLiteral("^\\s*(?:r2ai\\s+)?(?:-e\\s+(?:r2ai\\.)?%1\\s*=|%2(?:\\s|$))")
            .arg(key, shortcut));
    const QString assignment = value.isEmpty() ? QStringLiteral("-e %1=").arg(key)
                                               : QStringLiteral("%1 %2").arg(shortcut, value);
    // Replace the last definition because r2ai processes the file in order.
    for (int i = lines.size() - 1; i >= 0; --i) {
        if (option.match(lines.at(i)).hasMatch()) {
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

} // namespace

R2AiSettingsDialog::R2AiSettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("AI Settings"));
    resize(620, 420);
    auto *layout = new QVBoxLayout(this);
    tabs = new QTabWidget(this);
    layout->addWidget(tabs);

    auto *connection = new QWidget(tabs);
    auto *form = new QFormLayout(connection);
    provider = new QComboBox(connection);
    provider->addItems(Core()->cmdList("r2ai -e api=?"));
    const QString currentProvider = Core()->getConfig("r2ai.api");
    if (provider->findText(currentProvider) < 0 && !currentProvider.isEmpty()) {
        provider->addItem(currentProvider);
    }
    provider->setCurrentText(currentProvider);
    model = new QLineEdit(Core()->getConfig("r2ai.model"), connection);
    model->setPlaceholderText(tr("Provider default"));
    baseUrl = new QLineEdit(Core()->getConfig("r2ai.baseurl"), connection);
    baseUrl->setPlaceholderText(tr("Provider default"));
    auto *apiKey = new QPushButton(tr("Set API Key…"), connection);
    connect(apiKey, &QPushButton::clicked, this, &R2AiSettingsDialog::editApiKey);
    form->addRow(tr("Provider"), provider);
    form->addRow(tr("Model"), model);
    form->addRow(tr("Base URL"), baseUrl);
    form->addRow(apiKey);
    tabs->addTab(connection, tr("Connection"));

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

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &R2AiSettingsDialog::save);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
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
    const Option options[]{
        {"api", "-p", provider->currentText()},
        {"model", "-m", model->text().trimmed()},
        {"baseurl", "-b", baseUrl->text().trimmed()}};
    const FileEditor &configuration = fileEditors.first();
    QStringList lines = configuration.editor->toPlainText().split(QLatin1Char('\n'));
    for (const Option &option : options) {
        if (option.value != Core()->getConfig(QStringLiteral("r2ai.") + option.key)) {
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
        for (const Option &option : options) {
            Core()->setConfig(QStringLiteral("r2ai.") + option.key, option.value);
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
