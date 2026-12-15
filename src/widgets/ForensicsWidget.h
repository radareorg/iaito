#pragma once

#include "core/FilesystemEvidence.h"
#include "widgets/ForensicsTask.h"
#include "widgets/IaitoDockWidget.h"

#include <memory>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QPair>

class QTreeWidgetItem;
class QTemporaryDir;
class QPlainTextEdit;

namespace Ui {
class ForensicsWidget;
}

class ForensicsWidget : public IaitoDockWidget
{
    Q_OBJECT

public:
    explicit ForensicsWidget(MainWindow *main);
    ~ForensicsWidget() override;
    bool addImage(const QString &path, QString *error = nullptr);
    bool saveCaseFile(const QString &path, QString *error = nullptr) const;
    bool openCaseFile(const QString &path, QString *error = nullptr);

public slots:
    void openImage();

signals:
    void sessionHexdumpRequested(RVA address);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    static constexpr int EntryRole = Qt::UserRole + 2;
    void refreshSessionImage();
    void openImageInSession(RVA offset);
    QTreeWidgetItem *addSource(const std::shared_ptr<FilesystemEvidence> &source);
    void showEvidenceItem(QTreeWidgetItem *item);
    void showDirectory(std::function<void()> listed = {});
    void populateDirectory(const QList<FilesystemEvidence::Entry> &entries, bool readable);
    void showEntry(QTreeWidgetItem *item);
    QList<QPair<QString, QString>> entryProperties(const FilesystemEvidence::Entry &entry) const;
    void showEntryProperties(const QString &name, const QList<QPair<QString, QString>> &properties);
    void updateFilePreview();
    void updateVersionActions();
    void findVersions();
    void showVersions(const FilesystemEvidence::VersionList &result);
    void inspectVersion(QWidget *tab);
    void exportFileVersion();
    void showNamedStreams();
    void displayFilePage(
        QPlainTextEdit *view,
        const FilesystemEvidence::FilePage &page,
        quint64 offset,
        bool image,
        bool hex);
    void updateExtents();
    void displayExtents(
        const FilesystemEvidence::Mapping &mapping,
        bool deleted,
        bool recovery,
        bool salvage = false);
    void checkRecovery(FilesystemEvidence::MappingMethod method);
    void exportSelected(FilesystemEvidence::MappingMethod method);
    void exportEntries(
        const QList<FilesystemEvidence::Entry> &entries, FilesystemEvidence::MappingMethod method);
    void dragSelectedFiles();
    void startJob(const QString &title, ForensicsTask::Action work, std::function<void()> done);
    QList<FilesystemEvidence::Entry> selectedFiles() const;
    void findOwners();
    void scanAllocation();
    void updateSearchControls();
    void searchVolume();
    void showSearchResults(const FilesystemEvidence::SearchResult &result);
    void activateSearchHit(QTreeWidgetItem *item);
    void exportSearchHit(bool recoverPng);
    void openSearchPath(const FilesystemEvidence::SearchHit &hit, quint64 id = UT64_MAX);
    void openRecordBookmark(FilesystemEvidence::DirectoryView view, quint64 id, quint64 owner);
    bool selectRecord(quint64 id);
    void bookmarkEntry();
    void bookmarkRange();
    void addBookmark(QJsonObject bookmark);
    void showBookmarks();
    void activateBookmark(QTreeWidgetItem *item);
    void openCase();
    void saveCase();
    void exportCase();
    void verifySource(int index, std::function<void(const QByteArray &)> done = {});
    QByteArray recordedHash(const QString &path) const;
    QByteArray verifiedHash(const QString &path) const;
    void recordCaseEvent(const QString &action, const QJsonObject &details);
    QJsonObject caseDocument() const;
    void goToImageOffset(quint64 offset);
    void filterEntries(const QString &filter);

    std::unique_ptr<Ui::ForensicsWidget> ui;
    QList<std::shared_ptr<FilesystemEvidence>> sources;
    int sessionSourceIndex = -1;
    bool sessionRefreshPending = false;
    int sourceIndex = -1;
    int volumeIndex = -1;
    QList<FilesystemEvidence::Entry> directories;
    QString volumeProperties;
    std::optional<FilesystemEvidence::Entry> activeVersion;
    quint64 fileOffset = 0;
    quint64 imageOffset = 0;
    QSharedPointer<ForensicsTask> job;
    QList<std::shared_ptr<QTemporaryDir>> dragDirectories;
    QList<QByteArray> dragSelection;
    QStringList draggedPaths;
    QJsonArray caseSources;
    QJsonArray bookmarks;
    QJsonArray caseEvents;
    QHash<QString, QDateTime> verifiedSourceTimes;
    QString casePath;
    bool caseDirty = false;
};
