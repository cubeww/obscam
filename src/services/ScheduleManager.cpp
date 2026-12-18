#include "services/ScheduleManager.h"

#include "core/Log.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "schedule";

QString recurrenceToString(ScheduleRecurrence r)
{
    switch (r) {
    case ScheduleRecurrence::Daily: return QStringLiteral("daily");
    case ScheduleRecurrence::Weekly: return QStringLiteral("weekly");
    case ScheduleRecurrence::OneTime: return QStringLiteral("once");
    }
    return QStringLiteral("once");
}

ScheduleRecurrence recurrenceFromString(const QString &s)
{
    if (s == QLatin1String("daily")) return ScheduleRecurrence::Daily;
    if (s == QLatin1String("weekly")) return ScheduleRecurrence::Weekly;
    return ScheduleRecurrence::OneTime;
}

QString targetToString(ScheduleTargetType t)
{
    switch (t) {
    case ScheduleTargetType::KeepCurrent: return QStringLiteral("current");
    case ScheduleTargetType::Rectangle: return QStringLiteral("rectangle");
    case ScheduleTargetType::Fullscreen: return QStringLiteral("fullscreen");
    }
    return QStringLiteral("fullscreen");
}

ScheduleTargetType targetFromString(const QString &s)
{
    if (s == QLatin1String("current")) return ScheduleTargetType::KeepCurrent;
    if (s == QLatin1String("rectangle")) return ScheduleTargetType::Rectangle;
    return ScheduleTargetType::Fullscreen;
}

QString actionToString(PostRecordAction a)
{
    switch (a) {
    case PostRecordAction::ExitApp: return QStringLiteral("exit");
    case PostRecordAction::ShutDown: return QStringLiteral("shutdown");
    case PostRecordAction::Hibernate: return QStringLiteral("hibernate");
    case PostRecordAction::StartNewRecording: return QStringLiteral("new_recording");
    case PostRecordAction::DoNothing: return QStringLiteral("none");
    }
    return QStringLiteral("none");
}

PostRecordAction actionFromString(const QString &s)
{
    if (s == QLatin1String("exit")) return PostRecordAction::ExitApp;
    if (s == QLatin1String("shutdown")) return PostRecordAction::ShutDown;
    if (s == QLatin1String("hibernate")) return PostRecordAction::Hibernate;
    if (s == QLatin1String("new_recording")) return PostRecordAction::StartNewRecording;
    return PostRecordAction::DoNothing;
}

int qtDayToSunBit(int qtDayOfWeek)
{
    // Qt: Mon=1..Sat=6, Sun=7 -> bit 0=Sun, 1=Mon..6=Sat
    return (qtDayOfWeek == 7) ? 0 : qtDayOfWeek;
}

} // namespace

ScheduleManager::ScheduleManager(QString filePath, QObject *parent)
    : QObject(parent)
    , m_filePath(std::move(filePath))
{
    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &ScheduleManager::onTick);
    load();
}

ScheduleManager::~ScheduleManager()
{
    stop();
}

void ScheduleManager::start()
{
    if (m_timer && !m_timer->isActive()) {
        m_timer->start();
    }
}

void ScheduleManager::stop()
{
    if (m_timer) {
        m_timer->stop();
    }
    clearActiveRecordingSchedule();
}

