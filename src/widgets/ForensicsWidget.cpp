#include "widgets/ForensicsWidget.h"
#include "common/FileDialog.h"
#include "core/FilesystemEvidence.h"
#include "core/Iaito.h"
#include "ui_ForensicsWidget.h"

#include <algorithm>
#include <limits>
#include <utility>
#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QMimeData>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStyle>
#include <QTemporaryDir>
#include <QTemporaryFile>

namespace {
constexpr int VolumeRole = Qt::UserRole + 1;
constexpr int ImageOffsetRole = Qt::UserRole + 3;
constexpr int SearchHitRole = Qt::UserRole + 4;
constexpr int ByteSizeRole = Qt::UserRole + 5;
constexpr int PageBytes = 4096;

class EvidenceEntryItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        if (treeWidget()->sortColumn() == 1) {
            return data(1, ByteSizeRole).toULongLong() < other.data(1, ByteSizeRole).toULongLong();
        }
        return QTreeWidgetItem::operator<(other);
    }
};

QString byteCount(quint64 size)
{
    return QCoreApplication::translate("ForensicsWidget", "%1 bytes").arg(QLocale().toString(size));
}

QString entryTypeName(char type)
{
    using Widget = ForensicsWidget;
    switch (type) {
    case 'd':
        return Widget::tr("Folder");
    case 'f':
    case 'r':
        return Widget::tr("File");
    case 'l':
    case 'D':
    case 'R':
    case 'S':
    case 'B':
    case 'C':
        return Widget::tr("Symbolic link");
    case 'b':
        return Widget::tr("Block device");
    case 'c':
        return Widget::tr("Character device");
    case 's':
        return Widget::tr("Special entry");
    case 'm':
        return Widget::tr("Mount");
    default:
        return Widget::tr("Unknown");
    }
}

QString hexPage(const QByteArray &bytes, quint64 offset)
{
    QString output;
    for (int i = 0; i < bytes.size(); i += 16) {
        const auto row = bytes.mid(i, 16);
        output += RAddressString(offset + i) + QStringLiteral("   ");
        output += QString::fromLatin1(row.toHex(' ')).leftJustified(47);
        output += QStringLiteral("   ");
        for (unsigned char byte : row) {
            output += QLatin1Char(byte >= 32 && byte <= 126 ? char(byte) : '.');
        }
        output += QLatin1Char('\n');
    }
    return output;
}

QString extentState(quint32 flags)
{
    using Range = FilesystemEvidence;
    const auto translate = [](const char *text) {
        return QCoreApplication::translate("ForensicsWidget", text);
    };
    if (flags & Range::Sparse) {
        return translate(QT_TRANSLATE_NOOP("ForensicsWidget", "Sparse hole"));
    }
    if (flags & Range::Unwritten) {
        return translate(QT_TRANSLATE_NOOP("ForensicsWidget", "Unwritten"));
    }
    if (flags & Range::Heuristic) {
        return translate(QT_TRANSLATE_NOOP("ForensicsWidget", "Heuristic"));
    }
    if (flags & Range::Free) {
        return translate(QT_TRANSLATE_NOOP("ForensicsWidget", "Free"));
    }
    if (flags & Range::Allocated) {
        return translate(QT_TRANSLATE_NOOP("ForensicsWidget", "Allocated"));
    }
    return {};
}

QString versionSource(const QString &source)
{
    using Widget = ForensicsWidget;
    if (source == QLatin1String("current")) {
        return Widget::tr("Current");
    }
    if (source == QLatin1String("snapshot")) {
        return Widget::tr("Snapshot");
    }
    if (source == QLatin1String("backup")) {
        return Widget::tr("Backup root");
    }
    if (source == QLatin1String("journal")) {
        return Widget::tr("Journal");
    }
    if (source == QLatin1String("catalog")) {
        return Widget::tr("Catalog");
    }
    return source;
}

QString versionMatch(FilesystemEvidence::Version::Match match)
{
    using Match = FilesystemEvidence::Version::Match;
    using Widget = ForensicsWidget;
    switch (match) {
    case Match::Identity:
        return Widget::tr("Identity");
    case Match::Object:
        return Widget::tr("Object ID");
    case Match::Path:
        return Widget::tr("Path only");
    }
    return {};
}

bool supportsVersions(
    const FilesystemEvidence::Volume &volume, const FilesystemEvidence::Entry &entry)
{
    return volume.fileVersions && !entry.directory && !entry.namedStream
           && (entry.type == 'f' || entry.type == R_FS_FILE_TYPE_REGULAR);
}

FilesystemEvidence::Entry namedStreamsDirectory(FilesystemEvidence::Entry entry, bool directoryById)
{
    entry.path += "/..namedfork";
    if (entry.directory && !directoryById) {
        entry.id = UT64_MAX;
    }
    entry.directory = true;
    return entry;
}
} // namespace

