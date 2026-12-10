#include "core/FilesystemEvidence.h"
#include "core/Iaito.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

namespace {
RIODesc *openEvidenceDescriptor(RIO *io, const QByteArray &uri)
{
    if (!uri.startsWith("zip0://")) {
        return r_io_open_nomap(io, uri.constData(), R_PERM_R, 0);
    }
    const std::unique_ptr<RList, decltype(&r_list_free)>
        members(r_io_open_many(io, uri.constData(), R_PERM_R, 0), r_list_free);
    return members ? static_cast<RIODesc *>(r_list_first(members.get())) : nullptr;
}

ut64 seekImage(ut64 &position, ut64 size, ut64 offset, int whence)
{
    switch (whence) {
    case R_IO_SEEK_SET:
        position = offset;
        break;
    case R_IO_SEEK_CUR:
        position += offset;
        break;
    case R_IO_SEEK_END:
        position = size + offset;
        break;
    }
    return position;
}

#if R2_ABIVERSION >= 188
FilesystemEvidence::WalkStatus walkStatus(int status)
{
    using Status = FilesystemEvidence::WalkStatus;
    switch (status) {
    case R_FS_WALK_COMPLETE:
        return Status::Complete;
    case R_FS_WALK_STOPPED:
        return Status::Stopped;
    case R_FS_WALK_UNSUPPORTED:
        return Status::Unsupported;
#if R2_ABIVERSION >= 195
    case R_FS_WALK_PARTIAL:
        return Status::Partial;
#endif
    default:
        return Status::Error;
    }
}
#endif
} // namespace

struct FilesystemEvidence::SessionImage
{
    struct Mount
    {
        QByteArray path;
        QByteArray filesystem;
        QByteArray options;
        quint64 start;
        quint64 length;

        bool operator==(const Mount &) const = default;
    };

    IaitoCore *core;
    RIODesc *descriptor;
    const void *descriptorData;
    int fd;
    QByteArray uri;
    QList<Mount> mounts;
    quint64 size;
    quint64 offset = 0;

    bool matches(const RIODesc *other) const
    {
        return other && other == descriptor && other->fd == fd && other->data == descriptorData
               && uri == other->uri;
    }

    static int read(RIO *, RIODesc *proxy, ut8 *buffer, int count)
    {
        auto &image = *static_cast<SessionImage *>(proxy->data);
        if (count <= 0 || image.offset >= image.size) {
            return 0;
        }
        RCoreLocked core = image.core->core();
        auto *desc = r_io_desc_get(core->io, image.fd);
        if (!image.matches(desc)) {
            return -1;
        }
        const int length = int(qMin<quint64>(count, image.size - image.offset));
        const ut64 previous = r_io_desc_seek(desc, 0, R_IO_SEEK_CUR);
        const int result = r_io_desc_read_at(desc, image.offset, buffer, length);
        if (previous != UT64_MAX) {
            r_io_desc_seek(desc, previous, R_IO_SEEK_SET);
        }
        if (result > 0) {
            image.offset += result;
        }
        return result;
    }

    static ut64 seek(RIO *, RIODesc *proxy, ut64 offset, int whence)
    {
        auto &image = *static_cast<SessionImage *>(proxy->data);
        return seekImage(image.offset, image.size, offset, whence);
    }
};

struct FilesystemEvidence::MappedImage
{
    std::shared_ptr<const FilesystemEvidence> source;
    ut64 offset = 0;

    static int read(RIO *, RIODesc *proxy, ut8 *buffer, int count)
    {
        auto &image = *static_cast<MappedImage *>(proxy->data);
        const auto size = image.source->size();
        if (count <= 0 || image.offset >= size) {
            return 0;
        }
        const int length = int(qMin<quint64>(count, size - image.offset));
        const int result = image.source->readImageAt(image.offset, buffer, length);
        if (result > 0) {
            image.offset += result;
        }
        return result;
    }

    static ut64 seek(RIO *, RIODesc *proxy, ut64 offset, int whence)
    {
        auto &image = *static_cast<MappedImage *>(proxy->data);
        return seekImage(image.offset, image.source->size(), offset, whence);
    }

    static bool close(RIODesc *proxy)
    {
        delete static_cast<MappedImage *>(proxy->data);
        proxy->data = nullptr;
        return true;
    }
};

std::shared_ptr<FilesystemEvidence> IaitoCore::openFilesystemEvidence(
    const QString &path, QString *error)
{
    auto evidence = std::shared_ptr<FilesystemEvidence>(new FilesystemEvidence(path));
    return evidence->open(error) ? evidence : nullptr;
}

