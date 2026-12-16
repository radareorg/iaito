#include "widgets/CustomCommandWidget.h"
#include "common/Helpers.h"
#include "core/MainWindow.h"
#include "ui_CustomCommandWidget.h"
#include <QComboBox>
#include <QFont>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTextCursor>
#include <QTimer>

CustomCommandWidget::CustomCommandWidget(MainWindow *main)
    : IaitoDockWidget(main)
    , ui(new Ui::CustomCommandWidget)
{
    ui->setupUi(this);
    setObjectName(
        main ? main->getUniqueObjectName(QStringLiteral("CustomCommandWidget"))
             : QStringLiteral("CustomCommandWidget"));
    qhelpers::bindFont(ui->outputTextEdit, false, true);
    setWindowTitle(tr("Custom Command"));

    connect(ui->runButton, &QPushButton::clicked, this, &CustomCommandWidget::runCommand);
    connect(ui->commandLineEdit, &QLineEdit::returnPressed, this, &CustomCommandWidget::runCommand);
    connect(ui->wrapCheckBox, &QCheckBox::toggled, this, &CustomCommandWidget::setWrap);
    setWrap(ui->wrapCheckBox->isChecked());
    // auto-run timer setup
    autoRunTimer = new QTimer(this);
    connect(autoRunTimer, &QTimer::timeout, this, &CustomCommandWidget::runCommand);
    connect(
        ui->intervalComboBox,
        QOverload<int>::of(&QComboBox::currentIndexChanged),
        this,
        &CustomCommandWidget::onIntervalChanged);
    autoRunTimer->stop();
}

CustomCommandWidget::~CustomCommandWidget() = default;

void CustomCommandWidget::executeCommand(const QString &command)
{
    ui->commandLineEdit->setText(command.trimmed());
    runCommand();
}

void CustomCommandWidget::runCommand()
{
    const QString cmd = ui->commandLineEdit->text().trimmed();
    if (cmd.isEmpty()) {
        return;
    }
    ui->outputTextEdit->clear();
    ui->outputTextEdit->appendHtml(Core()->cmdHtml(cmd.toUtf8().constData()));
    const bool scrollToTop = ui->scrollTopCheckBox->isChecked();
    ui->outputTextEdit->moveCursor(scrollToTop ? QTextCursor::Start : QTextCursor::End);
    ui->outputTextEdit->ensureCursorVisible();

    const int interval = intervalMs();
    if (interval > 0) {
        autoRunTimer->start(interval);
    } else {
        ui->commandLineEdit->selectAll();
        autoRunTimer->stop();
        ui->commandLineEdit->setFocus();
    }
}

void CustomCommandWidget::setWrap(bool wrap)
{
    ui->outputTextEdit->setLineWrapMode(
        wrap ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
}

int CustomCommandWidget::intervalMs() const
{
    return qRound(ui->intervalComboBox->currentText().toDouble() * 1000);
}

void CustomCommandWidget::onIntervalChanged()
{
    const int interval = intervalMs();
    if (interval <= 0) {
        autoRunTimer->stop();
    } else if (autoRunTimer->isActive()) {
        autoRunTimer->start(interval);
    }
}
