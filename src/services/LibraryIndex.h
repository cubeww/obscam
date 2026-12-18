#pragma once

#include "core/AppTypes.h"
#include "media/MediaProbe.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVector>
#include <atomic>
#include <cstdint>
#include <memory>

namespace obscam {

struct LibraryEntry {
    QString filePath;  // absolute native path
    QString fileName;  // e.g. "Color-chart.mp4"
    QString stem;      // prefix before last '.' (or full fileName if none)
    QString extension; // lowercase without dot, e.g. "mp4"
    MediaKind kind = MediaKind::Video;
    qint64 fileSize = 0;
    qint64 modifiedMs = 0; // UTC msecsSinceEpoch

    media::MediaInfo info;
    bool thumbnailReady = false;
    bool thumbnailFailed = false;
    QImage thumbnail; // scaled RGBA8888 (null for audio or unreadable/pending)
};

// Watches the active output directory (or a chosen immediate subfolder) and
// maintains an in-memory media index populated asynchronously by a bounded
// worker pool. Results carry generation + per-file (token, size, mtime) stamps
// so stale metadata or thumbnails from renamed, replaced, or deleted files are
// discarded automatically.
class LibraryIndex final : public QObject {
    Q_OBJECT

public:
    explicit LibraryIndex(QObject *parent = nullptr);
    ~LibraryIndex() override;

    void shutdown();

    void setRootFolder(const QString &folder);
    void setSubfolder(const QString &subfolderName); // empty returns to root
    QString rootFolder() const { return m_rootFolder; }
    QString currentFolder() const { return m_currentFolder; }
    QString currentSubfolderName() const { return m_subfolderName; }
    QStringList immediateSubfolders() const;

    void setActiveKind(MediaKind kind);
    void refreshNow(bool forceReprobe = false);
    void notifyFileSaved(const QString &filePath);
    void prioritize(const QString &filePath);

    void noteRenamed(const QString &oldPath, const QString &newPath);
    void noteDeleted(const QStringList &filePaths);

    QVector<LibraryEntry> entriesFor(MediaKind kind) const;
    bool findEntry(const QString &filePath, LibraryEntry *out) const;

    static QString canonicalKey(const QString &filePath);
    static QString stemOf(const QString &fileName);

signals:
    void folderChanged(const QString &rootFolder, const QString &currentFolder);
    void entriesChanged(obscam::MediaKind kind);
    void entryUpdated(obscam::MediaKind kind, const QString &filePath);
    void entryRenamed(obscam::MediaKind oldKind, obscam::MediaKind newKind,
                      const QString &oldPath, const QString &newPath);

private:
    struct Record {
        LibraryEntry entry;
        quint64 token = 0;
        quint64 queuedToken = 0;
    };

    void switchCurrentFolder(const QString &folder, const QString &subfolderName);
    void ensureWatcher();
    void scanNow(bool forceReprobe, const QString &forceKey = {});
    void enqueueMissingForKind(MediaKind kind);
    void enqueueProbe(const QString &key, Record &rec, int priority);
    void onProbeFinished(quint64 generation,
                         const QString &key,
                         quint64 token,
                         qint64 stampSize,
                         qint64 stampMtime,
                         const media::MediaInfo &info,
                         const QImage &thumbnail);

    QString m_rootFolder;
    QString m_currentFolder;
    QString m_subfolderName;
    QString m_watchedFolder;

    bool m_probingEnabled = false;
    bool m_shuttingDown = false;
    MediaKind m_activeKind = MediaKind::Video;
    quint64 m_generation = 0;
    quint64 m_nextToken = 0;

    QHash<QString, Record> m_records;
    QFileSystemWatcher m_watcher;
    QTimer m_rescanTimer;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_cancelFlag;
};

} // namespace obscam