RVA IaitoCore::mapFilesystemEvidence(const std::shared_ptr<FilesystemEvidence> &source, RVA offset)
{
    RCoreLocked core = this->core();
    if (!core || currentlyDebugging || !source || offset >= source->size()) {
        return RVA_INVALID;
    }
    auto *io = core->io;
    RIODesc *descriptor = nullptr;
    bool opened = false;
    if (source->sessionImage) {
        descriptor = r_io_desc_get(io, source->sessionImage->fd);
        if (!source->sessionImage->matches(descriptor)) {
            return RVA_INVALID;
        }
    } else {
        using MappedImage = FilesystemEvidence::MappedImage;
        static char pluginName[] = "forensics";
        static RIOPlugin evidencePlugin{
            .meta = RPluginMeta{.name = pluginName},
            .read = MappedImage::read,
            .seek = MappedImage::seek,
            .close = MappedImage::close,
        };
        for (int fd = r_io_fd_get_lowest(io); fd >= 0; fd = r_io_fd_get_next(io, fd)) {
            auto *candidate = r_io_desc_get(io, fd);
            if (candidate && candidate->plugin == &evidencePlugin
                && static_cast<MappedImage *>(candidate->data)->source == source) {
                descriptor = candidate;
                break;
            }
        }
        if (!descriptor) {
            // Keep the selected backing alive for as long as the session descriptor is open.
            auto image = std::make_unique<MappedImage>(MappedImage{source});
            descriptor = r_io_desc_new(
                io, &evidencePlugin, source->descriptorUri.constData(), R_PERM_R, 0, image.get());
            if (!descriptor) {
                return RVA_INVALID;
            }
            descriptor->name = r_str_new(source->descriptorUri.constData());
            if (!r_io_desc_add(io, descriptor)) {
                r_io_desc_free(descriptor);
                return RVA_INVALID;
            }
            image.release();
            opened = true;
        }
    }
    const int fd = descriptor->fd;
    if (!io->va && r_io_desc_size(descriptor) == source->size() && r_io_use_fd(io, fd)) {
        return offset;
    }
    const std::unique_ptr<RList, decltype(&r_list_free)>
        maps(r_io_map_get_by_fd(io, fd), r_list_free);
    RListIter *iter;
    RIOMap *map;
    IaitoRListForeach(maps.get(), iter, RIOMap, map)
    {
        if ((map->perm & R_PERM_RW) == R_PERM_R && offset >= map->delta
            && offset - map->delta < r_io_map_size(map)) {
            const RVA address = r_io_map_begin(map) + (offset - map->delta);
            if (r_io_map_get_at(io, address) == map) {
                return address;
            }
        }
    }
    ut64 base = 0;
    if (r_io_desc_size(descriptor) == source->size()
        && r_io_map_locate(io, &base, source->size(), 0x1000)
        && r_io_map_add(io, fd, R_PERM_R, 0, base, source->size())) {
        if (!io->desc) {
            r_io_use_fd(io, fd);
        }
        return base + offset;
    }
    if (opened) {
        r_io_fd_close(io, fd);
    }
    return RVA_INVALID;
}

std::shared_ptr<FilesystemEvidence> IaitoCore::openSessionFilesystemEvidence(
    const std::shared_ptr<FilesystemEvidence> &previous)
{
    std::unique_ptr<FilesystemEvidence::SessionImage> session;
    {
        RCoreLocked core = this->core();
        if (!core || currentlyDebugging) {
            return {};
        }
        auto *io = core->io;
        auto *desc = io->desc;
        if (!desc || !(desc->perm & R_PERM_R)) {
            return {};
        }
        const quint64 size = r_io_desc_size(desc);
        if (!size || size == UT64_MAX) {
            return {};
        }
        QList<FilesystemEvidence::SessionImage::Mount> mounts;
        RListIter *iter;
        RFSRoot *root;
        IaitoRListForeach(core->fs->roots, iter, RFSRoot, root)
        {
            const QByteArray filesystem(root->p->meta.name);
            if (filesystem == "r2" || filesystem == "posix" || filesystem == "io"
                || filesystem == "tmp") {
                continue;
            }
            quint64 start = root->delta;
            quint64 length = size;
            if (io->va) {
                const auto *map = r_io_map_get_at(io, start);
                if (!map || map->fd != desc->fd) {
                    continue;
                }
                const quint64 relative = start - r_io_map_begin(map);
                if (map->delta >= size || relative >= size - map->delta) {
                    continue;
                }
                start = map->delta + relative;
                length = r_io_map_size(map) - relative;
            }
            if (start < size) {
#if R2_ABIVERSION >= 95
                const QByteArray options(root->options);
#else
                const QByteArray options;
#endif
                mounts.append({root->path, filesystem, options, start, qMin(length, size - start)});
            }
        }
        if (previous && previous->sessionImage && previous->sessionImage->matches(desc)
            && previous->size() == size && previous->sessionImage->mounts == mounts) {
            return previous;
        }
        session.reset(new FilesystemEvidence::SessionImage{
            this, desc, desc->data, desc->fd, desc->uri, std::move(mounts), size});
    }
    QString path = QFile::decodeName(session->uri);
    const QFileInfo info(path.startsWith(QStringLiteral("file://")) ? path.mid(7) : path);
    if (info.isFile()) {
        path = info.canonicalFilePath();
    }
    auto evidence = std::shared_ptr<FilesystemEvidence>(new FilesystemEvidence(path));
    evidence->sessionImage = std::move(session);
    return evidence->openSession() ? evidence : nullptr;
}

FilesystemEvidence::FilesystemEvidence(const QString &path)
    : imagePath(path)
{}