ForensicsWidget::ForensicsWidget(MainWindow *main)
    : IaitoDockWidget(main)
    , ui(new Ui::ForensicsWidget)
{
    setObjectName(QStringLiteral("ForensicsWidget"));
    setWindowTitle(tr("Forensics"));
    auto *contents = new QWidget(this);
    ui->setupUi(contents);
    setWidget(contents);
    ui->layout->setStretch(1, 1);
    setAcceptDrops(true);
    ui->entries->setDragHandler([this]() { dragSelectedFiles(); });
    ui->workspace->setStretchFactor(1, 1);
    ui->workspace->setSizes({230, 680});
    ui->inspection->setStretchFactor(0, 2);
    ui->inspection->setStretchFactor(1, 1);
    ui->entries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < ui->entries->columnCount(); ++column) {
        ui->entries->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    ui->entries->header()->setStretchLastSection(false);
    ui->entries->setSortingEnabled(true);
    ui->entries->sortByColumn(0, Qt::AscendingOrder);
    ui->up->setEnabled(false);
    ui->visibleEntries->setEnabled(false);
    ui->up->setIcon(style()->standardIcon(QStyle::SP_ArrowUp));
    ui->openImage->setIcon(style()->standardIcon(QStyle::SP_DialogOpenButton));
    const auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    ui->fileText->setFont(mono);
    ui->fileHex->setFont(mono);
    ui->imageHex->setFont(mono);
    ui->versionBanner->hide();
    const int versionTab = ui->inspector->indexOf(ui->versionPage);
    ui->inspector->setTabEnabled(versionTab, false);
#if R2_ABIVERSION < 195
    ui->inspector->removeTab(versionTab);
#endif
    ui->versions->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui->versions->header()->setStretchLastSection(false);
    for (int column = 1; column < ui->versions->columnCount(); ++column) {
        ui->versions->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    connect(ui->findVersions, &QPushButton::clicked, this, &ForensicsWidget::findVersions);
    connect(
        ui->versions,
        &QTreeWidget::currentItemChanged,
        this,
        &ForensicsWidget::updateVersionActions);
    connect(ui->previewVersion, &QPushButton::clicked, this, [this]() {
        inspectVersion(ui->fileHexPage);
    });
    connect(ui->versions, &QTreeWidget::itemActivated, this, [this]() {
        inspectVersion(ui->fileHexPage);
    });
    connect(ui->versionExtents, &QPushButton::clicked, this, [this]() {
        inspectVersion(ui->extentPage);
    });
    connect(ui->exportVersion, &QPushButton::clicked, this, &ForensicsWidget::exportFileVersion);
    connect(ui->returnToEntry, &QPushButton::clicked, this, [this]() {
        activeVersion.reset();
        fileOffset = 0;
        updateFilePreview();
        updateExtents();
    });
    updateVersionActions();
    ui->progressPanel->hide();
    ui->exportFiles->setEnabled(false);
    ui->previousPage->setIcon(style()->standardIcon(QStyle::SP_ArrowLeft));
    ui->nextPage->setIcon(style()->standardIcon(QStyle::SP_ArrowRight));
    connect(ui->openImage, &QPushButton::clicked, this, &ForensicsWidget::openImage);
    connect(ui->openInSession, &QPushButton::clicked, this, [this]() {
        if (sourceIndex >= 0) {
            openImageInSession(imageOffset < sources.at(sourceIndex)->size() ? imageOffset : 0);
        }
    });
    connect(
        this,
        &IaitoDockWidget::becameVisibleToUser,
        this,
        &ForensicsWidget::refreshSessionImage,
        Qt::QueuedConnection);
    connect(Core(), &IaitoCore::refreshAll, this, &ForensicsWidget::refreshSessionImage);
    connect(Core(), &IaitoCore::filesystemMountsChanged, this, &ForensicsWidget::refreshSessionImage);
    connect(ui->filter, &QLineEdit::textChanged, this, &ForensicsWidget::filterEntries);
    connect(ui->evidence, &QTreeWidget::currentItemChanged, this, &ForensicsWidget::showEvidenceItem);
    connect(ui->entries, &QTreeWidget::currentItemChanged, this, &ForensicsWidget::showEntry);
    connect(ui->inspector, &QTabWidget::currentChanged, this, [this]() {
        updateFilePreview();
        updateExtents();
    });
    connect(ui->previousPage, &QToolButton::clicked, this, [this]() {
        auto &offset = ui->inspector->currentWidget() == ui->imageHexPage ? imageOffset
                                                                          : fileOffset;
        offset = offset > PageBytes ? offset - PageBytes : 0;
        updateFilePreview();
    });
    connect(ui->nextPage, &QToolButton::clicked, this, [this]() {
        auto &offset = ui->inspector->currentWidget() == ui->imageHexPage ? imageOffset
                                                                          : fileOffset;
        offset += PageBytes;
        updateFilePreview();
    });
    connect(ui->fileOffset, &QLineEdit::returnPressed, this, [this]() {
        bool ok;
        const quint64 offset = ui->fileOffset->text().trimmed().toULongLong(&ok, 0);
        if (ok) {
            (ui->inspector->currentWidget() == ui->imageHexPage ? imageOffset : fileOffset) = offset;
            updateFilePreview();
        } else {
            ui->filePageStatus->setText(tr("Enter a decimal or hexadecimal offset."));
        }
    });
    connect(ui->findOwners, &QPushButton::clicked, this, &ForensicsWidget::findOwners);
    connect(ui->owners, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const int volume = item->data(0, VolumeRole).toInt();
        const auto hit = item->data(0, SearchHitRole).value<FilesystemEvidence::SearchHit>();
        ui->evidence->setCurrentItem(ui->evidence->topLevelItem(sourceIndex)->child(volume));
        openSearchPath(hit);
    });
    connect(ui->bookmarkOffset, &QPushButton::clicked, this, &ForensicsWidget::bookmarkRange);
    connect(ui->openCase, &QPushButton::clicked, this, &ForensicsWidget::openCase);
    connect(ui->saveCase, &QPushButton::clicked, this, &ForensicsWidget::saveCase);
    connect(ui->exportCase, &QPushButton::clicked, this, &ForensicsWidget::exportCase);
    connect(ui->verifySource, &QPushButton::clicked, this, [this]() { verifySource(sourceIndex); });
    connect(ui->bookmarks, &QTreeWidget::itemActivated, this, &ForensicsWidget::activateBookmark);
    ui->verifySource->setEnabled(false);
    ui->bookmarks->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    ui->bookmarks->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    connect(
        ui->allocation,
        &FilesystemAllocationView::scanRequested,
        this,
        &ForensicsWidget::scanAllocation);
    connect(
        ui->allocation,
        &FilesystemAllocationView::imageOffsetActivated,
        this,
        &ForensicsWidget::goToImageOffset);
    using SearchKind = FilesystemEvidence::SearchKind;
    ui->searchKind->addItem(tr("File name"), int(SearchKind::Name));
    ui->searchKind->addItem(tr("Text bytes"), int(SearchKind::Text));
    ui->searchKind->addItem(tr("Hex bytes"), int(SearchKind::Hex));
    ui->searchKind->addItem(tr("File signatures"), int(SearchKind::Signature));
    ui->searchScope->addItem(tr("Whole volume"), 0);
    ui->searchResults->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui->searchResults->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    ui->searchResults->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    ui->searchResults->header()->setStretchLastSection(false);
    ui->exportHit->setEnabled(false);
    ui->recoverPng->hide();
    updateSearchControls();
    connect(
        ui->searchKind,
        QOverload<int>::of(&QComboBox::currentIndexChanged),
        this,
        &ForensicsWidget::updateSearchControls);
    connect(ui->runSearch, &QPushButton::clicked, this, &ForensicsWidget::searchVolume);
    connect(ui->searchTerm, &QLineEdit::returnPressed, this, &ForensicsWidget::searchVolume);
    connect(ui->searchResults, &QTreeWidget::itemActivated, this, &ForensicsWidget::activateSearchHit);
    connect(ui->searchResults, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        const auto hit = item ? item->data(0, SearchHitRole).value<FilesystemEvidence::SearchHit>()
                              : FilesystemEvidence::SearchHit();
        ui->exportHit->setEnabled(hit.offset != UT64_MAX);
        ui->recoverPng->setVisible(
            hit.offset != UT64_MAX && hit.match == QLatin1String("PNG") && hit.length == 8);
    });
    connect(ui->exportHit, &QPushButton::clicked, this, [this]() { exportSearchHit(false); });
    connect(ui->recoverPng, &QPushButton::clicked, this, [this]() { exportSearchHit(true); });
    using Method = FilesystemEvidence::MappingMethod;
    connect(ui->exportFiles, &QPushButton::clicked, this, [this]() {
        exportSelected(Method::Retained);
    });
    connect(ui->entries, &QTreeWidget::itemSelectionChanged, this, [this]() {
        ui->exportFiles->setEnabled(!job && !selectedFiles().isEmpty());
    });
    connect(ui->cancelJob, &QPushButton::clicked, this, [this]() {
        if (job) {
            job->interrupt();
            ui->cancelJob->setEnabled(false);
            ui->progressLabel->setText(tr("Cancelling…"));
        }
    });
    connect(ui->entries, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        auto *item = ui->entries->itemAt(pos);
        if (!item) {
            return;
        }
        if (!item->isSelected()) {
            ui->entries->clearSelection();
            ui->entries->setCurrentItem(item);
        } else {
            ui->entries->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
        }
        QMenu menu(this);
        auto *exportAction = menu.addAction(tr("Export Selected…"));
        exportAction->setEnabled(!selectedFiles().isEmpty());
        connect(exportAction, &QAction::triggered, this, [this]() {
            exportSelected(Method::Retained);
        });
        menu.addAction(tr("Bookmark Entry…"), this, &ForensicsWidget::bookmarkEntry);
        const auto entry = item->data(0, EntryRole).value<FilesystemEvidence::Entry>();
        const auto &volume = sources.at(sourceIndex)->volumes().at(volumeIndex);
        if (supportsVersions(volume, entry)) {
            menu.addAction(tr("Find Versions"), this, &ForensicsWidget::findVersions);
        }
        if (volume.namedStreams && !entry.namedStream
            && (!entry.directory || !entry.deleted || volume.filesystem == QLatin1String("ntfs"))) {
            menu.addAction(tr("Browse Named Streams"), this, &ForensicsWidget::showNamedStreams);
        }
#if R2_ABIVERSION >= 188
        if (entry.deleted && !entry.directory) {
            auto *preview = menu.addAction(tr("Preview Recovery"));
            connect(preview, &QAction::triggered, this, [this]() {
                checkRecovery(Method::Retained);
            });
            if (volume.filesystem == QLatin1String("fat")
                || volume.filesystem == QLatin1String("ext2")) {
                menu.addAction(tr("Preview Contiguous Estimate"), this, [this]() {
                    checkRecovery(Method::Contiguous);
                });
                menu.addAction(tr("Export Contiguous Estimate…"), this, [this]() {
                    exportSelected(Method::Contiguous);
                });
            }
#if R2_ABIVERSION >= 190
            if (volume.filesystem != QLatin1String("fat")) {
                menu.addAction(tr("Map Salvageable Extents"), this, [this]() {
                    checkRecovery(Method::Salvage);
                });
            }
#endif
        }
#endif
        if (entry.firstOffset < sources.at(sourceIndex)->size()) {
            menu.addAction(tr("Show in Image Hex"), this, [this, entry]() {
                goToImageOffset(entry.firstOffset);
            });
            menu.addAction(tr("Open in Hexdump"), this, [this, entry]() {
                openImageInSession(entry.firstOffset);
            });
        }
        menu.addSeparator();
        menu.addAction(
            tr("Properties…"), this, [this, name = entry.name, fields = entryProperties(entry)]() {
                showEntryProperties(name, fields);
            });
        menu.exec(ui->entries->viewport()->mapToGlobal(pos));
    });
    connect(ui->extents, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const QVariant offset = item->data(0, ImageOffsetRole);
        if (offset.isValid()) {
            goToImageOffset(offset.toULongLong());
        }
    });
    connect(ui->visibleEntries, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        directories.clear();
        showDirectory();
    });
    connect(ui->up, &QToolButton::clicked, this, [this]() {
        if (!directories.isEmpty()) {
            directories.removeLast();
            showDirectory();
        }
    });
    connect(ui->entries, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        using View = FilesystemEvidence::DirectoryView;
        const auto entry = item->data(0, EntryRole).value<FilesystemEvidence::Entry>();
        if (entry.directory && View(ui->visibleEntries->currentData().toInt()) != View::FreeInodes) {
            directories.append(entry);
            showDirectory();
        }
    });
}

ForensicsWidget::~ForensicsWidget()
{
    if (job) {
        job->interrupt();
    }
}

void ForensicsWidget::openImage()
{
    if (job) {
        return;
    }
    const QString path = Iaito::getOpenFileName(this, tr("Add Image"), {});
    if (!path.isEmpty()) {
        QString error;
        if (!addImage(path, &error)) {
            QMessageBox::warning(this, tr("Add Image"), error);
        }
    }
}

void ForensicsWidget::openImageInSession(RVA offset)
{
    if (job || sourceIndex < 0) {
        return;
    }
    const auto source = sources.at(sourceIndex);
    const RVA address = Core()->mapFilesystemEvidence(*source, offset);
    if (address == RVA_INVALID) {
        ui->status->setText(tr("Could not open the image in the current radare2 session."));
        return;
    }
    Core()->seek(address);
    Core()->triggerRefreshAll();
    ui->status->setText(tr("Image offset %1 opened at session address %2.")
                            .arg(RAddressString(offset), RAddressString(address)));
    emit sessionHexdumpRequested(address);
}

bool ForensicsWidget::addImage(const QString &path, QString *error)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    for (int i = 0; i < sources.size(); ++i) {
        if (i != sessionSourceIndex && sources.at(i)->path() == canonical) {
            auto *image = ui->evidence->topLevelItem(i);
            ui->evidence->setCurrentItem(image->childCount() == 1 ? image->child(0) : image);
            return true;
        }
    }
    auto source = Core()->openFilesystemEvidence(path, error);
    if (!source) {
        return false;
    }
    auto *image = addSource(source);
    ui->evidence->setCurrentItem(image->childCount() == 1 ? image->child(0) : image);
    return true;
}

