#include "common/Configuration.h"
#include "common/DecompileTask.h"
#include "common/R2DecaiDecompiler.h"
#include "common/R2SleighDecompiler.h"
#include "common/R2pdcCmdDecompiler.h"
#include "core/MainWindow.h"
#include "widgets/DecompilerWidget.h"

#include <QComboBox>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

class DecompilerOptionTests : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;

    static QString runJs(const QByteArray &script)
    {
        return Core()->cmd(("js base64:" + script.toBase64()).constData());
    }

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName("iaito-tests");
        QCoreApplication::setApplicationName("decompileroptions");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Core()->initialize(false);
        QVERIFY(!R2SleighDecompiler::isAvailable());
        Config()->loadInitial();
        Config()->setOutputRedirectionEnabled(false);
        Config()->setDecompilerAutoRefreshEnabled(false);
        QVERIFY(Core()->registerDecompiler(new R2pdcCmdDecompiler));
        QVERIFY(Core()->registerDecompiler(new R2DecaiDecompiler));

        // Mimic decai's r2js output without registering native eval variables.
        runJs(R"(
            var decaiTestLog = console.log;
            var decaiTestOptions = {
                model: "test model", lang: "C", prompt: "", headers: "X-Test=a=b"
            };
            r2.plugin("core", function() {
                return {name: "iaito-decai-options", call: function(command) {
                    if (command === "decai -e") {
                        Object.keys(decaiTestOptions).forEach(function(key) {
                            console.log("decai -e " + key + "=" + decaiTestOptions[key]);
                        });
                        return true;
                    }
                    if (command.startsWith("decai -e ")) {
                        var assignment = command.slice(9);
                        var equal = assignment.indexOf("=");
                        decaiTestOptions[assignment.slice(0, equal)] = assignment.slice(equal + 1);
                        return true;
                    }
                    return false;
                }};
            });
        )");
        QCOMPARE(runJs("r2.log(console.log === decaiTestLog);"), QString("true\n"));
        QVERIFY(Core()->cmd("e decai.").isEmpty());
    }

    void listAndEditOptions()
    {
        Decompiler *decai = Core()->getDecompilerById("decai");
        QCOMPARE(decai->listOptions(),
                 QStringList({"model=test model", "lang=C", "prompt=", "headers=X-Test=a=b"}));
        QCOMPARE(decai->getOption("model"), QString("test model"));
        QCOMPARE(decai->getOption("headers"), QString("X-Test=a=b"));
        QVERIFY(decai->getOption("prompt").isEmpty());
        decai->setOption("lang", "Rust");
        QCOMPARE(decai->getOption("lang"), QString("Rust"));
        decai->setOption("lang", "C");
        QCOMPARE(runJs("r2.log(console.log === decaiTestLog);"), QString("true\n"));
    }

    void populateOptionsOnSelection()
    {
        Config()->setSelectedDecompiler("pdc");
        MainWindow main;
        DecompilerWidget widget(&main);
        auto *decompilers = widget.findChild<QComboBox *>("decompilerComboBox");
        auto *options = widget.findChild<QComboBox *>("optionsComboBox");
        QVERIFY(decompilers);
        QVERIFY(options);
        QVERIFY(options->isHidden());
        const int decaiIndex = decompilers->findData("decai");
        QVERIFY(decaiIndex >= 0);
        decompilers->setCurrentIndex(decaiIndex);
        QVERIFY(!options->isHidden());
        QVERIFY(options->isEnabled());
        QCOMPARE(options->count(), 4);
        QCOMPARE(options->itemText(0), QString("decai.model=test model"));
        QCOMPARE(options->itemData(0).toString(), QString("model"));
        QCOMPARE(options->itemText(2), QString("decai.prompt="));
        QCOMPARE(options->itemText(3), QString("decai.headers=X-Test=a=b"));
    }

    void r2sleighDecompiler()
    {
        const QByteArray pluginPath = qgetenv("IAITO_TEST_R2SLEIGH_PLUGIN");
        if (pluginPath.isEmpty()) {
            QSKIP("Set IAITO_TEST_R2SLEIGH_PLUGIN to the r2sleigh core plugin");
        }
        Core()->cmd(("L " + pluginPath).constData());
        QVERIFY(R2SleighDecompiler::isAvailable());

        auto *decompiler = new R2SleighDecompiler;
        QVERIFY(Core()->registerDecompiler(decompiler));
        QCOMPARE(decompiler->commandAt(5), QStringLiteral("pd:sj @ 5"));
        QCOMPARE(decompiler->getOption("mode"), QStringLiteral("plain"));
        decompiler->setOption("mode", "offsets");
        QCOMPARE(Core()->getConfig("r2s.mode"), QStringLiteral("offsets"));
        QCOMPARE(decompiler->getOption("mode"), QStringLiteral("offsets"));

        Config()->setSelectedDecompiler("r2sleigh");
        MainWindow main;
        DecompilerWidget widget(&main);
        auto *decompilers = widget.findChild<QComboBox *>("decompilerComboBox");
        auto *options = widget.findChild<QComboBox *>("optionsComboBox");
        QVERIFY(decompilers);
        QVERIFY(options);
        QCOMPARE(decompilers->currentData().toString(), QStringLiteral("r2sleigh"));
        QVERIFY(options->findData("mode") >= 0);
        QVERIFY(options->findData("linear.count") >= 0);

        Core()->cmd("o malloc://64; e asm.arch=x86; e asm.bits=64; s 0; ompg +x;"
                    "wx b801000000c3; af");
        std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)> code(
            decompiler->decompileSync(0), &r_codemeta_free);
        QVERIFY(code);
        QVERIFY(QByteArray(code->code).contains("return r2sleigh_carrier_u32(1);"));
#if R2_ABIVERSION >= 40
        const RCodeMetaItem *annotation;
        bool hasReturnOffset = false;
        R_VEC_FOREACH(&code->annotations, annotation)
        {
            if (annotation->type == R_CODEMETA_TYPE_OFFSET && annotation->offset.offset == 5) {
                hasReturnOffset = true;
                break;
            }
        }
        QVERIFY(hasReturnOffset);
#endif
    }

    void cancelRunningDecompilation()
    {
        // Each @@s step checks the break flag of the console the task runs on.
        Core()->cmd("o malloc://20000");
        R2JsonDecompiler slow(
            "slow",
            "slow",
            "sleep 0.001 @@s:0 19999 1;?e",
            "slow",
            R2JsonDecompiler::AnnotationMode::OffsetsOnly);
        Config()->setDecompilerRunInBackground(true);
        auto *task = new DecompileTask(&slow, 0);
        AsyncTask::Ptr taskPtr(task);
        QSignalSpy finished(task, &AsyncTask::finished);
        Core()->getAsyncTaskManager()->start(taskPtr);
        QTRY_VERIFY(slow.isRunning());
        QVERIFY(slow.isCancelable());
        QTest::qWait(200);

        task->interrupt();
        QVERIFY(finished.wait(2000));
        QTRY_VERIFY(!slow.isRunning());
        std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)> code(
            task->takeCode(), &r_codemeta_free);
        QVERIFY(code);
    }
};

QTEST_MAIN(DecompilerOptionTests)
#include "test_decompileroptions.moc"