FilesystemEvidence::~FilesystemEvidence()
{
    r_fs_free(fs);
    r_io_free(io);
}

bool FilesystemEvidence::openSession()
{
    io = r_io_new();
    fs = r_fs_new();
    if (!io || !fs) {
        return false;
    }
    // The private I/O instance keeps volume bounds and seek state independent of the UI core.
    static RIOPlugin
        proxy{.meta = RPluginMeta{}, .read = SessionImage::read, .seek = SessionImage::seek};
    auto *desc = r_io_desc_new(io, &proxy, "session", R_PERM_R, 0, sessionImage.get());
    if (!desc) {
        return false;
    }
    if (!r_io_desc_add(io, desc)) {
        r_io_desc_free(desc);
        return false;
    }
    r_io_use_fd(io, desc->fd);
    io->va = false;
    imageSize = sessionImage->size;
    r_io_bind(io, &fs->iob);
    const auto core = sessionImage->core->core();
    if (!sessionImage->matches(r_io_desc_get(core->io, sessionImage->fd))) {
        return false;
    }
    discoverVolumes();
    for (const auto &mount : sessionImage->mounts) {
        const auto label = QString::fromUtf8(mount.path);
        const auto existing
            = std::find_if(imageVolumes.begin(), imageVolumes.end(), [&](const Volume &volume) {
                  return !volume.mount.isEmpty() && !volume.mountedInSession
                         && volume.start == mount.start && volume.length <= mount.length
                         && volume.filesystem == QString::fromUtf8(mount.filesystem);
              });
        if (existing != imageVolumes.end() && mount.options.isEmpty()) {
            existing->partition = label;
            existing->mountedInSession = true;
        } else {
            addVolume(label, mount.start, mount.length, mount.filesystem, mount.options);
            imageVolumes.last().mountedInSession = true;
        }
    }
    return std::any_of(imageVolumes.cbegin(), imageVolumes.cend(), [](const Volume &volume) {
        return !volume.mount.isEmpty();
    });
}

bool FilesystemEvidence::open(QString *error)
{
    auto fail = [error](const char *message) {
        if (error) {
            *error = QCoreApplication::translate("FilesystemEvidence", message);
        }
        return false;
    };
    const QFileInfo info(imagePath);
    if (!info.isFile()) {
        return fail(QT_TRANSLATE_NOOP("FilesystemEvidence", "Select a local disk image."));
    }
    imagePath = info.canonicalFilePath();
    io = r_io_new();
    fs = r_fs_new();
    if (!io || !fs) {
        return fail(QT_TRANSLATE_NOOP("FilesystemEvidence", "Cannot initialize filesystem I/O."));
    }
    io->va = false;
    const bool gzip = imagePath.endsWith(QStringLiteral(".gz"), Qt::CaseInsensitive);
    const bool zip = imagePath.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive);
#ifdef Q_OS_WIN
    const QByteArray encodedPath = imagePath.toUtf8();
#else
    const QByteArray encodedPath = QFile::encodeName(imagePath);
#endif
    const QByteArray imageUri = (zip ? "zip0://" : gzip ? "gzip://" : "file://") + encodedPath;
    auto *descriptor = openEvidenceDescriptor(io, imageUri);
    if (!descriptor) {
        if (gzip || zip) {
            return fail(
                QT_TRANSLATE_NOOP("FilesystemEvidence", "Cannot open a disk image from the archive."));
        }
        return fail(QT_TRANSLATE_NOOP("FilesystemEvidence", "Cannot open the image read-only."));
    }
    imageSize = r_io_desc_size(descriptor);
    if (!imageSize || imageSize == UT64_MAX) {
        return fail(QT_TRANSLATE_NOOP("FilesystemEvidence", "Cannot determine the image size."));
    }
    descriptorUri = descriptor->uri;
    r_io_bind(io, &fs->iob);
    discoverVolumes();
    return true;
}

void FilesystemEvidence::discoverVolumes()
{
    const auto header = readImage(0, 520).bytes;
    const auto signature = header.mid(512, 8);
    if (signature == "EFI PART") {
        addPartitions("gpt");
    } else if (signature.startsWith("PM")) {
        if (!addPartitions("apm")) {
            addPartitions("apple");
        }
    } else if (header.mid(510, 2) == QByteArray::fromHex("55aa")) {
        if (addPartitions("mbr") || addPartitions("msdos")) {
            addPartitions("ebr", true);
        }
    }
    if (imageVolumes.isEmpty()) {
        addVolume(QCoreApplication::translate("FilesystemEvidence", "Whole image"), 0, imageSize);
    }
    std::sort(imageVolumes.begin(), imageVolumes.end(), [](const Volume &a, const Volume &b) {
        return a.start < b.start;
    });
}