void ForensicsWidget::refreshSessionImage()
{
    if (!isVisibleToUser()) {
        return;
    }
    if (job) {
        sessionRefreshPending = true;
        return;
    }
    sessionRefreshPending = false;
    const auto previous = sessionSourceIndex < 0 ? nullptr : sources.at(sessionSourceIndex);
    const auto source = Core()->openSessionFilesystemEvidence(previous);
    if (source == previous) {
        return;
    }

    auto *selection = sourceIndex != sessionSourceIndex ? ui->evidence->currentItem() : nullptr;
    const bool keepSelection = selection != nullptr;
    {
        const QSignalBlocker blockEvidence(ui->evidence);
        if (sessionSourceIndex >= 0) {
            delete ui->evidence->takeTopLevelItem(sessionSourceIndex);
            sources.removeAt(sessionSourceIndex);
            sessionSourceIndex = -1;
        }
        if (source) {
            sessionSourceIndex = int(sources.size());
            auto *image = addSource(source);
            if (!selection) {
                selection = image->childCount() == 1 ? image->child(0) : image;
                for (int i = 0; i < image->childCount(); ++i) {
                    const auto &volume = source->volumes().at(i);
                    if (volume.mountedInSession && !volume.mount.isEmpty()) {
                        selection = image->child(i);
                        break;
                    }
                }
            }
        }
        if (!selection && !sources.isEmpty()) {
            auto *image = ui->evidence->topLevelItem(0);
            selection = image->childCount() == 1 ? image->child(0) : image;
        }
        ui->evidence->setCurrentItem(selection);
    }
    if (keepSelection) {
        auto *image = selection->parent() ? selection->parent() : selection;
        sourceIndex = ui->evidence->indexOfTopLevelItem(image);
    } else {
        showEvidenceItem(selection);
    }
}

QTreeWidgetItem *ForensicsWidget::addSource(const std::shared_ptr<FilesystemEvidence> &source)
{
    sources.append(source);
    bool recorded = false;
    for (const auto &item : std::as_const(caseSources)) {
        if (item.toObject()["path"].toString() == source->path()) {
            recorded = true;
            break;
        }
    }
    if (!recorded) {
        caseSources.append(
            QJsonObject{{"path", source->path()}, {"size", QString::number(source->size())}});
        recordCaseEvent("sourceOpened", {{"image", source->path()}});
    }
    QString name = QFileInfo(source->path()).fileName();
    if (source->isSessionImage()) {
        name = tr("%1 (current session)").arg(name.isEmpty() ? source->path() : name);
    }
    auto *image = new QTreeWidgetItem(ui->evidence, {name});
    auto imageFont = image->font(0);
    imageFont.setBold(true);
    image->setFont(0, imageFont);
    image->setIcon(0, style()->standardIcon(QStyle::SP_DriveHDIcon));
    image->setToolTip(0, source->path());
    const auto &volumes = source->volumes();
    for (int i = 0; i < volumes.size(); ++i) {
        const auto &volume = volumes.at(i);
        const auto label = volume.filesystem.isEmpty()
                               ? volume.partition
                               : tr("%1 · %2").arg(volume.partition, volume.filesystem.toUpper());
        auto *item = new QTreeWidgetItem(image, {label});
        item->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
        item->setData(0, VolumeRole, i);
        item->setToolTip(0, tr("%1 at %2").arg(volume.filesystem, RAddressString(volume.start)));
    }
    image->setExpanded(true);
    return image;
}

void ForensicsWidget::dragEnterEvent(QDragEnterEvent *event)
{
    if (job || !event->mimeData()->hasUrls()) {
        return;
    }
    const auto urls = event->mimeData()->urls();
    if (std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) {
            return url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile();
        })) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
}

void ForensicsWidget::dropEvent(QDropEvent *event)
{
    if (job) {
        return;
    }
    bool opened = false;
    QString error;
    for (const auto &url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            opened |= addImage(url.toLocalFile(), &error);
        }
    }
    if (!error.isEmpty()) {
        ui->status->setText(error);
    }
    if (opened) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
}

void ForensicsWidget::showEvidenceItem(QTreeWidgetItem *item)
{
    auto *image = item && item->parent() ? item->parent() : item;
    sourceIndex = image ? ui->evidence->indexOfTopLevelItem(image) : -1;
    ui->verifySource->setEnabled(item != nullptr);
    const auto source = item ? sources.at(sourceIndex) : nullptr;
    ui->openInSession->setEnabled(source && !job);
    const QVariant selectedVolume = item ? item->data(0, VolumeRole) : QVariant();
    volumeIndex = selectedVolume.isValid() ? selectedVolume.toInt() : -1;
    ui->allocation->setVolume(volumeIndex >= 0 ? &source->volumes().at(volumeIndex) : nullptr);
    ui->searchScope->clear();
    ui->searchScope->addItem(tr("Whole volume"), 0);
    ui->searchResults->clear();
    imageOffset = volumeIndex >= 0 ? source->volumes().at(volumeIndex).start : 0;
    ui->owners->clear();
    const QSignalBlocker blockViewSignals(ui->visibleEntries);
    ui->visibleEntries->clear();
    using View = FilesystemEvidence::DirectoryView;
    ui->visibleEntries->addItem(tr("Live entries"), int(View::Live));
    ui->visibleEntries->setEnabled(false);
    QStringList details;
    if (source) {
        details << source->path() << byteCount(source->size())
                << (source->isSessionImage() ? tr("Read-only access to the current radare2 image")
                                             : tr("Read-only image"));
    }
    if (volumeIndex >= 0) {
        const auto &volume = source->volumes().at(volumeIndex);
        if (volume.allocationRanges) {
            ui->searchScope->addItem(tr("Free space"), uint(FilesystemEvidence::Free));
            ui->searchScope->addItem(tr("Orphan space"), uint(FilesystemEvidence::Orphan));
        }
        if (volume.unwrittenRanges) {
            ui->searchScope->addItem(tr("Unwritten extents"), uint(FilesystemEvidence::Unwritten));
        }
        if (volume.deletedEntries) {
            ui->visibleEntries->addItem(tr("Live and deleted"), int(View::All));
            ui->visibleEntries->addItem(tr("Deleted entries"), int(View::Deleted));
            if (volume.filesystem == QLatin1String("ext2")) {
                ui->visibleEntries->addItem(tr("Free inodes"), int(View::FreeInodes));
            }
            if (volume.deletedRecords) {
                ui->visibleEntries->addItem(tr("Deleted records by ID"), int(View::DeletedRecords));
            }
            ui->visibleEntries->setEnabled(true);
        }
        details << QString() << tr("Partition  %1").arg(volume.partition)
                << tr("Start  %1").arg(RAddressString(volume.start))
                << tr("Length  %1").arg(byteCount(volume.length))
                << tr("Filesystem  %1")
                       .arg(volume.filesystem.isEmpty() ? tr("Unknown") : volume.filesystem);
        const QString volumeDetails = source->volumeDetails(volumeIndex);
        if (!volumeDetails.isEmpty()) {
            details << QString() << volumeDetails.trimmed();
        }
    }
    updateSearchControls();
    volumeProperties = details.join(QLatin1Char('\n'));
    directories.clear();
    showDirectory();
}

void ForensicsWidget::showDirectory(std::function<void()> listed)
{
    const auto directory = directories.isEmpty() ? FilesystemEvidence::Entry() : directories.last();
    const auto &path = directory.path;
    ui->entries->clear();
    showEntry(nullptr);
    ui->up->setEnabled(!path.isEmpty());
    ui->location->setText(path.isEmpty() ? QStringLiteral("/") : QString::fromUtf8(path));
    if (volumeIndex < 0) {
        ui->status->setText(
            sourceIndex >= 0 ? tr("Select a volume to browse its filesystem.")
                             : tr("Open or mount a disk image in radare2 to inspect its volumes."));
        return;
    }
    const auto &source = sources.at(sourceIndex);
    bool readable;
    using View = FilesystemEvidence::DirectoryView;
    auto view = View(ui->visibleEntries->currentData().toInt());
    if (view == View::FreeInodes || (view == View::DeletedRecords && path.isEmpty())) {
        struct Listing
        {
            QList<FilesystemEvidence::Entry> entries;
            bool readable = false;
            bool cancelled = false;
        };
        const auto results = std::make_shared<Listing>();
        const int index = volumeIndex;
        startJob(
            view == View::FreeInodes ? tr("Scanning free inodes…") : tr("Scanning deleted records…"),
            [source, index, view, results](ForensicsTask &task) {
                if (!task.cancelled()) {
                    results->entries = source->listDirectory(index, {}, &results->readable, view);
                }
                results->cancelled = task.cancelled();
            },
            [this, results, listed = std::move(listed)]() {
                if (!results->cancelled) {
                    populateDirectory(results->entries, results->readable);
                    if (listed) {
                        listed();
                    }
                }
            });
        return;
    }
    if (view == View::DeletedRecords) {
        view = View::Deleted;
    }
    const auto entries = source->listDirectory(volumeIndex, path, &readable, view, directory.id);
    populateDirectory(entries, readable);
    if (listed) {
        listed();
    }
}

