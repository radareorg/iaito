#include "common/Configuration.h"
#include "common/ResponsiveDialog.h"
#include "common/theme/IaitoStyle.h"
#include "core/Iaito.h"
#include "core/MainWindow.h"
#include "dialogs/AboutDialog.h"
#include "dialogs/AddressSpaceManagerDialog.h"
#include "dialogs/AssemblerDialog.h"
#include "dialogs/BreakpointsDialog.h"
#include "dialogs/CommentsDialog.h"
#include "dialogs/DumpDialog.h"
#include "dialogs/EditFunctionDialog.h"
#include "dialogs/EditInstructionDialog.h"
#include "dialogs/EditMethodDialog.h"
#include "dialogs/EditStringDialog.h"
#include "dialogs/FlagDialog.h"
#include "dialogs/HexdumpRangeDialog.h"
#include "dialogs/InitialOptionsDialog.h"
#include "dialogs/LinkTypeDialog.h"
#include "dialogs/MapFileDialog.h"
#include "dialogs/NewFileDialog.h"
#include "dialogs/R2PluginsDialog.h"
#include "dialogs/SaveProjectDialog.h"
#include "dialogs/ScriptManagerDialog.h"
#include "dialogs/ScriptManagerWidget.h"
#include "dialogs/SetToDataDialog.h"
#include "dialogs/TypesInteractionDialog.h"
#include "dialogs/VersionInfoDialog.h"
#include "dialogs/WelcomeDialog.h"
#include "dialogs/WriteCommandsDialogs.h"
#include "dialogs/XrefsDialog.h"
#include "dialogs/settings/InterfaceThemeEditDialog.h"
#include "dialogs/settings/SettingsDialog.h"
#include "widgets/CustomCommandWidget.h"
#include "widgets/InterfacesWidget.h"
#include "widgets/RefsWidget.h"
#include "widgets/XrefsWidget.h"

#include <IaitoConfig.h>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyleOption>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

class ResponsiveDialogTests : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;