bool FilesystemEvidence::addPartitions(const char *scheme, bool logicalOnly)
{
    for (int i = 0;; ++i) {
        const char *available = r_fs_partition_type_get(i);
        if (!available) {
            return false;
        }
        if (std::strcmp(available, scheme) == 0) {
            break;
        }
    }
    std::unique_ptr<RList, decltype(&r_list_free)>
        partitions(r_fs_partitions(fs, scheme, 0), r_list_free);
    auto *list = partitions.get();
    const auto previous = imageVolumes.size();
    RListIter *iter;
    RFSPartition *partition;
    IaitoRListForeach(list, iter, RFSPartition, partition)
    {
        if (!partition->start || partition->start >= imageSize || !partition->length
            || partition->length > imageSize - partition->start) {
            continue;
        }
        if (logicalOnly
            && std::any_of(imageVolumes.cbegin(), imageVolumes.cend(), [partition](const Volume &v) {
                   return v.start == partition->start;
               })) {
            continue;
        }
        const QString name = QCoreApplication::translate("FilesystemEvidence", "%1 partition %2")
                                 .arg(QString::fromLatin1(scheme).toUpper())
                                 .arg(partition->number + 1);
        addVolume(name, partition->start, partition->length);
    }
    return imageVolumes.size() != previous;
}

void FilesystemEvidence::addVolume(
    const QString &name,
    quint64 start,
    quint64 length,
    const QByteArray &filesystem,
    const QByteArray &options)
{
    const QByteArray mount = "/volume" + QByteArray::number(imageVolumes.size());
    Volume volume{name, {}, {}, start, length};
    const quint32 imageBank = io->bank;
    auto *bank = r_io_bank_new(mount.constData());
    if (!bank || !r_io_bank_add(io, bank)) {
        r_io_bank_free(bank);
        imageVolumes.append(volume);
        return;
    }
    volume.bank = bank->id;
    r_io_bank_use(io, volume.bank);
    io->va = true;
    const auto *map = r_io_map_add(io, io->desc->fd, R_PERM_R, start, start, length);
    std::unique_ptr<char, decltype(&free)>
        detected(map && filesystem.isEmpty() ? r_fs_name(fs, start) : nullptr, free);
    const char *type = filesystem.isEmpty() ? detected.get() : filesystem.constData();
    RFSRoot *root = nullptr;
    if (map && type) {
#if R2_ABIVERSION >= 95
        root = r_fs_mount_with_options(
            fs, type, mount.constData(), start, options.isEmpty() ? nullptr : options.constData());
#else
        Q_UNUSED(options);
        root = r_fs_mount(fs, type, mount.constData(), start);
#endif
    }
    volume.filesystem = QString::fromUtf8(type);
    volume.mount = root ? mount : QByteArray();
#if R2_ABIVERSION >= 187
    if (root) {
        const bool ext = volume.filesystem == QLatin1String("ext2");
        const bool ntfs = volume.filesystem == QLatin1String("ntfs");
        const bool hfs = volume.filesystem == QLatin1String("hfs")
                         || volume.filesystem == QLatin1String("hfsplus");
        volume.deletedEntries = root->p->open_id
                                && (ext || ntfs || hfs || volume.filesystem == QLatin1String("fat"));
        if (ext && volume.deletedEntries) {
            auto *directory = r_fs_open_id(fs, mount.constData(), 2, R_FS_OPEN_CHAIN);
            volume.deletedEntries = directory != nullptr;
            if (directory) {
                r_fs_close(fs, directory);
                r_fs_file_free(directory);
            }
        }
        volume.deletedRecords = volume.deletedEntries && (ntfs || hfs);
        volume.namedStreams = volume.deletedRecords;
#if R2_ABIVERSION >= 188
        volume.fileExtents = root->p->extents && (!ext || volume.deletedEntries);
        volume.allocationRanges = root->p->ranges && (!ext || volume.deletedEntries);
#endif
#if R2_ABIVERSION >= 189
        volume.unwrittenRanges = ext && volume.allocationRanges;
#endif
#if R2_ABIVERSION >= 195
        volume.fileVersions = root->p->versions != nullptr;
#endif
    }
#endif
    r_io_bank_use(io, imageBank);
    io->va = false;
    imageVolumes.append(volume);
}

bool FilesystemEvidence::selectVolume(const Volume &volume) const
{
    if (volume.mount.isEmpty() || !r_io_bank_use(io, volume.bank)) {
        return false;
    }
    io->va = true;
    return true;
}

QString FilesystemEvidence::volumeDetails(int index) const
{
    const std::lock_guard lock(ioMutex);
    const auto &volume = imageVolumes.at(index);
    if (!selectVolume(volume)) {
        return {};
    }
    auto *roots = r_fs_root(fs, volume.mount.constData());
    auto *root = static_cast<RFSRoot *>(r_list_first(roots));
    RStrBuf *details = r_strbuf_new("");
    if (root && root->p->details) {
        root->p->details(root, details);
    }
    const QString result = QString::fromUtf8(r_strbuf_get(details));
    r_strbuf_free(details);
    r_list_free(roots);
    return result;
}