void ForensicsWidget::populateDirectory(
    const QList<FilesystemEvidence::Entry> &entries, bool readable)
{
    for (const auto &entry : entries) {
        const QString status = entry.conflict       ? tr("Conflict")
                               : entry.inferredName ? tr("Inferred")
                               : entry.partial      ? tr("Partial")
                                                    : QString();
        auto *item = new EvidenceEntryItem(
            ui->entries,
            {entry.name,
             entry.directory                    ? QString()
             : entry.type == 's' && !entry.size ? QStringLiteral("—")
                                                : QLocale().toString(entry.size),
             entryTypeName(entry.type),
             entry.deleted ? tr("Yes") : tr("No"),
             status});
        item->setData(1, ByteSizeRole, QVariant::fromValue(entry.size));
        item->setIcon(
            0, style()->standardIcon(entry.directory ? QStyle::SP_DirIcon : QStyle::SP_FileIcon));
        item->setData(0, EntryRole, QVariant::fromValue(entry));
    }
    ui->status->setText(
        readable
            ? (entries.size() == 1 ? tr("1 entry") : tr("%n entries", nullptr, int(entries.size())))
            : tr("The selected filesystem directory is unavailable."));
    filterEntries(ui->filter->text());
}

void ForensicsWidget::showEntry(QTreeWidgetItem *item)
{
    fileOffset = 0;
    activeVersion.reset();
    ui->versions->clear();
    QString details = volumeProperties;
    if (item) {
        auto entry = item->data(0, EntryRole).value<FilesystemEvidence::Entry>();
        if (!entry.directory && !entry.deleted && (entry.firstOffset == UT64_MAX || !entry.size)) {
            const auto info = sources.at(sourceIndex)->readFile(volumeIndex, entry, 0, 0);
            if (info.opened && (entry.firstOffset != info.firstOffset || entry.size != info.size)) {
                entry.firstOffset = info.firstOffset;
                entry.size = info.size;
                item->setData(0, EntryRole, QVariant::fromValue(entry));
                item->setData(1, ByteSizeRole, QVariant::fromValue(entry.size));
                if (entry.type != 's' || entry.size) {
                    item->setText(1, QLocale().toString(entry.size));
                }
            }
        }
        QStringList lines;
        for (const auto &[label, value] : entryProperties(entry)) {
            lines.append(label + QStringLiteral("  ") + value);
        }
        details = lines.join(QLatin1Char('\n'));
    }
    ui->properties->setPlainText(details);
    updateVersionActions();
    ui->versionStatus->setText(tr("Find retained versions of the selected file."));
    updateFilePreview();
    updateExtents();
}

void ForensicsWidget::updateVersionActions()
{
    const auto *item = ui->entries->currentItem();
    const bool volume = volumeIndex >= 0
                        && sources.at(sourceIndex)->volumes().at(volumeIndex).fileVersions;
    const int tab = ui->inspector->indexOf(ui->versionPage);
    if (tab >= 0) {
        ui->inspector->setTabEnabled(tab, volume);
    }
    using Evidence = FilesystemEvidence;
    const bool supported = volume && item
                           && supportsVersions(
                               sources.at(sourceIndex)->volumes().at(volumeIndex),
                               item->data(0, EntryRole).value<Evidence::Entry>());
    ui->findVersions->setEnabled(supported);
    const auto *row = ui->versions->currentItem();
    const auto version = row ? row->data(0, Qt::UserRole).value<Evidence::Version>()
                             : Evidence::Version();
    ui->previewVersion->setEnabled(version.canOpen());
    ui->versionExtents->setEnabled(
        version.canOpen() && sources.at(sourceIndex)->volumes().at(volumeIndex).fileExtents);
    ui->exportVersion->setEnabled(version.canOpen());
}

void ForensicsWidget::findVersions()
{
    const auto *item = ui->entries->currentItem();
    if (job || !item || volumeIndex < 0 || !ui->findVersions->isEnabled()) {
        return;
    }
    using Evidence = FilesystemEvidence;
    const auto entry = item->data(0, EntryRole).value<Evidence::Entry>();
    const auto source = sources.at(sourceIndex);
    const int index = volumeIndex;
    const auto result = std::make_shared<Evidence::VersionList>();
    ui->inspector->setCurrentWidget(ui->versionPage);
    ui->versions->clear();
    ui->versionStatus->setText(tr("Searching retained filesystem metadata…"));
    startJob(
        tr("Finding file versions…"),
        [source, index, entry, result](ForensicsTask &task) {
            *result = source->listVersions(index, entry, [&task](quint64, quint64) {
                return !task.cancelled();
            });
        },
        [this, result]() { showVersions(*result); });
}

void ForensicsWidget::showVersions(const FilesystemEvidence::VersionList &result)
{
    using Evidence = FilesystemEvidence;
    for (const auto &version : result.versions) {
        const QString missing = QStringLiteral("—");
        const auto number = [&missing](quint64 value) {
            return value == UT64_MAX ? missing : QString::number(value);
        };
        const auto entry = Evidence::versionEntry({}, version);
        QStringList states;
        if (entry.deleted) {
            states.append(tr("Deleted"));
        }
        if (entry.inferredName) {
            states.append(tr("Heuristic"));
        }
        if (entry.partial) {
            states.append(tr("Incomplete"));
        }
        if (entry.conflict) {
            states.append(tr("Allocation conflict"));
        }
        if (!version.canOpen()) {
            states.append(tr("Metadata only"));
        }
        auto *row = new QTreeWidgetItem(
            ui->versions,
            {version.name.isEmpty() ? missing : version.name,
             versionSource(version.source),
             versionMatch(version.match),
             number(version.transaction),
             QLocale().toString(version.size),
             states.join(QStringLiteral(" · "))});
        QString details
            = tr("Object ID  %1\nEntry ID  %2\nGeneration  %3")
                  .arg(number(version.objectId), number(version.id), number(version.generation));
        if (!version.mountOptions.isEmpty()) {
            details += tr("\nMount options  %1").arg(version.mountOptions);
        }
        row->setToolTip(0, details);
        row->setData(0, Qt::UserRole, QVariant::fromValue(version));
    }
    ui->versions->setCurrentItem(ui->versions->topLevelItem(0));
    using Status = Evidence::WalkStatus;
    QString status = tr("%n version(s)", nullptr, int(result.versions.size()));
    if (result.limited) {
        status += tr(" · Result limit reached");
    } else if (result.status == Status::Stopped) {
        status += tr(" · Search cancelled");
    } else if (result.status == Status::Partial || result.status == Status::Error) {
        status += tr(" · Search incomplete");
    } else if (result.status == Status::Unsupported) {
        status = tr("This volume does not provide versions for the selected file.");
    }
    ui->versionStatus->setText(status);
}

void ForensicsWidget::inspectVersion(QWidget *tab)
{
    const auto *row = ui->versions->currentItem();
    const auto *item = ui->entries->currentItem();
    if (job || !row || !item) {
        return;
    }
    using Evidence = FilesystemEvidence;
    const auto version = row->data(0, Qt::UserRole).value<Evidence::Version>();
    if (!version.canOpen()) {
        return;
    }
    activeVersion
        = Evidence::versionEntry(item->data(0, EntryRole).value<Evidence::Entry>(), version);
    fileOffset = 0;
    QString description
        = tr("%1 · %2 · %3")
              .arg(activeVersion->name, versionSource(version.source), versionMatch(version.match));
    if (version.transaction != UT64_MAX) {
        description += tr(" · Transaction %1").arg(QString::number(version.transaction));
    }
    ui->versionDescription->setText(description);
    ui->inspector->setCurrentWidget(tab);
}

void ForensicsWidget::exportFileVersion()
{
    const auto *row = ui->versions->currentItem();
    const auto *item = ui->entries->currentItem();
    if (job || !row || !item) {
        return;
    }
    using Evidence = FilesystemEvidence;
    const auto version = row->data(0, Qt::UserRole).value<Evidence::Version>();
    if (version.canOpen()) {
        exportEntries(
            {Evidence::versionEntry(item->data(0, EntryRole).value<Evidence::Entry>(), version)},
            Evidence::MappingMethod::Retained);
    }
}

void ForensicsWidget::showNamedStreams()
{
    const auto *item = ui->entries->currentItem();
    if (job || !item || volumeIndex < 0) {
        return;
    }
    const auto &volume = sources.at(sourceIndex)->volumes().at(volumeIndex);
    directories.append(namedStreamsDirectory(
        item->data(0, EntryRole).value<FilesystemEvidence::Entry>(),
        volume.filesystem == QLatin1String("ntfs")));
    showDirectory();
}

