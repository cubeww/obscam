#include "services/LibraryIndex.h"

#include "media/ThumbnailGenerator.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QRunnable>
#include <QSet>
#include <QThread>
#include <algorithm>
#include <array>
#include <functional>

namespace obscam {
namespace {

constexpr int kThumbMaxWidth = 300;
constexpr int kThumbMaxHeight = 226;

int kindIndex(MediaKind kind)
{
    switch (kind) {
    case MediaKind::Video: return 0;
    case MediaKind::Audio: return 1;
    case MediaKind::Image: return 2;
    }
    return 0;
}

class ProbeTask final : public QRunnable {
public:
    using DoneCallback = std::function<void(media::MediaInfo, QImage)>;

    ProbeTask(std::shared_ptr<std::atomic<bool>> cancelFlag,
              QString filePath,
              MediaKind kind,
              DoneCallback done)
        : m_cancelFlag(std::move(cancelFlag))
        , m_filePath(std::move(filePath))
        , m_kind(kind)
        , m_done(std::move(done))
    {
        setAutoDelete(true);
    }

    void run() override
    {
        if (m_cancelFlag && m_cancelFlag->load(std::memory_order_relaxed)) {
            return;
        }

        media::MediaInfo info = media::MediaProbe::probe(m_filePath, m_kind);
        if (m_cancelFlag && m_cancelFlag->load(std::memory_order_relaxed)) {
            return;
        }

        QImage thumb;
        if (info.valid && m_kind != MediaKind::Audio) {
            thumb = media::ThumbnailGenerator::generate(
                m_filePath, m_kind, QSize(kThumbMaxWidth, kThumbMaxHeight), m_cancelFlag.get());
        }
        if (m_cancelFlag && m_cancelFlag->load(std::memory_order_relaxed)) {
            return;
        }

        if (m_done) {
            m_done(std::move(info), std::move(thumb));
        }
    }

private:
    std::shared_ptr<std::atomic<bool>> m_cancelFlag;
    QString m_filePath;
    MediaKind m_kind = MediaKind::Video;
    DoneCallback m_done;
};

} // namespace

LibraryIndex::LibraryIndex(QObject *parent)
    : QObject(parent)
    , m_cancelFlag(std::make_shared<std::atomic<bool>>(false))
{
    const int threads = qBound(1, QThread::idealThreadCount() / 2, 4);
    m_pool.setMaxThreadCount(threads);

    m_rescanTimer.setSingleShot(true);
    m_rescanTimer.setInterval(150);
    connect(&m_rescanTimer, &QTimer::timeout, this, [this]() {
        if (!m_shuttingDown) {
            scanNow(false);
        }
    });

    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &) {
        if (!m_shuttingDown) {
            m_rescanTimer.start();
        }
    });
}

LibraryIndex::~LibraryIndex()
{
    shutdown();
}

void LibraryIndex::shutdown()
{
    if (m_shuttingDown) {
        return;
    }
    m_shuttingDown = true;
    m_rescanTimer.stop();
    if (m_cancelFlag) {
        m_cancelFlag->store(true, std::memory_order_relaxed);
    }
    const QStringList dirs = m_watcher.directories();
    if (!dirs.isEmpty()) {
        m_watcher.removePaths(dirs);
    }
    m_watchedFolder.clear();
    m_pool.clear();
    m_pool.waitForDone(3000);
}

QString LibraryIndex::canonicalKey(const QString &filePath)
{
    if (filePath.isEmpty()) {
        return {};
    }
    return QDir::cleanPath(QFileInfo(filePath).absoluteFilePath()).toLower();
}

QString LibraryIndex::stemOf(const QString &fileName)
{
    const int dot = fileName.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        return fileName.left(dot);
    }
    return fileName;
}

void LibraryIndex::setRootFolder(const QString &folder)
{
    const QString native = folder.isEmpty() ? QString() : QDir::toNativeSeparators(QDir::cleanPath(folder));
    if (canonicalKey(native) == canonicalKey(m_rootFolder) && m_subfolderName.isEmpty()) {
        ensureWatcher();
        return;
    }
    m_rootFolder = native;
    switchCurrentFolder(native, {});
}