QList<FilesystemEvidence::Entry> FilesystemEvidence::listDirectory(
    int index, const QByteArray &path, bool *readable, DirectoryView view, quint64 directoryId) const
{
    const std::lock_guard lock(ioMutex);
    const auto &volume = imageVolumes.at(index);
    if (readable) {
        *readable = false;
    }
    if ((view != DirectoryView::Live && !volume.deletedEntries) || !selectVolume(volume)) {
        return {};
    }
    const QByteArray fullPath = volume.mount + path;
    RList *list;
#if R2_ABIVERSION >= 187
    if (view == DirectoryView::FreeInodes || view == DirectoryView::DeletedRecords) {
        if ((view == DirectoryView::FreeInodes && volume.filesystem != QLatin1String("ext2"))
            || (view == DirectoryView::DeletedRecords && !volume.deletedRecords)) {
            return {};
        }
        list = r_fs_dir(fs, volume.mount.constData(), 0, R_FS_VIEW_DELETED);
    } else {
        int mask = R_FS_VIEW_NORMAL | R_FS_VIEW_SPECIAL;
        if (view != DirectoryView::Live) {
            mask |= R_FS_VIEW_DELETED;
        }
        list = r_fs_dir(fs, fullPath.constData(), directoryId, mask);
    }
#else
    Q_UNUSED(directoryId);
    list = iaitoFilesystemDirectory(fs, fullPath.constData());
#endif
    const std::unique_ptr<RList, decltype(&r_list_free)> files(list, r_list_free);
    if (readable) {
        *readable = bool(files);
    }
    QList<Entry> entries;
    RListIter *iter;
    RFSFile *file;
    IaitoRListForeach(list, iter, RFSFile, file)
    {
        const QByteArray name(file->name);
        if (name.isEmpty() || name == "." || name == ".." || name.contains('/')) {
            continue;
        }
        Entry entry;
        entry.name = QString::fromUtf8(name);
        entry.path = path + '/' + name;
        entry.size = file->size;
        entry.type = file->type;
        entry.directory = file->type == R_FS_FILE_TYPE_DIRECTORY;
        entry.modified = file->time;
        entry.owner = file->uid;
        entry.group = file->gid;
        entry.mode = file->perm;
        entry.namedStream = volume.namedStreams && path.endsWith("/..namedfork");
#if R2_ABIVERSION >= 187
        entry.id = file->id;
        if (file->off >= volume.start && file->off - volume.start < volume.length) {
            entry.firstOffset = file->off;
        }
        entry.deleted = file->flags & R_FS_FILE_DELETED;
        entry.inferredName = file->flags & R_FS_FILE_HEURISTIC;
        entry.conflict = file->flags & R_FS_FILE_CONFLICT;
        entry.partial = file->flags & R_FS_FILE_PARTIAL;
        if (view == DirectoryView::Deleted && !entry.deleted && !entry.directory) {
            continue;
        }
#endif
        entries.append(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return a.directory != b.directory ? a.directory : a.name.localeAwareCompare(b.name) < 0;
    });
    return entries;
}

FilesystemEvidence::VersionList FilesystemEvidence::listVersions(
    int index, const Entry &entry, const Progress &progress) const
{
    VersionList result;
#if R2_ABIVERSION >= 195
    const std::lock_guard lock(ioMutex);
    const auto &volume = imageVolumes.at(index);
    if (!volume.fileVersions || entry.directory || entry.namedStream || !selectVolume(volume)) {
        return result;
    }
    const bool byId = entry.deleted || entry.path.isEmpty();
    if (byId && entry.id == UT64_MAX) {
        result.status = WalkStatus::Error;
        return result;
    }
    const QByteArray path = byId ? volume.mount : volume.mount + entry.path;
    const auto collect = [](const RFSVersion *raw, void *user) {
        auto &result = *static_cast<VersionList *>(user);
        if (result.versions.size() == 10000) {
            result.limited = true;
            return false;
        }
        Version version;
        version.source = QString::fromUtf8(raw->source);
        version.name = QString::fromUtf8(raw->name);
        version.mountOptions = QString::fromUtf8(raw->mount_options);
        version.id = raw->id;
        version.objectId = raw->object_id;
        version.generation = raw->generation;
        version.transaction = raw->transaction;
        version.size = raw->size;
        version.flags = raw->flags;
        version.match = raw->match == R_FS_VERSION_MATCH_IDENTITY ? Version::Match::Identity
                        : raw->match == R_FS_VERSION_MATCH_PATH   ? Version::Match::Path
                                                                  : Version::Match::Object;
#if R2_ABIVERSION >= 197
        version.ref = raw->ref;
#endif
        result.versions.append(std::move(version));
        return true;
    };
    struct Cancellation
    {
        const Progress &progress;
    } cancellation{progress};
    RBreakBind binding{};
    binding.user = &cancellation;
    binding.check = [](void *user) {
        const auto &progress = static_cast<Cancellation *>(user)->progress;
        return progress && !progress(0, 0);
    };
    result.status = walkStatus(
        r_fs_versions(fs, path.constData(), byId ? entry.id : UT64_MAX, collect, &result, &binding));
#else
    Q_UNUSED(index);
    Q_UNUSED(entry);
    Q_UNUSED(progress);
#endif
    return result;
}

