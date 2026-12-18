#pragma once

#include "core/Settings.h"

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QVector>

class QTimer;

namespace obscam {

struct ScheduleOccurrence {
    bool valid = false;
    QDateTime start;
    int durationSeconds = 0;
    QString fireKey;
};

// Persists scheduled recordings to schedules.json, computes next occurrences
// for one-time / daily / weekly jobs, and emits triggers while Obscam runs.
class ScheduleManager final : public QObject {
    Q_OBJECT

public:
    explicit ScheduleManager(QString filePath, QObject *parent = nullptr);
    ~ScheduleManager() override;

    void start();
    void stop();

    const QVector<ScheduleEntry> &entries() const { return m_entries; }
    bool load();
    bool save() const;

    QString nextAutoName() const;
    void addEntry(ScheduleEntry entry);
    void updateEntry(const ScheduleEntry &entry);
    void removeEntry(const QString &id);
    ScheduleEntry copyEntry(const QString &id);

    void setActiveRecordingSchedule(const QString &id, const QDateTime &endAt, PostRecordAction action);
    void clearActiveRecordingSchedule();
    QString activeScheduleId() const { return m_activeId; }

    static ScheduleOccurrence nextOccurrence(const ScheduleEntry &entry, const QDateTime &now);
    static int resolvedDurationSeconds(const ScheduleEntry &entry);
    static QString formatTargetSummary(const ScheduleEntry &entry);
    static QString formatAfterAction(PostRecordAction action);
    QString statusTextFor(const ScheduleEntry &entry, const QDateTime &now) const;
    QString summaryText() const;

signals:
    void schedulesChanged();
    void scheduleStartRequested(const obscam::ScheduleEntry &entry, int durationSeconds, const QDateTime &endAt);
    void scheduleStopRequested(obscam::PostRecordAction action, const QString &scheduleName);

private:
    void onTick();

    QString m_filePath;
    QVector<ScheduleEntry> m_entries;
    QTimer *m_timer = nullptr;

    QString m_activeId;
    QString m_activeName;
    QDateTime m_activeEndAt;
    PostRecordAction m_activeAction = PostRecordAction::DoNothing;
    bool m_stopSent = false;
};

} // namespace obscam
