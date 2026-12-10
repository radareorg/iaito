#pragma once

#include "core/IaitoCommon.h"

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <QList>
#include <QMetaType>

class IaitoCore;
class QIODevice;

class FilesystemEvidence
{
public:
    enum class DirectoryView { Live, All, Deleted, FreeInodes, DeletedRecords };
    enum class MappingMethod { Metadata, Retained, Contiguous, Salvage };
    enum class WalkStatus { Unsupported, Error, Stopped, Partial, Complete };
    enum class SearchKind { Name, Text, Hex, Signature };
    enum RangeFlag {
        Free = 1,
        Allocated = 2,
        Orphan = 4,
        Bad = 8,
        Unknown = 16,
        Heuristic = 32,
        Sparse = 64,
        Unwritten = 128,
    };

    struct Range
    {
        quint64 logical;
        quint64 physical;
        quint64 length;
        quint32 flags;
    };

    struct Mapping
    {
        QList<Range> ranges;
        WalkStatus status = WalkStatus::Unsupported;
        quint64 declaredBytes = 0;
        bool partial = false;
        bool conflict = false;
        bool heuristic = false;
    };

    struct Volume
    {
        QString partition;
        QString filesystem;
        QByteArray mount;
        quint64 start;
        quint64 length;
        bool deletedEntries = false;
        bool fileExtents = false;
        bool allocationRanges = false;
        bool unwrittenRanges = false;
        bool deletedRecords = false;
        bool namedStreams = false;
        bool fileVersions = false;
        quint32 bank = 0;
        bool mountedInSession = false;
    };

    struct Version
    {
        enum class Match { Identity, Object, Path };

        QString source;
        QString name;
        QString mountOptions;
        quint64 id = UT64_MAX;
        quint64 objectId = UT64_MAX;
        quint64 generation = UT64_MAX;
        quint64 transaction = UT64_MAX;
        quint64 size = 0;
        quint32 flags = 0;
        Match match = Match::Object;
        bool canOpen() const
        {
#if R2_ABIVERSION >= 197
            return ref.mount_id != 0;
#else
            return false;
#endif
        }

    private:
        friend class FilesystemEvidence;
#if R2_ABIVERSION >= 197
        RFSVersionRef ref{};
#endif
    };

    struct VersionList
    {
        QList<Version> versions;
        WalkStatus status = WalkStatus::Unsupported;
        bool limited = false;
    };

    struct Entry
    {
        QString name;
        QByteArray path;
        quint64 size = 0;
        bool directory = false;
        char type = 0;
        quint64 id = UT64_MAX;
        quint64 firstOffset = UT64_MAX;
        quint64 modified = 0;
        quint32 owner = 0;
        quint32 group = 0;
        quint32 mode = 0;
        bool deleted = false;
        bool inferredName = false;
        bool conflict = false;
        bool partial = false;
        bool namedStream = false;
        std::optional<Version> version;
    };

    struct FilePage
    {
        QByteArray bytes;
        quint64 size = 0;
        quint64 firstOffset = UT64_MAX;
        bool opened = false;
        bool error = false;
    };

    struct Transfer
    {
        quint64 declaredBytes = 0;
        quint64 writtenBytes = 0;
        QByteArray sha256;
        QString error;
        bool complete = false;
        bool conflict = false;
        bool heuristic = false;
        bool cancelled = false;
        bool writeError = false;
    };

    struct SearchHit
    {
        QString match;
        quint64 offset = UT64_MAX;
        quint64 length = 0;
        quint64 rangeRemaining = 0;
        quint32 flags = 0;
        bool deleted = false;
        QByteArray path;
    };

    struct SearchResult
    {
        QList<SearchHit> hits;
        WalkStatus status = WalkStatus::Unsupported;
        QString error;
        bool limited = false;
    };

    using Progress = std::function<bool(quint64 done, quint64 total)>;

    ~FilesystemEvidence();
    const QString &path() const { return imagePath; }
    quint64 size() const { return imageSize; }
    bool isSessionImage() const { return bool(sessionImage); }
    const QList<Volume> &volumes() const { return imageVolumes; }
    QString volumeDetails(int index) const;
    QList<Entry> listDirectory(
        int index,
        const QByteArray &path,
        bool *readable,
        DirectoryView view = DirectoryView::Live,
        quint64 directoryId = UT64_MAX) const;
    VersionList listVersions(int index, const Entry &entry, const Progress &progress = {}) const;
    static Entry versionEntry(const Entry &entry, const Version &version);
    // A zero limit returns the file metadata without reading its contents.
    FilePage readFile(int index, const Entry &entry, quint64 offset, int limit) const;
    FilePage readImage(quint64 offset, int limit) const;
    QByteArray imageSha256(const Progress &progress = {}) const;
    quint64 validatedPngLength(const SearchHit &hit, const Progress &progress = {}) const;
    Mapping fileMapping(
        int index, const Entry &entry, MappingMethod method, const Progress &progress = {}) const;
    Mapping allocationMapping(int index, quint32 states, const Progress &progress = {}) const;
    SearchResult search(
        int index,
        SearchKind kind,
        quint32 scope,
        const QString &term,
        const Progress &progress) const;
    QStringList findOwners(int index, quint64 offset, bool deleted) const;
    Transfer exportFile(
        int index,
        const Entry &entry,
        MappingMethod method,
        QIODevice &output,
        const Progress &progress = {}) const;
    Transfer exportImageRange(
        quint64 offset, quint64 length, QIODevice &output, const Progress &progress = {}) const;

private:
    friend class IaitoCore;
    struct SessionImage;
    struct MappedImage;
    explicit FilesystemEvidence(const QString &path);
    bool open(QString *error);
    bool openSession();
    void discoverVolumes();
    bool addPartitions(const char *scheme, bool logicalOnly = false);
    void addVolume(
        const QString &name,
        quint64 start,
        quint64 length,
        const QByteArray &filesystem = {},
        const QByteArray &options = {});
    bool selectVolume(const Volume &volume) const;
    RFSFile *openEntry(int index, const Entry &entry, MappingMethod method) const;
    QByteArray readOpenFile(RFSFile *file, quint64 offset, int request, bool cached) const;
    int readImageAt(quint64 offset, ut8 *buffer, int length) const;
    SearchResult findNames(int index, const QString &pattern, const Progress &progress) const;

    QString imagePath;
    QByteArray descriptorUri;
    std::unique_ptr<SessionImage> sessionImage;
    quint64 imageSize = 0;
    QList<Volume> imageVolumes;
    mutable std::mutex ioMutex;
    RIO *io = nullptr;
    RFS *fs = nullptr;
};

Q_DECLARE_METATYPE(FilesystemEvidence::Entry)
Q_DECLARE_METATYPE(FilesystemEvidence::SearchHit)
Q_DECLARE_METATYPE(FilesystemEvidence::Version)