void LibraryIndex::setSubfolder(const QString &subfolderName)
{
    if (m_rootFolder.isEmpty()) {
        return;
    }
    const QString clean = subfolderName.trimmed();
    if (clean.isEmpty() || clean.contains(QLatin1Char('/')) || clean.contains(QLatin1Char('\\'))
        || clean == QLatin1String(".") || clean == QLatin1String("..")) {
        if (!m_subfolderName.isEmpty()) {
            switchCurrentFolder(m_rootFolder, {});
        }
        return;
    }
    const QString subPath = QDir::toNativeSeparators(QDir(m_rootFolder).filePath(clean));
    if (!QFileInfo(subPath).isDir()) {
        return;
    }
    if (canonicalKey(subPath) == canonicalKey(m_currentFolder)) {
        return;
    }
    switchCurrentFolder(subPath, clean);
}

QStringList LibraryIndex::immediateSubfolders() const
{
    if (m_rootFolder.isEmpty()) {
        return {};
    }
    const QDir dir(m_rootFolder);
    if (!dir.exists()) {
        return {};
    }
    QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QCollator coll;
    coll.setCaseSensitivity(Qt::CaseInsensitive);
    coll.setNumericMode(true);
    std::sort(names.begin(), names.end(), [&coll](const QString &a, const QString &b) {
        return coll.compare(a, b) < 0;
    });
    return names;
}

void LibraryIndex::switchCurrentFolder(const QString &folder, const QString &subfolderName)
{
    m_rescanTimer.stop();
    ++m_generation;
    if (m_cancelFlag) {
        m_cancelFlag->store(true, std::memory_order_relaxed);
    }
    m_cancelFlag = std::make_shared<std::atomic<bool>>(false);
    m_pool.clear();

    m_currentFolder = folder;
    m_subfolderName = subfolderName;
    m_records.clear();

    const QStringList dirs = m_watcher.directories();
    if (!dirs.isEmpty()) {
        m_watcher.removePaths(dirs);
    }
    m_watchedFolder.clear();
    ensureWatcher();

    emit folderChanged(m_rootFolder, m_currentFolder);
    scanNow(false);
    emit entriesChanged(MediaKind::Video);
    emit entriesChanged(MediaKind::Audio);
    emit entriesChanged(MediaKind::Image);
}

void LibraryIndex::ensureWatcher()
{
    if (m_shuttingDown || m_currentFolder.isEmpty()) {
        return;
    }
    if (QFileInfo(m_currentFolder).isDir()) {
        if (canonicalKey(m_watchedFolder) != canonicalKey(m_currentFolder)) {
            const QStringList dirs = m_watcher.directories();
            if (!dirs.isEmpty()) {
                m_watcher.removePaths(dirs);
            }
            if (m_watcher.addPath(m_currentFolder)) {
                m_watchedFolder = m_currentFolder;
            }
        }
    } else if (!m_watchedFolder.isEmpty()) {
        m_watcher.removePaths(m_watcher.directories());
        m_watchedFolder.clear();
    }
}

void LibraryIndex::setActiveKind(MediaKind kind)
{
    m_activeKind = kind;
    m_probingEnabled = true;
    if (!m_shuttingDown) {
        enqueueMissingForKind(kind);
    }
}

void LibraryIndex::refreshNow(bool forceReprobe)
{
    if (m_shuttingDown) {
        return;
    }
    m_rescanTimer.stop();
    ensureWatcher();
    scanNow(forceReprobe);
}

void LibraryIndex::notifyFileSaved(const QString &filePath)
{
    if (m_shuttingDown || filePath.isEmpty()) {
        return;
    }
    ensureWatcher();
    const QFileInfo fi(filePath);
    const QString parentKey = canonicalKey(fi.absolutePath());
    if (parentKey != canonicalKey(m_currentFolder)) {
        return;
    }
    const QString key = canonicalKey(fi.absoluteFilePath());
    m_rescanTimer.stop();
    scanNow(false, key);
    prioritize(fi.absoluteFilePath());
}

void LibraryIndex::prioritize(const QString &filePath)
{
    if (m_shuttingDown || filePath.isEmpty()) {
        return;
    }
    const QString key = canonicalKey(filePath);
    auto it = m_records.find(key);
    if (it == m_records.end()) {
        return;
    }
    Record &rec = it.value();
    if (!rec.entry.info.probed && rec.queuedToken != rec.token) {
        enqueueProbe(key, rec, 2);
    }
}