bool ScheduleManager::load()
{
    m_entries.clear();
    QFile f(m_filePath);
    if (!f.exists()) {
        return true;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        Log::warning(kLogCategory, QStringLiteral("Unable to open schedules file %1").arg(m_filePath));
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return false;
    }
    const QJsonArray arr = doc.object().value(QStringLiteral("schedules")).toArray();
    for (const QJsonValue &v : arr) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        ScheduleEntry e;
        e.id = o.value(QStringLiteral("id")).toString();
        if (e.id.isEmpty()) e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        e.name = o.value(QStringLiteral("name")).toString().trimmed();
        if (e.name.isEmpty()) e.name = nextAutoName();
        e.active = o.value(QStringLiteral("active")).toBool(true);
        e.recurrence = recurrenceFromString(o.value(QStringLiteral("recurrence")).toString());
        e.startDateTime = QDateTime::fromString(o.value(QStringLiteral("start")).toString(), Qt::ISODate);
        e.endDateTime = QDateTime::fromString(o.value(QStringLiteral("end")).toString(), Qt::ISODate);
        if (!e.startDateTime.isValid()) e.startDateTime = QDateTime::currentDateTime();
        if (!e.endDateTime.isValid()) e.endDateTime = e.startDateTime.addSecs(3600);
        e.useDuration = o.value(QStringLiteral("useDuration")).toBool(false);
        e.durationSeconds = qBound(1, o.value(QStringLiteral("durationSeconds")).toInt(3600), 86399);
        e.weekdayMask = o.value(QStringLiteral("weekdayMask")).toInt(0) & 0x7F;
        e.targetType = targetFromString(o.value(QStringLiteral("targetType")).toString());
        e.displayIndex = qMax(0, o.value(QStringLiteral("displayIndex")).toInt(0));
        if (const QJsonObject r = o.value(QStringLiteral("regionRect")).toObject(); !r.isEmpty()) {
            const int w = r.value(QStringLiteral("w")).toInt(1280);
            const int h = r.value(QStringLiteral("h")).toInt(720);
            if (w >= 16 && h >= 16) {
                e.regionRect = QRect(r.value(QStringLiteral("x")).toInt(320),
                                     r.value(QStringLiteral("y")).toInt(180), w, h);
            }
        }
        e.afterAction = actionFromString(o.value(QStringLiteral("afterAction")).toString());
        e.lastFiredKey = o.value(QStringLiteral("lastFiredKey")).toString();
        m_entries.push_back(std::move(e));
    }
    return true;
}

bool ScheduleManager::save() const
{
    const QFileInfo fi(m_filePath);
    QDir().mkpath(fi.absolutePath());

    QJsonArray arr;
    for (const ScheduleEntry &e : m_entries) {
        arr.append(QJsonObject{
            {QStringLiteral("id"), e.id},
            {QStringLiteral("name"), e.name},
            {QStringLiteral("active"), e.active},
            {QStringLiteral("recurrence"), recurrenceToString(e.recurrence)},
            {QStringLiteral("start"), e.startDateTime.toString(Qt::ISODate)},
            {QStringLiteral("end"), e.endDateTime.toString(Qt::ISODate)},
            {QStringLiteral("useDuration"), e.useDuration},
            {QStringLiteral("durationSeconds"), e.durationSeconds},
            {QStringLiteral("weekdayMask"), e.weekdayMask & 0x7F},
            {QStringLiteral("targetType"), targetToString(e.targetType)},
            {QStringLiteral("displayIndex"), e.displayIndex},
            {QStringLiteral("regionRect"), QJsonObject{
                {QStringLiteral("x"), e.regionRect.x()},
                {QStringLiteral("y"), e.regionRect.y()},
                {QStringLiteral("w"), e.regionRect.width()},
                {QStringLiteral("h"), e.regionRect.height()},
            }},
            {QStringLiteral("afterAction"), actionToString(e.afterAction)},
            {QStringLiteral("lastFiredKey"), e.lastFiredKey},
        });
    }

    const QJsonObject root{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("schedules"), arr},
    };

    QSaveFile f(m_filePath);
    if (!f.open(QIODevice::WriteOnly)) {
        Log::warning(kLogCategory, QStringLiteral("Unable to save schedules file %1").arg(m_filePath));
        return false;
    }
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return f.write(bytes) == bytes.size() && f.commit();
}

QString ScheduleManager::nextAutoName() const
{
    for (int i = 1; i < 10000; ++i) {
        const QString cand = QStringLiteral("Schedule %1").arg(i);
        bool used = false;
        for (const auto &e : m_entries) {
            if (e.name.compare(cand, Qt::CaseInsensitive) == 0) {
                used = true;
                break;
            }
        }
        if (!used) return cand;
    }
    return QStringLiteral("Schedule");
}

