#include "GuiCorePlugin.h"
#include "IaitoApplication.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet> // for deduplicating entrypoints by address
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QVector>

#include <cstring>
#include <functional>
#include <memory>

#include "Decompiler.h"
#include "common/AsyncTask.h"
#include "common/BasicInstructionHighlighter.h"
#include "common/Configuration.h"
#include "common/InitialLoadTask.h"
#include "common/Json.h"
#include "common/R2Shims.h"
#include "common/R2Task.h"
#include "common/TempConfig.h"
#include "common/TypeLayout.h"
#include "core/Iaito.h"
#include "dialogs/R2TaskDialog.h"
#include "plugins/PluginManager.h"

#include "common/Radare2Compat.h"

#define BO bo
#define ADDRESS_OF(x) (x)->addr

Q_GLOBAL_STATIC(IaitoCore, uniqueInstance)

#define R_JSON_KEY(name) static const QString name = QStringLiteral(#name)
#define CORE_LOCK() RCoreLocked core(this)

// Workaround for r2-6.0.2 bug: wrap r_core_file_open and
// trim a leading "file://" URI prefix from the path argument.
static RIODesc *core_file_open_strip_file_uri(RCore *core, const char *path, int perms, ut64 mapaddr)
{
    if (!path) {
        return r_core_file_open(core, path, perms, mapaddr);
    }
    // If the path starts with the URI scheme "file://", skip it.
    // Example: "file:///tmp/a" -> "/tmp/a"
    if (!strncmp(path, "file://", 7)) {
        return r_core_file_open(core, path + 7, perms, mapaddr);
    }
    return r_core_file_open(core, path, perms, mapaddr);
}

namespace RJsonKey {
R_JSON_KEY(addr);
R_JSON_KEY(addrs);
R_JSON_KEY(addr_end);
R_JSON_KEY(arrow);
R_JSON_KEY(background);
R_JSON_KEY(baddr);
R_JSON_KEY(bind);
R_JSON_KEY(blocks);
R_JSON_KEY(blocksize);
R_JSON_KEY(bytes);
R_JSON_KEY(calltype);
R_JSON_KEY(cc);
R_JSON_KEY(classname);
R_JSON_KEY(code);
R_JSON_KEY(color);
R_JSON_KEY(comment);
R_JSON_KEY(comments);
R_JSON_KEY(cost);
R_JSON_KEY(data);
R_JSON_KEY(description);
R_JSON_KEY(ebbs);
R_JSON_KEY(edges);
R_JSON_KEY(enabled);
R_JSON_KEY(entropy);
R_JSON_KEY(fcn_addr);
R_JSON_KEY(fcn_name);
R_JSON_KEY(fields);
R_JSON_KEY(file);
R_JSON_KEY(flags);
R_JSON_KEY(flagname);
R_JSON_KEY(format);
R_JSON_KEY(from);
R_JSON_KEY(functions);
R_JSON_KEY(graph);
R_JSON_KEY(haddr);
R_JSON_KEY(hw);
R_JSON_KEY(in_functions);
R_JSON_KEY(index);
R_JSON_KEY(jump);
R_JSON_KEY(laddr);
R_JSON_KEY(lang);
R_JSON_KEY(len);
R_JSON_KEY(length);
R_JSON_KEY(license);
R_JSON_KEY(methods);
R_JSON_KEY(name);
R_JSON_KEY(realname);
R_JSON_KEY(nargs);
R_JSON_KEY(nbbs);
R_JSON_KEY(nlocals);
R_JSON_KEY(offset);
R_JSON_KEY(opcode);
R_JSON_KEY(opcodes);
R_JSON_KEY(ordinal);
R_JSON_KEY(libname);
R_JSON_KEY(outdegree);
R_JSON_KEY(paddr);
R_JSON_KEY(path);
R_JSON_KEY(perm);
R_JSON_KEY(pid);
R_JSON_KEY(plt);
R_JSON_KEY(prot);
R_JSON_KEY(ref);
R_JSON_KEY(refs);
R_JSON_KEY(reg);
R_JSON_KEY(rwx);
R_JSON_KEY(section);
R_JSON_KEY(sections);
R_JSON_KEY(size);
R_JSON_KEY(stackframe);
R_JSON_KEY(status);
R_JSON_KEY(string);
R_JSON_KEY(strings);
R_JSON_KEY(symbols);
R_JSON_KEY(text);
R_JSON_KEY(to);
R_JSON_KEY(trace);
R_JSON_KEY(type);
R_JSON_KEY(uid);
R_JSON_KEY(vaddr);
R_JSON_KEY(value);
R_JSON_KEY(vsize);
} // namespace RJsonKey

#undef R_JSON_KEY

static RVA getOffsetOrAddr(const QJsonObject &obj, bool *ok = nullptr)
{
    QJsonValue val = obj.value(RJsonKey::offset);
    if (val.isUndefined()) {
        val = obj.value("addr");
    }
    return val.toVariant().toULongLong(ok);
}

static void updateOwnedCharPtr(char *&variable, const QString &newValue)
{
    auto data = newValue.toUtf8();
    r_mem_free(variable);
    variable = strdup(data.data());
}

static QString fromOwnedCharPtr(char *str)
{
    QString result(str ? str : "");
    r_mem_free(str);
    return result;
}

struct InstructionProbeResult
{
    bool valid = false;
    int size = 1;
};

static int getMaxInstructionProbeSize(RCore *core)
{
    int maxOpSize = r_arch_info(core->anal->arch, R_ARCH_INFO_MAXOP_SIZE);
    if (maxOpSize < 1) {
        maxOpSize = 16;
    }
    return qMin(maxOpSize, 64);
}

static InstructionProbeResult probeInstructionAddress(RCore *core, RVA address, int probeSize)
{
    InstructionProbeResult result;
    ut8 buf[64];
    probeSize = qBound(1, probeSize, (int) sizeof(buf));
    if (!r_io_read_at(core->io, address, buf, probeSize)) {
        return result;
    }

    RAnalOp op;
    r_anal_op_init(&op);
    int ret = r_anal_op(core->anal, &op, address, buf, probeSize, R_ARCH_OP_MASK_BASIC);
    result.size = op.size > 0 ? op.size : 1;
    result.valid = ret > 0 && op.size > 0 && op.type != R_ANAL_OP_TYPE_ILL;
    r_anal_op_fini(&op);
    return result;
}

// Aligns address to the start of an instruction, never moving it forward.
// Moving forward would break scrolling up: the requested address would snap
// past the current top and the view would appear stuck.
static RVA alignInstructionAddress(RCore *core, RVA address)
{
    if (address == RVA_INVALID) {
        return address;
    }

    int codeAlign = r_arch_info(core->anal->arch, R_ARCH_INFO_CODE_ALIGN);
    if (codeAlign > 1) {
        address -= address % static_cast<RVA>(codeAlign);
    }

    int probeSize = getMaxInstructionProbeSize(core);
    if (probeInstructionAddress(core, address, probeSize).valid) {
        return address;
    }

    if (RAnalBlock *bb = r_anal_bb_from_offset(core->anal, address)) {
        RVA bbAddress = r_anal_bb_opaddr_at(bb, address);
        if (bbAddress != UT64_MAX && bbAddress <= address) {
            return bbAddress;
        }
    }

    int maxSearchDistance = qBound(4, probeSize * 2, 64);
    for (int delta = 1; delta <= maxSearchDistance && address >= static_cast<RVA>(delta); delta++) {
        RVA candidate = address - delta;
        if (probeInstructionAddress(core, candidate, probeSize).valid) {
            return candidate;
        }
    }
    return address;
}

RCoreLocked::RCoreLocked(IaitoCore *core)
    : core(core)
{
    core->coreMutex.lock();
}

RCoreLocked::~RCoreLocked()
{
    core->coreLockDepth--;
    core->coreMutex.unlock();
}

RCoreLocked::operator RCore *() const
{
    return core->core_;
}

RCore *RCoreLocked::operator->() const
{
    return core->core_;
}

static void iaitoREventCallback(REvent *, int type, void *user, void *data)
{
    auto core = reinterpret_cast<IaitoCore *>(user);
    core->handleREvent(type, data);
}

IaitoCore::IaitoCore(QObject *parent)
    : QObject(parent)
#if QT_VERSION < QT_VERSION_CHECK(5, 14, 0)
    , coreMutex(QMutex::Recursive)
#else
    , coreMutex()
#endif
{}

IaitoCore *IaitoCore::instance()
{
    return uniqueInstance;
}

void IaitoCore::initialize(bool loadPlugins)
{
    RCore *kore = iaitoPluginCore();
    if (kore != nullptr) {
        core_ = kore;
    } else {
        core_ = r_core_new();
    }
    // Disable SIGINT-based interruption — a GUI must never raise(SIGINT).
    // Interrupt is handled by setting core_->cons->context->breaked directly.
#if R2_ABIVERSION >= 80
    r_cons_set_embedded(core_->cons, true);
#endif
    CORE_LOCK();
    setConfig("dbg.wrap", true);

    r_event_hook(core_->anal->ev, R_EVENT_ALL, iaitoREventCallback, this);
#if 0
#ifdef APPIMAGE
	auto prefix = QDir(QCoreApplication::applicationDirPath());
	// Executable is in appdir/bin
	prefix.cdUp();
	qInfo() << "Setting r2 prefix =" << prefix.absolutePath() << " for AppImage.";
	setConfig("dir.prefix", prefix.absolutePath());

	auto pluginsDir = prefix;
	if (pluginsDir.cd("share/radare2/plugins")) {
		qInfo() << "Setting r2 plugins dir =" << pluginsDir.absolutePath();
		setConfig("dir.plugins", pluginsDir.absolutePath());
	} else {
		qInfo() << "r2 plugins dir =" << pluginsDir.absolutePath() << "does not exist!";
	}
#endif
#endif

    if (loadPlugins) {
        QString pluginsDir = QDir(Plugins()->getUserPluginsDirectory()).absolutePath();
        auto iaitoPluginsDirectory = pluginsDir.toStdString();
        r_lib_opendir(core->lib, iaitoPluginsDirectory.c_str());
    } else {
        setConfig("cfg.plugins", false);
    }
    if (getConfigi("cfg.plugins")) {
        r_core_loadlibs(this->core_, R_CORE_LOADLIBS_ALL, nullptr);
    }
    registerGuiCorePlugin(this);
    // IMPLICIT r_bin_iobind (core_->bin, core_->io);

    // Otherwise r2 may ask the user for input and Iaito would freeze
    setConfig("scr.interactive", false);

    // Default to the new binary project format (prj.new)
    setConfig("prj.new", true);

    // Webserver defaults for Iaito
    setConfig("http.sandbox", false);
    setConfig("http.dirlist", false);
    setConfig("http.verbose", false);

    // Initialize graph node highlighter
    bbHighlighter = new BasicBlockHighlighter();

    // Initialize Async tasks manager
    asyncTaskManager = new AsyncTaskManager(this);
}

IaitoCore::~IaitoCore()
{
    RCore *kore = iaitoPluginCore();
    if (kore != nullptr) {
        // leave qt
        QCoreApplication::exit();
    } else {
        // 	r_core_free (core_);
        r_cons_free(core_->cons);
        core_->cons = NULL;
    }
    delete bbHighlighter;
}

RCoreLocked IaitoCore::core()
{
    return RCoreLocked(this);
}

QDir IaitoCore::getIaitoRCDefaultDirectory() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
}

QVector<QString> IaitoCore::getIaitoRCFilePaths(int n) const
{
    QVector<QString> result;
    auto filename = (n == 0) ? ".iaitorc" : ".iaitorc2";
    result.push_back(QFileInfo(QDir::home(), filename).absoluteFilePath());
    QStringList locations = QStandardPaths::standardLocations(QStandardPaths::AppConfigLocation);
    for (auto &location : locations) {
        result.push_back(QFileInfo(QDir(location), filename).absoluteFilePath());
    }
    // File in config editor is from this path
    result.push_back(QFileInfo(getIaitoRCDefaultDirectory(), "rc").absoluteFilePath());
    return result;
}

void IaitoCore::loadIaitoRC(int n)
{
    CORE_LOCK();
    const auto result = getIaitoRCFilePaths(n);
    for (auto &iaitoRCFilePath : result) {
        auto iaitoRCFileInfo = QFileInfo(iaitoRCFilePath);
        if (!iaitoRCFileInfo.exists() || !iaitoRCFileInfo.isFile()) {
            continue;
        }
        qInfo() << "Loading " << n << " file from " << iaitoRCFilePath;
        r_core_cmd_file(core, iaitoRCFilePath.toUtf8().constData());
    }
}

void IaitoCore::loadDefaultIaitoRC()
{
    CORE_LOCK();
    auto iaitoRCFilePath = QFileInfo(getIaitoRCDefaultDirectory(), "rc").absoluteFilePath();
    const auto iaitoRCFileInfo = QFileInfo(iaitoRCFilePath);
    if (!iaitoRCFileInfo.exists() || !iaitoRCFileInfo.isFile()) {
        return;
    }
    qInfo() << "Loading initialization script from " << iaitoRCFilePath;
    r_core_cmd_file(core, iaitoRCFilePath.toUtf8().constData());
}

void IaitoCore::loadSecondaryIaitoRC()
{
    CORE_LOCK();
    auto iaitoRCFilePath = QFileInfo(getIaitoRCDefaultDirectory(), "rc2").absoluteFilePath();
    const auto iaitoRCFileInfo = QFileInfo(iaitoRCFilePath);
    if (!iaitoRCFileInfo.exists() || !iaitoRCFileInfo.isFile()) {
        return;
    }
    qInfo() << "Loading secondary script from " << iaitoRCFilePath;
    r_core_cmd_file(core, iaitoRCFilePath.toUtf8().constData());
}

QList<QString> IaitoCore::sdbList(QString path)
{
    CORE_LOCK();
    QList<QString> list = QList<QString>();
    Sdb *root = sdb_ns_path(core->sdb, path.toUtf8().constData(), 0);
    if (root) {
        void *vsi;
        ls_iter_t *iter;
        ls_foreach(root->ns, iter, vsi)
        {
            SdbNs *nsi = (SdbNs *) vsi;
            list << nsi->name;
        }
    }
    return list;
}

using SdbListPtr = std::unique_ptr<SdbList, decltype(&ls_free)>;
static SdbListPtr makeSdbListPtr(SdbList *list)
{
    return {list, ls_free};
}

QList<QString> IaitoCore::sdbListKeys(QString path)
{
    CORE_LOCK();
    QList<QString> list = QList<QString>();
    Sdb *root = sdb_ns_path(core->sdb, path.toUtf8().constData(), 0);
    if (root) {
        void *vsi;
        ls_iter_t *iter;
        SdbListPtr l = makeSdbListPtr(sdb_foreach_list(root, false));
        ls_foreach(l, iter, vsi)
        {
            SdbKv *nsi = (SdbKv *) vsi;
            list << reinterpret_cast<char *>(nsi->base.key);
        }
    }
    return list;
}

QString IaitoCore::sdbGet(QString path, QString key)
{
    CORE_LOCK();
    Sdb *db = sdb_ns_path(core->sdb, path.toUtf8().constData(), 0);
    if (db) {
        const char *val = sdb_const_get(db, key.toUtf8().constData(), 0);
        if (val && *val)
            return val;
    }
    return QString();
}

bool IaitoCore::sdbSet(QString path, QString key, QString val)
{
    CORE_LOCK();
    Sdb *db = sdb_ns_path(core->sdb, path.toUtf8().constData(), 1);
    return db && sdb_set(db, key.toUtf8().constData(), val.toUtf8().constData(), 0);
}

QString IaitoCore::sanitizeStringForCommand(QString s)
{
    static const QRegularExpression regexp(QStringLiteral(R"([;|@`])"));
    return s.replace(regexp, QStringLiteral("_"));
}

QString IaitoCore::cmdHtml(QString &str)
{
    return this->cmdHtml(str.toStdString().c_str());
}

QString IaitoCore::cmdHtml(const char *str)
{
    CORE_LOCK();

    RVA offset = ADDRESS_OF(core);
    r_core_cmd0(core, "e scr.html=true;e scr.color=2");
    char *res = r_core_cmd_str(core, str);
    r_core_cmd0(core, "e scr.html=false;e scr.color=0");
    QString o = fromOwnedCharPtr(res);

    if (offset != ADDRESS_OF(core)) {
        updateSeek();
    }
    return o;
}

QString IaitoCore::cmd(const char *str)
{
    CORE_LOCK();

    RVA offset = ADDRESS_OF(core);
    // this hack is only necessary for r2-6.0.8, its fine in r2-master and below
    if (r_str_startswith(str, "eco ")) {
        r_core_cmd0(core, str);
        updateSeek();
        return QString();
    }
    char *res = r_core_cmd_str(core, str);
    QString o = fromOwnedCharPtr(res);

    if (offset != ADDRESS_OF(core)) {
        updateSeek();
    }
    return o;
}

bool IaitoCore::isRedirectableDebugee()
{
    if (!currentlyDebugging || currentlyAttachedToPID != -1) {
        return false;
    }

    // We are only able to redirect locally debugged unix processes
    QJsonArray openFilesArray = cmdj("oj").array();
    for (QJsonValue value : openFilesArray) {
        QJsonObject openFile = value.toObject();
        QString URI = openFile["uri"].toString();
        if (URI.contains("ptrace") || URI.contains("mach")) {
            return true;
        }
    }
    return false;
}

bool IaitoCore::isDebugTaskInProgress()
{
    if (!debugTask.isNull()) {
        return true;
    }

    return false;
}

bool IaitoCore::asyncCmdEsil(const char *command, QSharedPointer<R2Task> &task)
{
    asyncCmd(command, task);

    if (task.isNull()) {
        return false;
    }

    // Capture by weak pointer to avoid a reference cycle: the lambda is owned
    // by task.data(), so capturing the QSharedPointer by value would keep the
    // task alive forever.
    QWeakPointer<R2Task> weakTask = task.toWeakRef();
    connect(task.data(), &R2Task::finished, task.data(), [this, weakTask]() {
        QSharedPointer<R2Task> t = weakTask.toStrongRef();
        if (!t) {
            return;
        }
        const QString res = t->getResult();
        if (res.contains(QStringLiteral("[ESIL] Stopped execution in an invalid instruction"))) {
            msgBox.showMessage(
                "Stopped when attempted to run an invalid instruction. You can "
                "disable this in Settings");
        }
    });

    return true;
}

bool IaitoCore::asyncCmd(const char *str, QSharedPointer<R2Task> &task)
{
    if (!task.isNull()) {
        return false;
    }

    CORE_LOCK();

    RVA offset = ADDRESS_OF(core);

    task = QSharedPointer<R2Task>(new R2Task(str, true));
    // See note in asyncCmdEsil — avoid the strong-ref cycle.
    QWeakPointer<R2Task> weakTask = task.toWeakRef();
    connect(task.data(), &R2Task::finished, task.data(), [this, offset, weakTask]() {
        if (!weakTask.toStrongRef()) {
            return;
        }
        CORE_LOCK();
        if (offset != ADDRESS_OF(core)) {
            updateSeek();
        }
    });

    return true;
}

QString IaitoCore::cmdRawAt(const char *cmd, RVA address)
{
    RVA oldOffset = getOffset();
    seekSilent(address);
    QString res = cmdRaw(cmd);
    seekSilent(oldOffset);
    return res;
}

bool IaitoCore::cmdRaw0(const QString &s)
{
    (void) r_core_cmd0(core_, s.toStdString().c_str());
    return core_->rc == 0;
}

QStringList IaitoCore::classdumpLanguages()
{
    QStringList languages;
    const QString output = cmdRaw("iccl").trimmed();
    if (!output.contains(QStringLiteral("invalid"), Qt::CaseInsensitive)
        && !output.contains(QStringLiteral("unknown"), Qt::CaseInsensitive)
        && !output.contains(QStringLiteral("0x"), Qt::CaseInsensitive)
        && !output.contains(QLatin1Char('{')) && !output.contains(QLatin1Char(';'))) {
        static const QRegularExpression languagePattern(QStringLiteral("^[A-Za-z0-9_+.-]+$"));
        for (const QString &line :
             output.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
            const QString language = line.trimmed();
            if (languagePattern.match(language).hasMatch() && !language.startsWith(QLatin1Char('-'))
                && !languages.contains(language)) {
                languages << language;
            }
        }
    }
    if (languages.isEmpty()) {
        languages << QStringLiteral("cxx") << QStringLiteral("java") << QStringLiteral("swift");
    }
    return languages;
}

QString IaitoCore::cmdRaw(const char *rcmd)
{
    QString res;
#if 1
    res = cmd(rcmd);
#else
    CORE_LOCK();
    r_cons_push(core->cons);
    // r_cmd_call does not return the output of the command
    r_cmd_call(core->rcmd, cmd);

    // we grab the output straight from r_cons
    res = r_cons_get_buffer(core->cons);

    // cleaning up
    r_cons_pop(core->cons);
    r_cons_echo(core->cons, NULL);
#endif
    return res;
}

QJsonDocument IaitoCore::cmdj(const char *str)
{
    CORE_LOCK();
    const bool html = r_config_get_b(core->config, "scr.html");
    r_config_set_b(core->config, "scr.html", false);
    char *res = r_core_cmd_str(core, str);
    r_config_set_b(core->config, "scr.html", html);
    QJsonDocument doc = parseJson(res, str);
    r_mem_free(res);
    return doc;
}

QJsonDocument IaitoCore::cmdjAt(const char *str, RVA address)
{
    RVA oldOffset = getOffset();
    seekSilent(address);
    QJsonDocument res = cmdj(str);
    seekSilent(oldOffset);
    return res;
}

QString IaitoCore::cmdTask(const QString &str)
{
    R2Task task(str);
    task.startTask();
    task.joinTask();
    return task.getResult();
}

QJsonDocument IaitoCore::cmdjTask(const QString &str)
{
    return cmdj(str);
}