QList<QPair<QString, QString>> ForensicsWidget::entryProperties(
    const FilesystemEvidence::Entry &entry) const
{
    const auto &source = sources.at(sourceIndex);
    const auto &volume = source->volumes().at(volumeIndex);
    using View = FilesystemEvidence::DirectoryView;
    const auto view = View(ui->visibleEntries->currentData().toInt());
    const bool recordView = view == View::FreeInodes || view == View::DeletedRecords;
    QString size = byteCount(entry.size);
    if (!entry.size && !entry.directory) {
        if (volume.filesystem == QLatin1String("ntfs") && !entry.namedStream) {
            size = tr("%1 reported for the unnamed data stream").arg(size);
        } else if (entry.type == 's') {
            size = tr("No size reported");
        }
    }
    QList<QPair<QString, QString>> properties{
        {tr("Name"), entry.name},
        {recordView ? tr("Path in record view") : tr("Path"), QString::fromUtf8(entry.path)},
        {tr("Type"), entryTypeName(entry.type)},
        {tr("Size"), size},
        {tr("Image"), source->path()},
        {tr("Volume"), volume.partition},
        {tr("Filesystem"), volume.filesystem},
        {tr("Volume offset"), RAddressString(volume.start)},
        {tr("First image offset"),
         entry.firstOffset == UT64_MAX ? tr("Unavailable") : RAddressString(entry.firstOffset)},
        {tr("State"), entry.deleted ? tr("Deleted") : tr("Live")},
    };
    const bool hasInodes = volume.filesystem == QLatin1String("ext2");
    if (entry.id != UT64_MAX) {
        properties.append(
            hasInodes ? qMakePair(tr("Inode"), QString::number(entry.id))
                      : qMakePair(tr("Entry ID"), RAddressString(entry.id)));
    }
    if ((hasInodes && volume.deletedEntries && entry.id != UT64_MAX) || entry.mode || entry.owner
        || entry.group) {
        properties.append({tr("Owner UID"), QString::number(entry.owner)});
        properties.append({tr("Group GID"), QString::number(entry.group)});
        properties.append({tr("Mode"), QString::number(entry.mode, 8).rightJustified(4, '0')});
    }
    if (entry.modified && entry.modified <= quint64(std::numeric_limits<qint64>::max())) {
        const auto time = QDateTime::fromSecsSinceEpoch(qint64(entry.modified)).toUTC();
        properties.append({tr("Modified"), time.toString(Qt::ISODate)});
    }
    if (entry.inferredName) {
        properties.append({tr("Name origin"), tr("Inferred from filesystem metadata")});
    }
    if (entry.partial) {
        properties.append({tr("File data"), tr("Partial")});
    }
    if (entry.conflict) {
        properties.append(
            {tr("Allocation"), tr("Entry metadata conflicts with current allocation")});
    }
    return properties;
}

void ForensicsWidget::showEntryProperties(
    const QString &name, const QList<QPair<QString, QString>> &properties)
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("%1 Properties").arg(name));

    auto *content = new QWidget;
    auto *form = new QFormLayout(content);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    for (const auto &[label, value] : properties) {
        auto *text = new QLabel;
        text->setTextFormat(Qt::PlainText);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        text->setWordWrap(true);
        text->setText(value);
        form->addRow(label, text);
    }

    auto *scroll = new QScrollArea(dialog);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(scroll);
    layout->addWidget(buttons);
    dialog->resize(560, 400);
    dialog->show();
}

void ForensicsWidget::updateFilePreview()
{
    auto *tab = ui->inspector->currentWidget();
    const bool image = tab == ui->imageHexPage;
    const bool hex = image || tab == ui->fileHexPage;
    const bool content = hex || tab == ui->fileTextPage;
    ui->versionBanner->setVisible(activeVersion && !image && (content || tab == ui->extentPage));
    if (!content) {
        return;
    }
    if (auto *parent = ui->filePaging->parentWidget(); parent != tab) {
        parent->layout()->removeWidget(ui->filePaging);
        tab->layout()->addWidget(ui->filePaging);
        ui->filePaging->show();
    }
    auto *preview = image ? ui->imageHex : hex ? ui->fileHex : ui->fileText;
    const quint64 offset = image ? imageOffset : fileOffset;
    preview->clear();
    ui->fileOffset->setText(RAddressString(offset));
    ui->fileOffset->setAccessibleName(image ? tr("Image offset") : tr("File offset"));
    ui->previousPage->setEnabled(false);
    ui->nextPage->setEnabled(false);
    ui->findOwners->setVisible(image);
    ui->findOwners->setEnabled(false);
    ui->bookmarkOffset->setVisible(image);
    ui->bookmarkOffset->setEnabled(false);
    auto *item = ui->entries->currentItem();
    const auto entry = activeVersion && !image ? *activeVersion
                       : item ? item->data(0, EntryRole).value<FilesystemEvidence::Entry>()
                              : FilesystemEvidence::Entry();
    const bool hasFile = image ? sourceIndex >= 0 : item && !entry.directory;
    ui->fileOffset->setEnabled(hasFile);
    auto *context = image ? ui->imageHexContext : ui->fileHexContext;
    if (hex) {
        context->setVisible(hasFile);
    }
    if (!hasFile) {
        ui->filePageStatus->setText(
            image ? tr("Open an image to inspect its bytes.")
                  : tr("Select a file to preview its contents."));
        return;
    }
    const auto &source = sources.at(sourceIndex);
    if (image) {
        context->setText(tr("%1 · Image offset %2")
                             .arg(QFileInfo(source->path()).fileName(), RAddressString(offset)));
        context->setToolTip(source->path());
    } else if (hex) {
        const QString state = entry.version   ? tr("Retained version")
                              : entry.deleted ? tr("Deleted")
                                              : tr("Live");
        const QString path = entry.path.isEmpty() ? entry.name : QString::fromUtf8(entry.path);
        QString description
            = tr("%1 · %2 · File offset %3").arg(path, state, RAddressString(offset));
        if (!entry.size && !entry.namedStream
            && source->volumes().at(volumeIndex).filesystem == QLatin1String("ntfs")) {
            description += tr(" · Unnamed data stream");
        }
        context->setText(description);
    }
    if (!image && (entry.version || (entry.deleted && R2_ABIVERSION >= 188))) {
        const auto page = std::make_shared<FilesystemEvidence::FilePage>();
        const auto ready = std::make_shared<bool>(false);
        const int index = volumeIndex;
        ui->filePageStatus->setText(tr("Checking readable file bytes…"));
        startJob(
            entry.version ? tr("Reading file version…") : tr("Reading deleted file…"),
            [source, index, entry, offset, page, ready](ForensicsTask &task) {
                if (!task.cancelled()) {
                    *page = source->readFile(index, entry, offset, PageBytes);
                    *ready = !task.cancelled();
                }
            },
            [this, preview, page, ready, offset, hex]() {
                if (*ready) {
                    displayFilePage(preview, *page, offset, false, hex);
                } else {
                    ui->filePageStatus->setText(tr("Preview cancelled."));
                }
            });
        return;
    }
    const auto page = image ? source->readImage(offset, PageBytes)
                            : source->readFile(volumeIndex, entry, offset, PageBytes);
    displayFilePage(preview, page, offset, image, hex);
}

void ForensicsWidget::displayFilePage(
    QPlainTextEdit *preview,
    const FilesystemEvidence::FilePage &page,
    quint64 offset,
    bool image,
    bool hex)
{
    ui->findOwners->setEnabled(image && offset < page.size);
    ui->bookmarkOffset->setEnabled(image && offset < page.size);
    if (!page.opened) {
        ui->filePageStatus->setText(tr("The selected file could not be opened."));
        return;
    }
    if (hex && !image && page.firstOffset != UT64_MAX) {
        ui->fileHexContext->setText(
            tr("%1 · First image offset %2")
                .arg(ui->fileHexContext->text(), RAddressString(page.firstOffset)));
    }
    ui->previousPage->setEnabled(offset > 0);
    if (offset > page.size) {
        ui->filePageStatus->setText(tr("The offset is beyond the end."));
        return;
    }
    if (page.error) {
        ui->filePageStatus->setText(tr("Only %1 of %2 requested bytes were readable.")
                                        .arg(page.bytes.size())
                                        .arg(qMin<quint64>(PageBytes, page.size - offset)));
    } else {
        ui->filePageStatus->setText(
            page.bytes.isEmpty()
                ? byteCount(page.size)
                : tr("Bytes %1–%2 of %3")
                      .arg(QLocale().toString(offset))
                      .arg(QLocale().toString(offset + quint64(page.bytes.size()) - 1))
                      .arg(QLocale().toString(page.size)));
        ui->nextPage->setEnabled(page.size - offset > PageBytes);
    }
    preview->setPlainText(hex ? hexPage(page.bytes, offset) : QString::fromUtf8(page.bytes));
}

void ForensicsWidget::goToImageOffset(quint64 offset)
{
    imageOffset = offset;
    if (ui->inspector->currentWidget() == ui->imageHexPage) {
        updateFilePreview();
    } else {
        ui->inspector->setCurrentWidget(ui->imageHexPage);
    }
}

void ForensicsWidget::updateExtents()
{
    if (ui->inspector->currentWidget() != ui->extentPage) {
        return;
    }
    ui->extents->clear();
    auto *item = ui->entries->currentItem();
    if (!item) {
        ui->extentStatus->setText(tr("Select an entry to inspect its extents."));
        return;
    }
    using Evidence = FilesystemEvidence;
    const auto entry = activeVersion ? *activeVersion
                                     : item->data(0, EntryRole).value<Evidence::Entry>();
    const auto source = sources.at(sourceIndex);
    if (entry.version) {
        const auto mapping = std::make_shared<Evidence::Mapping>();
        const int index = volumeIndex;
        ui->extentStatus->setText(tr("Mapping file version…"));
        startJob(
            tr("Mapping file version…"),
            [source, index, entry, mapping](ForensicsTask &task) {
                if (!task.cancelled()) {
                    *mapping = source->fileMapping(
                        index, entry, Evidence::MappingMethod::Retained, [&task](quint64, quint64) {
                            return !task.cancelled();
                        });
                }
            },
            [this, mapping]() { displayExtents(*mapping, false, false); });
    } else {
        const auto mapping
            = source->fileMapping(volumeIndex, entry, Evidence::MappingMethod::Metadata);
        displayExtents(mapping, entry.deleted, false);
    }
}