FilesystemEvidence::Entry FilesystemEvidence::versionEntry(const Entry &entry, const Version &version)
{
    Entry historical;
    historical.name = version.name.isEmpty() ? entry.name : version.name;
    historical.path = entry.path;
    historical.size = version.size;
    historical.type = entry.type;
    historical.id = version.id;
#if R2_ABIVERSION >= 187
    historical.deleted = version.flags & R_FS_FILE_DELETED;
    historical.inferredName = version.flags & R_FS_FILE_HEURISTIC;
    historical.partial = version.flags & R_FS_FILE_PARTIAL;
    historical.conflict = version.flags & R_FS_FILE_CONFLICT;
#endif
    historical.version = version;
    return historical;
}

RFSFile *FilesystemEvidence::openEntry(int index, const Entry &entry, MappingMethod method) const
{
    const auto &volume = imageVolumes.at(index);
    if (!selectVolume(volume)) {
        return nullptr;
    }
    if (entry.version) {
#if R2_ABIVERSION >= 197
        const auto *root = r_fs_mountpoint(fs, volume.mount.constData());
        if (root && entry.version->canOpen() && root->mount_id == entry.version->ref.mount_id) {
            return r_fs_open_version(fs, &entry.version->ref);
        }
#endif
        return nullptr;
    }
    if (entry.deleted) {
#if R2_ABIVERSION >= 188
        if (entry.id != UT64_MAX) {
            ut32 flags = method == MappingMethod::Metadata ? R_FS_OPEN_CHAIN : R_FS_OPEN_RECOVER;
            if (method == MappingMethod::Contiguous) {
                flags |= R_FS_OPEN_CONTIGUOUS;
            }
#if R2_ABIVERSION >= 190
            if (method == MappingMethod::Salvage) {
                flags |= R_FS_OPEN_SALVAGE;
            }
#endif
            return r_fs_open_id(fs, volume.mount.constData(), entry.id, flags);
        }
#endif
        return nullptr;
    }
#if R2_ABIVERSION >= 188
    if (entry.namedStream && entry.id != UT64_MAX) {
        return r_fs_open_id(fs, volume.mount.constData(), entry.id, R_FS_OPEN_CHAIN);
    }
#endif
    Q_UNUSED(method);
    const QByteArray path = volume.mount + entry.path;
    return r_fs_open(fs, path.constData(), false);
}

FilesystemEvidence::FilePage FilesystemEvidence::readFile(
    int index, const Entry &entry, quint64 offset, int limit) const
{
    const std::lock_guard lock(ioMutex);
    FilePage page;
    if (limit < 0 || entry.directory) {
        return page;
    }
    auto *file = openEntry(index, entry, MappingMethod::Retained);
    if (!file) {
        return page;
    }
    page.opened = true;
    page.size = file->size;
#if R2_ABIVERSION >= 187
    const auto &volume = imageVolumes.at(index);
    if (page.size && file->off >= volume.start && file->off - volume.start < volume.length) {
        page.firstOffset = file->off;
    }
#endif
    if (limit > 0 && offset < page.size) {
        const auto request = int(qMin<quint64>(limit, page.size - offset));
        page.bytes = readOpenFile(file, offset, request, file->data != nullptr);
        page.error = page.bytes.size() != request;
    }
    r_fs_close(fs, file);
    r_fs_file_free(file);
    return page;
}

QByteArray FilesystemEvidence::readOpenFile(
    RFSFile *file, quint64 offset, int request, bool cached) const
{
    const int count = cached ? request : r_fs_read(fs, file, offset, request);
    if (!file->data || count <= 0 || count > request) {
        return {};
    }
    const auto *data = reinterpret_cast<const char *>(file->data);
    return QByteArray(data + (cached ? offset : 0), count);
}

FilesystemEvidence::FilePage FilesystemEvidence::readImage(quint64 offset, int limit) const
{
    FilePage page;
    page.opened = true;
    page.size = imageSize;
    if (limit > 0 && offset < imageSize) {
        const int length = int(qMin<quint64>(limit, imageSize - offset));
        page.bytes.resize(length);
        const int count = readImageAt(offset, reinterpret_cast<ut8 *>(page.bytes.data()), length);
        page.error = count != length;
        page.bytes.resize(qBound(0, count, length));
    }
    return page;
}

int FilesystemEvidence::readImageAt(quint64 offset, ut8 *buffer, int length) const
{
    const std::lock_guard lock(ioMutex);
    return r_io_pread_at(io, offset, buffer, length);
}

QByteArray FilesystemEvidence::imageSha256(const Progress &progress) const
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (quint64 offset = 0; offset < imageSize;) {
        if (progress && !progress(offset, imageSize)) {
            return {};
        }
        const int length = int(qMin<quint64>(1024 * 1024, imageSize - offset));
        const auto page = readImage(offset, length);
        if (page.error || page.bytes.size() != length) {
            return {};
        }
        hash.addData(page.bytes);
        offset += length;
    }
    return hash.result().toHex();
}