QJsonDocument IaitoCore::parseJson(const char *res, const char *cmd)
{
    QByteArray json(res);

    if (json.isEmpty()) {
        return QJsonDocument();
    }

    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(json, &jsonError);

    if (jsonError.error != QJsonParseError::NoError) {
        if (cmd) {
            R_LOG_ERROR(
                "Failed to parse JSON for command \"%s\": %s",
                cmd,
                jsonError.errorString().toLocal8Bit().constData());
        } else {
            R_LOG_ERROR("Failed to parse JSON: %s", jsonError.errorString().toLocal8Bit().constData());
        }
        const int MAX_JSON_DUMP_SIZE = 8 * 1024;
        if (json.length() > MAX_JSON_DUMP_SIZE) {
            int originalSize = json.length();
            json.resize(MAX_JSON_DUMP_SIZE);
            R_LOG_INFO("%d bytes total: %s", originalSize, json.constData());
        } else {
            R_LOG_INFO("%s", json.constData());
        }
    }

    return doc;
}

QStringList IaitoCore::autocomplete(const QString &cmd, RLinePromptType promptType, size_t limit)
{
    RLineBuffer buf;
    int c = snprintf(buf.data, sizeof(buf.data), "%s", cmd.toUtf8().constData());
    if (c < 0) {
        return {};
    }
    buf.index = buf.length = std::min((int) (sizeof(buf.data) - 1), c);

    RLineCompletion completion;
    r_line_completion_init(&completion, limit);
    r_core_autocomplete(core(), &completion, &buf, promptType);

    QStringList r;
#if R2_ABIVERSION >= 40
    const ut64 amount = RVecCString_length(&completion.args);
    r.reserve(static_cast<int>(amount));
    for (ut64 i = 0; i < amount; i++) {
        char **value = RVecCString_at(&completion.args, i);
        if (!value || !*value) {
            continue;
        }
        r.push_back(QString::fromUtf8(*value));
    }
#else
    int amount = r_pvector_length(&completion.args);
    r.reserve(amount);
    for (int i = 0; i < amount; i++) {
        r.push_back(
            QString::fromUtf8(reinterpret_cast<const char *>(r_pvector_at(&completion.args, i))));
    }
#endif

#if R2_VERSION_NUMBER >= 60006
    r_line_completion_clear(&completion);
#else
    r_line_completion_fini(&completion);
#endif
    return r;
}

static bool isR2Project(RIODesc *file)
{
    // r2 -t also opens projects synchronously. They replace the current IO session.
    ut8 header[8];
    return r_io_desc_read_at(file, 0, header, sizeof(header)) == sizeof(header)
           && !memcmp(header, "RPRJ", 4);
}

/**
 * @brief IaitoCore::loadFile
 * Load initial file. TODO Maybe use the "o" commands?
 * @param path File path
 * @param baddr Base (RBin) address
 * @param mapaddr Map address
 * @param perms
 * @param va
 * @param loadbin Load RBin information
 * @param forceBinPlugin
 * @param background If supplied, return an unstarted RBin task for a regular binary.
 * @return
 */
bool IaitoCore::loadFile(
    QString path,
    ut64 baddr,
    ut64 mapaddr,
    int perms,
    int va,
    bool bincache,
    bool loadbin,
    const QString &forceBinPlugin,
    QSharedPointer<InitialLoadTask> *background)
{
    CORE_LOCK();
    r_config_set_i(core->config, "io.va", va);
    r_config_set_b(core->config, "bin.cache", bincache);

    // An empty "map offset" field results in 0, but the callers that don't go
    // through the dialog may pass RVA_INVALID. Normalize both to "not given".
    const bool haveMapAddr = (mapaddr != 0 && mapaddr != RVA_INVALID);
    const ut64 realMapAddr = haveMapAddr ? mapaddr : 0;
    // Address where the contents of the file are mapped (bin.laddr).
    // Headerless files are mapped there as a whole, binaries with sections
    // are mapped by RBin and ignore it. When there's no map offset use the
    // base address, so a headerless file loaded at a given base address is
    // also mapped there instead of exposing its contents somewhere else.
    // (this is what r2 warns about with "Don't use -B on unknown files")
    const ut64 loadAddr = haveMapAddr ? realMapAddr : (baddr == RVA_INVALID ? 0 : baddr);

    Core()->loadIaitoRC(0);
    RIODesc *f = core_file_open_strip_file_uri(core, path.toUtf8().constData(), perms, loadAddr);
    if (!f) {
        R_LOG_ERROR("r_core_file_open failed");
        return false;
    }

    if (!forceBinPlugin.isNull()) {
        r_bin_force_plugin(r_core_get_bin(core), forceBinPlugin.toUtf8().constData());
    }

    bool haveEntry = true;
    if (loadbin && va) {
        // When a map offset is given, RBin must use it as base address too.
        // Otherwise all the addresses coming from the bin object (strings,
        // symbols, sections, imports, ...) are relative to the base address
        // stored in the binary, while its contents are mapped somewhere
        // else, so every widget ends up pointing outside of the io maps.
        // r2 does something similar with `oba 0 <mapaddr>` when using -m.
        ut64 binAddr = baddr;
        if (haveMapAddr && baddr == RVA_INVALID) {
            binAddr = realMapAddr;
        }
        if (background && !isR2Project(f)) {
            // Give the hex and disassembly views a flat file until RBin supplies
            // the real maps. Keep it as a fallback for unrecognized formats.
            RIOMap *map = r_io_map_add(core->io, f->fd, perms, 0, loadAddr, r_io_desc_size(f));
            const ut32 id = map ? map->id : UT32_MAX;
            r_core_seek(core, loadAddr, true);
            *background = QSharedPointer<InitialLoadTask>::create(path, binAddr);
            connect(background->data(), &AsyncTask::finished, this, [=, this, fd = f->fd]() {
                CORE_LOCK();
                RList *maps = r_io_map_get_by_fd(core->io, fd);
                RIOMap *preview = r_io_map_get(core->io, id);
                if (preview && preview->fd == fd && r_list_length(maps) > 1) {
                    r_io_map_del(core->io, id);
                }
                r_list_free(maps);
                finishFileLoad(loadAddr, haveMapAddr, true, perms);
            });
            return true;
        }
        if (!r_core_bin_load(core, path.toUtf8().constData(), binAddr)) {
            R_LOG_ERROR("Cannot find rbin information");
        }

#if HAVE_MULTIPLE_RBIN_FILES_INSIDE_SELECT_WHICH_ONE
        if (!core_file_open_strip_file_uri(
                core, path.toUtf8().constData(), R_IO_READ | (rw ? R_IO_WRITE : 0), mapaddr)) {
            R_LOG_ERROR("Cannot open file");
        } else {
            // load RBin information
            // XXX only for sub-bins
            r_core_bin_load(core, path.toUtf8().constData(), baddr);
            r_bin_select_idx(core->bin, NULL, idx);
        }
#endif
    } else {
        // Loading shellcodes here
        r_core_cmdf(core, "'-e bin.laddr=0x%" PFMT64x, loadAddr);
        r_core_cmdf(core, "'om %d 0x%" PFMT64x, f->fd, loadAddr);
        r_core_cmdf(core, "'s 0x%" PFMT64x, loadAddr);
        haveEntry = false;
    }
    finishFileLoad(loadAddr, haveMapAddr, haveEntry, perms);
    return true;
}

void IaitoCore::finishFileLoad(ut64 loadAddr, bool haveMapAddr, bool haveEntry, int perms)
{
    CORE_LOCK();
    r_core_bin_export_info(core, R_MODE_SET);

    /*
        auto iod = core->io ? core->io->desc : NULL;
        auto debug = core->file && iod && (core->file->fd == iod->fd) &&
       iod->plugin && \ iod->plugin->isdbg;
    */
    auto debug = r_config_get_b(core->config, "cfg.debug");

    if (!debug) {
        if (haveMapAddr) {
            // like `r2 -m`, seek where the file has been mapped
            r_core_seek(core, loadAddr, true);
        } else if (haveEntry && r_flag_get(core->flags, "entry0")) {
            r_core_cmd0(core, "'s entry0");
        } else if (loadAddr) {
            // no entrypoint, at least seek where the contents are
            r_core_seek(core, loadAddr, true);
        }
    }

    if (perms & R_PERM_W) {
        r_core_cmd0(core, "omfg+w");
    }
    // run script
    // Core()->loadIaitoRC(1);
    Core()->loadSecondaryIaitoRC();

    fflush(stdout);
}

bool IaitoCore::tryFile(QString path, bool rw)
{
    if (path == "") {
        return false;
    }
    CORE_LOCK();
    int flags = rw ? R_PERM_RW : R_PERM_R;
    RIODesc *cf = core_file_open_strip_file_uri(core, path.toUtf8().constData(), flags, 0LL);
    if (!cf) {
        return false;
    }

    r_core_cmdf(core, "o-%d", cf->fd);

    return true;
}

/**
 * @brief Maps a file using r2 API
 * @param path Path to file
 * @param mapaddr Map Address
 * @return bool
 */
bool IaitoCore::mapFile(QString path, RVA mapaddr)
{
    CORE_LOCK();
    const bool haveMapAddr = (mapaddr != 0 && mapaddr != RVA_INVALID);
    const RVA addr = haveMapAddr ? mapaddr : 0;
    if (core_file_open_strip_file_uri(core, path.toUtf8().constData(), R_PERM_RX, addr)) {
        // Load the bin information at the address where the file is mapped,
        // otherwise its strings, symbols and sections are shown at addresses
        // that don't match the contents of the io maps. Without a map address
        // let RBin use the base address defined by the file itself.
        r_core_bin_load(core, path.toUtf8().constData(), haveMapAddr ? addr : UT64_MAX);
    } else {
        return false;
    }
    return true;
}

void IaitoCore::renameFunction(const RVA offset, const QString &newName)
{
    cmdRaw("afn " + newName + " " + RAddressString(offset));
    emit functionRenamed(offset, newName);
}

void IaitoCore::delFunction(RVA addr)
{
    cmdRaw("af- " + RAddressString(addr));
    emit functionsChanged();
}

void IaitoCore::renameFlag(QString old_name, QString new_name)
{
    cmdRaw("fr " + old_name + " " + new_name);
    emit flagsChanged();
}

void IaitoCore::renameFunctionVariable(QString newName, QString oldName, RVA functionAddress)
{
    {
        CORE_LOCK();
        RAnalFunction *function = r_anal_get_function_at(core->anal, functionAddress);
        RAnalVar *variable
            = function ? r_anal_function_get_var_byname(function, oldName.toUtf8().constData())
                       : nullptr;
        if (!variable || !r_anal_var_rename(core->anal, variable, newName.toUtf8().constData())) {
            return;
        }
    }
    emit refreshCodeViews();
}

void IaitoCore::delFlag(RVA addr)
{
    cmdRawAt("f-", addr);
    emit flagsChanged();
}

void IaitoCore::delFlag(const QString &name)
{
    cmdRaw("f-" + name);
    emit flagsChanged();
}

QString IaitoCore::getInstructionBytes(RVA addr)
{
    return cmdj("aoj @ " + RAddressString(addr))
        .array()
        .first()
        .toObject()[RJsonKey::bytes]
        .toString();
}

QString IaitoCore::getInstructionOpcode(RVA addr)
{
    return cmdj("aoj @ " + RAddressString(addr))
        .array()
        .first()
        .toObject()[RJsonKey::opcode]
        .toString();
}

void IaitoCore::editInstruction(RVA addr, const QString &inst)
{
    cmdRawAt(QStringLiteral("wa %1").arg(inst), addr);
    emit instructionChanged(addr);
}

void IaitoCore::nopInstruction(RVA addr)
{
    cmdRawAt("wao nop", addr);
    emit instructionChanged(addr);
}

void IaitoCore::jmpReverse(RVA addr)
{
    cmdRawAt("wao recj", addr);
    emit instructionChanged(addr);
}

void IaitoCore::editBytes(RVA addr, const QString &bytes)
{
    cmdRawAt(QStringLiteral("wx %1").arg(bytes), addr);
    emit instructionChanged(addr);
}

void IaitoCore::editBytesEndian(RVA addr, const QString &bytes)
{
    cmdRawAt(QStringLiteral("wv %1").arg(bytes), addr);
    emit stackChanged();
}

void IaitoCore::setToCode(RVA addr)
{
    cmdRawAt("Cd-", addr);
    emit instructionChanged(addr);
}

void IaitoCore::setAsString(RVA addr, int size, StringTypeFormats type)
{
    if (RVA_INVALID == addr) {
        return;
    }

    QString command;

    switch (type) {
    case StringTypeFormats::s_None: {
        command = "Cs";
        break;
    }
    case StringTypeFormats::s_ASCII_LATIN1: {
        command = "Csa";
        break;
    }
    case StringTypeFormats::s_UTF8: {
        command = "Cs8";
        break;
    }
    case StringTypeFormats::s_PASCAL: {
        command = "Csp";
        break;
    }
    case StringTypeFormats::s_UTF16: {
        command = "Csw";
        break;
    }
    default:
        return;
    }

    seekAndShow(addr);

    cmdRawAt(QStringLiteral("%1 %2").arg(command).arg(size), addr);
    emit instructionChanged(addr);
}

void IaitoCore::removeString(RVA addr)
{
    cmdRawAt("Cs-", addr);
    emit instructionChanged(addr);
}

QString IaitoCore::getString(RVA addr)
{
    return cmdRawAt("ps", addr);
}

void IaitoCore::setToData(RVA addr, int size, int repeat)
{
    if (size <= 0 || repeat <= 0) {
        return;
    }
    cmdRawAt("Cd-", addr);
    cmdRawAt(QStringLiteral("Cd %1 %2").arg(size).arg(repeat), addr);
    emit instructionChanged(addr);
}

int IaitoCore::sizeofDataMeta(RVA addr)
{
    bool ok;
    int size = cmdRawAt("Cd.", addr).toInt(&ok);
    return (ok ? size : 0);
}

void IaitoCore::setComment(RVA addr, const QString &cmt)
{
    if (addr == RVA_INVALID) {
        return;
    }
    {
        CORE_LOCK();
        if (!r_meta_set_string(core->anal, R_META_TYPE_COMMENT, addr, cmt.toUtf8().constData())) {
            return;
        }
    }
    emit commentsChanged(addr);
}

void IaitoCore::delComment(RVA addr)
{
    if (addr == RVA_INVALID) {
        return;
    }
    {
        CORE_LOCK();
        r_meta_del(core->anal, R_META_TYPE_COMMENT, addr, 1);
    }
    emit commentsChanged(addr);
}

/**
 * @brief Gets the comment present at a specific address
 * @param addr The address to be checked
 * @return String containing comment
 */
QString IaitoCore::getCommentAt(RVA addr)
{
    CORE_LOCK();
    return QString::fromUtf8(r_meta_get_string(core->anal, R_META_TYPE_COMMENT, addr));
}

void IaitoCore::setImmediateBase(const QString &r2BaseName, RVA offset)
{
    if (offset == RVA_INVALID) {
        offset = getOffset();
    }

    this->cmdRawAt(QStringLiteral("ahi %1").arg(r2BaseName), offset);
    emit instructionChanged(offset);
}

void IaitoCore::setCurrentBits(int bits, RVA offset)
{
    if (offset == RVA_INVALID) {
        offset = getOffset();
    }

    this->cmdRawAt(QStringLiteral("ahb %1").arg(bits), offset);
    emit instructionChanged(offset);
}

void IaitoCore::applyStructureOffset(const QString &structureOffset, RVA offset)
{
    if (offset == RVA_INVALID) {
        offset = getOffset();
    }

    this->cmdRawAt(QStringLiteral("aht ") + sanitizeStringForCommand(structureOffset), offset);
    emit instructionChanged(offset);
}

void IaitoCore::seekSilent(ut64 offset)
{
    CORE_LOCK();
    if (offset == RVA_INVALID) {
        return;
    }
    r_core_seek(core, offset, true);
}

void IaitoCore::seek(ut64 offset)
{
    // Slower than using the API, but the API is not complete
    // which means we either have to duplicate code from radare2
    // here, or refactor radare2 API.
    CORE_LOCK();
    if (offset == RVA_INVALID) {
        return;
    }

    // use cmd and not cmdRaw to make sure seekChanged is emitted
    cmd(QStringLiteral("'s %1").arg(offset));
    // cmd already does emit seekChanged(core_->addr);
}

void IaitoCore::showMemoryWidget()
{
    emit showMemoryWidgetRequested();
}

void IaitoCore::seekAndShow(ut64 offset)
{
    seek(offset);
    showMemoryWidget();
}

void IaitoCore::seekAndShow(QString offset)
{
    seek(offset);
    showMemoryWidget();
}

void IaitoCore::seek(QString thing)
{
    cmdRaw(QStringLiteral("'s %1").arg(thing));
    updateSeek();
}

void IaitoCore::seekPrev()
{
    // Use cmd because cmdRaw does not work with seek history
    cmd("s-");
}

void IaitoCore::seekNext()
{
    // Use cmd because cmdRaw does not work with seek history
    cmd("s+");
}

void IaitoCore::updateSeek()
{
    emit seekChanged(getOffset());
}

void IaitoCore::setAddressRangeSelection(RVA start, RVA end)
{
    if (start == RVA_INVALID || end == RVA_INVALID || end < start) {
        clearAddressRangeSelection();
        return;
    }

    if (addressRangeSelectionStart == start && addressRangeSelectionEnd == end) {
        return;
    }

    addressRangeSelectionStart = start;
    addressRangeSelectionEnd = end;
    emit addressRangeSelectionChanged(start, end);
}

void IaitoCore::clearAddressRangeSelection()
{
    if (addressRangeSelectionStart == RVA_INVALID && addressRangeSelectionEnd == RVA_INVALID) {
        return;
    }

    addressRangeSelectionStart = RVA_INVALID;
    addressRangeSelectionEnd = RVA_INVALID;
    emit addressRangeSelectionChanged(RVA_INVALID, RVA_INVALID);
}

RVA IaitoCore::prevOpAddr(RVA startAddr, int count)
{
    CORE_LOCK();
    startAddr = ::alignInstructionAddress(core, startAddr);
    if (startAddr == 0 || startAddr == RVA_INVALID) {
        return startAddr;
    }
    bool ok = false;
    RVA offset = cmdRawAt(QStringLiteral("/O %1").arg(count), startAddr).toULongLong(&ok, 16);
    if (ok && offset < startAddr) {
        return offset;
    }
    // /O failed or returned garbage — step back one byte and realign.
    // alignInstructionAddress never moves forward, so the result is
    // guaranteed to be strictly less than startAddr.
    return ::alignInstructionAddress(core, startAddr - 1);
}

// Skip forward up to `limit` bytes to a self-aligned addr (probe valid),
// so alignInstructionAddress won't snap it backward and stick the scroll.
static RVA nudgeToSelfAlignedForward(RCore *core, RVA addr, int limit)
{
    int probeSize = getMaxInstructionProbeSize(core);
    for (int i = 0; i < limit; i++) {
        if (probeInstructionAddress(core, addr, probeSize).valid) {
            return addr;
        }
        RVA next = addr + 1;
        if (next <= addr) {
            break;
        }
        addr = next;
    }
    return addr;
}

// Walk `count` instructions forward via r_anal_op; result is self-aligned.
static RVA walkInstructionsForward(RCore *core, RVA startAddr, int count)
{
    int probeSize = getMaxInstructionProbeSize(core);
    RVA addr = startAddr;
    for (int i = 0; i < count; i++) {
        auto probe = probeInstructionAddress(core, addr, probeSize);
        int size = probe.size > 0 ? probe.size : 1;
        RVA next = addr + static_cast<RVA>(size);
        if (next <= addr) {
            return addr;
        }
        addr = next;
    }
    int skipLimit = qBound(16, probeSize * 4, 128);
    return nudgeToSelfAlignedForward(core, addr, skipLimit);
}

RVA IaitoCore::nextOpAddr(RVA startAddr, int count)
{
    CORE_LOCK();
    if (startAddr == RVA_INVALID || count <= 0) {
        return startAddr;
    }
    startAddr = ::alignInstructionAddress(core, startAddr);
    if (startAddr == RVA_INVALID) {
        return startAddr;
    }

    int probeSize = getMaxInstructionProbeSize(core);
    int skipLimit = qBound(16, probeSize * 4, 128);

    // Fast path: trust pdj only if its offset strictly advances and is self-aligned.
    QJsonArray array
        = Core()
              ->cmdj("pdj " + QString::number(count + 1) + "@" + QString::number(startAddr))
              .array();
    if (array.size() >= count + 1) {
        QJsonValue instValue = array.at(count);
        if (instValue.isObject()) {
            bool ok;
            RVA offset = getOffsetOrAddr(instValue.toObject(), &ok);
            if (ok && offset > startAddr) {
                if (probeInstructionAddress(core, offset, probeSize).valid) {
                    return offset;
                }
                RVA adjusted = nudgeToSelfAlignedForward(core, offset, skipLimit);
                if (adjusted > startAddr
                    && probeInstructionAddress(core, adjusted, probeSize).valid) {
                    return adjusted;
                }
            }
        }
    }

    RVA walked = walkInstructionsForward(core, startAddr, count);
    if (walked > startAddr) {
        return walked;
    }
    return startAddr + 1;
}

RVA IaitoCore::alignInstructionAddress(RVA address)
{
    CORE_LOCK();
    return ::alignInstructionAddress(core, address);
}

RVA IaitoCore::getOffset()
{
    return ADDRESS_OF(core_);
}

QList<IaitoCore::CommandAnnotation> IaitoCore::getCommandAnnotations()
{
    CORE_LOCK();
    QList<CommandAnnotation> result;
    const auto *space = r_spaces_current(&core->anal->meta_spaces);
    RIntervalTreeIter it;
    void *data;
    // Keep full-width addresses and original text regardless of the console output format.
    r_interval_tree_foreach(&core->anal->meta, it, data)
    {
        const auto *item = static_cast<RAnalMetaItem *>(data);
        if (item->type == R_META_TYPE_RUN && item->str && (!space || item->space == space)) {
            const auto *node = r_interval_tree_iter_get(&it);
            result.append(
                CommandAnnotation{
                    node->start, node->end - node->start + 1, QString::fromUtf8(item->str)});
        }
    }
    return result;
}