void ForensicsWidget::displayExtents(
    const FilesystemEvidence::Mapping &mapping, bool deleted, bool recovery, bool salvage)
{
    using Status = FilesystemEvidence::WalkStatus;
    ui->extents->clear();
    quint64 readable = 0;
    for (const auto &range : mapping.ranges) {
        const bool physical = range.physical != UT64_MAX;
        if ((!salvage || physical) && range.length <= UT64_MAX - readable) {
            readable += range.length;
        }
        auto *row = new QTreeWidgetItem(
            ui->extents,
            {RAddressString(range.logical),
             physical ? RAddressString(range.physical) : QStringLiteral("—"),
             QLocale().toString(range.length),
             extentState(range.flags)});
        if (physical) {
            row->setData(0, ImageOffsetRole, QVariant::fromValue(range.physical));
        }
    }
    if (mapping.status == Status::Unsupported) {
        ui->extentStatus->setText(tr("This volume does not provide file extents."));
    } else if (recovery) {
        QString summary = (salvage ? tr("%1 mapped of %2 · Gaps may remain")
                                   : tr("%1 readable of %2"))
                              .arg(byteCount(readable), byteCount(mapping.declaredBytes));
        if (mapping.heuristic) {
            summary += tr(" · Heuristic");
        }
        if (mapping.conflict) {
            summary += tr(" · Allocation conflict");
        }
        if (mapping.status != Status::Complete || mapping.partial) {
            summary += tr(" · Incomplete");
        }
        ui->extentStatus->setText(summary);
    } else if (deleted) {
        ui->extentStatus->setText(tr("Deleted metadata can point to reused image ranges."));
    } else if (mapping.status != Status::Complete || mapping.partial) {
        ui->extentStatus->setText(tr("The file extent map is incomplete."));
    } else {
        ui->extentStatus->setText(tr("Activate an extent to open its image bytes."));
    }
}

void ForensicsWidget::checkRecovery(FilesystemEvidence::MappingMethod method)
{
    auto *item = ui->entries->currentItem();
    if (!item || job) {
        return;
    }
    const auto entry = item->data(0, EntryRole).value<FilesystemEvidence::Entry>();
    const auto source = sources.at(sourceIndex);
    const int index = volumeIndex;
    const auto result = std::make_shared<FilesystemEvidence::Mapping>();
    const auto ready = std::make_shared<bool>(false);
    startJob(
        tr("Checking recovery…"),
        [source, index, entry, method, result, ready](ForensicsTask &task) {
            if (!task.cancelled()) {
                *result
                    = source->fileMapping(index, entry, method, [&task](quint64 done, quint64 total) {
                          task.report(tr("Checking recovery…"), done, total);
                          return !task.cancelled();
                      });
                *ready = !task.cancelled();
            }
        },
        [this, result, ready, method]() {
            if (*ready) {
                const QSignalBlocker blockTabSignals(ui->inspector);
                activeVersion.reset();
                ui->inspector->setCurrentWidget(ui->extentPage);
                updateFilePreview();
                displayExtents(
                    *result, true, true, method == FilesystemEvidence::MappingMethod::Salvage);
            }
        });
}

QList<FilesystemEvidence::Entry> ForensicsWidget::selectedFiles() const
{
    QList<FilesystemEvidence::Entry> entries;
    for (auto *item : ui->entries->selectedItems()) {
        const auto entry = item->data(0, EntryRole).value<FilesystemEvidence::Entry>();
        if (!item->isHidden() && !entry.directory && !entry.path.isEmpty()) {
#if R2_ABIVERSION < 188
            if (entry.deleted) {
                continue;
            }
#endif
            entries.append(entry);
        }
    }
    return entries;
}

void ForensicsWidget::startJob(
    const QString &title, ForensicsTask::Action work, std::function<void()> done)
{
    if (job) {
        return;
    }
    job = QSharedPointer<ForensicsTask>::create(title, std::move(work));
    ui->workspace->setEnabled(false);
    ui->versionBanner->setEnabled(false);
    ui->openImage->setEnabled(false);
    ui->openInSession->setEnabled(false);
    ui->up->setEnabled(false);
    ui->visibleEntries->setEnabled(false);
    ui->exportFiles->setEnabled(false);
    ui->progressLabel->setText(title);
    ui->progress->setRange(0, 0);
    ui->cancelJob->setEnabled(true);
    ui->progressPanel->show();
    connect(
        job.data(),
        &ForensicsTask::progressChanged,
        this,
        [this](const QString &text, quint64 completed, quint64 total) {
            if (job && !job->cancelled()) {
                ui->progressLabel->setText(text);
                ui->progress->setRange(0, total ? 1000 : 0);
                if (total) {
                    ui->progress->setValue(int(1000 * double(completed) / double(total)));
                }
            }
        });
    connect(job.data(), &ForensicsTask::finished, this, [this, done = std::move(done)]() {
        const bool cancelled = job->cancelled();
        job.clear();
        ui->workspace->setEnabled(true);
        ui->versionBanner->setEnabled(true);
        ui->openImage->setEnabled(true);
        ui->openInSession->setEnabled(sourceIndex >= 0);
        ui->up->setEnabled(!directories.isEmpty());
        ui->visibleEntries->setEnabled(ui->visibleEntries->count() > 1);
        ui->exportFiles->setEnabled(!selectedFiles().isEmpty());
        ui->progressPanel->hide();
        if (cancelled) {
            ui->status->setText(tr("Operation cancelled."));
        }
        if (done) {
            done();
        }
        if (sessionRefreshPending) {
            refreshSessionImage();
        }
    });
    Core()->getAsyncTaskManager()->start(job);
}

void ForensicsWidget::exportSelected(FilesystemEvidence::MappingMethod method)
{
    exportEntries(selectedFiles(), method);
}