FilesystemEvidence::Mapping FilesystemEvidence::fileMapping(
    int index, const Entry &entry, MappingMethod method, const Progress &progress) const
{
    const std::lock_guard lock(ioMutex);
    Mapping mapping;
    mapping.declaredBytes = entry.size;
    mapping.conflict = entry.conflict;
    mapping.heuristic = method == MappingMethod::Contiguous && entry.deleted;
#if R2_ABIVERSION >= 188
    const auto &volume = imageVolumes.at(index);
    if (volume.mount.isEmpty() || !volume.fileExtents) {
        return mapping;
    }
    auto *file = openEntry(index, entry, method);
    if (!file) {
        mapping.status = WalkStatus::Error;
        return mapping;
    }
    mapping.declaredBytes = file->size;
    struct Extents
    {
        const Volume &volume;
        QList<Range> &ranges;
        const Progress &progress;
        quint64 declared;
        bool outsideVolume = false;
    } extents{volume, mapping.ranges, progress, mapping.declaredBytes};
    const auto collect = [](const RFSRange *range, void *user) {
        auto &extents = *static_cast<Extents *>(user);
        const auto &volume = extents.volume;
        if (extents.progress
            && !extents.progress(qMin<quint64>(range->logical, extents.declared), extents.declared)) {
            return false;
        }
        if (range->physical != UT64_MAX
            && (range->physical < volume.start || range->physical - volume.start >= volume.length
                || range->size > volume.length - (range->physical - volume.start))) {
            extents.outsideVolume = true;
            return false;
        }
        extents.ranges.append({range->logical, range->physical, range->size, range->flags});
        return true;
    };
    const int status = r_fs_extents(file, collect, &extents);
    mapping.status = extents.outsideVolume ? WalkStatus::Error : walkStatus(status);
    mapping.conflict |= (file->flags & R_FS_FILE_CONFLICT) != 0;
    mapping.partial = entry.partial || (file->flags & R_FS_FILE_PARTIAL);
    mapping.heuristic
        = method == MappingMethod::Contiguous
          || std::any_of(mapping.ranges.cbegin(), mapping.ranges.cend(), [](const Range &range) {
                 return range.flags & Heuristic;
             });
    r_fs_close(fs, file);
    r_fs_file_free(file);
#else
    Q_UNUSED(index);
    Q_UNUSED(method);
    Q_UNUSED(progress);
#endif
    return mapping;
}

QStringList FilesystemEvidence::findOwners(int index, quint64 offset, bool deleted) const
{
    const std::lock_guard lock(ioMutex);
    const auto &volume = imageVolumes.at(index);
    if (offset < volume.start || offset - volume.start >= volume.length || !selectVolume(volume)) {
        return {};
    }
    std::optional<RCoreLocked> legacy;
    if (!volume.deletedEntries) {
        legacy.emplace(Core());
    }
#if R2_ABIVERSION >= 187
    RList *list = r_fs_find_off(
        fs, volume.mount.constData(), offset, deleted ? R_FS_VIEW_DELETED : R_FS_VIEW_NORMAL);
#else
    RList *list = deleted ? nullptr : r_fs_find_off(fs, volume.mount.constData(), offset);
#endif
    const std::unique_ptr<RList, decltype(&r_list_free)> paths(list, r_list_free);
    QStringList owners;
    RListIter *iter;
    const char *path;
    IaitoRListForeach(list, iter, const char, path)
    {
        const QByteArray fullPath(path);
        if (fullPath.startsWith(volume.mount + '/')) {
            owners.append(QString::fromUtf8(fullPath.mid(volume.mount.size())));
        }
    }
    owners.removeDuplicates();
    return owners;
}

FilesystemEvidence::Mapping FilesystemEvidence::allocationMapping(
    int index, quint32 states, const Progress &progress) const
{
    const std::lock_guard lock(ioMutex);
    Mapping mapping;
#if R2_ABIVERSION >= 188
    const auto &volume = imageVolumes.at(index);
    if (!volume.allocationRanges || !selectVolume(volume)) {
        return mapping;
    }
    struct Scan
    {
        const Volume &volume;
        QList<Range> &ranges;
        const Progress &progress;
        bool outsideVolume = false;
    } scan{volume, mapping.ranges, progress};
    const auto collect = [](const RFSRange *range, void *user) {
        auto &scan = *static_cast<Scan *>(user);
        if (range->physical < scan.volume.start || !range->size) {
            scan.outsideVolume = true;
            return false;
        }
        const quint64 relative = range->physical - scan.volume.start;
        if (relative >= scan.volume.length || range->size > scan.volume.length - relative) {
            scan.outsideVolume = true;
            return false;
        }
        if (scan.progress && !scan.progress(relative + range->size, scan.volume.length)) {
            return false;
        }
        scan.ranges.append({range->logical, range->physical, range->size, range->flags});
        return true;
    };
    const int status = r_fs_ranges(fs, volume.mount.constData(), states, collect, &scan);
    mapping.status = scan.outsideVolume ? WalkStatus::Error : walkStatus(status);
    mapping.declaredBytes = volume.length;
#else
    Q_UNUSED(index);
    Q_UNUSED(states);
    Q_UNUSED(progress);
#endif
    return mapping;
}