QString IaitoCore::getCommandAnnotation(RVA address, RVA *size)
{
    CORE_LOCK();
    if (size) {
        *size = 0;
    }
    RAnalMetaItem *item = r_meta_get_at(core->anal, address, R_META_TYPE_RUN, size);
    return item && item->str ? QString::fromUtf8(item->str) : QString();
}

void IaitoCore::setCommandAnnotation(RVA address, RVA size, const QString &command)
{
    CORE_LOCK();
    // Store the command verbatim without passing it through the r2 command parser.
    r_meta_set(core->anal, R_META_TYPE_RUN, address, size, command.toUtf8().constData());
    emit refreshCodeViews();
}

ut64 IaitoCore::math(const QString &expr)
{
    CORE_LOCK();
    return r_num_math(core ? core->num : NULL, expr.toUtf8().constData());
}

bool IaitoCore::tryMath(const QString &expr, ut64 &value)
{
    const QByteArray expression = expr.trimmed().toUtf8();
    if (expression.isEmpty()) {
        return false;
    }

    CORE_LOCK();
    RNum *number = core ? core->num : nullptr;
    if (!number) {
        return false;
    }
    const char *error = nullptr;
    value = r_num_math_err(number, expression.constData(), &error);
    return !error && !number->dbz && !r_num_failed(number);
}

ut64 IaitoCore::num(const QString &expr)
{
    CORE_LOCK();
    return r_num_get(core ? core->num : NULL, expr.toUtf8().constData());
}

QString IaitoCore::itoa(ut64 num, int rdx)
{
    return QString::number(num, rdx);
}

void IaitoCore::setConfig(const char *k, const char *v)
{
    CORE_LOCK();
    r_config_set(core->config, k, v);
}

void IaitoCore::setConfig(const QString &k, const char *v)
{
    CORE_LOCK();
    r_config_set(core->config, k.toUtf8().constData(), v);
}

void IaitoCore::setConfig(const char *k, const QString &v)
{
    CORE_LOCK();
    r_config_set(core->config, k, v.toUtf8().constData());
}

void IaitoCore::setConfig(const char *k, int v)
{
    CORE_LOCK();
    r_config_set_i(core->config, k, static_cast<ut64>(v));
}

void IaitoCore::setConfig(const char *k, bool v)
{
    CORE_LOCK();
    r_config_set_b(core->config, k, v);
}

int IaitoCore::getConfigi(const char *k)
{
    CORE_LOCK();
    return static_cast<int>(r_config_get_i(core->config, k));
}

ut64 IaitoCore::getConfigut64(const char *k)
{
    CORE_LOCK();
    return r_config_get_i(core->config, k);
}

bool IaitoCore::getConfigb(const char *k)
{
    CORE_LOCK();
    return r_config_get_i(core->config, k) != 0;
}

QString IaitoCore::getConfigDescription(const char *k)
{
    CORE_LOCK();
    RConfigNode *node = r_config_node_get(core->config, k);
    return node ? QString(node->desc) : QStringLiteral("Unrecognized configuration key");
}

void IaitoCore::triggerRefreshAll()
{
    emit refreshAll();
}

void IaitoCore::triggerAsmOptionsChanged()
{
    emit asmOptionsChanged();
}

void IaitoCore::triggerGraphOptionsChanged()
{
    emit graphOptionsChanged();
}

void IaitoCore::message(const QString &msg, bool debug)
{
    if (msg.isEmpty())
        return;
    if (debug) {
        qDebug() << msg;
        emit newDebugMessage(msg);
        return;
    }
    emit newMessage(msg);
}

QString IaitoCore::getFilePath()
{
    CORE_LOCK();
    char *o = r_core_cmd_str(core, "o.");
    r_str_trim_tail(o);
    auto os = QString(o);
    free(o);
    return os;
}

QString IaitoCore::getConfig(const char *k)
{
    CORE_LOCK();
    return QString(r_config_get(core->config, k));
}

void IaitoCore::setConfig(const char *k, const QVariant &v)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    switch (v.typeId()) {
    case QMetaType::Bool:
        setConfig(k, v.toBool());
        break;
    case QMetaType::Int:
        setConfig(k, v.toInt());
        break;
    default:
        setConfig(k, v.toString());
        break;
    }
#else
    switch (v.type()) {
    case QVariant::Type::Bool:
        setConfig(k, v.toBool());
        break;
    case QVariant::Type::Int:
        setConfig(k, v.toInt());
        break;
    default:
        setConfig(k, v.toString());
        break;
    }
#endif
}

void IaitoCore::setCPU(QString arch, QString cpu, int bits)
{
    if (arch != nullptr) {
        setConfig("asm.arch", arch);
    }
    if (cpu != nullptr) {
        setConfig("asm.cpu", cpu);
    }
    setConfig("asm.bits", bits);
}

void IaitoCore::setEndianness(bool big)
{
    setConfig("cfg.bigendian", big);
}

QByteArray IaitoCore::assemble(const QString &code)
{
    return assembleAt(code, getOffset());
}

QByteArray IaitoCore::assembleAt(const QString &code, RVA address)
{
    CORE_LOCK();
    const ut64 oldPc = core->rasm->pc;
    r_asm_set_pc(core->rasm, address);
#if R2_VERSION_NUMBER >= 60006 || R2_ABIVERSION >= 28
    RAsmCode *ac = r_asm_assemble(core->rasm, code.toUtf8().constData());
#else
    RAsmCode *ac = r_asm_massemble(core->rasm, code.toUtf8().constData());
#endif
    QByteArray res;
    if (ac && ac->bytes) {
        res = QByteArray(reinterpret_cast<const char *>(ac->bytes), ac->len);
    }
    r_asm_code_free(ac);
    r_asm_set_pc(core->rasm, oldPc);
    return res;
}

QString IaitoCore::disassemble(const QByteArray &data)
{
    return disassembleAt(data, getOffset());
}

QString IaitoCore::disassembleAt(const QByteArray &data, RVA address)
{
    CORE_LOCK();
    const ut64 oldPc = core->rasm->pc;
    r_asm_set_pc(core->rasm, address);
    RAsmCode *ac = r_asm_mdisassemble(
        core->rasm, reinterpret_cast<const ut8 *>(data.constData()), data.length());
    QString code;
    if (ac && ac->assembly) {
        code = QString::fromUtf8(ac->assembly);
    }
    r_asm_code_free(ac);
    r_asm_set_pc(core->rasm, oldPc);
    return code;
}

QString IaitoCore::disassembleSingleInstruction(RVA addr)
{
    return cmdRawAt("pi 1", addr).simplified();
}

RAnalFunction *IaitoCore::functionIn(ut64 addr)
{
    CORE_LOCK();
    RList *fcns = r_anal_get_functions_in(core->anal, addr);
    RAnalFunction *fcn = !r_list_empty(fcns) ? reinterpret_cast<RAnalFunction *>(r_list_first(fcns))
                                             : nullptr;
    r_list_free(fcns);
    return fcn;
}

RAnalFunction *IaitoCore::functionAt(ut64 addr)
{
    CORE_LOCK();
    return r_anal_get_function_at(core->anal, addr);
}

/**
 * @brief finds the start address of a function in a given address
 * @param addr - an address which belongs to a function
 * @returns if function exists, return its start address. Otherwise return
 * RVA_INVALID
 */
RVA IaitoCore::getFunctionStart(RVA addr)
{
    CORE_LOCK();
    RAnalFunction *fcn = Core()->functionIn(addr);
    return fcn ? fcn->addr : RVA_INVALID;
}

/**
 * @brief finds the end address of a function in a given address
 * @param addr - an address which belongs to a function
 * @returns if function exists, return its end address. Otherwise return
 * RVA_INVALID
 */
RVA IaitoCore::getFunctionEnd(RVA addr)
{
    CORE_LOCK();
    RAnalFunction *fcn = Core()->functionIn(addr);
    return fcn ? r_anal_function_max_addr(fcn) : RVA_INVALID;
}

/**
 * @brief finds the last instruction of a function in a given address
 * @param addr - an address which belongs to a function
 * @returns if function exists, return the address of its last instruction.
 * Otherwise return RVA_INVALID
 */
RVA IaitoCore::getLastFunctionInstruction(RVA addr)
{
    CORE_LOCK();
    RAnalFunction *fcn = Core()->functionIn(addr);
    if (!fcn) {
        return RVA_INVALID;
    }
#if R2_ABIVERSION >= 168
    RAnalBlock **lastBBPtr = RVecAnalBlockPtr_last(&fcn->bbs);
    RAnalBlock *lastBB = lastBBPtr ? *lastBBPtr : nullptr;
#else
    RAnalBlock *lastBB = (RAnalBlock *) r_list_last(fcn->bbs);
#endif
    return lastBB ? lastBB->addr + r_anal_bb_offset_inst(lastBB, lastBB->ninstr - 1) : RVA_INVALID;
}

QString IaitoCore::cmdFunctionAt(QString addr)
{
    QString ret;
    // Use cmd because cmdRaw would not work with grep
    ret = cmd(QStringLiteral("fd @ %1~[0]").arg(addr));
    return ret.trimmed();
}

QString IaitoCore::cmdFunctionAt(RVA addr)
{
    return cmdFunctionAt(QString::number(addr));
}

void IaitoCore::cmdEsil(const char *command)
{
    // use cmd and not cmdRaw because of unexpected commands
    QString res = cmd(command);
    if (res.contains(QStringLiteral("[ESIL] Stopped execution in an invalid instruction"))) {
        msgBox.showMessage(
            "Stopped when attempted to run an invalid "
            "instruction. You can disable this in Settings");
    }
}

QString IaitoCore::createFunctionAt(RVA addr)
{
    QString ret = cmdRawAt("af", addr);
    QTimer::singleShot(0, this, [this]() { emit functionsChanged(); });
    return ret;
}

QString IaitoCore::createFunctionAt(RVA addr, QString name)
{
    static const QRegularExpression regExp("[^a-zA-Z0-9_]");
    name.remove(regExp);
    QString ret = cmdRawAt("af", addr);
    if (!name.isEmpty()) {
        cmdRaw("afn " + name + " " + RAddressString(addr));
    }
    QTimer::singleShot(0, this, [this]() { emit functionsChanged(); });
    return ret;
}

QJsonDocument IaitoCore::getRegistersInfo()
{
    return cmdj("aeafj");
}

RVA IaitoCore::getOffsetJump(RVA addr)
{
    bool ok;
    RVA value = cmdj("aoj @" + QString::number(addr))
                    .array()
                    .first()
                    .toObject()
                    .value(RJsonKey::jump)
                    .toVariant()
                    .toULongLong(&ok);

    if (!ok) {
        return RVA_INVALID;
    }

    return value;
}

QList<Decompiler *> IaitoCore::getDecompilers()
{
    return decompilers;
}

Decompiler *IaitoCore::getDecompilerById(const QString &id)
{
    for (Decompiler *dec : decompilers) {
        if (dec->getId() == id) {
            return dec;
        }
    }
    return nullptr;
}

bool IaitoCore::registerDecompiler(Decompiler *decompiler)
{
    if (getDecompilerById(decompiler->getId())) {
        return false;
    }
    decompiler->setParent(this);
    decompilers.push_back(decompiler);
    return true;
}

QJsonDocument IaitoCore::getFileInfo()
{
    return cmdj("ij");
}

QJsonDocument IaitoCore::getFileVersionInfo()
{
    return cmdj("iVj");
}

QJsonDocument IaitoCore::getSignatureInfo()
{
    return cmdj("iCj");
}

// Utility function to check if a telescoped item exists and add it with
// prefixes to the desc
static inline const QString appendVar(
    QString &dst, const QString val, const QString prepend_val, const QString append_val)
{
    if (!val.isEmpty()) {
        dst += prepend_val + val + append_val;
    }
    return val;
}

RefDescription IaitoCore::formatRefDesc(QJsonObject refItem)
{
    RefDescription desc;

    // Ignore empty refs and refs that only contain addr
    if (refItem.size() <= 1) {
        return desc;
    }

    QString str = refItem["string"].toVariant().toString();
    if (!str.isEmpty()) {
        char *s = strdup(str.toStdString().c_str());
        desc.ref = s; // str;
        free(s);
        desc.refColor = ConfigColor("comment");
    } else {
        QString type, string;
        do {
            desc.ref += " ->";
            appendVar(desc.ref, refItem["reg"].toVariant().toString(), " @", "");
            appendVar(desc.ref, refItem["mapname"].toVariant().toString(), " (", ")");
            appendVar(desc.ref, refItem["section"].toVariant().toString(), " (", ")");
            appendVar(desc.ref, refItem["func"].toVariant().toString(), " ", "");
            type = appendVar(desc.ref, refItem["type"].toVariant().toString(), " ", "");
            appendVar(desc.ref, refItem["perms"].toVariant().toString(), " ", "");
            appendVar(desc.ref, refItem["asm"].toVariant().toString(), " \"", "\"");
            string = appendVar(desc.ref, refItem["string"].toVariant().toString(), " ", "");
            if (!string.isNull()) {
                // There is no point in adding ascii and addr info after a
                // string
                break;
            }
            if (!refItem["value"].isNull()) {
                appendVar(
                    desc.ref, RAddressString(refItem["value"].toVariant().toULongLong()), " ", "");
            }
            refItem = refItem["ref"].toObject();
        } while (!refItem.empty());

        // Set the ref's color according to the last item type
        if (type == "ascii" || !string.isEmpty()) {
            desc.refColor = ConfigColor("comment");
        } else if (type == "program") {
            desc.refColor = ConfigColor("fname");
        } else if (type == "library") {
            desc.refColor = ConfigColor("floc");
        } else if (type == "stack") {
            desc.refColor = ConfigColor("addr");
        }
    }

    return desc;
}

QList<QJsonObject> IaitoCore::getRegisterRefs(int depth)
{
    QList<QJsonObject> ret;
    if (!currentlyDebugging) {
        return ret;
    }

    QJsonObject registers = cmdj("drj").object();

    for (const QString &key : registers.keys()) {
        QJsonObject reg;
        reg["value"] = registers.value(key);
        reg["ref"] = getAddrRefs(registers.value(key).toVariant().toULongLong(), depth);
        reg["name"] = key;
        ret.append(reg);
    }

    return ret;
}

QList<QJsonObject> IaitoCore::getStack(int size, int depth)
{
    QList<QJsonObject> stack;
    if (!currentlyDebugging) {
        return stack;
    }

    CORE_LOCK();
    bool ret;
    RVA addr = cmdRaw("dr?SP").toULongLong(&ret, 16);
    if (!ret) {
        return stack;
    }

    int base = r_config_get_i(core->config, "asm.bits");
    for (int i = 0; i < size; i += base / 8) {
        if ((base == 32 && addr + i >= UT32_MAX) || (base == 16 && addr + i >= UT16_MAX)) {
            break;
        }

        stack.append(getAddrRefs(addr + i, depth));
    }

    return stack;
}

QJsonObject IaitoCore::getAddrRefs(RVA addr, int depth)
{
    QJsonObject json;
    if (depth < 1 || addr == UT64_MAX) {
        return json;
    }

    CORE_LOCK();
    int bits = r_config_get_i(core->config, "asm.bits");
    QByteArray buf = QByteArray();
    ut64 type = r_core_anal_address(core, addr);

    json["addr"] = QString::number(addr);

    // Search for the section the addr is in, avoid duplication for heap/stack
    // with type
    if (!(type & R_ANAL_ADDR_TYPE_HEAP || type & R_ANAL_ADDR_TYPE_STACK)) {
        // Attempt to find the address within a map
        RDebugMap *map = r_debug_map_get(core->dbg, addr);
        if (map && map->name && map->name[0]) {
            json["mapname"] = map->name;
        }

        RBinSection *sect = r_bin_get_section_at(r_bin_cur_object(core->bin), addr, true);
        if (sect && sect->name[0]) {
            json["section"] = sect->name;
        }
    }

    // Check if the address points to a register
    RFlagItem *fi = r_flag_get_i(core->flags, addr);
    if (fi) {
        RRegItem *r = r_reg_get(core->dbg->reg, fi->name, -1);
        if (r) {
            json["reg"] = r->name;
            r_unref(r);
        }
    }

    // Attempt to find the address within a function
    RAnalFunction *fcn = r_anal_get_fcn_in(core->anal, addr, 0);
    if (fcn) {
        json["fcn"] = fcn->name;
    }

    // Update type and permission information
    if (type != 0) {
        if (type & R_ANAL_ADDR_TYPE_HEAP) {
            json["type"] = "heap";
        } else if (type & R_ANAL_ADDR_TYPE_STACK) {
            json["type"] = "stack";
        } else if (type & R_ANAL_ADDR_TYPE_PROGRAM) {
            json["type"] = "program";
        } else if (type & R_ANAL_ADDR_TYPE_LIBRARY) {
            json["type"] = "library";
        } else if (type & R_ANAL_ADDR_TYPE_ASCII) {
            json["type"] = "ascii";
        } else if (type & R_ANAL_ADDR_TYPE_SEQUENCE) {
            json["type"] = "sequence";
        }

        QString perms = "";
        if (type & R_ANAL_ADDR_TYPE_READ) {
            perms += "r";
        }
        if (type & R_ANAL_ADDR_TYPE_WRITE) {
            perms += "w";
        }
        if (type & R_ANAL_ADDR_TYPE_EXEC) {
            RAnalOp op;
            buf.resize(32);
            perms += "x";
            // Instruction disassembly
            r_io_read_at(core->io, addr, (unsigned char *) buf.data(), buf.size());
            r_asm_set_pc(core->rasm, addr);
            r_anal_op_init(&op);
            r_asm_disassemble(core->rasm, &op, (unsigned char *) buf.data(), buf.size());
            json["asm"] = op.mnemonic;
            r_anal_op_fini(&op);
        }

        if (!perms.isEmpty()) {
            json["perms"] = perms;
        }
    }

    // Try to telescope further if depth permits it
    if ((type & R_ANAL_ADDR_TYPE_READ) && !(type & R_ANAL_ADDR_TYPE_EXEC)) {
        buf.resize(64);
        ut32 *n32 = (ut32 *) buf.data();
        ut64 *n64 = (ut64 *) buf.data();
        r_io_read_at(core->io, addr, (unsigned char *) buf.data(), buf.size());
        ut64 n = (bits == 64) ? *n64 : *n32;
        // The value of the next address will serve as an indication that
        // there's more to telescope if we have reached the depth limit
        json["value"] = QString::number(n);
        if (depth && n != addr) {
            // Make sure we aren't telescoping the same address
            QJsonObject ref = getAddrRefs(n, depth - 1);
            if (!ref.empty() && !ref["type"].isNull()) {
                // If the dereference of the current pointer is an ascii
                // character we might have a string in this address
                if (ref["type"].toString().contains("ascii")) {
                    buf.resize(128);
                    r_io_read_at(core->io, addr, (unsigned char *) buf.data(), buf.size());
                    QString strVal = QString(buf);
                    // Indicate that the string is longer than the printed value
                    if (strVal.size() == buf.size()) {
                        strVal += "...";
                    }
                    json["string"] = strVal;
                }
                json["ref"] = ref;
            }
        }
    }
    return json;
}

QJsonDocument IaitoCore::getProcessThreads(int pid)
{
    if (-1 == pid) {
        // Return threads list of the currently debugged PID
        return cmdj("dptj");
    } else {
        return cmdj("dptj " + QString::number(pid));
    }
}

QJsonDocument IaitoCore::getChildProcesses(int pid)
{
    // Return the currently debugged process and it's children
    if (-1 == pid) {
        return cmdj("dpj");
    }
    // Return the given pid and it's child processes
    return cmdj("dpj " + QString::number(pid));
}

QJsonDocument IaitoCore::getRegisterValues()
{
    return cmdj("drj");
}

QList<VariableDescription> IaitoCore::getVariables(RVA at)
{
    QList<VariableDescription> ret;
    QJsonObject varsObject = cmdj(QStringLiteral("afvj @ %1").arg(at)).object();

    auto addVars = [&](VariableDescription::RefType refType, const QJsonArray &array) {
        for (const QJsonValue varValue : array) {
            QJsonObject varObject = varValue.toObject();
            VariableDescription desc;
            desc.refType = refType;
            desc.name = varObject["name"].toString();
            desc.type = varObject["type"].toString();
            ret << desc;
        }
    };

    addVars(VariableDescription::RefType::SP, varsObject["sp"].toArray());
    addVars(VariableDescription::RefType::BP, varsObject["bp"].toArray());
    addVars(VariableDescription::RefType::Reg, varsObject["reg"].toArray());

    return ret;
}

QVector<RegisterRefValueDescription> IaitoCore::getRegisterRefValues()
{
    QJsonArray registerRefArray = cmdj("drrj").array();
    QVector<RegisterRefValueDescription> result;

    for (const QJsonValue value : registerRefArray) {
        QJsonObject regRefObject = value.toObject();

        RegisterRefValueDescription desc;
        desc.name = regRefObject[RJsonKey::reg].toString();
        desc.value = regRefObject[RJsonKey::value].toString();
        desc.ref = regRefObject[RJsonKey::ref].toString();

        result.push_back(desc);
    }
    return result;
}

QString IaitoCore::getRegisterName(QString registerRole)
{
    return cmdRaw("drn " + registerRole).trimmed();
}

RVA IaitoCore::getProgramCounterValue()
{
    bool ok;
    if (currentlyDebugging) {
        RVA addr = cmdRaw("dr?PC").toULongLong(&ok, 16);
        if (ok) {
            return addr;
        }
    }
    return RVA_INVALID;
}

void IaitoCore::setRegister(QString regName, QString regValue)
{
    cmdRaw(QStringLiteral("dr %1=%2").arg(regName).arg(regValue));
    emit registersChanged();
    emit refreshCodeViews();
}

