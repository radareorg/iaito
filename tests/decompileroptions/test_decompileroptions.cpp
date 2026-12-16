#include <QSemaphore>
#include "common/Configuration.h"
#include "common/DecompileTask.h"
#include "common/R2DecaiDecompiler.h"
#include "common/R2SleighDecompiler.h"
#include "common/R2pdcCmdDecompiler.h"
#include "core/MainWindow.h"
#include "widgets/DecompilerWidget.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <thread>

namespace {
class ControlledDecompiler : public Decompiler
{
public:
    ControlledDecompiler()
        : Decompiler("controlled", "Controlled")
    {}

    void decompileAt(RVA addr) override
    {
        addresses.append(addr);
        running = true;
    }

    RCodeMeta *decompileSync(RVA) override { return nullptr; }
    bool isRunning() override { return running; }
    bool isCancelable() override { return running; }

    void cancel() override
    {
        ++cancelCount;
        complete();
    }

    void complete()
    {
        running = false;
        emit finished(makeWarning(QString::number(addresses.last())));
    }

    QList<RVA> addresses;
    int cancelCount = 0;

private:
    bool running = false;
};
} // namespace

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

    void queuedTaskWaitAndCancellation()
    {
        class Work : public AsyncTask
        {
        public:
            QSemaphore entered;
            QSemaphore resume;
            void runTask() override
            {
                entered.release();
                resume.tryAcquire(1, 3000);
            }
        };
        AsyncTaskManager manager;
        manager.findChild<QThreadPool *>()->setMaxThreadCount(1);
        auto first = QSharedPointer<Work>::create();
        auto second = QSharedPointer<Work>::create();
        manager.start(first);
        QVERIFY(first->entered.tryAcquire(1, 2000));
        manager.start(second);
        QVERIFY(second->isRunning());
        QVERIFY(!second->wait(10));
        second->interrupt();
        second->interrupt();
        QVERIFY(!first->isInterrupted());
        first->resume.release();
        QVERIFY(second->wait(2000));
        QVERIFY(!second->entered.tryAcquire());
        QVERIFY(!second->isRunning());
    }

    void backgroundDecompilationOwnership_data()
    {
        QTest::addColumn<bool>("cancelQueued");
        QTest::newRow("separate-results") << false;
        QTest::newRow("cancel-waiting-request") << true;
    }

    void backgroundDecompilationOwnership()
    {
        QFETCH(bool, cancelQueued);
        Config()->setDecompilerRunInBackground(true);
        constexpr RVA firstAddress = 10;
        constexpr RVA secondAddress = 20;

        AsyncTaskManager manager;
        manager.findChild<QThreadPool *>()->setMaxThreadCount(2);
        ControlledDecompiler backend;
        auto first = QSharedPointer<DecompileTask>::create(&backend, firstAddress);
        auto second = QSharedPointer<DecompileTask>::create(&backend, secondAddress);
        QSignalSpy firstFinished(first.data(), &AsyncTask::finished);
        QSignalSpy secondStarted(second.data(), &AsyncTask::logChanged);
        QSignalSpy secondFinished(second.data(), &AsyncTask::finished);

        manager.start(first);
        QTRY_COMPARE(backend.addresses.size(), 1);
        QCOMPARE(backend.addresses.first(), firstAddress);
        manager.start(second);
        QTRY_COMPARE(secondStarted.size(), 1);

        if (cancelQueued) {
            second->interrupt();
            QTRY_COMPARE(secondFinished.size(), 1);
            QCOMPARE(backend.cancelCount, 0);
            QCOMPARE(backend.addresses.size(), 1);
            QVERIFY(firstFinished.isEmpty());
        }

        std::thread completion([&backend]() { backend.complete(); });
        completion.join();
        QTRY_COMPARE(firstFinished.size(), 1);
        std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)>
            firstCode(first->takeCode(), &r_codemeta_free);
        QVERIFY(firstCode);
        QCOMPARE(QString::fromUtf8(firstCode->code), QString::number(firstAddress));

        if (!cancelQueued) {
            QTRY_COMPARE(backend.addresses.size(), 2);
            QCOMPARE(backend.addresses.last(), secondAddress);
            QVERIFY(secondFinished.isEmpty());
            backend.complete();
            QTRY_COMPARE(secondFinished.size(), 1);
        }
        std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)>
            secondCode(second->takeCode(), &r_codemeta_free);
        QVERIFY(secondCode);
        QCOMPARE(
            QString::fromUtf8(secondCode->code),
            cancelQueued ? QStringLiteral("Decompilation cancelled")
                         : QString::number(secondAddress));
    }

    void cancelR2sleighDecompilation()
    {
        const QByteArray pluginPath = qgetenv("IAITO_TEST_R2SLEIGH_PLUGIN");
        const QString binary = qEnvironmentVariable("IAITO_TEST_R2SLEIGH_BINARY");
        if (pluginPath.isEmpty() || binary.isEmpty() || !QFileInfo::exists(binary)) {
            QSKIP("Set IAITO_TEST_R2SLEIGH_PLUGIN and IAITO_TEST_R2SLEIGH_BINARY to a binary "
                  "whose main takes seconds to decompile, such as radare2's test bins/elf/bash");
        }
        Core()->cmd(("L " + pluginPath).constData());
        QVERIFY(R2SleighDecompiler::isAvailable());
        QVERIFY(Core()->loadFile(binary, RVA_INVALID, RVA_INVALID, R_PERM_R, 1, false, true));
        const RVA main = Core()->math("main");
        QVERIFY(main != 0 && main != RVA_INVALID);

        R2SleighDecompiler decompiler;
        Config()->setDecompilerRunInBackground(true);
        auto *stopping = new DecompileTask(&decompiler, main);
        AsyncTask::Ptr stoppingPtr(stopping);
        QSignalSpy stopped(stopping, &AsyncTask::finished);
        Core()->getAsyncTaskManager()->start(stoppingPtr);
        QTest::qWait(1500);
        // Still running, or the binary is too small to show a cancel.
        QVERIFY(stopped.isEmpty() && decompiler.isCancelable());
        QElapsedTimer sinceInterrupt;
        sinceInterrupt.start();
        stopping->interrupt();
        QVERIFY(stopped.wait(2000));
        qInfo(
            "pd:sj @ main finished %lld ms after the interrupt",
            (long long) sinceInterrupt.elapsed());
        QTRY_VERIFY(!decompiler.isRunning());
        std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)> partial(
            stopping->takeCode(), &r_codemeta_free);
        QVERIFY(partial && !QByteArray(partial->code).contains("symbol `main`"));

        // The break ends with the stopped task: the next request runs to the end.
        auto *again = new DecompileTask(&decompiler, main);
        AsyncTask::Ptr againPtr(again);
        QSignalSpy finished(again, &AsyncTask::finished);
        Core()->getAsyncTaskManager()->start(againPtr);
        QVERIFY(finished.wait(300000));
        std::unique_ptr<RCodeMeta, decltype(&r_codemeta_free)> code(
            again->takeCode(), &r_codemeta_free);
        QVERIFY(code);
        const QByteArray full(code->code);
        QVERIFY2(full.contains("symbol `main`") && full.size() > 10000, full.left(200).constData());
    }
};

QTEST_MAIN(DecompilerOptionTests)
#include "test_decompileroptions.moc"