void ScheduleManager::addEntry(ScheduleEntry entry)
{
    if (entry.id.isEmpty()) {
        entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    entry.name = entry.name.trimmed();
    if (entry.name.isEmpty()) {
        entry.name = nextAutoName();
    }
    m_entries.push_back(std::move(entry));
    save();
    emit schedulesChanged();
}

void ScheduleManager::updateEntry(const ScheduleEntry &entry)
{
    for (auto &e : m_entries) {
        if (e.id == entry.id) {
            const bool timingChanged = (e.recurrence != entry.recurrence
                                        || e.startDateTime != entry.startDateTime
                                        || e.weekdayMask != entry.weekdayMask);
            e = entry;
            if (timingChanged || e.active) {
                // Allow re-firing if the user moved the start time or re-enabled it.
                if (timingChanged) {
                    e.lastFiredKey.clear();
                }
            }
            save();
            emit schedulesChanged();
            return;
        }
    }
}

void ScheduleManager::removeEntry(const QString &id)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id) {
            m_entries.removeAt(i);
            save();
            emit schedulesChanged();
            return;
        }
    }
}

ScheduleEntry ScheduleManager::copyEntry(const QString &id)
{
    for (const auto &e : m_entries) {
        if (e.id == id) {
            ScheduleEntry copy = e;
            copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            copy.name = nextAutoName();
            copy.lastFiredKey.clear();
            m_entries.push_back(copy);
            save();
            emit schedulesChanged();
            return copy;
        }
    }
    return {};
}

void ScheduleManager::setActiveRecordingSchedule(const QString &id, const QDateTime &endAt, PostRecordAction action)
{
    m_activeId = id;
    m_activeEndAt = endAt;
    m_activeAction = action;
    m_stopSent = false;
    m_activeName.clear();
    for (const auto &e : m_entries) {
        if (e.id == id) {
            m_activeName = e.name;
            break;
        }
    }
    emit schedulesChanged();
}

void ScheduleManager::clearActiveRecordingSchedule()
{
    if (!m_activeId.isEmpty()) {
        m_activeId.clear();
        m_activeName.clear();
        m_activeEndAt = {};
        m_stopSent = false;
        emit schedulesChanged();
    }
}

int ScheduleManager::resolvedDurationSeconds(const ScheduleEntry &entry)
{
    if (entry.useDuration) {
        return qMax(1, entry.durationSeconds);
    }
    if (entry.recurrence == ScheduleRecurrence::OneTime) {
        const qint64 secs = entry.startDateTime.secsTo(entry.endDateTime);
        return static_cast<int>(qMax<qint64>(1, secs));
    }
    const QTime st = entry.startDateTime.time();
    const QTime et = entry.endDateTime.time();
    int secs = st.secsTo(et);
    if (secs <= 0) {
        secs += 86400;
    }
    return qMax(1, secs);
}

ScheduleOccurrence ScheduleManager::nextOccurrence(const ScheduleEntry &entry, const QDateTime &now)
{
    ScheduleOccurrence occ;
    if (!entry.active || !entry.startDateTime.isValid()) {
        return occ;
    }
    const int dur = resolvedDurationSeconds(entry);
    // Allow matching an occurrence whose start fell within the past 5 seconds
    // so a 1-second timer tick never misses an exact second boundary.
    const QDateTime graceFloor = now.addSecs(-5);

    if (entry.recurrence == ScheduleRecurrence::OneTime) {
        const QString key = entry.startDateTime.toString(Qt::ISODate);
        if (entry.lastFiredKey == key || entry.startDateTime < graceFloor) {
            return occ;
        }
        occ.valid = true;
        occ.start = entry.startDateTime;
        occ.durationSeconds = dur;
        occ.fireKey = key;
        return occ;
    }

    const QTime targetTime = entry.startDateTime.time();
    // Begin at graceFloor.date() so a tick just after midnight still catches an
    // unfired daily/weekly occurrence from the final seconds of the previous day.
    const QDate startDate = graceFloor.date();
    for (int offset = 0; offset <= 9; ++offset) {
        const QDate d = startDate.addDays(offset);
        if (entry.recurrence == ScheduleRecurrence::Weekly) {
            if (entry.weekdayMask == 0) return occ;
            const int bit = qtDayToSunBit(d.dayOfWeek());
            if ((entry.weekdayMask & (1 << bit)) == 0) continue;
        }
        const QDateTime cand(d, targetTime);
        if (cand < graceFloor) continue;
        const QString key = cand.toString(Qt::ISODate);
        if (entry.lastFiredKey == key) continue;
        occ.valid = true;
        occ.start = cand;
        occ.durationSeconds = dur;
        occ.fireKey = key;
        return occ;
    }
    return occ;
}