private slots:
    void initTestCase()
    {
        qputenv("XDG_DATA_HOME", settings.path().toUtf8());
        qputenv("XDG_CACHE_HOME", settings.path().toUtf8());
        QCoreApplication::setOrganizationName("iaito-tests");
        QCoreApplication::setApplicationName("responsivedialogs");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        qApp->setStyle(new IaitoStyle);
        ResponsiveDialog::installApplicationHandler();
        Core()->initialize(false);
        Config()->loadInitial();
        Config()->setOutputRedirectionEnabled(false);
        Config()->setDecompilerAutoRefreshEnabled(false);
        Core()->cmd("o malloc://64");
    }

    void desktopResizeKeepsPosition()
    {
        QDialog dialog;
        auto *layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel("Resizable dialog"));
        dialog.resize(320, 240);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        const QPoint position = dialog.screen()->availableGeometry().topLeft() + QPoint(20, 20);
        dialog.move(position);
        for (const QSize &size : {QSize(360, 280), QSize(420, 320), QSize(320, 240)}) {
            dialog.resize(size);
            QTest::qWait(30);
            QCOMPARE(dialog.pos(), position);
            QCOMPARE(dialog.size(), size);
        }
    }

    void mobileTitleAndClose()
    {
        qputenv("IAITO_MOBILE_UI", "1");
        QDialog ordinary;
        ordinary.setWindowTitle("Panel settings");
        auto *layout = new QVBoxLayout(&ordinary);
        layout->addWidget(new QLabel("A dialog without its own Close button"));
        QInputDialog input;
        input.setWindowTitle("Enter a name");
        input.setLabelText("Name");
        for (QDialog *dialog : {&ordinary, static_cast<QDialog *>(&input)}) {
            dialog->resize(340, 240);
            dialog->move(0, 0);
            dialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(dialog));
            auto *header = dialog->findChild<QWidget *>("iaitoDialogHeader");
            auto *close = dialog->findChild<QToolButton *>("iaitoDialogCloseButton");
            QVERIFY(header && close);
            QVERIFY(header->isVisible() && close->isVisible());
            QVERIFY(close->width() >= 44 && close->height() >= 44);
            QVERIFY(dialog->findChild<QWidget *>("iaitoWindowOutline"));
            const QRect available = dialog->screen()->availableGeometry();
            QTRY_VERIFY(
                (dialog->frameGeometry().center() - available.center()).manhattanLength() <= 2);
            QVERIFY(dialog->contentsRect().top() >= header->geometry().bottom());
            dialog->resize(400, 280);
            QTRY_VERIFY(
                (dialog->frameGeometry().center() - available.center()).manhattanLength() <= 2);
            if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
                dialog->grab().save(
                    qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/mobile-"
                    + dialog->windowTitle() + ".png");
            }
            QTest::mouseClick(close, Qt::LeftButton);
            QTRY_VERIFY(dialog->isHidden());
        }
        qunsetenv("IAITO_MOBILE_UI");
    }

    void leavesMobileSystemPickerAlone()
    {
        qputenv("IAITO_MOBILE_UI", "1");
        QFileDialog picker;
        picker.setOption(QFileDialog::DontUseNativeDialog, false);
        picker.show();
        QVERIFY(QTest::qWaitForWindowExposed(&picker));
        QVERIFY(!picker.findChild<QObject *>("iaitoDialogAdapter"));
        QVERIFY(!picker.findChild<QWidget *>("iaitoDialogHeader"));
        picker.reject();
        qunsetenv("IAITO_MOBILE_UI");
    }

    void closingScriptEditors_data()
    {
        QTest::addColumn<bool>("embedded");
        QTest::newRow("settings") << true;
        QTest::newRow("standalone") << false;
    }

    void closingScriptEditors()
    {
        QFETCH(bool, embedded);
        std::unique_ptr<QDialog> dialog;
        if (embedded) {
            dialog.reset(new SettingsDialog);
        } else {
            dialog.reset(new ScriptManagerDialog);
        }
        dialog->setAttribute(Qt::WA_DeleteOnClose, false);
        auto *scripts = dialog->findChild<ScriptManagerWidget *>();
        QVERIFY(scripts);
        auto *tree = scripts->findChild<QTreeWidget *>();
        QVERIFY(tree);
        const QString path = settings.filePath(embedded ? "settings.r2" : "standalone.r2");
        QTreeWidgetItem fileItem;
        fileItem.setData(0, Qt::UserRole, path);
        emit tree->itemActivated(&fileItem, 0);
        QPlainTextEdit *editor = nullptr;
        for (auto *edit : scripts->findChildren<QPlainTextEdit *>()) {
            if (!edit->isReadOnly()) {
                editor = edit;
            }
        }
        QVERIFY(editor);
        auto answer = [](QMessageBox::StandardButton choice) {
            QTimer::singleShot(0, [choice]() {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                box->button(choice)->click();
            });
        };
        dialog->show();
        const QString text = QStringLiteral("# café");
        editor->insertPlainText(text);
        answer(QMessageBox::Cancel);
        QTest::keyClick(dialog.get(), Qt::Key_Escape);
        QVERIFY(dialog->isVisible());
        QCOMPARE(editor->toPlainText(), text);
        QVERIFY(!QFile::exists(path));
        answer(QMessageBox::Save);
        dialog->accept();
        QVERIFY(!dialog->isVisible());
        dialog->show();
        editor->insertPlainText("discard");
        answer(QMessageBox::Discard);
        dialog->close();
        QVERIFY(!dialog->isVisible());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), text.toUtf8());
    }

    void fractionalCommandIntervals()
    {
        CustomCommandWidget command(nullptr);
        auto *interval = command.findChild<QComboBox *>("intervalComboBox");
        auto *timer = command.findChild<QTimer *>(QString(), Qt::FindDirectChildrenOnly);
        QVERIFY(interval && timer);
        interval->setCurrentText("1");
        timer->start(1000);
        interval->setCurrentText("0.5");
        QCOMPARE(timer->interval(), 500);
        interval->setCurrentText("0.1");
        QCOMPARE(timer->interval(), 100);
        interval->setCurrentText("0");
        QVERIFY(!timer->isActive());
    }

    void scriptButtonsFollowOutstandingJob()
    {
        ScriptManagerWidget scripts;
        auto *run = scripts.findChild<QPushButton *>("runScriptButton");
        auto *stop = scripts.findChild<QPushButton *>("stopScriptButton");
        QVERIFY(run && stop);
        for (auto *edit : scripts.findChildren<QPlainTextEdit *>()) {
            if (!edit->isReadOnly()) {
                edit->insertPlainText("# test");
            }
        }
        QVERIFY(run->isEnabled());
        run->click();
        QVERIFY(!run->isEnabled());
        QVERIFY(stop->isEnabled());
        stop->click();
        QVERIFY(!stop->isEnabled());
        QTRY_VERIFY(run->isEnabled());
        QVERIFY(!stop->isEnabled());
    }

    void settingsIconsFollowPages()
    {
        SettingsDialog dialog;
        auto *tree = dialog.findChild<QTreeWidget *>("configCategories");
        auto *combo = dialog.findChild<QComboBox *>("categoryComboBox");
        QVERIFY(tree && combo);
        dialog.showSection(SettingsDialog::Section::Scripts);
        auto *item = tree->currentItem();
        QVERIFY(item);
        item->setText(0, "Skripte");
        item->setIcon(0, {});
        dialog.showSection(SettingsDialog::Section::Appearance);
        emit Config()->interfaceThemeChanged();
        dialog.showSection(SettingsDialog::Section::Scripts);
        QCOMPARE(tree->currentItem(), item);
        QVERIFY(!item->icon(0).isNull());
        QCOMPARE(combo->itemIcon(combo->currentIndex()).cacheKey(), item->icon(0).cacheKey());
    }

    void hiddenDocksCoalesceRefreshes()
    {
        RefsWidget refs(nullptr);
        XrefsWidget xrefs(nullptr);
        InterfacesWidget interfaces(nullptr);
        const auto model = [](QWidget &dock) {
            return dock.findChild<QTreeView *>("treeView")->model();
        };
        QSignalSpy outgoing(model(refs), &QAbstractItemModel::modelReset);
        QSignalSpy incoming(model(xrefs), &QAbstractItemModel::modelReset);
        QSignalSpy classes(model(interfaces), &QAbstractItemModel::modelReset);
        for (int i = 0; i < 100; ++i) {
            emit Core()->seekChanged(i);
        }
        emit Core()->refreshAll();
        QCOMPARE(outgoing.count() + incoming.count() + classes.count(), 0);
        refs.show();
        xrefs.show();
        interfaces.show();
        QTRY_COMPARE(outgoing.count(), 1);
        QTRY_COMPARE(incoming.count(), 1);
        QTRY_COMPARE(classes.count(), 1);
        auto *status = interfaces.findChild<QStatusBar *>();
        QVERIFY(status);
        const int rows = model(interfaces)->rowCount();
        QVERIFY(status->currentMessage().startsWith(QString::number(rows)));
    }

    void readableSettingsCombos()
    {
        qputenv("IAITO_MOBILE_UI", "1");
        SettingsDialog dialog;
        QFont font = dialog.font();
        font.setPointSize(16);
        dialog.setFont(font);
        dialog.resize(390, 700);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *pages = dialog.findChild<QStackedWidget *>("configPanel");
        auto *scroll = pages->currentWidget()->findChild<QScrollArea *>("responsiveScrollArea");
        QVERIFY(scroll);
        QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        for (const char *name :
             {"languageComboBox", "themeComboBox", "visualNavbarLocationComboBox"}) {
            auto *combo = dialog.findChild<QComboBox *>(name);
            QVERIFY(combo);
            QTRY_VERIFY(combo->minimumContentsLength() > 0);
            QStyleOptionComboBox option;
            option.initFrom(combo);
            const QRect textRect = combo->style()->subControlRect(
                QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo);
            QVERIFY2(
                textRect.width() >= combo->fontMetrics().horizontalAdvance(combo->currentText()),
                name);
        }
        if (dialog.screen()->availableGeometry().width() >= 800) {
            dialog.resize(800, 700);
            auto *combo = dialog.findChild<QComboBox *>("themeComboBox");
            QTRY_COMPARE(combo->minimumContentsLength(), 0);
        }
        qunsetenv("IAITO_MOBILE_UI");
    }

    void fit_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<int>("fontSize");
        QTest::newRow("small-phone") << QSize(320, 480) << 10;
        QTest::newRow("phone") << QSize(360, 640) << 10;
        QTest::newRow("large-text") << QSize(360, 640) << 16;
        QTest::newRow("landscape") << QSize(640, 320) << 10;
        QTest::newRow("desktop") << QSize(760, 700) << 10;
    }

    void fit()
    {
        QFETCH(QSize, size);
        QFETCH(int, fontSize);
        WelcomeDialog welcome;
        AboutDialog about;
        for (QDialog *dialog : {static_cast<QDialog *>(&welcome), static_cast<QDialog *>(&about)}) {
            QFont font = dialog->font();
            font.setPointSize(fontSize);
            dialog->setFont(font);
            dialog->resize(size);
            dialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(dialog));
            QTRY_COMPARE(dialog->size(), size);
            auto *scroll = dialog->findChild<QScrollArea *>("scrollArea");
            QVERIFY(scroll);
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
            QTRY_VERIFY(scroll->widget()->width() <= scroll->viewport()->width());
            for (auto *label : scroll->findChildren<QLabel *>()) {
                if (label->wordWrap()) {
                    QVERIFY2(
                        label->height() >= label->heightForWidth(label->width()),
                        qPrintable(label->objectName()));
                }
            }
            for (auto *button : scroll->findChildren<QPushButton *>()) {
                QVERIFY2(
                    button->width() >= button->sizeHint().width(), qPrintable(button->objectName()));
            }
            auto *close = dialog == &welcome ? dialog->findChild<QPushButton *>("continueButton")
                                             : dialog->findChild<QDialogButtonBox *>("buttonBox")
                                                   ->button(QDialogButtonBox::Close);
            QVERIFY(close);
            const QRect buttonRect(close->mapTo(dialog, QPoint()), close->size());
            QVERIFY(dialog->rect().contains(buttonRect));
            QVERIFY(buttonRect.top() >= scroll->geometry().bottom());
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            QCoreApplication::processEvents();
            auto *last = dialog->findChild<QLabel *>(
                dialog == &welcome ? "contributingTextLabel" : "label");
            const int bottom = last->mapTo(scroll->viewport(), last->rect().bottomLeft()).y();
            QVERIFY(bottom < scroll->viewport()->height());
            scroll->verticalScrollBar()->setValue(0);
            if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
                dialog->grab().save(
                    qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/" + dialog->objectName()
                    + "-" + QTest::currentDataTag() + ".png");
            }
            QTest::mouseClick(close, Qt::LeftButton);
            QVERIFY(!dialog->isVisible());
        }
        QVERIFY(welcome.findChild<QLabel *>("versionLabel")->text().contains(IAITO_VERSION_FULL));
        QVERIFY(about.findChild<QLabel *>("label")->text().contains(IAITO_VERSION_FULL));
    }

    void resizeReflows()
    {
        WelcomeDialog welcome;
        AboutDialog about;
        for (QDialog *dialog : {static_cast<QDialog *>(&welcome), static_cast<QDialog *>(&about)}) {
            dialog->show();
            for (QSize size : {QSize(360, 640), QSize(760, 480), QSize(320, 480)}) {
                dialog->resize(size);
                QTRY_COMPARE(dialog->size(), size);
                auto *scroll = dialog->findChild<QScrollArea *>("scrollArea");
                QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
                if (dialog == &welcome) {
                    auto *links = dialog->findChild<QLabel *>("communityTitleLabel");
                    auto *contributing = dialog->findChild<QLabel *>("contributingLabel");
                    QTRY_COMPARE(contributing->y() > links->y(), size.width() < 600);
                } else {
                    auto *plugins = dialog->findChild<QPushButton *>("showPluginsButton");
                    auto *version = dialog->findChild<QPushButton *>("showVersionButton");
                    QTRY_COMPARE(version->y() > plugins->y(), size.width() < 600);
                }
            }
        }
    }

    void catalog_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("fontSize");
        for (const auto &name : {"analysis",      "new-file",       "settings",
                                 "assembler",     "breakpoint",     "comments",
                                 "dump",          "edit-function",  "edit-instruction",
                                 "edit-method",   "edit-string",    "flag",
                                 "hexdump-range", "link-type",      "map-file",
                                 "plugins",       "save-project",   "scripts",
                                 "set-data",      "types",          "version-info",
                                 "base64",        "increment",      "duplicate",
                                 "xrefs",         "address-spaces", "interface-theme"}) {
            QTest::newRow(name) << QString(name) << 10;
            QTest::newRow(qPrintable(QString(name) + "-large-text")) << QString(name) << 16;
        }
    }

    void catalog()
    {
        QFETCH(QString, name);
        QFETCH(int, fontSize);
        std::unique_ptr<MainWindow> main;
        if (name == "analysis" || name == "new-file" || name == "xrefs"
            || name == "address-spaces") {
            main.reset(new MainWindow);
        }
        std::unique_ptr<QDialog> dialog;
        if (name == "analysis")
            dialog.reset(new InitialOptionsDialog(main.get()));
        if (name == "new-file")
            dialog.reset(new NewFileDialog(main.get()));
        if (name == "settings")
            dialog.reset(new SettingsDialog);
        if (name == "assembler")
            dialog.reset(new AssemblerDialog);
        if (name == "breakpoint")
            dialog.reset(new BreakpointsDialog);
        if (name == "comments")
            dialog.reset(new CommentsDialog);
        if (name == "dump")
            dialog.reset(new DumpDialog);
        if (name == "edit-function")
            dialog.reset(new EditFunctionDialog);
        if (name == "edit-instruction")
            dialog.reset(new EditInstructionDialog(EDIT_TEXT));
        if (name == "edit-method")
            dialog.reset(new EditMethodDialog(false));
        if (name == "edit-string")
            dialog.reset(new EditStringDialog);
        if (name == "flag")
            dialog.reset(new FlagDialog(0));
        if (name == "hexdump-range")
            dialog.reset(new HexdumpRangeDialog);
        if (name == "link-type")
            dialog.reset(new LinkTypeDialog);
        if (name == "map-file")
            dialog.reset(new MapFileDialog);
        if (name == "plugins")
            dialog.reset(new R2PluginsDialog);
        if (name == "save-project")
            dialog.reset(new SaveProjectDialog(true));
        if (name == "scripts")
            dialog.reset(new ScriptManagerDialog);
        if (name == "set-data")
            dialog.reset(new SetToDataDialog(0));
        if (name == "types")
            dialog.reset(new TypesInteractionDialog);
        if (name == "version-info")
            dialog.reset(new VersionInfoDialog);
        if (name == "base64")
            dialog.reset(new Base64EnDecodedWriteDialog);
        if (name == "increment")
            dialog.reset(new IncrementDecrementDialog);
        if (name == "duplicate")
            dialog.reset(new DuplicateFromOffsetDialog);
        if (name == "xrefs")
            dialog.reset(new XrefsDialog(main.get(), nullptr));
        if (name == "address-spaces")
            dialog.reset(new AddressSpaceManagerDialog(main.get()));
        if (name == "interface-theme")
            dialog.reset(new InterfaceThemeEditDialog);
        QVERIFY(dialog);
        dialog->setAttribute(Qt::WA_DeleteOnClose, false);
        QFont font = dialog->font();
        font.setPointSize(fontSize);
        dialog->setFont(font);
        dialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(dialog.get()));

        auto checkActions = [&]() {
            if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
                dialog->grab().save(
                    qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/catalog-"
                    + QTest::currentDataTag() + ".png");
            }
            const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
            QTRY_VERIFY2_WITH_TIMEOUT(
                available.contains(dialog->frameGeometry()),
                qPrintable(
                    name + " frame " + QString::number(dialog->width()) + "x"
                    + QString::number(dialog->height())),
                1500);
            for (auto *box : dialog->findChildren<QDialogButtonBox *>()) {
                if (!box->isVisible())
                    continue;
                for (auto *button : box->buttons()) {
                    if (!button->isVisible())
                        continue;
                    QTRY_VERIFY2_WITH_TIMEOUT(
                        dialog->rect().contains(
                            QRect(button->mapTo(dialog.get(), QPoint()), button->size())),
                        qPrintable(name + ": " + button->text()),
                        1500);
                }
            }
        };
        checkActions();
        if (name == "analysis") {
            dialog->findChild<QSlider *>("analSlider")->setValue(6);
            QCoreApplication::processEvents();
            checkActions();
            auto *scroll = dialog->findChild<QScrollArea *>("scrollArea");
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
            for (const auto &buttonName : {"okButton", "cancelButton", "AdvOptButton",
                                           "scriptButton", "backgroundBinCheckBox",
                                           "backgroundAnalysisCheckBox"}) {
                auto *button = dialog->findChild<QAbstractButton *>(buttonName);
                QVERIFY(button && button->isVisible());
                QVERIFY(!scroll->isAncestorOf(button));
                QVERIFY(dialog->rect().contains(
                    QRect(button->mapTo(dialog.get(), QPoint()), button->size())));
            }
            auto *advanced = dialog->findChild<QPushButton *>("AdvOptButton");
            auto *steps = dialog->findChild<QPushButton *>("stepsButton");
            auto *script = dialog->findChild<QPushButton *>("scriptButton");
            for (auto *button : {advanced, steps, script}) {
                QVERIFY(button && button->isVisible());
                if (button == steps) {
                    scroll->ensureWidgetVisible(button);
                }
                button->click();
                auto *panel = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(panel && panel->parentWidget() == dialog.get());
                QVERIFY(QTest::qWaitForWindowExposed(panel));
                auto *area = panel->findChild<QScrollArea *>();
                QVERIFY(area);
                auto *buttons = panel->findChild<QDialogButtonBox *>();
                QVERIFY(buttons && !area->isAncestorOf(buttons));
                QWidget *last;
                if (button == advanced) {
                    panel->findChild<QCheckBox *>("pdbCheckBox")->setChecked(true);
                    last = panel->findChild<QPushButton *>("pdbSelectButton");
                } else if (button == script) {
                    last = panel->findChild<QLabel *>("scriptHint");
                    QVERIFY(panel->findChild<QPlainTextEdit *>("scriptEditor")->isVisible());
                } else {
                    last = area->findChildren<QCheckBox *>().last();
                }
                QVERIFY(last && last->isEnabled());
                if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
                    panel->grab().save(qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/"
                                       + button->objectName() + "-" + QTest::currentDataTag()
                                       + ".png");
                }
                panel->resize(panel->width(), 240);
                QTRY_VERIFY(area->verticalScrollBar()->maximum() > 0);
                QTRY_COMPARE(area->horizontalScrollBar()->maximum(), 0);
                area->verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMaximum);
                QTRY_VERIFY(area->viewport()->rect().contains(
                    QRect(last->mapTo(area->viewport(), QPoint()), last->size())));
                QVERIFY(panel->rect().contains(buttons->geometry()));
                buttons->button(QDialogButtonBox::Cancel)->click();
                QTRY_VERIFY(!panel->isVisible());
            }
        }
        if (name == "settings") {
            auto *categories = dialog->findChild<QComboBox *>("categoryComboBox");
            for (int i = 0; i < categories->count(); ++i) {
                categories->setCurrentIndex(i);
                QCoreApplication::processEvents();
                checkActions();
            }
            categories->setCurrentIndex(0);
            auto *pages = dialog->findChild<QStackedWidget *>("configPanel");
            auto *scroll = pages->currentWidget()->findChild<QScrollArea *>("responsiveScrollArea");
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        }
        if (name == "new-file") {
            auto *tabs = dialog->findChild<QTabWidget *>("tabWidget");
            for (int i = 0; i < tabs->count(); ++i) {
                tabs->setCurrentIndex(i);
                QCoreApplication::processEvents();
                auto *page = tabs->currentWidget();
                auto *actions = page->findChild<QWidget *>(page->objectName() + "Actions");
                QVERIFY(actions);
                QTRY_VERIFY2_WITH_TIMEOUT(
                    dialog->rect().contains(
                        QRect(actions->mapTo(dialog.get(), QPoint()), actions->size())),
                    qPrintable(page->objectName()),
                    1500);
                checkActions();
            }
            tabs->setCurrentIndex(0);
        }
        if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
            QCoreApplication::processEvents();
            dialog->grab().save(
                qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/catalog-"
                + QTest::currentDataTag() + ".png");
        }
    }

    void initialSizeFitsScreen()
    {
        WelcomeDialog welcome;
        AboutDialog about;
        for (QDialog *dialog : {static_cast<QDialog *>(&welcome), static_cast<QDialog *>(&about)}) {
            dialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(dialog));
            const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
            QVERIFY(available.contains(dialog->frameGeometry()));
            auto *scroll = dialog->findChild<QScrollArea *>("scrollArea");
            QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        }
    }
};

QTEST_MAIN(ResponsiveDialogTests)
#include "test_responsivedialogs.moc"
