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
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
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
        auto *script = panel->findChild<QCheckBox *>("scriptCheckBox");
        auto *path = panel->findChild<QLineEdit *>("scriptLineEdit");
        QVERIFY(!path->isEnabled());
        arch->setCurrentText("arm");
        cpu->setEditText("cortex-a9");
        script->click();
        QVERIFY(path->isEnabled());
        path->setText("example.r2");
        buttons->button(QDialogButtonBox::Ok)->click();
        QTRY_VERIFY(!panel->isVisible());
        advanced->click();
        QCOMPARE(path->text(), QString("example.r2"));
        arch->setCurrentText("x86");
        cpu->setEditText("different");
        path->clear();
        script->click();
        buttons->button(QDialogButtonBox::Cancel)->click();
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(arch->currentText(), QString("arm"));
        QCOMPARE(cpu->currentText(), QString("cortex-a9"));
        QVERIFY(script->isChecked() && path->isEnabled());
        QCOMPARE(path->text(), QString("example.r2"));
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