QString ScheduleManager::formatTargetSummary(const ScheduleEntry &entry)
{
    if (entry.targetType == ScheduleTargetType::KeepCurrent) {
        return QStringLiteral("Current mode");
    }
    if (entry.targetType == ScheduleTargetType::Rectangle) {
        const QRect r = entry.regionRect;
        return QStringLiteral("Rectangle %1x%2 (%3, %4)")
            .arg(r.width()).arg(r.height()).arg(r.x()).arg(r.y());
    }
    return QStringLiteral("Display %1").arg(entry.displayIndex + 1);
}

QString ScheduleManager::formatAfterAction(PostRecordAction action)
{
    switch (action) {
    case PostRecordAction::ExitApp: return QStringLiteral("Exit Obscam");
    case PostRecordAction::ShutDown: return QStringLiteral("Shutdown");
    case PostRecordAction::Hibernate: return QStringLiteral("Hibernate");
    case PostRecordAction::StartNewRecording: return QStringLiteral("Start new recording");
    case PostRecordAction::DoNothing: return QStringLiteral("(Do nothing)");
    }
    return QStringLiteral("(Do nothing)");
}

QString ScheduleManager::statusTextFor(const ScheduleEntry &entry, const QDateTime &now) const
{
    if (!m_activeId.isEmpty() && entry.id == m_activeId) {
        return QStringLiteral("Recording");
    }
    if (entry.recurrence == ScheduleRecurrence::OneTime
        && !entry.lastFiredKey.isEmpty()
        && entry.lastFiredKey == entry.startDateTime.toString(Qt::ISODate)) {
        return QStringLiteral("Completed");
    }
    if (!entry.active) {
        return QStringLiteral("Disabled");
    }
    const ScheduleOccurrence occ = nextOccurrence(entry, now);
    if (occ.valid) {
        return QStringLiteral("Waiting");
    }
    return (entry.recurrence == ScheduleRecurrence::OneTime)
               ? QStringLiteral("Completed")
               : QStringLiteral("Inactive");
}

QString ScheduleManager::summaryText() const
{
    if (m_entries.isEmpty()) {
        return QStringLiteral("There are no scheduled recordings.");
    }
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime soonest;
    QString soonestName;
    for (const auto &e : m_entries) {
        const ScheduleOccurrence occ = nextOccurrence(e, now);
        if (occ.valid && (!soonest.isValid() || occ.start < soonest)) {
            soonest = occ.start;
            soonestName = e.name;
        }
    }
    if (soonest.isValid()) {
        return QStringLiteral("Next: %1 (%2)")
            .arg(soonestName, soonest.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    }
    return QStringLiteral("%1 scheduled (none active)").arg(m_entries.size());
}

void ScheduleManager::onTick()
{
    const QDateTime now = QDateTime::currentDateTime();

    if (!m_activeId.isEmpty() && m_activeEndAt.isValid() && !m_stopSent) {
        if (now >= m_activeEndAt) {
            m_stopSent = true;
            Log::info(kLogCategory, QStringLiteral("Scheduled recording '%1' reached end time.").arg(m_activeName));
            emit scheduleStopRequested(m_activeAction, m_activeName);
            return;
        }
    }

    if (!m_activeId.isEmpty()) {
        return;
    }

    for (auto &e : m_entries) {
        const ScheduleOccurrence occ = nextOccurrence(e, now);
        if (occ.valid && now >= occ.start) {
            e.lastFiredKey = occ.fireKey;
            if (e.recurrence == ScheduleRecurrence::OneTime) {
                e.active = false;
            }
            const QDateTime endAt = occ.start.addSecs(occ.durationSeconds);
            save();
            emit schedulesChanged();
            Log::info(kLogCategory, QStringLiteral("Triggering schedule '%1' (duration %2s)")
                                        .arg(e.name).arg(occ.durationSeconds));
            emit scheduleStartRequested(e, occ.durationSeconds, endAt);
            return;
        }
    }
}

} // namespace obscam