void LibraryIndex::noteRenamed(const QString &oldPath, const QString &newPath)
{
    const QString oldKey = canonicalKey(oldPath);
    const QString newKey = canonicalKey(newPath);
    if (oldKey.isEmpty() || newKey.isEmpty()) {
        return;
    }

    auto it = m_records.find(oldKey);
    if (it == m_records.end()) {
        refreshNow(false);
        return;
    }

    Record rec = it.value();
    const MediaKind oldKind = rec.entry.kind;
    m_records.erase(it);

    const QFileInfo fi(newPath);
    MediaKind newKind = oldKind;
    if (!media::MediaProbe::classifyExtension(fi.fileName(), &newKind)) {
        emit entriesChanged(oldKind);
        return;
    }

    rec.entry.filePath = QDir::toNativeSeparators(fi.absoluteFilePath());
    rec.entry.fileName = fi.fileName();
    rec.entry.stem = stemOf(fi.fileName());
    rec.entry.extension = fi.suffix().toLower();
    rec.entry.kind = newKind;
    if (fi.exists()) {
        rec.entry.fileSize = fi.size();
        rec.entry.modifiedMs = fi.lastModified().toUTC().toMSecsSinceEpoch();
    }
    rec.token = ++m_nextToken;

    if (newKind != oldKind) {
        rec.entry.info = media::MediaInfo{};
        rec.entry.thumbnail = QImage();
        rec.entry.thumbnailReady = false;
        rec.entry.thumbnailFailed = false;
        rec.queuedToken = 0;
    } else if (rec.entry.info.probed) {
        rec.queuedToken = rec.token;
    } else {
        rec.queuedToken = 0;
    }

    m_records.insert(newKey, rec);
    emit entryRenamed(oldKind, newKind,
                      QDir::toNativeSeparators(QFileInfo(oldPath).absoluteFilePath()),
                      rec.entry.filePath);

    if (m_probingEnabled && newKind == m_activeKind && !rec.entry.info.probed) {
        auto inserted = m_records.find(newKey);
        if (inserted != m_records.end()) {
            enqueueProbe(newKey, inserted.value(), 1);
        }
    }
}

void LibraryIndex::noteDeleted(const QStringList &filePaths)
{
    std::array<bool, 3> dirty{false, false, false};
    for (const QString &path : filePaths) {
        const QString key = canonicalKey(path);
        auto it = m_records.find(key);
        if (it != m_records.end()) {
            dirty[kindIndex(it.value().entry.kind)] = true;
            m_records.erase(it);
        }
    }
    if (dirty[0]) emit entriesChanged(MediaKind::Video);
    if (dirty[1]) emit entriesChanged(MediaKind::Audio);
    if (dirty[2]) emit entriesChanged(MediaKind::Image);
}

QVector<LibraryEntry> LibraryIndex::entriesFor(MediaKind kind) const
{
    QVector<LibraryEntry> out;
    out.reserve(m_records.size());
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        if (it.value().entry.kind == kind) {
            out.append(it.value().entry);
        }
    }
    return out;
}

bool LibraryIndex::findEntry(const QString &filePath, LibraryEntry *out) const
{
    const auto it = m_records.constFind(canonicalKey(filePath));
    if (it == m_records.cend()) {
        return false;
    }
    if (out) {
        *out = it.value().entry;
    }
    return true;
}