FilesystemEvidence::Transfer FilesystemEvidence::exportFile(
    int index,
    const Entry &entry,
    MappingMethod method,
    QIODevice &output,
    const Progress &progress) const
{
    const std::lock_guard lock(ioMutex);
    Transfer result;
    result.declaredBytes = entry.size;
    result.heuristic = method == MappingMethod::Contiguous && entry.deleted;
    if (entry.directory || method == MappingMethod::Metadata || method == MappingMethod::Salvage
        || !output.isWritable()) {
        result.error
            = QCoreApplication::translate("FilesystemEvidence", "Cannot export this entry.");
        return result;
    }

    // Legacy readers can share global GRUB I/O state with the main core.
    const bool legacy = !imageVolumes.at(index).deletedEntries;
    auto lockLegacy = [legacy]() -> std::optional<RCoreLocked> {
        return legacy ? std::optional<RCoreLocked>(std::in_place, Core()) : std::nullopt;
    };
    RFSFile *opened;
    {
        const auto lock = lockLegacy();
        opened = openEntry(index, entry, method);
    }
    const auto closeFile = [this, &lockLegacy](RFSFile *file) {
        const auto lock = lockLegacy();
        r_fs_close(fs, file);
        r_fs_file_free(file);
    };
    const std::unique_ptr<RFSFile, decltype(closeFile)> file(opened, closeFile);
    if (!file) {
        result.error = QCoreApplication::translate("FilesystemEvidence", "Cannot open the entry.");
        return result;
    }

    result.declaredBytes = file->size;
    quint64 available = file->size;
    bool completeMap = true;
#if R2_ABIVERSION >= 188
    if (entry.deleted || entry.version) {
        struct Plan
        {
            const Progress &progress;
            quint64 readable = 0;
            quint64 declared = 0;
            bool heuristic = false;
        } plan{progress, 0, file->size};
        const auto collect = [](const RFSRange *range, void *user) {
            auto &plan = *static_cast<Plan *>(user);
            if ((plan.progress && !plan.progress(0, 0)) || range->logical != plan.readable
                || range->size > plan.declared - plan.readable) {
                return false;
            }
            plan.readable += range->size;
            plan.heuristic |= (range->flags & R_FS_RANGE_HEURISTIC) != 0;
            return true;
        };
        const int status = r_fs_extents(file.get(), collect, &plan);
        if (!entry.version || status != R_FS_WALK_UNSUPPORTED) {
            available = plan.readable;
            completeMap = status == R_FS_WALK_COMPLETE && available == file->size;
        }
        result.conflict = (file->flags & R_FS_FILE_CONFLICT) != 0;
        result.heuristic |= plan.heuristic;
    }
#endif
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const bool cached = file->data != nullptr;
    while (result.writtenBytes < available) {
        if (progress && !progress(result.writtenBytes, available)) {
            result.cancelled = true;
            break;
        }
        const int length = int(qMin<quint64>(256 * 1024, available - result.writtenBytes));
        QByteArray bytes;
        {
            const auto lock = lockLegacy();
            bytes = readOpenFile(file.get(), result.writtenBytes, length, cached);
        }
        if (bytes.isEmpty()) {
            break;
        }
        if (output.write(bytes) != bytes.size()) {
            result.error = output.errorString();
            result.writeError = true;
            break;
        }
        hash.addData(bytes);
        result.writtenBytes += quint64(bytes.size());
    }
    result.cancelled |= progress && !progress(result.writtenBytes, available);
    result.conflict |= entry.conflict;
    if (entry.version) {
#if R2_ABIVERSION >= 188
        completeMap &= !entry.partial && !(file->flags & R_FS_FILE_PARTIAL);
        result.conflict |= (file->flags & R_FS_FILE_CONFLICT) != 0;
#endif
    }
    result.complete = !result.cancelled && !result.writeError && completeMap
                      && result.writtenBytes == result.declaredBytes;
    if (result.complete || result.writtenBytes) {
        result.sha256 = hash.result().toHex();
    }
    if (!result.complete && !result.cancelled && result.error.isEmpty()) {
        result.error
            = result.conflict
                  ? QCoreApplication::translate(
                        "FilesystemEvidence", "The data range has a live owner.")
                  : QCoreApplication::translate("FilesystemEvidence", "The file data is incomplete.");
    }
    return result;
}

FilesystemEvidence::Transfer FilesystemEvidence::exportImageRange(
    quint64 offset, quint64 length, QIODevice &output, const Progress &progress) const
{
    Transfer result;
    result.declaredBytes = length;
    if (offset >= imageSize || length > imageSize - offset || !output.isWritable()) {
        result.error = QCoreApplication::translate("FilesystemEvidence", "Invalid export range.");
        return result;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (result.writtenBytes < length) {
        if (progress && !progress(result.writtenBytes, length)) {
            result.cancelled = true;
            return result;
        }
        const int count = int(qMin<quint64>(256 * 1024, length - result.writtenBytes));
        const auto page = readImage(offset + result.writtenBytes, count);
        if (page.error || page.bytes.size() != count) {
            result.error
                = QCoreApplication::translate("FilesystemEvidence", "Cannot read the range.");
            return result;
        }
        if (output.write(page.bytes) != count) {
            result.error = output.errorString();
            result.writeError = true;
            return result;
        }
        hash.addData(page.bytes);
        result.writtenBytes += count;
    }
    result.complete = true;
    result.sha256 = hash.result().toHex();
    return result;
}