void IaitoCore::setCurrentDebugThread(int tid)
{
    if (!asyncCmd("dpt=" + QString::number(tid), debugTask)) {
        return;
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        emit registersChanged();
        emit refreshCodeViews();
        emit stackChanged();
        syncAndSeekProgramCounter();
        emit switchedThread();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::setCurrentDebugProcess(int pid)
{
    if (!currentlyDebugging || !asyncCmd("dp=" + QString::number(pid), debugTask)) {
        return;
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        emit registersChanged();
        emit refreshCodeViews();
        emit stackChanged();
        emit flagsChanged();
        syncAndSeekProgramCounter();
        emit switchedProcess();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::startDebug()
{
    if (!currentlyDebugging) {
        offsetPriorDebugging = getOffset();
    }
    currentlyOpenFile = getFilePath();

    if (!asyncCmd("ood", debugTask)) {
        return;
    }

    emit debugTaskStateChanged();

    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        if (debugTaskDialog) {
            delete debugTaskDialog;
            debugTaskDialog = nullptr;
        }
        debugTask.clear();

        bool nativeDebugWorking = getConfigb("cfg.debug");

        if (!nativeDebugWorking) {
            // Native debugger failed (e.g. permission denied).
            // Fall back to ESIL emulation so registers/stack are usable.
            QMessageBox::warning(
                nullptr,
                tr("Debugger failed"),
                tr("Native debugger could not start (permission denied?).\n"
                   "Falling back to ESIL emulation mode."));
            // Initialize ESIL VM: state, stack memory, and program counter
            cmd("aei; aeim; aeip");
            if (!currentlyDebugging || !currentlyEmulating) {
                setConfig("asm.flags", false);
                setConfig("io.cache", true);
                currentlyDebugging = true;
                currentlyEmulating = true;
                emit toggleDebugView();
            }
        } else {
            if (!currentlyDebugging) {
                setConfig("asm.flags", false);
                currentlyDebugging = true;
                emit toggleDebugView();
            }
            syncAndSeekProgramCounter();
        }

        emit registersChanged();
        emit stackChanged();
        emit codeRebased();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTaskDialog = new R2TaskDialog(debugTask);
    debugTaskDialog->setBreakOnClose(true);
    debugTaskDialog->setAttribute(Qt::WA_DeleteOnClose);
    debugTaskDialog->setDesc(tr("Starting native debug..."));
    debugTaskDialog->show();

    debugTask->startTask();
}

void IaitoCore::startEmulation()
{
    if (!currentlyDebugging) {
        offsetPriorDebugging = getOffset();
    }

    // Load the ESIL debug backend and init state, stack, progcounter
    if (!asyncCmd("dL esil; aei; aeim; aeip", debugTask)) {
        return;
    }

    emit debugTaskStateChanged();

    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        if (debugTaskDialog) {
            delete debugTaskDialog;
        }
        debugTask.clear();

        if (!currentlyDebugging || !currentlyEmulating) {
            // prevent register flags from appearing during debug/emul
            setConfig("asm.flags", false);
            // allows to view self-modifying code changes or other binary
            // changes
            setConfig("io.cache", true);
            currentlyDebugging = true;
            currentlyEmulating = true;
            emit toggleDebugView();
        }

        emit registersChanged();
        emit stackChanged();
        emit codeRebased();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTaskDialog = new R2TaskDialog(debugTask);
    debugTaskDialog->setBreakOnClose(true);
    debugTaskDialog->setAttribute(Qt::WA_DeleteOnClose);
    debugTaskDialog->setDesc(tr("Starting emulation..."));
    debugTaskDialog->show();

    debugTask->startTask();
}

void IaitoCore::attachRemote(const QString &uri)
{
    if (!currentlyDebugging) {
        offsetPriorDebugging = getOffset();
    }

    // connect to a debugger with the given plugin
    asyncCmd("e cfg.debug = true; oodf " + uri, debugTask);
    emit debugTaskStateChanged();

    connect(debugTask.data(), &R2Task::finished, this, [this, uri]() {
        if (debugTaskDialog) {
            delete debugTaskDialog;
        }
        debugTask.clear();
        // Check if we actually connected
        bool connected = false;
        QJsonArray openFilesArray = getOpenedFiles();
        for (QJsonValue value : openFilesArray) {
            QJsonObject openFile = value.toObject();
            QString fileUri = openFile["uri"].toString();
            if (!fileUri.compare(uri)) {
                connected = true;
            }
        }
        seekAndShow(getProgramCounterValue());
        if (!connected) {
            emit attachedRemote(false);
            emit debugTaskStateChanged();
            return;
        }

        emit registersChanged();
        if (!currentlyDebugging || !currentlyEmulating) {
            // prevent register flags from appearing during debug/emul
            setConfig("asm.flags", false);
            currentlyDebugging = true;
            emit toggleDebugView();
        }

        emit codeRebased();
        emit attachedRemote(true);
        emit debugTaskStateChanged();
    });

    debugTaskDialog = new R2TaskDialog(debugTask);
    debugTaskDialog->setBreakOnClose(true);
    debugTaskDialog->setAttribute(Qt::WA_DeleteOnClose);
    debugTaskDialog->setDesc(tr("Connecting to: ") + uri);
    debugTaskDialog->show();

    debugTask->startTask();
}

void IaitoCore::attachDebug(int pid)
{
    if (!currentlyDebugging) {
        offsetPriorDebugging = getOffset();
    }

    // attach to process with dbg plugin
    asyncCmd("e cfg.debug = true; oodf dbg://" + QString::number(pid), debugTask);
    emit debugTaskStateChanged();

    connect(debugTask.data(), &R2Task::finished, this, [this, pid]() {
        if (debugTaskDialog) {
            delete debugTaskDialog;
        }
        debugTask.clear();

        syncAndSeekProgramCounter();
        if (!currentlyDebugging || !currentlyEmulating) {
            // prevent register flags from appearing during debug/emul
            setConfig("asm.flags", false);
            currentlyDebugging = true;
            currentlyOpenFile = getFilePath();
            currentlyAttachedToPID = pid;
            emit toggleDebugView();
        }

        emit codeRebased();
        emit debugTaskStateChanged();
    });

    debugTaskDialog = new R2TaskDialog(debugTask);
    debugTaskDialog->setBreakOnClose(true);
    debugTaskDialog->setAttribute(Qt::WA_DeleteOnClose);
    debugTaskDialog->setDesc(tr("Attaching to process (") + QString::number(pid) + ")...");
    debugTaskDialog->show();

    debugTask->startTask();
}

void IaitoCore::setConsBreaked()
{
    if (core_ && core_->cons && core_->cons->context) {
        core_->cons->context->breaked = true;
    }
}

void IaitoCore::suspendDebug()
{
    if (!debugTask.isNull()) {
        debugTask->breakTask();
        // r2 debug/analysis phases may clear the breaked flag via
        // r_cons_break_push/pop cycles.  Keep re-setting it on a
        // timer so the interrupt is never lost — same pattern as
        // the analysis progress dialog (commit a0ce535).
        interruptTimer.setInterval(100);
        interruptTimer.setSingleShot(false);
        connect(
            &interruptTimer,
            &QTimer::timeout,
            this,
            &IaitoCore::setConsBreaked,
            Qt::UniqueConnection);
        interruptTimer.start();
    }
}

void IaitoCore::stopDebug()
{
    if (!currentlyDebugging) {
        return;
    }

    if (!debugTask.isNull()) {
        // Disconnect previous finished handlers from debug operations
        // (continue, step, etc.) since we are taking over cleanup.
        disconnect(debugTask.data(), &R2Task::finished, this, nullptr);

        // The R2TaskDialog (if any) will auto-close via its own finished
        // connection and WA_DeleteOnClose.  Clear our pointer so we don't
        // hold a dangling reference.
        debugTaskDialog = nullptr;

        // Interrupt the running task.  suspendDebug() sets the breaked flag
        // and starts a timer to keep re-setting it — r2 may clear it via
        // r_cons_break_push/pop cycles.  We must NOT block the main thread
        // with joinTask() because that prevents the timer from firing,
        // which can cause an indefinite hang.
        suspendDebug();

        connect(debugTask.data(), &R2Task::finished, this, [this]() {
            debugTask.clear();
            finishStopDebug();
        });
        return;
    }

    finishStopDebug();
}

void IaitoCore::finishStopDebug()
{
    // Stop the interrupt timer and clear stale breaked state so they
    // don't leak into cleanup commands
    interruptTimer.stop();
    r_cons_break_clear(core_->cons);

    currentlyDebugging = false;
    emit debugTaskStateChanged();

    if (currentlyEmulating) {
        cmdEsil("aeim-; aei-; wcr; .ar-");
        currentlyEmulating = false;
    } else if (currentlyAttachedToPID != -1) {
        // Use cmd because cmdRaw would not work with command concatenation
        cmd(QStringLiteral("dp- %1; o %2; .ar-")
                .arg(QString::number(currentlyAttachedToPID), currentlyOpenFile));
        currentlyAttachedToPID = -1;
    } else {
        QString ptraceFiles = "";
        // close ptrace file descriptors left open
        QJsonArray openFilesArray = cmdj("oj").array();
        for (QJsonValue value : openFilesArray) {
            QJsonObject openFile = value.toObject();
            QString URI = openFile["uri"].toString();
            if (URI.contains("ptrace")) {
                ptraceFiles += "o-" + QString::number(openFile["fd"].toInt()) + ";";
            }
        }
        // Use cmd because cmdRaw would not work with command concatenation
        cmd("doc" + ptraceFiles);
    }

    syncAndSeekProgramCounter();
    setConfig("asm.flags", true);
    setConfig("io.cache", false);
    emit toggleDebugView();
    emit codeRebased();
    offsetPriorDebugging = getOffset();
    emit debugTaskStateChanged();
}

void IaitoCore::syncAndSeekProgramCounter()
{
    seekAndShow(getProgramCounterValue());
    emit registersChanged();
}

void IaitoCore::continueDebug()
{
    if (!currentlyDebugging) {
        return;
    }

    if (currentlyEmulating) {
        if (!asyncCmdEsil("aec", debugTask)) {
            return;
        }
    } else {
        if (!asyncCmd("dc", debugTask)) {
            return;
        }
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::continueUntilDebug(QString offset)
{
    if (!currentlyDebugging) {
        return;
    }

    if (currentlyEmulating) {
        if (!asyncCmdEsil("aecu " + offset, debugTask)) {
            return;
        }
    } else {
        if (!asyncCmd("dcu " + offset, debugTask)) {
            return;
        }
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::continueUntilCall()
{
    if (!currentlyDebugging) {
        return;
    }

    if (currentlyEmulating) {
        if (!asyncCmdEsil("aecc", debugTask)) {
            return;
        }
    } else {
        if (!asyncCmd("dcc", debugTask)) {
            return;
        }
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::continueUntilSyscall()
{
    if (!currentlyDebugging) {
        return;
    }

    if (currentlyEmulating) {
        if (!asyncCmdEsil("aecs", debugTask)) {
            return;
        }
    } else {
        if (!asyncCmd("dcs", debugTask)) {
            return;
        }
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::continueUntilSignal(int signal)
{
    if (!currentlyDebugging) {
        return;
    }

    if (!asyncCmd("dck " + QString::number(signal), debugTask)) {
        return;
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::continueUntilProgram()
{
    if (!currentlyDebugging) {
        return;
    }

    if (!asyncCmd("dcp", debugTask)) {
        return;
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::continueUntilRet()
{
    if (!currentlyDebugging) {
        return;
    }

    if (!asyncCmd("dcr", debugTask)) {
        return;
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::stepDebug()
{
    if (!currentlyDebugging) {
        return;
    }

    if (currentlyEmulating) {
        if (!asyncCmdEsil("aes", debugTask)) {
            return;
        }
    } else {
        if (!asyncCmd("ds", debugTask)) {
            return;
        }
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::stepOverDebug()
{
    if (!currentlyDebugging) {
        return;
    }

    if (currentlyEmulating) {
        if (!asyncCmdEsil("aeso", debugTask)) {
            return;
        }
    } else {
        if (!asyncCmd("dso", debugTask)) {
            return;
        }
    }

    emit debugTaskStateChanged();
    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit stackChanged();
        emit refreshCodeViews();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

void IaitoCore::stepOutDebug()
{
    if (!currentlyDebugging) {
        return;
    }

    if (!asyncCmd("dsf", debugTask)) {
        return;
    }

    emit debugTaskStateChanged();

    connect(debugTask.data(), &R2Task::finished, this, [this]() {
        debugTask.clear();
        interruptTimer.stop();
        r_cons_break_clear(core_->cons);
        syncAndSeekProgramCounter();
        emit debugTaskStateChanged();
    });

    debugTask->startTask();
}

QStringList IaitoCore::getDebugPlugins()
{
    QStringList plugins;
    QJsonArray pluginArray = cmdj("dLj").array();

    for (const QJsonValue value : pluginArray) {
        QJsonObject pluginObject = value.toObject();

        QString plugin = pluginObject[RJsonKey::name].toString();

        plugins << plugin;
    }
    return plugins;
}

QString IaitoCore::getActiveDebugPlugin()
{
    return getConfig("dbg.backend");
}

void IaitoCore::setDebugPlugin(QString plugin)
{
    setConfig("dbg.backend", plugin);
}

void IaitoCore::toggleBreakpoint(RVA addr)
{
    cmdRaw(QStringLiteral("dbs %1").arg(addr));
    emit breakpointsChanged(addr);
}

void IaitoCore::addBreakpoint(const BreakpointDescription &config)
{
    CORE_LOCK();
    RBreakpointItem *breakpoint = nullptr;
    int watchpoint_prot = 0;
    if (config.hw) {
        watchpoint_prot = config.permission & ~(R_BP_PROT_EXEC);
    }

    auto address = config.addr;
    char *module = nullptr;
    QByteArray moduleNameData;
    if (config.type == BreakpointDescription::Named) {
        address = Core()->math(config.positionExpression);
    } else if (config.type == BreakpointDescription::Module) {
        address = 0;
        moduleNameData = config.positionExpression.toUtf8();
        module = moduleNameData.data();
    }
    breakpoint = r_debug_bp_add(
        core->dbg,
        address,
        (config.hw && watchpoint_prot == 0),
        watchpoint_prot,
        watchpoint_prot,
        module,
        config.moduleDelta);
    if (!breakpoint) {
        QMessageBox::critical(nullptr, tr("Breakpoint error"), tr("Failed to create breakpoint"));
        return;
    }
    if (config.type == BreakpointDescription::Named) {
        updateOwnedCharPtr(breakpoint->expr, config.positionExpression);
    }

    if (config.hw) {
        breakpoint->size = config.size;
    }
    if (config.type == BreakpointDescription::Named) {
        updateOwnedCharPtr(breakpoint->name, config.positionExpression);
    }

    int index = std::find(
                    core->dbg->bp->bps_idx,
                    core->dbg->bp->bps_idx + core->dbg->bp->bps_idx_count,
                    breakpoint)
                - core->dbg->bp->bps_idx;

    breakpoint->enabled = config.enabled;
    if (config.trace) {
        setBreakpointTrace(index, config.trace);
    }
    if (!config.condition.isEmpty()) {
        updateOwnedCharPtr(breakpoint->cond, config.condition);
    }
    if (!config.command.isEmpty()) {
        updateOwnedCharPtr(breakpoint->data, config.command);
    }
    emit breakpointsChanged(breakpoint->addr);
}

void IaitoCore::updateBreakpoint(int index, const BreakpointDescription &config)
{
    CORE_LOCK();
    if (auto bp = r_bp_get_index(core->dbg->bp, index)) {
        r_bp_del(core->dbg->bp, bp->addr);
    }
    // Delete by index currently buggy,
    // required for breakpoints with non address based position
    // r_bp_del_index(core->dbg->bp, index);
    addBreakpoint(config);
}

void IaitoCore::delBreakpoint(RVA addr)
{
    cmdRaw("db- " + RAddressString(addr));
    emit breakpointsChanged(addr);
}

void IaitoCore::delAllBreakpoints()
{
    cmdRaw("db-*");
    emit refreshCodeViews();
}

void IaitoCore::enableBreakpoint(RVA addr)
{
    cmdRaw("dbe " + RAddressString(addr));
    emit breakpointsChanged(addr);
}

void IaitoCore::disableBreakpoint(RVA addr)
{
    cmdRaw("dbd " + RAddressString(addr));
    emit breakpointsChanged(addr);
}

void IaitoCore::setBreakpointTrace(int index, bool enabled)
{
    if (enabled) {
        cmdRaw(QStringLiteral("dbite %1").arg(index));
    } else {
        cmdRaw(QStringLiteral("dbitd %1").arg(index));
    }
}

static BreakpointDescription breakpointDescriptionFromR2(int index, r_bp_item_t *bpi)
{
    BreakpointDescription bp;
    bp.addr = bpi->addr;
    bp.index = index;
    bp.size = bpi->size;
    if (bpi->expr) {
        bp.positionExpression = bpi->expr;
        bp.type = BreakpointDescription::Named;
    }
    bp.name = bpi->name;
    bp.permission = bpi->perm;
    bp.command = bpi->data;
    bp.condition = bpi->cond;
    bp.hw = bpi->hw;
    bp.trace = bpi->trace;
    bp.enabled = bpi->enabled;
    return bp;
}

int IaitoCore::breakpointIndexAt(RVA addr)
{
    CORE_LOCK();
    return r_bp_get_index_at(core->dbg->bp, addr);
}

BreakpointDescription IaitoCore::getBreakpointAt(RVA addr)
{
    CORE_LOCK();
    int index = breakpointIndexAt(addr);
    auto bp = r_bp_get_index(core->dbg->bp, index);
    if (bp) {
        return breakpointDescriptionFromR2(index, bp);
    }
    return BreakpointDescription();
}

QList<BreakpointDescription> IaitoCore::getBreakpoints()
{
    CORE_LOCK();
    QList<BreakpointDescription> ret;
    for (int i = 0; i < core->dbg->bp->bps_idx_count; i++) {
        RBreakpointItem *bpi = r_bp_get_index(core->dbg->bp, i);
        if (!bpi)
            continue;
        ret.push_back(breakpointDescriptionFromR2(i, bpi));
    }

    return ret;
}

QList<RVA> IaitoCore::getBreakpointsAddresses()
{
    QList<RVA> bpAddresses;
    for (const BreakpointDescription &bp : getBreakpoints()) {
        bpAddresses << bp.addr;
    }

    return bpAddresses;
}

QList<RVA> IaitoCore::getBreakpointsInFunction(RVA funcAddr)
{
    QList<RVA> allBreakpoints = getBreakpointsAddresses();
    QList<RVA> functionBreakpoints;

    // Use std manipulations to take only the breakpoints that belong to this
    // function
    std::copy_if(
        allBreakpoints.begin(),
        allBreakpoints.end(),
        std::back_inserter(functionBreakpoints),
        [this, funcAddr](RVA BPadd) { return getFunctionStart(BPadd) == funcAddr; });
    return functionBreakpoints;
}

bool IaitoCore::isBreakpoint(const QList<RVA> &breakpoints, RVA addr)
{
    return breakpoints.contains(addr);
}

QJsonDocument IaitoCore::getBacktrace()
{
    return cmdj("dbtj");
}

QList<ProcessDescription> IaitoCore::getAllProcesses()
{
    QList<ProcessDescription> ret;
    QJsonArray processArray = cmdj("dplj").array();

    for (const QJsonValue value : processArray) {
        QJsonObject procObject = value.toObject();

        ProcessDescription proc;

        proc.pid = procObject[RJsonKey::pid].toInt();
        proc.uid = procObject[RJsonKey::uid].toInt();
        proc.status = procObject[RJsonKey::status].toString();
        proc.path = procObject[RJsonKey::path].toString();

        ret << proc;
    }

    return ret;
}

QList<MemoryMapDescription> IaitoCore::getMemoryMap()
{
    QList<MemoryMapDescription> ret;
    QJsonArray memoryMapArray = cmdj("dmj").array();

    for (const QJsonValue value : memoryMapArray) {
        QJsonObject memMapObject = value.toObject();

        MemoryMapDescription memMap;

        memMap.name = memMapObject[RJsonKey::name].toString();
        memMap.fileName = memMapObject[RJsonKey::file].toString();
        memMap.addrStart = memMapObject[RJsonKey::addr].toVariant().toULongLong();
        memMap.addrEnd = memMapObject[RJsonKey::addr_end].toVariant().toULongLong();
        memMap.type = memMapObject[RJsonKey::type].toString();
        memMap.permission = memMapObject[RJsonKey::perm].toString();

        ret << memMap;
    }

    return ret;
}

QStringList IaitoCore::getStats()
{
    QStringList stats;
    cmdRaw("fs functions");

    // The cmd coomand is frequently used in this function because
    // cmdRaw would not work with grep
    stats << cmd("f~?").trimmed();

    QString imps = cmd("ii~?").trimmed();
    stats << imps;

    cmdRaw("fs symbols");
    stats << cmd("f~?").trimmed();
    cmdRaw("fs strings");
    stats << cmd("f~?").trimmed();
    cmdRaw("fs relocs");
    stats << cmd("f~?").trimmed();
    cmdRaw("fs sections");
    stats << cmd("f~?").trimmed();
    cmdRaw("fs *");
    stats << cmd("f~?").trimmed();

    return stats;
}

void IaitoCore::setGraphEmpty(bool empty)
{
    emptyGraph = empty;
}

bool IaitoCore::isGraphEmpty()
{
    return emptyGraph;
}

void IaitoCore::getOpcodes()
{
    this->opcodes = cmdList("aoml");
    this->regs = cmdList("drp~[1]");
}

void IaitoCore::setSettings()
{
    setConfig("scr.interactive", false);

    setConfig("hex.pairs", false);
    setConfig("asm.xrefs", false);

    setConfig("asm.tabs.once", false);
    setConfig("asm.flags.middle", 2);

    setConfig("anal.hasnext", false);
    setConfig("asm.lines.call", false);

    setConfig("cfg.fortunes.tts", false);
    setConfig("cfg.fortunes.type", "tips");

    // Colors
    setConfig("scr.color", COLOR_MODE_DISABLED);

    // Don't show hits
    setConfig("search.flags", false);
}

QList<RVA> IaitoCore::getSeekHistory()
{
    CORE_LOCK();
    QList<RVA> ret;

    QJsonArray jsonArray = cmdj("sj").array();
    for (const QJsonValue value : jsonArray)
        ret << value.toVariant().toULongLong();

    return ret;
}

QStringList IaitoCore::getAsmPluginNames()
{
    CORE_LOCK();
    RListIter *it;
    QStringList ret;

    RArchPlugin *ap;
#if R2_ABIVERSION >= 84
    IaitoRListForeach(core->anal->arch->libstore->plugins, it, RArchPlugin, ap)
#else
    IaitoRListForeach(core->anal->arch->plugins, it, RArchPlugin, ap)
#endif
    {
        ret << ap->meta.name;
    }

    return ret;
}

QStringList IaitoCore::getAnalPluginNames()
{
    CORE_LOCK();
    RListIter *it;
    QStringList ret;

    RAnalPlugin *ap;
#if R2_ABIVERSION >= 84
    IaitoRListForeach(core->anal->libstore->plugins, it, RAnalPlugin, ap)
#else
    IaitoRListForeach(core->anal->plugins, it, RAnalPlugin, ap)
#endif
    {
        ret << ap->meta.name;
    }

    return ret;
}

QStringList IaitoCore::getProjectNames()
{
    CORE_LOCK();
    QStringList ret;

    QJsonArray jsonArray = cmdj("Pj").array();
    for (const QJsonValue value : jsonArray) {
        const QString projectName = value.toString();
        if (isProjectNameValid(projectName)) {
            ret.append(projectName);
        }
    }

    return ret;
}

QList<RBinPluginDescription> IaitoCore::getRBinPluginDescriptions(const QString &type)
{
    QList<RBinPluginDescription> ret;

    QJsonObject jsonRoot = cmdj("iLj").object();
    for (const QString &key : jsonRoot.keys()) {
        if (!type.isNull() && key != type)
            continue;

        QJsonArray pluginArray = jsonRoot[key].toArray();

        for (const QJsonValue pluginValue : pluginArray) {
            QJsonObject pluginObject = pluginValue.toObject();

            RBinPluginDescription desc;

            desc.name = pluginObject[RJsonKey::name].toString();
            desc.description = pluginObject[RJsonKey::description].toString();
            desc.license = pluginObject[RJsonKey::license].toString();
            desc.type = key;

            ret.append(desc);
        }
    }

    return ret;
}

QList<RIOPluginDescription> IaitoCore::getRIOPluginDescriptions()
{
    QList<RIOPluginDescription> ret;
    QJsonArray plugins = (cmdj("oLj").isArray()) ? cmdj("oLj").array()
                                                 : cmdj("oLj").object()["io_plugins"].toArray();

    if (plugins.size() == 0) {
        R_LOG_ERROR("Cannot find io plugins from r2");
    }
    for (const QJsonValue pluginValue : plugins) {
        QJsonObject pluginObject = pluginValue.toObject();

        RIOPluginDescription plugin;

        plugin.name = pluginObject["name"].toString();

        plugin.description = pluginObject["description"].toString();
        plugin.license = pluginObject["license"].toString();
        plugin.permissions = pluginObject["permissions"].toString();
        for (const auto uri : pluginObject["uris"].toArray()) {
            plugin.uris << uri.toString();
        }

        ret << plugin;
    }

    return ret;
}

QList<RCorePluginDescription> IaitoCore::getRCorePluginDescriptions()
{
    QList<RCorePluginDescription> ret;

    QJsonArray plugins = cmdj("Lcj").array();
    for (const QJsonValue pluginValue : plugins) {
        QJsonObject pluginObject = pluginValue.toObject();

        RCorePluginDescription plugin;

        plugin.name = pluginObject["name"].toString();
        plugin.description = pluginObject["desc"].toString();
        plugin.author = pluginObject["author"].toString();
        plugin.license = pluginObject["license"].toString();

        ret << plugin;
    }

    return ret;
}

QList<RAsmPluginDescription> IaitoCore::getRAsmPluginDescriptions()
{
    CORE_LOCK();
    RListIter *it;
    QList<RAsmPluginDescription> ret;

    RArchPlugin *ap;
    if (core->anal->arch != nullptr) {
#if R2_ABIVERSION >= 84
        IaitoRListForeach(core->anal->arch->libstore->plugins, it, RArchPlugin, ap)
#else
        IaitoRListForeach(core->anal->arch->plugins, it, RArchPlugin, ap)
#endif
        {
            RAsmPluginDescription plugin;

            plugin.name = ap->meta.name;
            plugin.author = ap->meta.author;
            plugin.version = ap->meta.version;
            plugin.description = ap->meta.desc;
            plugin.license = ap->meta.license;
            plugin.architecture = ap->arch;
            plugin.cpus = ap->cpus;

            ret << plugin;
        }
    }

    return ret;
}

QList<RAsmPluginDescription> IaitoCore::getRAnalPluginDescriptions()
{
    CORE_LOCK();
    RListIter *it;
    QList<RAsmPluginDescription> ret;

    RAnalPlugin *ap;
#if R2_ABIVERSION >= 84
    IaitoRListForeach(core->anal->libstore->plugins, it, RAnalPlugin, ap)
#else
    IaitoRListForeach(core->anal->plugins, it, RAnalPlugin, ap)
#endif
    {
        RAsmPluginDescription plugin;
        plugin.name = ap->meta.name;
        plugin.author = ap->meta.author;
        plugin.version = ap->meta.version;
        plugin.description = ap->meta.desc;
        plugin.license = ap->meta.license;
        // plugin.architecture = ap->arch;
        // plugin.cpus = ap->cpus;

        ret << plugin;
    }

    return ret;
}

QList<RLangPluginDescription> IaitoCore::getRLangPluginDescriptions()
{
    CORE_LOCK();
    RListIter *it;
    QList<RLangPluginDescription> ret;

    RLangPlugin *lp;
#if R2_ABIVERSION >= 84
    IaitoRListForeach(core->lang->libstore->plugins, it, RLangPlugin, lp)
#else
    IaitoRListForeach(core->lang->langs, it, RLangPlugin, lp)
#endif
    {
        RLangPluginDescription plugin;
        plugin.name = lp->meta.name;
        plugin.description = lp->meta.desc;
        plugin.license = lp->meta.license;
        plugin.alias = lp->alias;
        plugin.ext = lp->ext;
        ret << plugin;
    }

    return ret;
}

QList<RFSPluginDescription> IaitoCore::getRFSPluginDescriptions()
{
    CORE_LOCK();
    RListIter *it;
    QList<RFSPluginDescription> ret;

    RFSPlugin *fp;
#if R2_ABIVERSION >= 84
    IaitoRListForeach(core->fs->libstore->plugins, it, RFSPlugin, fp)
#else
    IaitoRListForeach(core->fs->plugins, it, RFSPlugin, fp)
#endif
    {
        RFSPluginDescription plugin;
        plugin.name = fp->meta.name;
        plugin.description = fp->meta.desc;
        plugin.license = fp->meta.license;
        plugin.author = fp->meta.author;
        ret << plugin;
    }

    return ret;
}

QList<RDebugPluginDescription> IaitoCore::getRDebugPluginDescriptions()
{
    CORE_LOCK();
    QList<RDebugPluginDescription> ret;

    QJsonArray pluginArray = cmdj("dLj").array();
    for (const QJsonValue &value : pluginArray) {
        QJsonObject pluginObject = value.toObject();
        RDebugPluginDescription plugin;
        plugin.name = pluginObject["name"].toString();
        plugin.description = pluginObject["description"].toString();
        plugin.license = pluginObject["license"].toString();
        plugin.author = pluginObject["author"].toString();
        plugin.arch = pluginObject["arch"].toString();
        ret << plugin;
    }

    return ret;
}

QList<RMutaPluginDescription> IaitoCore::getRMutaPluginDescriptions()
{
    CORE_LOCK();
    RListIter *it;
    QList<RMutaPluginDescription> ret;

    RMutaPlugin *mp;
#if R2_ABIVERSION >= 84
    IaitoRListForeach(core->muta->libstore->plugins, it, RMutaPlugin, mp)
#else
    IaitoRListForeach(core->muta->plugins, it, RMutaPlugin, mp)
#endif
    {
        RMutaPluginDescription plugin;
        plugin.name = mp->meta.name;
        plugin.description = mp->meta.desc;
        plugin.license = mp->meta.license;
        plugin.author = mp->meta.author;
        switch (mp->type) {
        case R_MUTA_TYPE_HASH:
            plugin.type = "hash";
            break;
        case R_MUTA_TYPE_BASE:
            plugin.type = "base";
            break;
        case R_MUTA_TYPE_CRYPTO:
            plugin.type = "crypto";
            break;
        case R_MUTA_TYPE_SIGN:
            plugin.type = "sign";
            break;
        case R_MUTA_TYPE_CHARSET:
            plugin.type = "charset";
            break;
        default:
            plugin.type = "other";
            break;
        }
        ret << plugin;
    }

    return ret;
}

QList<ExceptionRegion> IaitoCore::getExceptionRegions(RVA function)
{
    if (exceptionJsonSupport < 0) {
        // Older iw implementations print flag commands even for iwj. Probe help
        // once, without calling unsupported commands or depending on a new ABI.
        const QString help = cmd("i?");
        const QRegularExpression jsonHelp(QStringLiteral("\\biw\\[[^\\]\\n]*j"));
        exceptionJsonSupport = help.contains(jsonHelp) ? 1 : 0;
    }
    if (!exceptionJsonSupport || !r_bin_cur(core()->bin)) {
        return {};
    }
    const auto regions = ExceptionRegion::parse(cmdj("iwj").array());
    if (function == RVA_INVALID || regions.isEmpty()) {
        return regions;
    }
    const auto blocks = cmdj("afbj @ " + RAddressString(function)).array();
    return ExceptionRegion::forBlocks(regions, blocks);
}

QList<FunctionDescription> IaitoCore::getAllFunctions()
{
    CORE_LOCK();

    QList<FunctionDescription> funcList;
    funcList.reserve(r_list_length(core->anal->fcns));

    RListIter *iter;
    RAnalFunction *fcn;
    IaitoRListForeach(core->anal->fcns, iter, RAnalFunction, fcn)
    {
        FunctionDescription function;
        function.offset = fcn->addr;
        function.linearSize = r_anal_function_linear_size(fcn);
        function.realSize = r_anal_function_realsize(fcn);
        function.nargs = r_anal_var_count(core->anal, fcn, 'b', 1)
                         + r_anal_var_count(core->anal, fcn, 'r', 1)
                         + r_anal_var_count(core->anal, fcn, 's', 1);
        function.nlocals = r_anal_var_count(core->anal, fcn, 'b', 0)
                           + r_anal_var_count(core->anal, fcn, 'r', 0)
                           + r_anal_var_count(core->anal, fcn, 's', 0);
#if R2_ABIVERSION >= 168
        function.nbbs = RVecAnalBlockPtr_length(&fcn->bbs);
#else
        function.nbbs = r_list_length(fcn->bbs);
#endif
        function.calltype = fcn->callconv ? QString::fromUtf8(fcn->callconv) : QString();
        function.name = fcn->name ? QString::fromUtf8(fcn->name) : QString();
        function.edges = r_anal_function_count_edges(fcn, nullptr);
        function.stackframe = fcn->maxstack;
#if R2_ABIVERSION >= 184
        r_anal_function_purity(fcn);
        r_anal_function_islineal(fcn);
        r_anal_function_count_refs(fcn, R_ANAL_REF_TYPE_CALL);
        function.attributes = fromOwnedCharPtr(r_anal_function_attrs_tostring(fcn->attrs, false));
#endif
        RAnalBlock *entryBB = r_anal_get_block_at(core->anal, fcn->addr);
        if (entryBB && (entryBB->color.r || entryBB->color.g || entryBB->color.b)) {
            char *cstr = r_cons_rgb_tostring(entryBB->color.r, entryBB->color.g, entryBB->color.b);
            if (cstr) {
                function.color = QString::fromUtf8(cstr);
                free(cstr);
            }
        }
#if R2_ABIVERSION >= 87
        if (fcn->pin) {
            QString pinStr = QString::fromUtf8(fcn->pin);
            if (pinStr.size() >= 2 && pinStr.startsWith(QLatin1Char('"'))
                && pinStr.endsWith(QLatin1Char('"'))) {
                pinStr = pinStr.mid(1, pinStr.size() - 2);
            }
            function.pin = pinStr;
        }
#endif
        funcList.append(function);
    }

    return funcList;
}

QList<SwitchTableDescription> IaitoCore::getAllSwitchTables()
{
    CORE_LOCK();
    QList<SwitchTableDescription> tables;
    QSet<RVA> seen;
    RListIter *functionIter;
    RAnalFunction *function;
    IaitoRListForeach(core->anal->fcns, functionIter, RAnalFunction, function)
    {
#if R2_ABIVERSION >= 168
        RAnalBlock **blockPtr;
        R_VEC_FOREACH(&function->bbs, blockPtr)
        {
            RAnalBlock *block = *blockPtr;
#else
        RListIter *blockIter;
        RAnalBlock *block;
        IaitoRListForeach(function->bbs, blockIter, RAnalBlock, block)
        {
#endif
            const RAnalSwitchOp *op = block->switch_op;
            // Shared basic blocks can belong to more than one function.
            if (!op || seen.contains(op->addr)) {
                continue;
            }
            seen.insert(op->addr);
            SwitchTableDescription table;
            table.address = op->addr;
            table.tableAddress = op->daddr;
            table.functionName = QString::fromUtf8(function->name ? function->name : "");
            RListIter *caseIter;
            RAnalCaseOp *entry;
            IaitoRListForeach(op->cases, caseIter, RAnalCaseOp, entry)
            {
                table.cases.append({entry->value, entry->jump});
            }
            tables.append(std::move(table));
        }
    }
    return tables;
}

QList<ImportDescription> IaitoCore::getAllImports()
{
    CORE_LOCK();
    QList<ImportDescription> ret;

#if 0
    QJsonArray importsArray = cmdj("iij").array();

    for (const QJsonValue value : importsArray) {
        QJsonObject importObject = value.toObject();

        ImportDescription import;

        import.plt = importObject[RJsonKey::plt].toVariant().toULongLong();
        import.ordinal = importObject[RJsonKey::ordinal].toInt();
        import.bind = importObject[RJsonKey::bind].toString();
        import.type = importObject[RJsonKey::type].toString();
        import.libname = importObject[RJsonKey::libname].toString();
        import.name = importObject[RJsonKey::name].toString();

        ret << import;
    }
#else
    RVecRBinImport *imports = core && core->bin ? r_bin_get_imports_vec(core->bin) : nullptr;
    if (imports) {
        RBinImport *bi;
        R_VEC_FOREACH(imports, bi)
        {
            QString type = QString(bi->bind) + " " + QString(bi->type);
            ImportDescription imp;
            const char *name = r_bin_name_tostring(bi->name);
            char *fname = r_str_newf("sym.imp.%s", name);
            RFlagItem *fi = r_flag_get(core->flags, fname);
            if (!fi) {
                free(fname);
                fname = r_str_newf("reloc.%s", name);
                fi = r_flag_get(core->flags, fname);
            }
            free(fname);
            ut64 addr = fi ? fi->addr : 0;
            imp.plt = addr;
            imp.name = QString(name);
            imp.bind = QString(bi->bind);
            imp.type = QString(bi->type);
            ret << imp;
        }
    }
#endif

    return ret;
}

QList<ExportDescription> IaitoCore::getAllExports()
{
    CORE_LOCK();
    QList<ExportDescription> ret;

    QJsonArray exportsArray = cmdj("iEj").array();

    for (const QJsonValue value : exportsArray) {
        QJsonObject exportObject = value.toObject();

        ExportDescription exp;

        exp.vaddr = exportObject[RJsonKey::vaddr].toVariant().toULongLong();
        exp.paddr = exportObject[RJsonKey::paddr].toVariant().toULongLong();
        exp.size = exportObject[RJsonKey::size].toVariant().toULongLong();
        exp.type = exportObject[RJsonKey::type].toString();
        exp.name = exportObject[RJsonKey::name].toString();
        exp.flag_name = exportObject[RJsonKey::flagname].toString();

        ret << exp;
    }

    return ret;
}

QList<SymbolDescription> IaitoCore::getAllSymbols()
{
    CORE_LOCK();
    QList<SymbolDescription> ret;

    if (core && core->bin && core->bin->cur && core->bin->cur->BO) {
        RVecRBinSymbol *symbols = r_bin_get_symbols_vec(core->bin);
        if (symbols) {
            const char *language = r_config_get(core->config, "bin.lang");
            const bool keepLibrary = r_config_get_b(core->config, "bin.demangle.pfxlib");
            RBinSymbol *bs;
            R_VEC_FOREACH(symbols, bs)
            {
                SymbolDescription symbol;
                symbol.vaddr = bs->vaddr;
                const char *rawName = r_bin_name_tostring2(bs->name, 'o');
                symbol.name = QString::fromUtf8(rawName);
                symbol.demangledName = QString::fromUtf8(r_bin_name_tostring2(bs->name, 'd'));
                if (symbol.demangledName == symbol.name) {
                    char *demangled
                        = r_bin_demangle(core->bin->cur, language, rawName, bs->vaddr, keepLibrary);
                    symbol.demangledName = QString::fromUtf8(demangled);
                    free(demangled);
                }
                symbol.bind = QString(bs->bind);
                symbol.type = QString(bs->type);
                ret << symbol;
            }
        }

        /* list entrypoints as symbols too */
        int n = 0;
        RBinAddr *entry;
        RListIter *it;
        IaitoRListForeach(core->bin->cur->BO->entries, it, RBinAddr, entry)
        {
            SymbolDescription symbol;
            symbol.vaddr = entry->vaddr;
            symbol.name = QStringLiteral("entry") + QString::number(n++);
            symbol.bind.clear();
            symbol.type = "entry";
            ret << symbol;
        }
    }

    return ret;
}

QList<HeaderDescription> IaitoCore::getAllHeaders()
{
    CORE_LOCK();
    QList<HeaderDescription> ret;

    QJsonArray headersArray = cmdj("ihj").array();

    for (const QJsonValue value : headersArray) {
        QJsonObject headerObject = value.toObject();

        HeaderDescription header;

        header.vaddr = headerObject[RJsonKey::vaddr].toVariant().toULongLong();
        header.paddr = headerObject[RJsonKey::paddr].toVariant().toULongLong();
        header.value = headerObject[RJsonKey::comment].toString();
        header.name = headerObject[RJsonKey::name].toString();

        ret << header;
    }

    return ret;
}

QList<ZignatureDescription> IaitoCore::getAllZignatures()
{
    CORE_LOCK();
    QList<ZignatureDescription> zignatures;

    QJsonArray zignaturesArray = cmdj("zj").array();

    for (const QJsonValue value : zignaturesArray) {
        QJsonObject zignatureObject = value.toObject();

        ZignatureDescription zignature;

        zignature.name = zignatureObject[RJsonKey::name].toString();
        zignature.space = zignatureObject.value(QStringLiteral("zignspace")).toString();
        zignature.bytes = zignatureObject[RJsonKey::bytes].toString();
        bool validOffset = false;
        zignature.offset = getOffsetOrAddr(zignatureObject, &validOffset);
        if (!validOffset) {
            zignature.offset = RVA_INVALID;
        }

        for (const QJsonValue ref : zignatureObject[RJsonKey::refs].toArray()) {
            zignature.refs << ref.toString();
        }

        QJsonObject graphObject = zignatureObject[RJsonKey::graph].toObject();
        zignature.cc = graphObject[RJsonKey::cc].toVariant().toULongLong();
        zignature.nbbs = graphObject[RJsonKey::nbbs].toVariant().toULongLong();
        zignature.edges = graphObject[RJsonKey::edges].toVariant().toULongLong();
        zignature.ebbs = graphObject[RJsonKey::ebbs].toVariant().toULongLong();

        zignatures << zignature;
    }

    return zignatures;
}

static bool writeDatabase(
    const QString &path, const QString &fileName, const std::function<bool(const QString &)> &save)
{
    QTemporaryDir staging;
    if (!staging.isValid()) {
        return false;
    }
    const QString stagedPath = staging.filePath(fileName);
    if (!save(stagedPath)) {
        return false;
    }
    QFile source(stagedPath);
    QSaveFile target(path);
    if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly)) {
        return false;
    }
    while (!source.atEnd()) {
        const QByteArray chunk = source.read(64 * 1024);
        if (chunk.isEmpty() || target.write(chunk) != chunk.size()) {
            return false;
        }
    }
    return target.commit();
}

bool IaitoCore::loadZignatureDatabase(const QString &path)
{
    if (!path.endsWith(QStringLiteral(".sdb")) && !path.endsWith(QStringLiteral(".sdb.txt"))
        && !path.endsWith(QStringLiteral(".json"))) {
        return false;
    }
    CORE_LOCK();
    return r_sign_load(core->anal, path.toUtf8().constData(), false);
}

bool IaitoCore::saveZignatureDatabase(const QString &path)
{
    CORE_LOCK();
    return writeDatabase(path, QStringLiteral("signatures.sdb"), [&](const QString &stagedPath) {
        return r_sign_save(core->anal, stagedPath.toUtf8().constData());
    });
}

QString IaitoCore::inspectFlirtSignature(const QString &path, bool apply)
{
    QString result;
    {
        CORE_LOCK();
        const QByteArray file = path.toUtf8();
        std::unique_ptr<char, decltype(&r_mem_free)>
            dump(r_sign_flirt_dump(core->anal, file.constData()), r_mem_free);
        if (dump) {
            result = QString::fromUtf8(dump.get());
        }
        if (apply && !result.isEmpty()) {
            r_sign_flirt_scan(core->anal, file.constData());
        }
    }
    if (apply && !result.isEmpty()) {
        triggerRefreshAll();
    }
    return result;
}

bool IaitoCore::loadTypeDatabase(const QString &path)
{
    CORE_LOCK();
    const QByteArray file = path.toUtf8();
    const bool text = path.endsWith(QStringLiteral(".sdb.txt"), Qt::CaseInsensitive);
    std::unique_ptr<Sdb, decltype(&sdb_free)>
        db(text ? sdb_new0() : sdb_new(nullptr, file.constData(), 0), sdb_free);
    if (text && (!db || !sdb_text_load(db.get(), file.constData()))) {
        return false;
    }
    return db && !sdb_isempty(db.get()) && sdb_merge(core->anal->sdb_types, db.get());
}

bool IaitoCore::saveTypeDatabase(const QString &path)
{
    CORE_LOCK();
    return writeDatabase(path, QStringLiteral("types.sdb"), [&](const QString &stagedPath) {
        std::unique_ptr<Sdb, decltype(&sdb_free)>
            db(sdb_new(nullptr, stagedPath.toUtf8().constData(), 0), sdb_free);
        return db && sdb_merge(db.get(), core->anal->sdb_types) && sdb_sync(db.get());
    });
}

static bool warpPathSupported(const QString &path)
{
    static const QRegularExpression unsupported(QStringLiteral(R"([^\p{L}\p{N}_./:\\-])"));
    return !path.contains(unsupported);
}

QString IaitoCore::loadWarpDatabase(const QString &path)
{
    QTemporaryDir staging;
    const QString stagedPath = QDir::fromNativeSeparators(staging.filePath("signatures.warp"));
    if (!staging.isValid() || !warpPathSupported(stagedPath) || !QFile::copy(path, stagedPath)) {
        return tr("Could not prepare the WARP file for loading.");
    }
    return cmdRaw(QStringLiteral("zw load ") + stagedPath);
}

bool IaitoCore::saveWarpDatabase(const QString &path)
{
    return writeDatabase(path, QStringLiteral("signatures.warp"), [this](const QString &staged) {
        const QString stagedPath = QDir::fromNativeSeparators(staged);
        if (!warpPathSupported(stagedPath)) {
            return false;
        }
        cmdRaw(QStringLiteral("zw save ") + stagedPath);
        return QFileInfo(stagedPath).size() > 0;
    });
}

QList<CommentDescription> IaitoCore::getAllComments(const QString &filterType)
{
    CORE_LOCK();
    QList<CommentDescription> ret;

    QJsonArray commentsArray = cmdj("CCj").array();
    for (const QJsonValue value : commentsArray) {
        QJsonObject commentObject = value.toObject();

        QString type = commentObject[RJsonKey::type].toString();
        if (type != filterType)
            continue;

        CommentDescription comment;
        comment.offset = getOffsetOrAddr(commentObject);
        comment.name = commentObject[RJsonKey::name].toString();

        ret << comment;
    }
    return ret;
}

QList<RelocDescription> IaitoCore::getAllRelocs()
{
    CORE_LOCK();
    QList<RelocDescription> ret;

    if (core && core->bin && core->bin->cur && core->bin->cur->BO) {
        RBinReloc *br;
        auto relocs = core->bin->cur->BO->relocs;
        if (!relocs) {
            return ret;
        }
#if R2_ABIVERSION >= 136
        R_VEC_FOREACH(relocs, br)
#else
        RRBNode *iter;
        r_crbtree_foreach(relocs, iter, RBinReloc, br)
#endif
        {
            RelocDescription reloc;

            reloc.vaddr = br->vaddr;
            reloc.paddr = br->paddr;
            reloc.type = (br->additive ? "ADD_" : "SET_") + QString::number(br->type);

            if (br->import)
                reloc.name = r_bin_name_tostring(br->import->name);
            else
                reloc.name = QStringLiteral("reloc_%1").arg(QString::number(br->vaddr, 16));

            ret << reloc;
        }
    }

    return ret;
}

QList<StringDescription> IaitoCore::getAllStrings()
{
    return parseStringsJson(cmdjTask("izzj"));
}

QList<StringDescription> IaitoCore::parseStringsJson(const QJsonDocument &doc)
{
    QList<StringDescription> ret;

    QJsonArray stringsArray = doc.array();
    for (const QJsonValue value : stringsArray) {
        QJsonObject stringObject = value.toObject();

        StringDescription string;

        string.string = stringObject[RJsonKey::string].toString();
        string.vaddr = stringObject[RJsonKey::vaddr].toVariant().toULongLong();
        string.type = stringObject[RJsonKey::type].toString();
        string.size = stringObject[RJsonKey::size].toVariant().toUInt();
        string.length = stringObject[RJsonKey::length].toVariant().toUInt();
        string.section = stringObject[RJsonKey::section].toString();

        ret << string;
    }

    return ret;
}

QList<FlagspaceDescription> IaitoCore::getAllFlagspaces()
{
    CORE_LOCK();
    QList<FlagspaceDescription> ret;

    QJsonArray flagspacesArray = cmdj("fsj").array();
    for (const QJsonValue value : flagspacesArray) {
        QJsonObject flagspaceObject = value.toObject();

        FlagspaceDescription flagspace;

        flagspace.name = flagspaceObject[RJsonKey::name].toString();

        ret << flagspace;
    }
    return ret;
}

QList<FlagDescription> IaitoCore::getAllFlags(QString flagspace)
{
    CORE_LOCK();
    QList<FlagDescription> ret;

    if (!flagspace.isEmpty())
        cmdRaw("fs " + flagspace);
    else
        cmdRaw("fs *");

    QJsonArray flagsArray = cmdj("fj").array();
    for (const QJsonValue value : flagsArray) {
        QJsonObject flagObject = value.toObject();

        FlagDescription flag;

        flag.offset = getOffsetOrAddr(flagObject);
        flag.size = flagObject[RJsonKey::size].toVariant().toULongLong();
        flag.name = flagObject[RJsonKey::name].toString();
        flag.realname = flagObject[RJsonKey::realname].toString();

        ret << flag;
    }
    return ret;
}

QList<GlobalVariableDescription> IaitoCore::getAllGlobalVariables()
{
    CORE_LOCK();
    QList<GlobalVariableDescription> variables;
    const QJsonArray globals = cmdj("avgj").array();
    for (const auto &value : globals) {
        const QJsonObject object = value.toObject();
        GlobalVariableDescription variable;
        variable.name = object[RJsonKey::name].toString();
        const auto flag = r_flag_get(core->flags, variable.name.toUtf8().constData());
        if (!flag) {
            continue;
        }
        // Qt JSON numbers cannot preserve every address above INT64_MAX.
        variable.address = flag->addr;
        variable.type = object[RJsonKey::type].toString();
        variable.size = object[RJsonKey::size].toVariant().toULongLong();
        variables.append(variable);
    }
    return variables;
}

bool IaitoCore::setGlobalVariable(
    RVA address,
    const QString &name,
    const QString &type,
    const QString &previousName,
    QString *errorMessage)
{
    CORE_LOCK();
    const auto fail = [errorMessage](const QString &message) {
        if (errorMessage) {
            *errorMessage = message;
        }
        return false;
    };
    const QByteArray nameBytes = name.toUtf8();
    if (address == RVA_INVALID || name.contains(QChar::Null)
        || !r_name_check(nameBytes.constData())) {
        return fail(
            tr("Enter a valid address and name (letters, digits, underscores, dots or colons)."));
    }

    RFlagItem *previous = nullptr;
    if (!previousName.isEmpty()) {
        previous = r_flag_get(core->flags, previousName.toUtf8().constData());
        if (!previous || previous->addr != address || !previous->space
            || QString::fromUtf8(previous->space->name) != QStringLiteral("globals")) {
            return fail(tr("The global variable no longer exists. Refresh the list and try again."));
        }
    } else {
        for (const auto &variable : getAllGlobalVariables()) {
            if (variable.address == address) {
                return fail(tr("A global variable is already registered at this address."));
            }
        }
    }
    if (const auto flag = r_flag_get(core->flags, nameBytes.constData())) {
        if (flag != previous) {
            return fail(tr("This name is already used by another flag or variable."));
        }
    }

    if (type.isEmpty() || type.contains(QLatin1Char('\n')) || type.contains(QLatin1Char('\r'))
        || type.contains(QChar::Null)) {
        return fail(tr("Choose a type for the global variable."));
    }

    const QString currentName = previous ? previousName : name;
    cmdRawAt(QStringLiteral("'avg %1 %2").arg(type, currentName), address);
    const auto typedFlag = r_flag_get(core->flags, currentName.toUtf8().constData());
    const auto meta = typedFlag ? r_flag_get_meta(core->flags, typedFlag->id) : nullptr;
    if (!typedFlag || typedFlag->addr != address || !meta || QString::fromUtf8(meta->type) != type) {
        return fail(
            tr("Could not apply the selected type. Check that it exists and has a valid size."));
    }
    if (previous && name != previousName) {
        cmdRaw("fs+globals");
        cmdRaw(QStringLiteral("fr %1 %2").arg(previousName, name));
        cmdRaw("fs-");
    }

    const auto flag = r_flag_get(core->flags, nameBytes.constData());
    if (!flag || flag->addr != address) {
        return fail(tr("Could not update the global variable."));
    }
    emit flagsChanged();
    emit refreshCodeViews();
    return true;
}

bool IaitoCore::deleteGlobalVariable(RVA address, const QString &name)
{
    CORE_LOCK();
    const QByteArray nameBytes = name.toUtf8();
    const auto flag = r_flag_get(core->flags, nameBytes.constData());
    if (!flag || flag->addr != address || !flag->space
        || QString::fromUtf8(flag->space->name) != QStringLiteral("globals")) {
        return false;
    }
    // avg- removes shared metadata as well as a flag, so ambiguous addresses are unsafe.
    for (const auto &variable : getAllGlobalVariables()) {
        if (variable.address == address && variable.name != name) {
            return false;
        }
    }
    cmdRawAt("avg-", address);
    if (r_flag_get(core->flags, nameBytes.constData())) {
        return false;
    }
    emit flagsChanged();
    emit refreshCodeViews();
    return true;
}

QList<SectionDescription> IaitoCore::getAllSections()
{
    CORE_LOCK();
    QList<SectionDescription> sections;

    QJsonDocument sectionsDoc = cmdj("iSj entropy");
    QJsonObject sectionsObj = sectionsDoc.object();
    QJsonArray sectionsArray = sectionsObj[RJsonKey::sections].toArray();

    for (const QJsonValue value : sectionsArray) {
        QJsonObject sectionObject = value.toObject();

        QString name = sectionObject[RJsonKey::name].toString();
        if (name.isEmpty())
            continue;

        SectionDescription section;
        section.name = name;
        section.vaddr = sectionObject[RJsonKey::vaddr].toVariant().toULongLong();
        section.vsize = sectionObject[RJsonKey::vsize].toVariant().toULongLong();
        section.paddr = sectionObject[RJsonKey::paddr].toVariant().toULongLong();
        section.size = sectionObject[RJsonKey::size].toVariant().toULongLong();
        section.perm = sectionObject[RJsonKey::perm].toString();
        section.entropy = sectionObject[RJsonKey::entropy].toString();

        sections << section;
    }
    return sections;
}

QStringList IaitoCore::getSectionList()
{
    CORE_LOCK();
    QStringList ret;

    QJsonArray sectionsArray = cmdj("iSj").array();
    for (const QJsonValue value : sectionsArray) {
        ret << value.toObject()[RJsonKey::name].toString();
    }
    return ret;
}

QList<SegmentDescription> IaitoCore::getAllSegments()
{
    CORE_LOCK();
    QList<SegmentDescription> ret;

    QJsonArray segments = cmdj("iSSj").array();

    for (const QJsonValue value : segments) {
        QJsonObject segmentObject = value.toObject();

        QString name = segmentObject[RJsonKey::name].toString();
        if (name.isEmpty())
            continue;

        SegmentDescription segment;
        segment.name = name;
        segment.vaddr = segmentObject[RJsonKey::vaddr].toVariant().toULongLong();
        segment.paddr = segmentObject[RJsonKey::paddr].toVariant().toULongLong();
        segment.size = segmentObject[RJsonKey::size].toVariant().toULongLong();
        segment.vsize = segmentObject[RJsonKey::vsize].toVariant().toULongLong();
        segment.perm = segmentObject[RJsonKey::perm].toString();

        ret << segment;
    }
    return ret;
}

QList<EntrypointDescription> IaitoCore::getAllEntrypoint()
{
    CORE_LOCK();
    QList<EntrypointDescription> ret;
    // track seen entrypoint addresses to avoid duplicates
    QSet<RVA> seen;

    QJsonArray entrypointsArray = cmdj("iej").array();
    // JSON entrypoints: constructors, destructors, etc.
    for (const QJsonValue value : entrypointsArray) {
        QJsonObject entrypointObject = value.toObject();
        EntrypointDescription entrypoint;
        entrypoint.vaddr = entrypointObject[RJsonKey::vaddr].toVariant().toULongLong();
        entrypoint.paddr = entrypointObject[RJsonKey::paddr].toVariant().toULongLong();
        entrypoint.baddr = entrypointObject[RJsonKey::baddr].toVariant().toULongLong();
        entrypoint.laddr = entrypointObject[RJsonKey::laddr].toVariant().toULongLong();
        entrypoint.haddr = entrypointObject[RJsonKey::haddr].toVariant().toULongLong();
        entrypoint.type = entrypointObject[RJsonKey::type].toString();
        if (!seen.contains(entrypoint.vaddr)) {
            seen.insert(entrypoint.vaddr);
            ret << entrypoint;
        }
    }
    // Add binary entrypoints (program entrypoints) from RBinAddr list
    if (core && core->bin && core->bin->cur && core->bin->cur->BO) {
        RListIter *it;
        RBinAddr *entry;
        int idx = 0;
        IaitoRListForeach(core->bin->cur->BO->entries, it, RBinAddr, entry)
        {
            RVA addr = entry->vaddr;
            if (!seen.contains(addr)) {
                EntrypointDescription ep;
                ep.vaddr = addr;
                ep.paddr = 0;
                ep.baddr = ep.laddr = ep.haddr = 0;
                // Label program entrypoints uniformly
                ep.type = QStringLiteral("entry%1").arg(idx++);
                seen.insert(addr);
                ret << ep;
            }
        }
    }
    // Add symbol entrypoints from "ies" command (e.g., main, other named entrypoints)
    {
        QStringList lines = cmd("ies").split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            // Expect lines like: "0xADDR name"
            QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (parts.size() < 2) {
                continue;
            }
            bool ok = false;
            RVA addr = parts.at(0).toULongLong(&ok, 16);
            if (!ok || seen.contains(addr)) {
                continue;
            }
            QString name = parts.mid(1).join(QLatin1String(" "));
            EntrypointDescription ep;
            ep.vaddr = addr;
            ep.paddr = 0;
            ep.baddr = ep.laddr = ep.haddr = 0;
            ep.type = name;
            seen.insert(addr);
            ret << ep;
        }
    }
    return ret;
}

QList<BinClassDescription> IaitoCore::getAllClassesFromBin()
{
    CORE_LOCK();
    QList<BinClassDescription> ret;

    QJsonArray classesArray = cmdj("icj").array();
    for (const QJsonValue value : classesArray) {
        QJsonObject classObject = value.toObject();

        BinClassDescription cls;

        cls.name = classObject[RJsonKey::classname].toString();
        cls.addr = classObject[RJsonKey::addr].toVariant().toULongLong();
        cls.index = classObject[RJsonKey::index].toVariant().toULongLong();

        for (const QJsonValue value2 : classObject[RJsonKey::methods].toArray()) {
            QJsonObject methObject = value2.toObject();

            BinClassMethodDescription meth;

            meth.name = methObject[RJsonKey::name].toString();
            meth.mangledName = methObject[QStringLiteral("rawname")].toString();
            if (meth.name.isEmpty()) {
                meth.name = meth.mangledName;
            }
            meth.addr = methObject[RJsonKey::addr].toVariant().toULongLong();

            cls.methods << meth;
        }

        for (const QJsonValue value2 : classObject[RJsonKey::fields].toArray()) {
            QJsonObject fieldObject = value2.toObject();

            BinClassFieldDescription field;

            field.name = fieldObject[RJsonKey::name].toString();
            field.addr = fieldObject[RJsonKey::addr].toVariant().toULongLong();

            cls.fields << field;
        }

        ret << cls;
    }
    return ret;
}

QList<BinClassDescription> IaitoCore::getAllClassesFromFlags()
{
    static const QRegularExpression classFlagRegExp("^class\\.(.*)$");
    static const QRegularExpression methodFlagRegExp("^method\\.([^\\.]*)\\.(.*)$");

    CORE_LOCK();
    QList<BinClassDescription> ret;
    // Indices into ret rather than pointers — appends to ret may reallocate
    // its backing storage and would invalidate any cached BinClassDescription*.
    QMap<QString, int> classesCache;

    const QJsonArray flagsArray = cmdj("fj@F:classes").array();
    for (const QJsonValue value : flagsArray) {
        const QJsonObject flagObject = value.toObject();
        const QString flagName = flagObject[RJsonKey::name].toString();

        QRegularExpressionMatch match = classFlagRegExp.match(flagName);
        if (match.hasMatch()) {
            const QString className = match.captured(1);
            auto it = classesCache.find(className);
            if (it == classesCache.end()) {
                ret << BinClassDescription{};
                it = classesCache.insert(className, ret.size() - 1);
            }
            BinClassDescription &desc = ret[it.value()];
            desc.name = className;
            desc.addr = getOffsetOrAddr(flagObject);
            desc.index = RVA_INVALID;
            continue;
        }

        match = methodFlagRegExp.match(flagName);
        if (match.hasMatch()) {
            const QString className = match.captured(1);
            auto it = classesCache.find(className);
            if (it == classesCache.end()) {
                // add a stub class, will be filled in if a class flag comes after
                BinClassDescription cls;
                cls.name = tr("Unknown (%1)").arg(className);
                cls.addr = RVA_INVALID;
                cls.index = 0;
                ret << cls;
                it = classesCache.insert(className, ret.size() - 1);
            }
            BinClassMethodDescription meth;
            meth.name = match.captured(2);
            meth.addr = getOffsetOrAddr(flagObject);
            ret[it.value()].methods << meth;
        }
    }
    return ret;
}

QList<QString> IaitoCore::getAllAnalClasses(bool sorted)
{
    CORE_LOCK();
    QList<QString> ret;

    SdbListPtr l = makeSdbListPtr(r_anal_class_get_all(core->anal, sorted));
    if (!l) {
        return ret;
    }
    ret.reserve(static_cast<int>(l->length));

    SdbListIter *it;
    void *entry;
    ls_foreach(l, it, entry)
    {
        auto kv = reinterpret_cast<SdbKv *>(entry);
        ret.append(QString::fromUtf8(reinterpret_cast<const char *>(kv->base.key)));
    }

    return ret;
}

QList<AnalMethodDescription> IaitoCore::getAnalClassMethods(const QString &cls)
{
    CORE_LOCK();
    QList<AnalMethodDescription> ret;

#if R2_ABIVERSION >= 40
    RVecAnalMethod *meths = r_anal_class_method_get_all(core->anal, cls.toUtf8().constData());
    if (!meths) {
        return ret;
    }

    const ut64 count = RVecAnalMethod_length(meths);
    ret.reserve(static_cast<int>(count));
    for (ut64 i = 0; i < count; i++) {
        const RAnalMethod *method = RVecAnalMethod_at(meths, i);
        if (!method) {
            continue;
        }

        AnalMethodDescription desc;
        desc.name = QString::fromUtf8(method->name);
        desc.addr = method->addr;
        desc.vtableOffset = method->vtable_offset;
        ret.append(desc);
    }
    RVecAnalMethod_free(meths);
#else
    RVector *meths = r_anal_class_method_get_all(core->anal, cls.toUtf8().constData());
    if (!meths) {
        return ret;
    }

    ret.reserve(static_cast<int>(meths->len));
    RAnalMethod *meth;
    IaitoRVectorForeach(meths, meth, RAnalMethod)
    {
        AnalMethodDescription desc;
        desc.name = QString::fromUtf8(meth->name);
        desc.addr = meth->addr;
        desc.vtableOffset = meth->vtable_offset;
        ret.append(desc);
    }
    r_vector_free(meths);
#endif

    return ret;
}

QList<AnalBaseClassDescription> IaitoCore::getAnalClassBaseClasses(const QString &cls)
{
    CORE_LOCK();
    QList<AnalBaseClassDescription> ret;

#if R2_ABIVERSION >= 40
    RVecAnalBaseClass *bases = r_anal_class_base_get_all(core->anal, cls.toUtf8().constData());
    if (!bases) {
        return ret;
    }

    const ut64 count = RVecAnalBaseClass_length(bases);
    ret.reserve(static_cast<int>(count));
    for (ut64 i = 0; i < count; i++) {
        const RAnalBaseClass *base = RVecAnalBaseClass_at(bases, i);
        if (!base) {
            continue;
        }

        AnalBaseClassDescription desc;
        desc.id = QString::fromUtf8(base->id);
        desc.offset = base->offset;
        desc.className = QString::fromUtf8(base->class_name);
        ret.append(desc);
    }
    RVecAnalBaseClass_free(bases);
#else
    RVector *bases = r_anal_class_base_get_all(core->anal, cls.toUtf8().constData());
    if (!bases) {
        return ret;
    }

    ret.reserve(static_cast<int>(bases->len));
    RAnalBaseClass *base;
    IaitoRVectorForeach(bases, base, RAnalBaseClass)
    {
        AnalBaseClassDescription desc;
        desc.id = QString::fromUtf8(base->id);
        desc.offset = base->offset;
        desc.className = QString::fromUtf8(base->class_name);
        ret.append(desc);
    }
    r_vector_free(bases);
#endif

    return ret;
}

QList<AnalVTableDescription> IaitoCore::getAnalClassVTables(const QString &cls)
{
    CORE_LOCK();
    QList<AnalVTableDescription> acVtables;

#if R2_ABIVERSION >= 40
    RVecAnalVTable *vtables = r_anal_class_vtable_get_all(core->anal, cls.toUtf8().constData());
    if (!vtables) {
        return acVtables;
    }

    const ut64 count = RVecAnalVTable_length(vtables);
    acVtables.reserve(static_cast<int>(count));
    for (ut64 i = 0; i < count; i++) {
        const RAnalVTable *vtable = RVecAnalVTable_at(vtables, i);
        if (!vtable) {
            continue;
        }

        AnalVTableDescription desc;
        desc.id = QString::fromUtf8(vtable->id);
        desc.offset = vtable->offset;
        desc.addr = vtable->addr;
        acVtables.append(desc);
    }
    RVecAnalVTable_free(vtables);
#else
    RVector *vtables = r_anal_class_vtable_get_all(core->anal, cls.toUtf8().constData());
    if (!vtables) {
        return acVtables;
    }

    acVtables.reserve(static_cast<int>(vtables->len));
    RAnalVTable *vtable;
    IaitoRVectorForeach(vtables, vtable, RAnalVTable)
    {
        AnalVTableDescription desc;
        desc.id = QString::fromUtf8(vtable->id);
        desc.offset = vtable->offset;
        desc.addr = vtable->addr;
        acVtables.append(desc);
    }
    r_vector_free(vtables);
#endif

    return acVtables;
}

void IaitoCore::createNewClass(const QString &cls)
{
    CORE_LOCK();
    r_anal_class_create(core->anal, cls.toUtf8().constData());
}

void IaitoCore::renameClass(const QString &oldName, const QString &newName)
{
    CORE_LOCK();
    r_anal_class_rename(core->anal, oldName.toUtf8().constData(), newName.toUtf8().constData());
}

void IaitoCore::deleteClass(const QString &cls)
{
    CORE_LOCK();
    r_anal_class_delete(core->anal, cls.toUtf8().constData());
}

bool IaitoCore::getAnalMethod(const QString &cls, const QString &meth, AnalMethodDescription *desc)
{
    CORE_LOCK();
    RAnalMethod analMeth;
    if (r_anal_class_method_get(
            core->anal, cls.toUtf8().constData(), meth.toUtf8().constData(), &analMeth)
        != R_ANAL_CLASS_ERR_SUCCESS) {
        return false;
    }
    desc->name = QString::fromUtf8(analMeth.name);
    desc->addr = analMeth.addr;
    desc->vtableOffset = analMeth.vtable_offset;
    r_anal_class_method_fini(&analMeth);
    return true;
}

void IaitoCore::setAnalMethod(const QString &className, const AnalMethodDescription &meth)
{
    CORE_LOCK();
    RAnalMethod analMeth;
    analMeth.name = strdup(meth.name.toUtf8().constData());
    analMeth.addr = meth.addr;
    analMeth.vtable_offset = meth.vtableOffset;
    r_anal_class_method_set(core->anal, className.toUtf8().constData(), &analMeth);
    r_anal_class_method_fini(&analMeth);
}

void IaitoCore::renameAnalMethod(
    const QString &className, const QString &oldMethodName, const QString &newMethodName)
{
    CORE_LOCK();
    r_anal_class_method_rename(
        core->anal,
        className.toUtf8().constData(),
        oldMethodName.toUtf8().constData(),
        newMethodName.toUtf8().constData());
}

QList<ResourcesDescription> IaitoCore::getAllResources()
{
    CORE_LOCK();
    QList<ResourcesDescription> resources;

#if IAITO_HAS_R_BIN_RESOURCES
    RBinFile *binFile = core && core->bin ? r_bin_cur(core->bin) : nullptr;
    RVecRBinResource *binResources = binFile ? r_bin_file_get_resources(binFile) : nullptr;
    if (binResources) {
        RBinResource *resource;
        R_VEC_FOREACH(binResources, resource)
        {
            ResourcesDescription res;
            res.name = QString::fromUtf8(resource->name ? resource->name : "");
            res.type = QString::fromUtf8(resource->type ? resource->type : "");
            res.language = QString::fromUtf8(resource->language ? resource->language : "");
            res.timestamp = QString::fromUtf8(resource->timestamp ? resource->timestamp : "");
            res.origin = QString::fromUtf8(resource->origin ? resource->origin : "");
            res.vaddr = resource->vaddr;
            res.paddr = resource->paddr;
            res.size = resource->size;
            res.id = resource->id;
            res.index = resource->index;
            res.typeId = resource->type_id;
            res.languageId = resource->language_id;
            res.codepage = resource->codepage;
            res.named = resource->named;
            res.hasExtendedMetadata = true;
            resources.append(res);
        }
    }
#else
    const QJsonArray resourcesArray = cmdj(QStringLiteral("iRj")).array();
    for (const QJsonValue &value : resourcesArray) {
        const QJsonObject resourceObject = value.toObject();
        ResourcesDescription res;
        res.name = resourceObject[RJsonKey::name].toString();
        res.vaddr = resourceObject[RJsonKey::vaddr].toVariant().toULongLong();
        res.index = resourceObject[RJsonKey::index].toVariant().toUInt();
        res.type = resourceObject[RJsonKey::type].toString();
        res.size = resourceObject[RJsonKey::size].toVariant().toULongLong();
        res.language = resourceObject[RJsonKey::lang].toString();
        res.timestamp = resourceObject[QStringLiteral("timestamp")].toString();
        resources.append(res);
    }
#endif

    return resources;
}

bool IaitoCore::dumpResource(
    const ResourcesDescription &resource, const QString &fileName, QString *errorMessage)
{
#if IAITO_HAS_R_BIN_RESOURCES
    CORE_LOCK();
    RBinFile *binFile = core && core->bin ? r_bin_cur(core->bin) : nullptr;
    RVecRBinResource *binResources = binFile ? r_bin_file_get_resources(binFile) : nullptr;
    if (!binResources) {
        if (errorMessage) {
            *errorMessage = tr("No binary resources are available.");
        }
        return false;
    }

    RBinResource *binResource = nullptr;
    RBinResource *candidate;
    R_VEC_FOREACH(binResources, candidate)
    {
        if (candidate->index == resource.index && candidate->paddr == resource.paddr
            && candidate->size == resource.size) {
            binResource = candidate;
            break;
        }
    }
    if (!binResource) {
        if (errorMessage) {
            *errorMessage = tr("The selected resource is no longer available.");
        }
        return false;
    }

#if R2_ABIVERSION >= 125
    RBuffer *buffer = r_bin_file_get_resource_data(binFile, binResource, false);
#else
    RBuffer *buffer = r_bin_file_get_resource_data(binFile, binResource);
#endif
    if (!buffer) {
        if (errorMessage) {
            *errorMessage = tr("Unable to read the selected resource.");
        }
        return false;
    }

    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorMessage) {
            *errorMessage = file.errorString();
        }
        r_unref(buffer);
        return false;
    }

    constexpr int ChunkSize = 64 * 1024;
    QByteArray chunk(ChunkSize, '\0');
    const ut64 bufferSize = r_buf_size(buffer);
    ut64 offset = 0;
    while (offset < bufferSize) {
        const int requested = static_cast<int>(qMin<ut64>(ChunkSize, bufferSize - offset));
        const st64 readSize
            = r_buf_read_at(buffer, offset, reinterpret_cast<ut8 *>(chunk.data()), requested);
        if (readSize <= 0) {
            file.cancelWriting();
            if (errorMessage) {
                *errorMessage = tr("Unable to read the selected resource.");
            }
            r_unref(buffer);
            return false;
        }

        qint64 written = 0;
        while (written < readSize) {
            const qint64 writeSize = file.write(chunk.constData() + written, readSize - written);
            if (writeSize <= 0) {
                file.cancelWriting();
                if (errorMessage) {
                    *errorMessage = file.errorString();
                }
                r_unref(buffer);
                return false;
            }
            written += writeSize;
        }
        offset += static_cast<ut64>(readSize);
    }

    const bool committed = file.commit();
    if (!committed && errorMessage) {
        *errorMessage = file.errorString();
    }
    r_unref(buffer);
    return committed;
#else
    CORE_LOCK();
    if (resource.vaddr == RVA_INVALID) {
        if (errorMessage) {
            *errorMessage = tr("The selected resource is not readable.");
        }
        return false;
    }

    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorMessage) {
            *errorMessage = file.errorString();
        }
        return false;
    }

    constexpr int ChunkSize = 64 * 1024;
    QByteArray chunk(ChunkSize, '\0');
    ut64 offset = 0;
    while (offset < resource.size) {
        const int requested = static_cast<int>(qMin<ut64>(ChunkSize, resource.size - offset));
        if (!r_io_read_at(
                core->io,
                resource.vaddr + offset,
                reinterpret_cast<ut8 *>(chunk.data()),
                requested)) {
            file.cancelWriting();
            if (errorMessage) {
                *errorMessage = tr("Unable to read the selected resource.");
            }
            return false;
        }
        qint64 written = 0;
        while (written < requested) {
            const qint64 writeSize = file.write(chunk.constData() + written, requested - written);
            if (writeSize <= 0) {
                file.cancelWriting();
                if (errorMessage) {
                    *errorMessage = file.errorString();
                }
                return false;
            }
            written += writeSize;
        }
        offset += static_cast<ut64>(requested);
    }

    const bool committed = file.commit();
    if (!committed && errorMessage) {
        *errorMessage = file.errorString();
    }
    return committed;
#endif
}

QList<VTableDescription> IaitoCore::getAllVTables()
{
    CORE_LOCK();
    QList<VTableDescription> vtables;

    QJsonArray vTablesArray = cmdj("avj").array();
    for (const QJsonValue vTableValue : vTablesArray) {
        QJsonObject vTableObject = vTableValue.toObject();

        VTableDescription res;

        res.addr = getOffsetOrAddr(vTableObject);
        QJsonArray methodArray = vTableObject[RJsonKey::methods].toArray();

        for (const QJsonValue methodValue : methodArray) {
            QJsonObject methodObject = methodValue.toObject();

            BinClassMethodDescription method;

            method.addr = getOffsetOrAddr(methodObject);
            method.name = methodObject[RJsonKey::name].toString();

            res.methods << method;
        }

        vtables << res;
    }
    return vtables;
}

QList<TypeDescription> IaitoCore::getAllTypes()
{
    QList<TypeDescription> types;

    types.append(getAllPrimitiveTypes());
    types.append(getAllUnions());
    types.append(getAllStructs());
    types.append(getAllEnums());
    types.append(getAllTypedefs());
    types.append(getAllFunctionTypes());

    return types;
}

QList<TypeDescription> IaitoCore::getAllPrimitiveTypes()
{
    CORE_LOCK();
    QList<TypeDescription> primitiveTypes;

    QJsonArray typesArray = cmdj("tj").array();
    for (const QJsonValue value : typesArray) {
        QJsonObject typeObject = value.toObject();

        TypeDescription exp;

        exp.type = typeObject[RJsonKey::type].toString();
        exp.size = typeObject[RJsonKey::size].toVariant().toULongLong();
        exp.format = typeObject[RJsonKey::format].toString();
        exp.category = tr("Primitive");
        primitiveTypes << exp;
    }

    return primitiveTypes;
}

QList<TypeDescription> IaitoCore::getAllUnions()
{
    CORE_LOCK();
    QList<TypeDescription> unions;

    QJsonArray typesArray = cmdj("tuj").array();
    for (const QJsonValue value : typesArray) {
        QJsonObject typeObject = value.toObject();

        TypeDescription exp;

        exp.type = typeObject[RJsonKey::name].toString();
        exp.format = typeObject[RJsonKey::format].toString();
        exp.category = "Union";
        QJsonArray fields = typeObject["fields"].toArray();
        ut64 maxSize = 0;
        for (const QJsonValue &fv : fields) {
            QJsonObject f = fv.toObject();
            ut64 sz = f[RJsonKey::size].toVariant().toULongLong();
            if (sz > maxSize) {
                maxSize = sz;
            }
        }
        exp.size = maxSize;
        unions << exp;
    }

    return unions;
}

QList<TypeDescription> IaitoCore::getAllStructs()
{
    CORE_LOCK();
    QList<TypeDescription> structs;

    QJsonArray typesArray = cmdj("tsj").array();
    for (const QJsonValue value : typesArray) {
        QJsonObject typeObject = value.toObject();

        TypeDescription exp;

        exp.type = typeObject[RJsonKey::name].toString();
        exp.format = typeObject[RJsonKey::format].toString();
        exp.category = "Struct";
        QJsonArray fields = typeObject["fields"].toArray();
        ut64 totalSize = 0;
        for (const QJsonValue &fv : fields) {
            QJsonObject f = fv.toObject();
            ut64 off = f["offset"].toVariant().toULongLong();
            ut64 sz = f[RJsonKey::size].toVariant().toULongLong();
            if (off + sz > totalSize) {
                totalSize = off + sz;
            }
        }
        exp.size = totalSize;
        structs << exp;
    }

    return structs;
}

QList<TypeDescription> IaitoCore::getAllEnums()
{
    CORE_LOCK();
    QList<TypeDescription> enums;

    int intSize = r_config_get_i(core->config, "asm.bits") / 8;
    QJsonObject typesObject = cmdj("tej").object();
    for (QString key : typesObject.keys()) {
        TypeDescription exp;
        exp.type = key;
        exp.size = intSize;
        exp.category = "Enum";
        enums << exp;
    }

    return enums;
}

QList<TypeDescription> IaitoCore::getAllTypedefs()
{
    CORE_LOCK();
    QList<TypeDescription> typeDefs;

    QJsonObject typesObject = cmdj("ttj").object();
    for (QString key : typesObject.keys()) {
        TypeDescription exp;
        exp.type = key;
        QString sizeStr = cmdRaw(QStringLiteral("'tss %1").arg(key)).trimmed();
        exp.size = sizeStr.toULongLong();
        exp.category = "Typedef";
        typeDefs << exp;
    }

    return typeDefs;
}

QList<TypeDescription> IaitoCore::getAllFunctionTypes()
{
    CORE_LOCK();
    QList<TypeDescription> funcTypes;

    int ptrSize = r_config_get_i(core->config, "asm.bits") / 8;
    QJsonObject typesObject = cmdj("tfj").object();
    QJsonArray typesArray = typesObject["types"].toArray();
    for (const QJsonValue value : typesArray) {
        QJsonObject typeObject = value.toObject();

        TypeDescription exp;

        exp.type = typeObject[RJsonKey::name].toString();
        exp.size = ptrSize;
        exp.category = "Function";
        funcTypes << exp;
    }

    return funcTypes;
}

QString IaitoCore::addTypes(const char *str)
{
    CORE_LOCK();
    char *error_msg = nullptr;
    char *parsed = r_anal_cparse(core->anal, str, &error_msg);
    QString error;

    if (!parsed) {
        if (error_msg) {
            error = error_msg;
            r_mem_free(error_msg);
        }
        return error;
    }

    r_anal_save_parsed_type(core->anal, parsed);
    r_mem_free(parsed);

    if (error_msg) {
        error = error_msg;
        r_mem_free(error_msg);
    }

    return error;
}

QString IaitoCore::getTypeAsC(QString name, QString category)
{
    CORE_LOCK();
    QString output = "Failed to fetch the output.";
    if (name.isEmpty() || category.isEmpty()) {
        return output;
    }
    QString typeName = sanitizeStringForCommand(name);
    if (category == "Struct") {
        output = cmdRaw(QStringLiteral("tsc %1").arg(typeName));
    } else if (category == "Union") {
        output = cmdRaw(QStringLiteral("tuc %1").arg(typeName));
    } else if (category == "Enum") {
        output = cmdRaw(QStringLiteral("tec %1").arg(typeName));
    } else if (category == "Typedef") {
        output = cmdRaw(QStringLiteral("ttc %1").arg(typeName));
    } else if (category == "Function") {
        output = cmdRaw(QStringLiteral("tfc %1").arg(typeName));
    }
    return output;
}

bool IaitoCore::isAddressMapped(RVA addr)
{
    // If value returned by "om. @ addr" is empty means that address is not
    // mapped
    return !Core()->cmdRawAt(QStringLiteral("om."), addr).isEmpty();
}

QList<SearchDescription> IaitoCore::getAllSearch(QString search_for, QString space)
{
    CORE_LOCK();
    QList<SearchDescription> searchRef;

    QJsonArray searchArray = cmdj(space + QStringLiteral(" ") + search_for).array();

    if (space == "/gj") {
        for (const QJsonValue value : searchArray) {
            QJsonObject searchObject = value.toObject();

            SearchDescription exp;

            exp.code.clear();
            for (const QJsonValue value2 : searchObject[RJsonKey::opcodes].toArray()) {
                QJsonObject gadget = value2.toObject();
                exp.code += gadget[RJsonKey::opcode].toString() + ";  ";
            }

            const QJsonObject obj = searchObject[RJsonKey::opcodes].toArray().first().toObject();
            exp.offset = getOffsetOrAddr(obj);
            exp.size = searchObject[RJsonKey::size].toVariant().toULongLong();

            searchRef << exp;
        }
    } else {
        for (const QJsonValue value : searchArray) {
            QJsonObject searchObject = value.toObject();

            SearchDescription exp;

            exp.offset = getOffsetOrAddr(searchObject);
            exp.size = searchObject[RJsonKey::len].toVariant().toULongLong();
            exp.code = searchObject[RJsonKey::code].toString();
            exp.data = searchObject[RJsonKey::data].toString();

            searchRef << exp;
        }
    }
    return searchRef;
}

BlockStatistics IaitoCore::getBlockStatistics(unsigned int blocksCount)
{
    BlockStatistics blockStats;
    if (blocksCount == 0) {
        blockStats.from = blockStats.to = blockStats.blocksize = 0;
        return blockStats;
    }

    QJsonObject statsObj;

    // User TempConfig here to set the search boundaries to all sections. This
    // makes sure that the Visual Navbar will show all the relevant addresses.
    {
        TempConfig tempConfig;
        tempConfig.set("search.in", "bin.sections");
        statsObj = cmdj("p-j " + QString::number(blocksCount)).object();
    }

    blockStats.from = statsObj[RJsonKey::from].toVariant().toULongLong();
    blockStats.to = statsObj[RJsonKey::to].toVariant().toULongLong();
    blockStats.blocksize = statsObj[RJsonKey::blocksize].toVariant().toULongLong();

    QJsonArray blocksArray = statsObj[RJsonKey::blocks].toArray();

    for (const QJsonValue value : blocksArray) {
        QJsonObject blockObj = value.toObject();

        BlockDescription block;

        block.addr = getOffsetOrAddr(blockObj);
        block.size = blockObj[RJsonKey::size].toVariant().toULongLong();
        block.flags = blockObj[RJsonKey::flags].toInt(0);
        block.functions = blockObj[RJsonKey::functions].toInt(0);
        block.inFunctions = blockObj[RJsonKey::in_functions].toInt(0);
        block.comments = blockObj[RJsonKey::comments].toInt(0);
        block.symbols = blockObj[RJsonKey::symbols].toInt(0);
        block.strings = blockObj[RJsonKey::strings].toInt(0);
        block.blocks = blockObj[RJsonKey::blocks].toInt(0);
        block.color = blockObj[RJsonKey::color].toString();

        block.rwx = 0;
        QString rwxStr = blockObj[RJsonKey::rwx].toString();
        if (rwxStr.isEmpty()) {
            rwxStr = blockObj[RJsonKey::perm].toString();
        }
        if (rwxStr.length() == 3) {
            if (rwxStr[0] == 'r') {
                block.rwx |= (1 << 0);
            }
            if (rwxStr[1] == 'w') {
                block.rwx |= (1 << 1);
            }
            if (rwxStr[2] == 'x') {
                block.rwx |= (1 << 2);
            }
        }

        blockStats.blocks << block;
    }

    return blockStats;
}

QList<XrefDescription> IaitoCore::getXRefsForVariable(
    QString variableName, bool findWrites, RVA offset)
{
    QList<XrefDescription> xrefList = QList<XrefDescription>();
    QJsonArray xrefsArray;
    if (findWrites) {
        xrefsArray = cmdjAt("afvWj", offset).array();
    } else {
        xrefsArray = cmdjAt("afvRj", offset).array();
    }
    for (const QJsonValue value : xrefsArray) {
        QJsonObject xrefObject = value.toObject();
        QString name = xrefObject[RJsonKey::name].toString();
        if (name == variableName) {
            QJsonArray addressArray = xrefObject[RJsonKey::addrs].toArray();
            for (const QJsonValue address : addressArray) {
                XrefDescription xref;
                RVA addr = address.toVariant().toULongLong();
                xref.from = addr;
                xref.to = addr;
                if (findWrites) {
                    xref.from_str = RAddressString(addr);
                } else {
                    xref.to_str = RAddressString(addr);
                }
                xrefList << xref;
            }
        }
    }
    return xrefList;
}

QList<XrefDescription> IaitoCore::getXRefs(
    RVA addr, bool to, bool whole_function, const QString &filterType)
{
    QList<XrefDescription> xrefList = QList<XrefDescription>();

    QJsonArray xrefsArray;

    if (to) {
        xrefsArray = cmdj("axtj@" + QString::number(addr)).array();
    } else {
        xrefsArray = cmdj("axfj@" + QString::number(addr)).array();
    }

    for (const QJsonValue value : xrefsArray) {
        QJsonObject xrefObject = value.toObject();

        XrefDescription xref;

        xref.type = xrefObject[RJsonKey::type].toString();

        if (!filterType.isNull() && filterType != xref.type)
            continue;

        xref.from = xrefObject[RJsonKey::from].toVariant().toULongLong();
        if (!to) {
            xref.from_str = RAddressString(xref.from);
        } else {
            QString fcn = xrefObject[RJsonKey::fcn_name].toString();
            if (!fcn.isEmpty()) {
                RVA fcnAddr = xrefObject[RJsonKey::fcn_addr].toVariant().toULongLong();
                xref.from_str = fcn + " + 0x" + QString::number(xref.from - fcnAddr, 16);
            } else {
                xref.from_str = RAddressString(xref.from);
            }
        }

        if (!whole_function && !to && xref.from != addr) {
            continue;
        }

        if (to && !xrefObject.contains(RJsonKey::to)) {
            xref.to = addr;
        } else {
            xref.to = xrefObject[RJsonKey::to].toVariant().toULongLong();
        }
        xref.to_str = Core()->cmdRaw(QStringLiteral("fd %1").arg(xref.to)).trimmed();

        xrefList << xref;
    }

    return xrefList;
}

void IaitoCore::addFlag(RVA offset, QString name, RVA size, QString color, QString comment)
{
    CORE_LOCK();
    name = sanitizeStringForCommand(name);
    auto fi = r_flag_set(this->core()->flags, name.toStdString().c_str(), offset, 0);
    if (fi) {
        // r_flag_set takes a 32-bit size, while flag ranges can span 64-bit sizes.
        fi->size = size;
        if (!color.isEmpty()) {
            r_flag_item_set_color(this->core()->flags, fi, color.toStdString().c_str());
        }
        if (!comment.isEmpty()) {
            r_flag_item_set_comment(this->core()->flags, fi, comment.toStdString().c_str());
        }
    }
    emit flagsChanged();
}

QString IaitoCore::flagNameAt(RVA offset, const QStringList &names)
{
    if (offset == RVA_INVALID) {
        return {};
    }
    CORE_LOCK();
    for (const auto &name : names) {
        if (name.isEmpty()) {
            continue;
        }
        for (const auto &prefix :
             {QString(),
              QStringLiteral("sym."),
              QStringLiteral("sym.imp."),
              QStringLiteral("reloc.")}) {
            QByteArray candidate = (prefix + name).toUtf8();
            auto flag = r_flag_get(core->flags, candidate.constData());
            if (flag && flag->addr == offset) {
                return QString::fromUtf8(flag->name);
            }
            r_name_filter(candidate.data(), 0);
            flag = r_flag_get(core->flags, candidate.constData());
            if (flag && flag->addr == offset) {
                return QString::fromUtf8(flag->name);
            }
        }
    }
    // Range iteration scans every flag, even for one address. Column sizing
    // calls this for many rows when the imports and symbols panels refresh.
    RFlagItem *flag;
#ifdef r_flag_item_vec_foreach
    const auto *flags = r_flag_get_vec(core->flags, offset);
    RFlagItem **it;
    r_flag_item_vec_foreach(flags, it, flag)
#else
    const auto *flags = r_flag_get_list(core->flags, offset);
    RListIter *it;
    IaitoRListForeach(flags, it, RFlagItem, flag)
#endif
    {
        if (flag->realname && names.contains(QString::fromUtf8(flag->realname))) {
            return QString::fromUtf8(flag->name);
        }
    }
    return {};
}

QString IaitoCore::flagColor(const QString &name)
{
    if (name.isEmpty()) {
        return {};
    }
    CORE_LOCK();
    auto flag = r_flag_get(core->flags, name.toUtf8().constData());
    auto meta = flag ? r_flag_get_meta(core->flags, flag->id) : nullptr;
    return meta && meta->color ? QString::fromUtf8(meta->color) : QString();
}

void IaitoCore::setFlagColor(const QString &name, const QString &color)
{
    CORE_LOCK();
    auto flag = r_flag_get(core->flags, name.toUtf8().constData());
    if (!flag) {
        return;
    }
    r_flag_item_set_color(core->flags, flag, color.toUtf8().constData());
    emit flagsChanged();
    emit refreshCodeViews();
}
/**
 * @brief Gets all the flags present at a specific address
 * @param addr The address to be checked
 * @return String containing all the flags which are comma-separated
 */
QString IaitoCore::listFlagsAsStringAt(RVA addr)
{
    CORE_LOCK();
    char *flagList = r_flag_get_liststr(core->flags, addr);
    QString result = fromOwnedCharPtr(flagList);
    return result;
}

QString IaitoCore::nearestFlag(RVA offset, RVA *flagOffsetOut)
{
    auto r = cmdj(QStringLiteral("fdj @") + QString::number(offset)).object();
    QString name = r.value("name").toString();
    if (flagOffsetOut) {
        int queryOffset = r.value("offset").toInt(0);
        *flagOffsetOut = offset + static_cast<RVA>(-queryOffset);
    }
    return name;
}

void IaitoCore::handleREvent(int type, void *data)
{
    switch (type) {
    case R_EVENT_CLASS_ADDED: {
        auto ev = reinterpret_cast<REventClass *>(data);
        emit classNew(QString::fromUtf8(ev->name));
        break;
    }
    case R_EVENT_CLASS_DELETED: {
        auto ev = reinterpret_cast<REventClass *>(data);
        emit classDeleted(QString::fromUtf8(ev->name));
        break;
    }
    case R_EVENT_CLASS_RENAME: {
        auto ev = reinterpret_cast<REventClassRename *>(data);
        emit classRenamed(QString::fromUtf8(ev->name_old), QString::fromUtf8(ev->name_new));
        break;
    }
    case R_EVENT_CLASS_ATTR_SET: {
        auto ev = reinterpret_cast<REventClassAttrSet *>(data);
        emit classAttrsChanged(QString::fromUtf8(ev->attr.class_name));
        break;
    }
    case R_EVENT_CLASS_ATTR_DEL: {
        auto ev = reinterpret_cast<REventClassAttr *>(data);
        emit classAttrsChanged(QString::fromUtf8(ev->class_name));
        break;
    }
    case R_EVENT_CLASS_ATTR_RENAME: {
        auto ev = reinterpret_cast<REventClassAttrRename *>(data);
        emit classAttrsChanged(QString::fromUtf8(ev->attr.class_name));
        break;
    }
    case R_EVENT_DEBUG_PROCESS_FINISHED: {
        auto ev = reinterpret_cast<REventDebugProcessFinished *>(data);
        emit debugProcessFinished(ev->pid);
        break;
    }
    default:
        break;
    }
}

void IaitoCore::triggerFlagsChanged()
{
    emit flagsChanged();
}

void IaitoCore::triggerVarsChanged()
{
    emit varsChanged();
}

void IaitoCore::triggerFunctionRenamed(const RVA offset, const QString &newName)
{
    emit functionRenamed(offset, newName);
}

void IaitoCore::loadPDB(const QString &file)
{
    cmdRaw0(QStringLiteral("idp ") + sanitizeStringForCommand(file));
}

static QString projectPath(const QString &root, const QString &name)
{
    QString path = QDir::fromNativeSeparators(root);
    if (path.startsWith("~/")) {
        path.replace(0, 1, QDir::homePath());
    }
    return QDir(path).filePath(name);
}

static QString memoryPinsProjectPath(const QString &root, const QString &name)
{
    QString path = projectPath(root, name);
    if (QFileInfo(path).isFile()) {
        path += QStringLiteral(".d");
    }
    return QDir(path).filePath(QStringLiteral("iaito-memory-pins.json"));
}

bool IaitoCore::openProject(const QString &name)
{
    if (!isProjectNameValid(name)) {
        QMessageBox::critical(nullptr, tr("Error"), tr("Invalid project name."));
        return false;
    }

    // Loading can close the active session before r2 notices a missing project.
    const QString root = getConfig("dir.projects");
    const QString path = projectPath(root, name);
    const auto readable = [](const QString &file) {
        const QFileInfo info(file);
        return info.isFile() && info.isReadable();
    };
    const bool available = readable(path) || readable(QDir(path).filePath("prj.bin"))
                           || readable(QDir(path).filePath("rc.r2"));
    const bool wasDirty = isProjectDirty();
    const bool ok = available && cmdRaw0(QStringLiteral("'P ") + name);
    if (ok) {
        const QString pinsPath = memoryPinsProjectPath(root, name);
        notes = QString::fromUtf8(QByteArray::fromBase64(cmdRaw("Pnj").toUtf8()));
        // Some r2 binary project versions omit types, type links and command metadata.
        QFile file(pinsPath);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
            if (saved.value("version").toInt() == 1) {
                {
                    CORE_LOCK();
                    const QJsonObject types = saved.value("types").toObject();
                    for (auto it = types.begin(); it != types.end(); ++it) {
                        const QByteArray key = it.key().toUtf8();
                        if (it.value().isString()
                            && !sdb_const_get(core->anal->sdb_types, key.constData(), 0)) {
                            sdb_set(
                                core->anal->sdb_types,
                                key.constData(),
                                it.value().toString().toUtf8().constData(),
                                0);
                        }
                    }
                }
                TypeLayout layout;
                layout.load(cmdRaw("tk"), getConfigi("asm.bits") / 8);
                const auto existing = layout.links();
                const QStringList names = layout.names();
                CORE_LOCK();
                for (const QJsonValue &entry : saved.value("links").toArray()) {
                    const QJsonObject link = entry.toObject();
                    bool valid = false;
                    const RVA address = link.value("address").toString().toULongLong(&valid, 16);
                    const QString type = link.value("type").toString();
                    if (valid && names.contains(type) && !existing.contains(address)) {
                        r_type_set_link(core->anal->sdb_types, type.toUtf8().constData(), address);
                    }
                }
                for (const QJsonValue &entry : saved.value("commands").toArray()) {
                    const QJsonObject pin = entry.toObject();
                    bool validAddress = false;
                    bool validSize = false;
                    const RVA address
                        = pin.value("address").toString().toULongLong(&validAddress, 16);
                    const RVA size = pin.value("size").toString().toULongLong(&validSize, 16);
                    const QString command = pin.value("command").toString();
                    if (validAddress && validSize && size && size - 1 <= RVA_MAX - address
                        && !command.isEmpty()
                        && !r_meta_get_at(core->anal, address, R_META_TYPE_RUN, nullptr)) {
                        r_meta_set(
                            core->anal, R_META_TYPE_RUN, address, size, command.toUtf8().constData());
                    }
                }
            }
        }
    } else {
        if (wasDirty && !isProjectDirty()) {
            CORE_LOCK();
            R_DIRTY_SET(core->config);
        }
        QMessageBox::critical(
            nullptr, tr("Error"), tr("Cannot open project. Check the project files and console."));
    }
    return ok;
}

bool IaitoCore::saveProject(const QString &name)
{
    if (!isProjectNameValid(name)) {
        QMessageBox::critical(nullptr, tr("Error"), tr("Invalid project name."));
        emit projectSaved(false, name);
        return false;
    }

    Core()->setConfig("scr.interactive", false);
    bool ok = cmdRaw0(QStringLiteral("'Ps ") + name.trimmed());
    if (ok) {
        TypeLayout layout;
        const QString database = cmdRaw("tk");
        layout.load(database, getConfigi("asm.bits") / 8);
        QJsonArray entries;
        const auto links = layout.links();
        for (auto it = links.cbegin(); it != links.cend(); ++it) {
            entries.append(
                QJsonObject{{"address", QString::number(it.key(), 16)}, {"type", it.value()}});
        }
        QJsonObject types;
        const QStringList names = layout.names();
        for (const QString &line : database.split(QLatin1Char('\n'))) {
            const int separator = line.indexOf(QLatin1Char('='));
            const QString key = line.left(separator);
            if (separator > 0
                && (names.contains(key) || key.startsWith("type.") || key.startsWith("struct.")
                    || key.startsWith("union.") || key.startsWith("enum.")
                    || key.startsWith("typedef."))) {
                types.insert(key, line.mid(separator + 1));
            }
        }
        QJsonArray commands;
        for (const auto &pin : getCommandAnnotations()) {
            commands.append(
                QJsonObject{
                    {"address", QString::number(pin.address, 16)},
                    {"size", QString::number(pin.size, 16)},
                    {"command", pin.command}});
        }
        QSaveFile file(memoryPinsProjectPath(getConfig("dir.projects"), name.trimmed()));
        const QByteArray data
            = QJsonDocument(
                  QJsonObject{
                      {"version", 1}, {"links", entries}, {"types", types}, {"commands", commands}})
                  .toJson();
        ok = file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
    }
    // The core can mark its part clean before the pins file is committed.
    projectSaveFailed = !ok;
    if (!ok) {
        QMessageBox::critical(
            nullptr,
            tr("Error"),
            tr("Cannot save the project or its memory pins. See console for details."));
    }
    emit projectSaved(ok, name);
    return ok;
}

void IaitoCore::deleteProject(const QString &name)
{
    cmdRaw0("'P-" + name);
}

bool IaitoCore::isProjectDirty()
{
    CORE_LOCK();
    return projectSaveFailed || R_DIRTY_CHECK(core->config) || R_DIRTY_CHECK(core->anal)
           || R_DIRTY_CHECK(core->flags);
}

void IaitoCore::markProjectClean()
{
    CORE_LOCK();
    projectSaveFailed = false;
    r_core_project_undirty(core);
}

bool IaitoCore::isProjectNameValid(const QString &name)
{
    // see is_valid_project_name() in libr/core/project.
    QString pattern(R"(^[a-zA-Z0-9\\\._:-]{1,}$)");
    // The below construct mimics the behaviour of QRegexP::exactMatch(), which
    // was here before
    static const QRegularExpression regexp("\\A(?:" + pattern + ")\\z");
    return regexp.match(name).hasMatch() && !name.endsWith(".zrp");
}

QList<DisassemblyLine> IaitoCore::disassembleLines(RVA offset, int lines)
{
    QJsonArray array = cmdj(
                           QStringLiteral("pdJ ") + QString::number(lines) + QStringLiteral(" @ ")
                           + QString::number(offset))
                           .array();
    QList<DisassemblyLine> r;

    for (const QJsonValueRef value : array) {
        QJsonObject object = value.toObject();
        DisassemblyLine line;
        line.offset = getOffsetOrAddr(object);
        line.text = ansiEscapeToHtml(object[RJsonKey::text].toString());
        line.background = QColor(object[RJsonKey::background].toString());

        const auto &arrow = object[RJsonKey::arrow];
        line.arrow = arrow.isNull() || arrow.isUndefined() ? RVA_INVALID
                                                           : arrow.toVariant().toULongLong();
        r << line;
    }

    return r;
}

/**
 * @brief return hexdump of <size> from an <offset> by a given formats
 * @param address - the address from which to print the hexdump
 * @param size - number of bytes to print
 * @param format - the type of hexdump (qwords, words. decimal, etc)
 */
QString IaitoCore::hexdump(RVA address, int size, HexdumpFormats format)
{
    QString command = "px";
    switch (format) {
    case HexdumpFormats::Normal:
        break;
    case HexdumpFormats::Half:
        command += "h";
        break;
    case HexdumpFormats::Word:
        command += "w";
        break;
    case HexdumpFormats::Quad:
        command += "q";
        break;
    case HexdumpFormats::Signed:
        command += "d";
        break;
    case HexdumpFormats::Octal:
        command += "o";
        break;
    }

    return cmdRawAt(QStringLiteral("%1 %2").arg(command).arg(size), address);
}

QByteArray IaitoCore::hexStringToBytes(const QString &hex)
{
    QByteArray hexChars = hex.toUtf8();
    QByteArray bytes;
    bytes.resize(hexChars.length() / 2);
    int size = r_hex_str2bin(hexChars.constData(), reinterpret_cast<ut8 *>(bytes.data()));
    bytes.resize(size > 0 ? size : 0);
    return bytes;
}

QString IaitoCore::bytesToHexString(const QByteArray &bytes)
{
    QByteArray hex;
    hex.resize(bytes.length() * 2);
    r_hex_bin2str(reinterpret_cast<const ut8 *>(bytes.constData()), bytes.size(), hex.data());
    return QString::fromUtf8(hex);
}

void IaitoCore::loadScript(const QString &scriptname)
{
    CORE_LOCK();
    r_core_cmd_file(core, scriptname.toUtf8().constData());
    triggerRefreshAll();
}

QString IaitoCore::getVersionInformation()
{
    int i;
    QString versionInfo;
    struct vcs_t
    {
        const char *name;
        const char *(*callback)();
    } vcs[]
        = {{"r_anal", &r_anal_version},
           {"r_lib", &r_lib_version},
           {"r_egg", &r_egg_version},
           {"r_asm", &r_asm_version},
           {"r_bin", &r_bin_version},
           {"r_cons", &r_cons_version},
           {"r_flag", &r_flag_version},
           {"r_core", &r_core_version},
           // {"r_crypto", &r_crypto_version},
           {"r_bp", &r_bp_version},
           {"r_debug", &r_debug_version},
           // {"r_hash", &r_hash_version},
           {"r_fs", &r_fs_version},
           {"r_io", &r_io_version},
#if !USE_LIB_MAGIC
           {"r_magic", &r_magic_version},
#endif
           {"r_reg", &r_reg_version},
           {"r_sign", &r_sign_version},
           {"r_search", &r_search_version},
           {"r_syscall", &r_syscall_version},
           {"r_util", &r_util_version},
           /* ... */
           {NULL, NULL}};
    versionInfo.append(QStringLiteral("%1 r2\n").arg(R2_GITTAP));
    for (i = 0; vcs[i].name; i++) {
        struct vcs_t *v = &vcs[i];
        const char *name = v->callback();
        versionInfo.append(QStringLiteral("%1 %2\n").arg(name, v->name));
    }
    return versionInfo;
}

QJsonArray IaitoCore::getOpenedFiles()
{
    QJsonDocument files = cmdj("oj");
    return files.array();
}

QList<QString> IaitoCore::getColorThemes()
{
    QList<QString> r;
    QJsonDocument themes = cmdj("ecoj");
    for (const QJsonValue s : themes.array()) {
        r << s.toString();
    }
    return r;
}

QString IaitoCore::ansiEscapeToHtml(const QString &text)
{
    int len;
    char *html = r_str_html_strip(text.toUtf8().constData(), &len);
    if (!html) {
        return QString();
    }
    QString r = QString::fromUtf8(html, len);
    r_mem_free(html);
    return r;
}

BasicBlockHighlighter *IaitoCore::getBBHighlighter()
{
    return bbHighlighter;
}

BasicInstructionHighlighter *IaitoCore::getBIHighlighter()
{
    return &biHighlighter;
}

void IaitoCore::setIOCache(bool enabled)
{
    if (enabled) {
        // disable write mode when cache is enabled
        setWriteMode(false);
    }
    setConfig("io.cache", enabled);
    this->iocache = enabled;

    emit ioCacheChanged(enabled);
    emit ioModeChanged();
}

bool IaitoCore::isIOCacheEnabled() const
{
    return iocache;
}

void IaitoCore::commitWriteCache()
{
    // Temporarily disable cache mode
    TempConfig tempConfig;
    tempConfig.set("io.cache", false);
    if (!isWriteModeEnabled()) {
        cmdRaw("oo+");
        cmdRaw("wci");
        cmdRaw("oo");
    } else {
        cmdRaw("wci");
    }
}

// Enable or disable write-mode. Avoid unecessary changes if not need.
void IaitoCore::setWriteMode(bool enabled)
{
    bool writeModeState = isWriteModeEnabled();

    if (writeModeState == enabled && !this->iocache) {
        // New mode is the same as current and IO Cache is disabled. Do nothing.
        return;
    }

    // Change from read-only to write-mode
    if (enabled && !writeModeState) {
        cmdRaw("oo+");
        // Change from write-mode to read-only
    } else {
        cmdRaw("oo");
    }
    // Disable cache mode because we specifically set write or
    // read-only modes.
    setIOCache(false);
    writeModeChanged(enabled);
    emit ioModeChanged();
}

bool IaitoCore::isWriteModeEnabled()
{
    const QJsonArray ans = cmdj("oj").array();
    for (const QJsonValue &v : ans) {
        const QJsonObject obj = v.toObject();
        if (obj.value("raised").toBool()) {
            return obj.value("writable").toBool();
        }
    }
    return false;
}

/**
 * @brief get a compact disassembly preview for tooltips
 * @param address - the address from which to print the disassembly
 * @param num_of_lines - number of instructions to print
 */
QStringList IaitoCore::getDisassemblyPreview(RVA address, int num_of_lines)
{
    QList<DisassemblyLine> disassemblyLines;
    {
        // temporarily simplify the disasm output to get it colorful and simple
        // to read
        TempConfig tempConfig;
        tempConfig.set("scr.color", COLOR_MODE_16M)
            .set("asm.lines", false)
            .set("asm.var", false)
            .set("asm.comments", false)
            .set("asm.bytes", false)
            .set("asm.tabs", 0);

        disassemblyLines = disassembleLines(address, num_of_lines + 1);
    }
    QStringList disasmPreview;
    for (const DisassemblyLine &line : disassemblyLines) {
        disasmPreview << line.text;
        if (disasmPreview.length() >= num_of_lines) {
            disasmPreview << "...";
            break;
        }
    }
    if (!disasmPreview.isEmpty()) {
        return disasmPreview;
    } else {
        return QStringList();
    }
}

/**
 * @brief get a compact hexdump preview for tooltips
 * @param address - the address from which to print the hexdump
 * @param size - number of bytes to print
 */
QString IaitoCore::getHexdumpPreview(RVA address, int size)
{
    // temporarily simplify the disasm output to get it colorful and simple to
    // read
    TempConfig tempConfig;
    tempConfig.set("scr.color", COLOR_MODE_16M)
        .set("asm.addr", true)
        .set("hex.header", false)
        .set("hex.cols", 16);
    QString raw = ansiEscapeToHtml(hexdump(address, size, HexdumpFormats::Normal)).trimmed();
    // collapse any duplicate <br> sequences caused by trailing newlines
    raw.replace(QRegularExpression("(<br>\\s*)+"), "<br>");
    return raw;
}

QByteArray IaitoCore::ioRead(RVA addr, int len)
{
    CORE_LOCK();

    QByteArray array;

    if (len <= 0)
        return array;

    /* Zero-copy */
    array.resize(len);
    if (!r_io_read_at(core->io, addr, (uint8_t *) array.data(), len)) {
        qWarning() << "Can't read data" << addr << len;
        array.fill(0xff);
    }

    return array;
}
