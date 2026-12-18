#include "common/Configuration.h"
#include "common/InitialLoadTask.h"
#include "common/ResponsiveDialog.h"
#include "common/SamplesDB.h"
#include "common/theme/IaitoStyle.h"
#include "core/Iaito.h"
#include "core/MainWindow.h"
#include "dialogs/InitialOptionsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

class InitialLoadTests : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;

private slots:
    void initTestCase()
    {
        qputenv("XDG_DATA_HOME", settings.path().toUtf8());
        qputenv("XDG_CACHE_HOME", settings.path().toUtf8());
        QCoreApplication::setOrganizationName("iaito-tests");
        QCoreApplication::setApplicationName("initialload");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        qApp->setStyle(new IaitoStyle);
        ResponsiveDialog::installApplicationHandler();
        Core()->initialize(false);
        Core()->setSettings();
        Config()->loadInitial();
        Config()->setOutputRedirectionEnabled(false);
        Config()->setDecompilerAutoRefreshEnabled(false);
    }

    void advancedOptions()
    {
        MainWindow window;
        window.setFilename("/tmp/" + QString(300, 'x') + "/example");
        InitialOptionsDialog dialog(&window);
        dialog.loadOptions(InitialOptions());
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *scroll = dialog.findChild<QScrollArea *>("scrollArea");
        QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        auto *advanced = dialog.findChild<QPushButton *>("AdvOptButton");
        advanced->click();
        auto *panel = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(panel && panel->parentWidget() == &dialog);
        QVERIFY(QTest::qWaitForWindowExposed(panel));
        if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
            panel->grab().save(qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/advanced.png");
        }
        auto *buttons = panel->findChild<QDialogButtonBox *>();
        auto *arch = panel->findChild<QComboBox *>("archComboBox");
        auto *cpu = panel->findChild<QComboBox *>("cpuComboBox");
        auto *pdb = panel->findChild<QCheckBox *>("pdbCheckBox");
        auto *path = panel->findChild<QLineEdit *>("pdbLineEdit");
        QVERIFY(!path->isEnabled());
        arch->setCurrentText("arm");
        cpu->setEditText("cortex-a9");
        pdb->click();
        QVERIFY(path->isEnabled());
        path->setText("example.pdb");
        buttons->button(QDialogButtonBox::Ok)->click();
        QTRY_VERIFY(!panel->isVisible());
        advanced->click();
        QCOMPARE(path->text(), QString("example.pdb"));
        arch->setCurrentText("x86");
        cpu->setEditText("different");
        path->clear();
        pdb->click();
        buttons->button(QDialogButtonBox::Cancel)->click();
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(arch->currentText(), QString("arm"));
        QCOMPARE(cpu->currentText(), QString("cortex-a9"));
        QVERIFY(pdb->isChecked() && path->isEnabled());
        QCOMPARE(path->text(), QString("example.pdb"));
    }

    void scriptOptions()
    {
        MainWindow window;
        const QString fileName = settings.filePath("sample");
        window.setFilename(fileName);
        QFile companion(fileName + ".r2");
        QVERIFY(companion.open(QFile::WriteOnly));
        companion.close();
        InitialOptionsDialog dialog(&window);
        dialog.loadOptions(InitialOptions());
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *button = dialog.findChild<QPushButton *>("scriptButton");
        QVERIFY(button->text().contains(".r2"));
        button->click();
        auto *panel = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(panel && panel->parentWidget() == &dialog);
        QVERIFY(QTest::qWaitForWindowExposed(panel));
        auto *buttons = panel->findChild<QDialogButtonBox *>();
        auto *run = panel->findChild<QCheckBox *>("scriptCheckBox");
        auto *path = panel->findChild<QLineEdit *>("scriptLineEdit");
        auto *editor = panel->findChild<QPlainTextEdit *>("scriptEditor");
        auto *ok = buttons->button(QDialogButtonBox::Ok);
        QCOMPARE(path->text(), companion.fileName());
        QVERIFY(!run->isChecked() && editor->isEnabled());
        run->click();
        path->setText("does-not-exist.r2");
        QVERIFY(!ok->isEnabled());
        path->setText(companion.fileName());
        QVERIFY(ok->isEnabled());
        const QString commands = "e asm.bytes=false\ne asm.comments=true";
        editor->setPlainText(commands);
        if (qEnvironmentVariableIsSet("IAITO_DIALOG_SCREENSHOTS")) {
            panel->grab().save(qEnvironmentVariable("IAITO_DIALOG_SCREENSHOTS") + "/script.png");
        }
        ok->click();
        QTRY_VERIFY(!panel->isVisible());
        button->click();
        editor->clear();
        run->click();
        path->clear();
        buttons->button(QDialogButtonBox::Cancel)->click();
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(editor->toPlainText(), commands);
        QCOMPARE(path->text(), companion.fileName());
        QVERIFY(run->isChecked());
        InitialOptions options;
        options.script = settings.filePath("explicit.r2");
        dialog.loadOptions(options);
        QCOMPARE(path->text(), options.script);
        QVERIFY(run->isChecked() && editor->toPlainText().isEmpty());
    }

    void runScripts_data()
    {
        QTest::addColumn<bool>("background");
        QTest::addColumn<bool>("useFile");
        QTest::newRow("paste-only") << false << false;
        QTest::newRow("file-then-paste") << true << true;
    }

    void browseScriptFile()
    {
        MainWindow window;
        window.setFilename(settings.filePath("example"));
        QFile script(settings.filePath("custom script.r2"));
        QVERIFY(script.open(QFile::WriteOnly));
        script.close();
        InitialOptionsDialog dialog(&window);
        dialog.loadOptions(InitialOptions());
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        dialog.findChild<QPushButton *>("scriptButton")->click();
        auto *panel = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(panel);
        QTimer::singleShot(0, panel, [panel, &script]() {
            auto *picker = panel->findChild<QFileDialog *>();
            if (picker) {
                picker->selectFile(script.fileName());
                static_cast<QDialog *>(picker)->accept();
                if (picker->isVisible()) {
                    picker->reject();
                }
            }
        });
        dialog.findChild<QPushButton *>("scriptSelectButton")->click();
        QCOMPARE(dialog.findChild<QLineEdit *>("scriptLineEdit")->text(),
                 QDir::toNativeSeparators(script.fileName()));
        QVERIFY(dialog.findChild<QCheckBox *>("scriptCheckBox")->isChecked());
        panel->reject();
        QVERIFY(dialog.findChild<QLineEdit *>("scriptLineEdit")->text().isEmpty());
        QVERIFY(!dialog.findChild<QCheckBox *>("scriptCheckBox")->isChecked());
    }

    void runScripts()
    {
        QFETCH(bool, background);
        QFETCH(bool, useFile);
        QTemporaryDir directory;
        const QString binary = directory.filePath("test binary");
        const QString source = QFileInfo::exists("/usr/bin/true") ? "/usr/bin/true"
                                                                  : qApp->applicationFilePath();
        QVERIFY(QFile::copy(source, binary));
        QFile companion(binary + ".r2");
        QVERIFY(companion.open(QFile::WriteOnly));
        companion.write("f load_file_marker = 0x1234\n");
        companion.close();
        MainWindow window;
        window.setFilename(binary);
        auto *dialog = new InitialOptionsDialog(&window);
        dialog->loadOptions(InitialOptions());
        dialog->findChild<QSlider *>("analSlider")->setValue(0);
        dialog->findChild<QCheckBox *>("backgroundBinCheckBox")->setChecked(background);
        dialog->findChild<QCheckBox *>("scriptCheckBox")->setChecked(useFile);
        auto *editor = dialog->findChild<QPlainTextEdit *>("scriptEditor");
        editor->setPlainText(
            QString("f load_line_one = %1\nf load_line_two = load_line_one+1")
                .arg(useFile ? "load_file_marker" : "0x1234"));
        dialog->findChild<QPushButton *>("okButton")->click();
        QTRY_VERIFY(!window.findChild<QToolButton *>("stopBackgroundLoad"));
        QCOMPARE(bool(r_flag_get(Core()->core()->flags, "load_file_marker")), useFile);
        QCOMPARE(Core()->math("load_line_two"), RVA(0x1235));
        Core()->cmd("f- load_file_marker; f- load_line_one; f- load_line_two; o-*");
    }

    void stopBeforeStart()
    {
        MainWindow window;
        auto task = QSharedPointer<InitialLoadTask>::create(
            QList<CommandDescription>{{"aa", "Analyze symbols"}});
        QSignalSpy refreshed(Core(), &IaitoCore::refreshAll);
        window.startBackgroundLoad(task);
        auto *stop = window.findChild<QToolButton *>("stopBackgroundLoad");
        QVERIFY(stop);
        stop->click();
        QTRY_COMPARE(refreshed.count(), 1);
        QVERIFY(task->isInterrupted());
        QVERIFY(!task->isRunning());
        QVERIFY(task->getLog().isEmpty());
    }

    void cleanupTestCase() { SamplesDB::waitForPending(); }
};

QTEST_MAIN(InitialLoadTests)
#include "test_initialload.moc"