void LibraryIndex::scanNow(bool forceReprobe, const QString &forceKey)
{
    std::array<bool, 3> dirty{false, false, false};
    QSet<QString> seen;

    if (!m_currentFolder.isEmpty()) {
        const QDir dir(m_currentFolder);
        if (dir.exists()) {
            const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
            seen.reserve(files.size());
            for (const QFileInfo &fi : files) {
                MediaKind kind = MediaKind::Video;
                if (!media::MediaProbe::classifyExtension(fi.fileName(), &kind)) {
                    continue;
                }
                const QString absNative = QDir::toNativeSeparators(fi.absoluteFilePath());
                const QString key = canonicalKey(absNative);
                seen.insert(key);

                const qint64 sz = fi.size();
                const qint64 mt = fi.lastModified().toUTC().toMSecsSinceEpoch();
                const bool mustReprobe = forceReprobe || (!forceKey.isEmpty() && key == forceKey);

                auto it = m_records.find(key);
                if (it != m_records.end()) {
                    Record &rec = it.value();
                    const bool stampChanged = (rec.entry.fileSize != sz || rec.entry.modifiedMs != mt);
                    const bool caseChanged = (rec.entry.fileName != fi.fileName());
                    if (caseChanged) {
                        rec.entry.filePath = absNative;
                        rec.entry.fileName = fi.fileName();
                        rec.entry.stem = stemOf(fi.fileName());
                        rec.entry.extension = fi.suffix().toLower();
                        dirty[kindIndex(kind)] = true;
                    }
                    if (stampChanged || mustReprobe) {
                        rec.entry.fileSize = sz;
                        rec.entry.modifiedMs = mt;
                        rec.entry.info = media::MediaInfo{};
                        rec.entry.thumbnail = QImage();
                        rec.entry.thumbnailReady = false;
                        rec.entry.thumbnailFailed = false;
                        rec.token = ++m_nextToken;
                        rec.queuedToken = 0;
                        dirty[kindIndex(kind)] = true;
                    }
                } else {
                    Record rec;
                    rec.entry.filePath = absNative;
                    rec.entry.fileName = fi.fileName();
                    rec.entry.stem = stemOf(fi.fileName());
                    rec.entry.extension = fi.suffix().toLower();
                    rec.entry.kind = kind;
                    rec.entry.fileSize = sz;
                    rec.entry.modifiedMs = mt;
                    rec.token = ++m_nextToken;
                    m_records.insert(key, rec);
                    dirty[kindIndex(kind)] = true;
                }
            }
        }
    }

    for (auto it = m_records.begin(); it != m_records.end();) {
        if (!seen.contains(it.key())) {
            dirty[kindIndex(it.value().entry.kind)] = true;
            it = m_records.erase(it);
        } else {
            ++it;
        }
    }

    if (dirty[0]) emit entriesChanged(MediaKind::Video);
    if (dirty[1]) emit entriesChanged(MediaKind::Audio);
    if (dirty[2]) emit entriesChanged(MediaKind::Image);

    if (m_probingEnabled) {
        enqueueMissingForKind(m_activeKind);
    }
}

void LibraryIndex::enqueueMissingForKind(MediaKind kind)
{
    for (auto it = m_records.begin(); it != m_records.end(); ++it) {
        Record &rec = it.value();
        if (rec.entry.kind != kind) {
            continue;
        }
        if (!rec.entry.info.probed && rec.queuedToken != rec.token) {
            enqueueProbe(it.key(), rec, 0);
        }
    }
}

void LibraryIndex::enqueueProbe(const QString &key, Record &rec, int priority)
{
    if (m_shuttingDown) {
        return;
    }
    rec.queuedToken = rec.token;
    const QPointer<LibraryIndex> self(this);
    const quint64 gen = m_generation;
    const quint64 tok = rec.token;
    const qint64 sz = rec.entry.fileSize;
    const qint64 mt = rec.entry.modifiedMs;
    auto *task = new ProbeTask(
        m_cancelFlag,
        rec.entry.filePath,
        rec.entry.kind,
        [self, gen, key, tok, sz, mt](media::MediaInfo info, QImage thumb) {
            if (LibraryIndex *obj = self.data()) {
                QMetaObject::invokeMethod(
                    obj,
                    [self, gen, key, tok, sz, mt, info = std::move(info), thumb = std::move(thumb)]() {
                        if (self) {
                            self->onProbeFinished(gen, key, tok, sz, mt, info, thumb);
                        }
                    },
                    Qt::QueuedConnection);
            }
        });
    m_pool.start(task, priority);
}

void LibraryIndex::onProbeFinished(quint64 generation,
                                   const QString &key,
                                   quint64 token,
                                   qint64 stampSize,
                                   qint64 stampMtime,
                                   const media::MediaInfo &info,
                                   const QImage &thumbnail)
{
    if (m_shuttingDown || generation != m_generation) {
        return;
    }
    auto it = m_records.find(key);
    if (it == m_records.end()) {
        return;
    }
    Record &rec = it.value();
    if (rec.token != token || rec.entry.fileSize != stampSize || rec.entry.modifiedMs != stampMtime) {
        return;
    }

    rec.entry.info = info;
    if (rec.entry.kind == MediaKind::Audio) {
        rec.entry.thumbnail = QImage();
        rec.entry.thumbnailReady = true;
        rec.entry.thumbnailFailed = false;
    } else if (!thumbnail.isNull()) {
        rec.entry.thumbnail = thumbnail;
        rec.entry.thumbnailReady = true;
        rec.entry.thumbnailFailed = false;
    } else {
        rec.entry.thumbnail = QImage();
        rec.entry.thumbnailReady = false;
        rec.entry.thumbnailFailed = true;
    }

    emit entryUpdated(rec.entry.kind, rec.entry.filePath);
}

} // namespace obscam