void ForensicsWidget::exportEntries(
    const QList<FilesystemEvidence::Entry> &entries, FilesystemEvidence::MappingMethod method)
{
    if (job || entries.isEmpty()) {
        return;
    }
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Export Evidence Files"));
    if (folder.isEmpty()) {
        return;
    }
    const auto source = sources.at(sourceIndex);
    const int index = volumeIndex;
    using View = FilesystemEvidence::DirectoryView;
    const auto view = View(ui->visibleEntries->currentData().toInt());
    const bool recordView = view == View::FreeInodes || view == View::DeletedRecords;
    const QString sourceHash = QString::fromLatin1(verifiedHash(source->path()));
    auto summary = std::make_shared<QString>();
    const auto receipt = std::make_shared<QJsonObject>();
    startJob(
        tr("Exporting files…"),
        [source, index, entries, method, folder, recordView, sourceHash, summary, receipt](
            ForensicsTask &task) {
            const QDir directory(folder);
            QJsonArray results;
            int saved = 0;
            int partial = 0;
            for (const auto &entry : entries) {
                if (task.cancelled()) {
                    break;
                }
                const QString progress = tr("Exporting %1").arg(entry.name);
                task.report(progress);
                QTemporaryFile output(directory.filePath(QStringLiteral(".iaito-export-XXXXXX")));
                FilesystemEvidence::Transfer transfer;
                QString path;
                if (output.open()) {
                    transfer = source->exportFile(
                        index,
                        entry,
                        method,
                        output,
                        [&task, &progress](quint64 done, quint64 total) {
                            task.report(progress, done, total);
                            return !task.cancelled();
                        });
                    if (!transfer.cancelled && !transfer.writeError
                        && (transfer.complete || transfer.writtenBytes)) {
                        const QString name = transfer.complete
                                                 ? entry.name
                                                 : entry.name + QStringLiteral(".partial");
                        const QString destination = FilesystemDrag::uniquePath(directory, name);
                        if (output.flush() && output.rename(destination)) {
                            output.setAutoRemove(false);
                            path = QFileInfo(destination).fileName();
                            ++saved;
                            partial += !transfer.complete;
                        } else {
                            transfer.error = output.errorString();
                        }
                    }
                } else {
                    transfer.error = output.errorString();
                }
                QJsonObject result{
                    {recordView ? "recordViewPath" : "path", QString::fromUtf8(entry.path)},
                    {"entryId", entry.id == UT64_MAX ? QString() : QString::number(entry.id)},
                    {"declaredBytes", QString::number(transfer.declaredBytes)},
                    {"exportedBytes", QString::number(path.isEmpty() ? 0 : transfer.writtenBytes)},
                    {"sha256", path.isEmpty() ? QString() : QString::fromLatin1(transfer.sha256)},
                    {"output", path},
                    {"deleted", entry.deleted},
                    {"complete", transfer.complete && !path.isEmpty()},
                    {"heuristic", transfer.heuristic},
                    {"conflict", transfer.conflict},
                    {"cancelled", transfer.cancelled},
                    {"error", transfer.error},
                };
                if (entry.version) {
                    const auto &version = *entry.version;
                    const auto number = [](quint64 value) {
                        return value == UT64_MAX ? QString() : QString::number(value);
                    };
                    using Match = FilesystemEvidence::Version::Match;
                    result.insert(
                        "version",
                        QJsonObject{
                            {"source", version.source},
                            {"recordedName", version.name},
                            {"objectId", number(version.objectId)},
                            {"generation", number(version.generation)},
                            {"transaction", number(version.transaction)},
                            {"mountOptions", version.mountOptions},
                            {"flags", int(version.flags)},
                            {"match",
                             version.match == Match::Identity ? "identity"
                             : version.match == Match::Path   ? "path_only"
                                                              : "object_id"},
                        });
                }
                results.append(result);
            }
            const auto &volume = source->volumes().at(index);
            const bool heuristic = method == FilesystemEvidence::MappingMethod::Contiguous;
            const QJsonObject manifest{
                {"image", source->path()},
                {"imageSha256", sourceHash},
                {"imageSize", QString::number(source->size())},
                {"volumeOffset", QString::number(volume.start)},
                {"filesystem", volume.filesystem},
                {"method",
                 entries.first().version ? "file version"
                 : heuristic             ? "contiguous estimate"
                                         : "retained mapping"},
                {"exportedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                {"cancelled", task.cancelled()},
                {"files", results},
            };
            const QString manifestPath
                = FilesystemDrag::uniquePath(directory, QStringLiteral("manifest.json"));
            QSaveFile metadata(manifestPath);
            const auto bytes = QJsonDocument(manifest).toJson();
            const bool hasManifest = metadata.open(QIODevice::WriteOnly)
                                     && metadata.write(bytes) == bytes.size() && metadata.commit();
            *receipt = manifest;
            receipt->insert("manifest", hasManifest ? manifestPath : QString());
            *summary = tr("%1 exported, %2 partial, %3 without output.")
                           .arg(saved)
                           .arg(partial)
                           .arg(entries.size() - saved);
            *summary += hasManifest ? tr(" Manifest saved to %1.").arg(manifestPath)
                                    : tr(" The manifest could not be saved.");
        },
        [this, summary, receipt]() {
            recordCaseEvent("filesExported", *receipt);
            ui->status->setText(*summary);
        });
}

void ForensicsWidget::dragSelectedFiles()
{
    const auto entries = selectedFiles();
    if (job || entries.isEmpty()) {
        return;
    }
    const auto source = sources.at(sourceIndex);
    const int index = volumeIndex;
    QList<QByteArray> key{
        source->path().toUtf8(),
        QByteArray::number(index),
        QByteArray::number(QFileInfo(source->path()).lastModified().toMSecsSinceEpoch()),
    };
    for (const auto &entry : entries) {
        key.append(entry.path);
        key.append(QByteArray::number(entry.id));
        key.append(entry.deleted ? "deleted" : "live");
    }
    if (dragSelection == key && !draggedPaths.isEmpty()) {
        FilesystemDrag::copyFiles(ui->entries, draggedPaths);
        return;
    }
    const auto temporary = std::make_shared<QTemporaryDir>();
    if (!temporary->isValid()) {
        ui->status->setText(tr("Could not create temporary files for the drag."));
        return;
    }
    const auto paths = std::make_shared<QStringList>();
    startJob(
        tr("Preparing files for drag…"),
        [source, index, entries, temporary, paths](ForensicsTask &task) {
            const QDir directory(temporary->path());
            for (const auto &entry : entries) {
                if (task.cancelled()) {
                    return;
                }
                const QString message = tr("Preparing %1").arg(entry.name);
                task.report(message);
                QTemporaryFile output(directory.filePath(QStringLiteral(".iaito-drag-XXXXXX")));
                if (!output.open()) {
                    continue;
                }
                const auto transfer = source->exportFile(
                    index,
                    entry,
                    FilesystemEvidence::MappingMethod::Retained,
                    output,
                    [&task, &message](quint64 done, quint64 total) {
                        task.report(message, done, total);
                        return !task.cancelled();
                    });
                if (transfer.cancelled || transfer.writeError
                    || (!transfer.complete && !transfer.writtenBytes)) {
                    continue;
                }
                const QString name = transfer.complete ? entry.name : entry.name + ".partial";
                const QString destination = FilesystemDrag::uniquePath(directory, name);
                if (output.flush() && output.rename(destination)) {
                    output.setAutoRemove(false);
                    paths->append(destination);
                }
            }
            if (task.cancelled()) {
                paths->clear();
            }
        },
        [this, temporary, key, paths]() {
            if (paths->isEmpty()) {
                ui->status->setText(tr("No files were prepared for dragging."));
                return;
            }
            dragDirectories.append(temporary);
            dragSelection = key;
            draggedPaths = *paths;
            if ((QApplication::mouseButtons() & Qt::LeftButton)
                && FilesystemDrag::copyFiles(ui->entries, draggedPaths) == Qt::CopyAction) {
                ui->status->setText(tr("%n files copied", nullptr, int(paths->size())));
            } else {
                ui->status->setText(tr("%n files ready to drag", nullptr, int(paths->size())));
            }
        });
}

void ForensicsWidget::scanAllocation()
{
    if (volumeIndex < 0 || job) {
        return;
    }
    using Evidence = FilesystemEvidence;
    const auto source = sources.at(sourceIndex);
    const int index = volumeIndex;
    const auto result = std::make_shared<Evidence::Mapping>();
    startJob(
        tr("Scanning allocation…"),
        [source, index, result](ForensicsTask &task) {
            const auto report = [&task](quint64 done, quint64 total) {
                task.report(tr("Scanning allocation…"), done, total);
                return !task.cancelled();
            };
            constexpr quint32 all = Evidence::Free | Evidence::Allocated | Evidence::Orphan
                                    | Evidence::Bad | Evidence::Unknown;
            *result = source->allocationMapping(index, all, report);
        },
        [this, result]() { ui->allocation->showMapping(*result); });
}

void ForensicsWidget::updateSearchControls()
{
    using Kind = FilesystemEvidence::SearchKind;
    const auto kind = Kind(ui->searchKind->currentData().toInt());
    const bool volume = volumeIndex >= 0;
    const bool names = kind == Kind::Name;
    const bool signatures = kind == Kind::Signature;
    ui->runSearch->setEnabled(volume);
    ui->searchTerm->setEnabled(volume && !signatures);
    ui->searchScope->setEnabled(volume && !names && ui->searchScope->count() > 1);
    ui->searchTerm->setPlaceholderText(
        names               ? tr("Name or glob")
        : kind == Kind::Hex ? tr("Hexadecimal bytes")
        : signatures        ? tr("PNG, JPEG, PDF, ZIP, GIF, ELF")
                            : tr("Text to find"));
    ui->searchStatus->setText(volume ? QString() : tr("Select a volume to search."));
}

void ForensicsWidget::searchVolume()
{
    if (volumeIndex < 0 || job) {
        return;
    }
    using Evidence = FilesystemEvidence;
    const auto kind = Evidence::SearchKind(ui->searchKind->currentData().toInt());
    const quint32 scope = ui->searchScope->currentData().toUInt();
    const QString term = ui->searchTerm->text();
    const auto source = sources.at(sourceIndex);
    const int index = volumeIndex;
    const auto result = std::make_shared<Evidence::SearchResult>();
    ui->searchResults->clear();
    startJob(
        tr("Searching evidence…"),
        [source, index, kind, scope, term, result](ForensicsTask &task) {
            *result = source->search(index, kind, scope, term, [&task](quint64 done, quint64 total) {
                task.report(tr("Searching evidence…"), done, total);
                return !task.cancelled();
            });
        },
        [this, result]() { showSearchResults(*result); });
}

void ForensicsWidget::showSearchResults(const FilesystemEvidence::SearchResult &result)
{
    using Evidence = FilesystemEvidence;
    ui->searchResults->clear();
    for (const auto &hit : result.hits) {
        const bool address = hit.offset != UT64_MAX;
        const QString scope = address ? (hit.flags & Evidence::Unwritten ? tr("Unwritten extent")
                                         : hit.flags & Evidence::Orphan  ? tr("Orphan space")
                                         : hit.flags & Evidence::Free    ? tr("Free space")
                                                                         : tr("Volume"))
                              : hit.deleted ? tr("Deleted claim")
                                            : tr("Live entry");
        auto *row = new QTreeWidgetItem(
            ui->searchResults,
            {hit.match, address ? RAddressString(hit.offset) : QStringLiteral("—"), scope});
        row->setData(0, SearchHitRole, QVariant::fromValue(hit));
    }
    QString status = tr("%n matches", nullptr, int(result.hits.size()));
    if (!result.error.isEmpty()) {
        status = result.error;
    } else if (result.limited) {
        status += tr(" · Result limit reached");
    } else if (result.status == Evidence::WalkStatus::Unsupported) {
        status = tr("The selected scope is unavailable.");
    } else if (result.status != Evidence::WalkStatus::Complete) {
        status += tr(" · Search incomplete");
    }
    ui->searchStatus->setText(status);
}

void ForensicsWidget::activateSearchHit(QTreeWidgetItem *item)
{
    if (!item || volumeIndex < 0) {
        return;
    }
    const auto hit = item->data(0, SearchHitRole).value<FilesystemEvidence::SearchHit>();
    if (hit.offset != UT64_MAX) {
        goToImageOffset(hit.offset);
        return;
    }
    openSearchPath(hit);
}

void ForensicsWidget::openSearchPath(const FilesystemEvidence::SearchHit &hit, quint64 id)
{
    if (volumeIndex < 0 || hit.path.isEmpty()) {
        return;
    }
    using Evidence = FilesystemEvidence;
    using View = Evidence::DirectoryView;
    const auto view = hit.deleted ? View::All : View::Live;
    const auto &source = sources.at(sourceIndex);
    QList<Evidence::Entry> parents;
    const auto parts = hit.path.mid(1).split('/');
    const auto &volume = source->volumes().at(volumeIndex);
    Evidence::Entry parent;
    for (int i = 0; i + 1 < parts.size(); ++i) {
        if (volume.namedStreams && parts.at(i) == "..namedfork") {
            parent = namedStreamsDirectory(parent, volume.filesystem == QLatin1String("ntfs"));
            parents.append(parent);
            continue;
        }
        const QByteArray path = parent.path + '/' + parts.at(i);
        const bool forkOwner = volume.namedStreams && parts.at(i + 1) == "..namedfork";
        const auto entries
            = source->listDirectory(volumeIndex, parent.path, nullptr, view, parent.id);
        const auto matches = [&path, forkOwner](const Evidence::Entry &entry) {
            return (entry.directory || forkOwner) && entry.path == path;
        };
        auto it = entries.cend();
        if (forkOwner && hit.deleted) {
            it = std::find_if(entries.cbegin(), entries.cend(), [&](const Evidence::Entry &entry) {
                return entry.deleted && matches(entry);
            });
        }
        if (it == entries.cend()) {
            it = std::find_if(entries.cbegin(), entries.cend(), matches);
        }
        if (it == entries.cend()) {
            ui->searchStatus->setText(tr("Cannot open the result’s parent directory."));
            return;
        }
        if (!forkOwner) {
            parents.append(*it);
        }
        parent = *it;
    }
    const QSignalBlocker blockViewSignals(ui->visibleEntries);
    ui->visibleEntries->setCurrentIndex(ui->visibleEntries->findData(int(view)));
    ui->filter->clear();
    directories = parents;
    ui->inspector->setCurrentWidget(ui->properties);
    showDirectory();
    for (int i = 0; i < ui->entries->topLevelItemCount(); ++i) {
        auto *row = ui->entries->topLevelItem(i);
        const auto entry = row->data(0, EntryRole).value<Evidence::Entry>();
        if (entry.path == hit.path && entry.deleted == hit.deleted
            && (id == UT64_MAX || entry.id == id)) {
            ui->entries->setCurrentItem(row);
            ui->entries->scrollToItem(row);
            ui->entries->setFocus();
            break;
        }
    }
}

void ForensicsWidget::openRecordBookmark(
    FilesystemEvidence::DirectoryView view, quint64 id, quint64 owner)
{
    const int choice = ui->visibleEntries->findData(int(view));
    if (choice < 0 || id == UT64_MAX) {
        ui->caseStatus->setText(tr("The bookmarked filesystem record is unavailable."));
        return;
    }
    const QSignalBlocker blockViewSignals(ui->visibleEntries);
    ui->visibleEntries->setCurrentIndex(choice);
    ui->filter->clear();
    directories.clear();
    ui->inspector->setCurrentWidget(ui->properties);
    showDirectory([this, id, owner]() {
        if (owner != UT64_MAX && selectRecord(owner)) {
            showNamedStreams();
        }
        if (!selectRecord(id)) {
            ui->caseStatus->setText(tr("The bookmarked filesystem record is unavailable."));
        }
    });
}

bool ForensicsWidget::selectRecord(quint64 id)
{
    for (int i = 0; i < ui->entries->topLevelItemCount(); ++i) {
        auto *row = ui->entries->topLevelItem(i);
        if (row->data(0, EntryRole).value<FilesystemEvidence::Entry>().id == id) {
            ui->entries->setCurrentItem(row);
            ui->entries->scrollToItem(row);
            ui->entries->setFocus();
            return true;
        }
    }
    return false;
}

void ForensicsWidget::exportSearchHit(bool recoverPng)
{
    auto *item = ui->searchResults->currentItem();
    if (!item || job) {
        return;
    }
    const auto hit = item->data(0, SearchHitRole).value<FilesystemEvidence::SearchHit>();
    if (hit.offset == UT64_MAX) {
        return;
    }
    quint64 requestedLength = 0;
    if (!recoverPng) {
        bool accepted;
        const QString requested = QInputDialog::getText(
            this,
            tr("Export Image Range"),
            tr("Bytes to export from %1 (up to %2)")
                .arg(RAddressString(hit.offset))
                .arg(QLocale().toString(hit.rangeRemaining)),
            QLineEdit::Normal,
            QString::number(hit.length),
            &accepted);
        if (!accepted) {
            return;
        }
        bool valid;
        requestedLength = requested.trimmed().toULongLong(&valid, 0);
        if (!valid || !requestedLength || requestedLength > hit.rangeRemaining) {
            ui->searchStatus->setText(tr("Enter a length within the matching range."));
            return;
        }
    }
    const QString title = recoverPng ? tr("Recover PNG") : tr("Export Image Range");
    const QString folder = QFileDialog::getExistingDirectory(this, title);
    if (folder.isEmpty()) {
        return;
    }
    const auto source = sources.at(sourceIndex);
    const QString sourceHash = QString::fromLatin1(verifiedHash(source->path()));
    const auto result = std::make_shared<QString>();
    const auto receipt = std::make_shared<QJsonObject>();
    startJob(
        recoverPng ? tr("Validating PNG…") : tr("Exporting image range…"),
        [source, hit, folder, requestedLength, recoverPng, sourceHash, result, receipt](
            ForensicsTask &task) {
            const quint64 length = recoverPng
                                       ? source->validatedPngLength(
                                             hit,
                                             [&task](quint64 done, quint64 total) {
                                                 task.report(tr("Validating PNG…"), done, total);
                                                 return !task.cancelled();
                                             })
                                       : requestedLength;
            if (!length || task.cancelled()) {
                if (!task.cancelled()) {
                    *result = tr("A complete PNG could not be verified inside this range.");
                }
                return;
            }
            const QDir directory(folder);
            const QString name = (recoverPng ? QStringLiteral("recovered-%1.png")
                                             : QStringLiteral("range-%1.bin"))
                                     .arg(RAddressString(hit.offset));
            const QString path = FilesystemDrag::uniquePath(directory, name);
            QSaveFile output(path);
            if (!output.open(QIODevice::WriteOnly)) {
                *result = output.errorString();
                return;
            }
            const auto transfer = source->exportImageRange(
                hit.offset, length, output, [&task](quint64 done, quint64 total) {
                    task.report(tr("Exporting image range…"), done, total);
                    return !task.cancelled();
                });
            if (!transfer.complete || task.cancelled()) {
                *result = transfer.error;
                return;
            }
            if (!output.commit()) {
                *result = output.errorString();
                return;
            }
            const QJsonObject exportInfo{
                {"image", source->path()},
                {"imageSha256", sourceHash},
                {"offset", QString::number(hit.offset)},
                {"length", QString::number(length)},
                {"output", QFileInfo(path).fileName()},
                {"sha256", QString::fromLatin1(transfer.sha256)},
                {"match", hit.match},
                {"method", recoverPng ? "validated PNG" : "image range"},
            };
            QSaveFile manifest(
                FilesystemDrag::uniquePath(directory, QFileInfo(path).fileName() + ".json"));
            const auto data = QJsonDocument(exportInfo).toJson();
            const bool recorded = manifest.open(QIODevice::WriteOnly)
                                  && manifest.write(data) == data.size() && manifest.commit();
            *receipt = exportInfo;
            receipt->insert("manifest", recorded ? manifest.fileName() : QString());
            *result = recorded
                          ? tr("Range exported to %1.").arg(path)
                          : tr("Range exported to %1. The manifest could not be saved.").arg(path);
        },
        [this, result, receipt]() {
            if (!receipt->isEmpty()) {
                recordCaseEvent("rangeExported", *receipt);
            }
            if (!result->isEmpty()) {
                ui->status->setText(*result);
            }
        });
}

void ForensicsWidget::findOwners()
{
    if (sourceIndex < 0 || job) {
        return;
    }
    ui->owners->clear();
    const auto &source = sources.at(sourceIndex);
    const quint64 offset = imageOffset;
    struct Owner
    {
        QStringList columns;
        int volume;
        bool deleted;
    };
    const auto results = std::make_shared<QList<Owner>>();
    startJob(
        tr("Finding files at the selected offset…"),
        [source, offset, results](ForensicsTask &task) {
            const auto &volumes = source->volumes();
            for (int i = 0; i < volumes.size() && !task.cancelled(); ++i) {
                const auto &volume = volumes.at(i);
                for (bool deleted : {false, true}) {
                    if (task.cancelled() || (deleted && !volume.deletedEntries)) {
                        continue;
                    }
                    for (const auto &owner : source->findOwners(i, offset, deleted)) {
                        results->append(
                            {{owner,
                              volume.partition,
                              deleted ? tr("Deleted claim") : tr("Live entry")},
                             i,
                             deleted});
                    }
                }
            }
        },
        [this, offset, results]() {
            for (const auto &owner : *results) {
                auto *item = new QTreeWidgetItem(ui->owners, owner.columns);
                item->setData(0, VolumeRole, owner.volume);
                FilesystemEvidence::SearchHit hit;
                hit.path = owner.columns.first().toUtf8();
                hit.deleted = owner.deleted;
                item->setData(0, SearchHitRole, QVariant::fromValue(hit));
            }
            ui->ownerStatus->setText(tr("%n entries at %1", nullptr, ui->owners->topLevelItemCount())
                                         .arg(RAddressString(offset)));
            ui->inspector->setCurrentWidget(ui->ownerPage);
        });
}

void ForensicsWidget::filterEntries(const QString &filter)
{
    for (int i = 0; i < ui->entries->topLevelItemCount(); ++i) {
        auto *item = ui->entries->topLevelItem(i);
        item->setHidden(!item->text(0).contains(filter, Qt::CaseInsensitive));
    }
}
