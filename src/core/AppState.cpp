#include "core/AppState.h"

#include "core/SettingsStore.h"

#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>

namespace obscam {

AppState::AppState(SettingsStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    m_settings = m_store ? m_store->load() : Settings::createDefaults();
    m_target.regionRect = m_settings.ui.lastRegionRect;
    refreshPrimaryDisplayTarget();
    recomputeReadiness();
}

void AppState::updateSettings(const std::function<void(Settings &)> &mutator, bool persist)
{
    mutator(m_settings);
    if (persist && m_store) {
        m_store->save(m_settings);
    }
    emit settingsChanged();
    recomputeReadiness();
}

void AppState::saveSettingsNow()
{
    if (m_store) {
        m_store->save(m_settings);
    }
}

void AppState::setMode(CaptureMode mode)
{
    if (m_mode == mode) {
        return;
    }
    m_mode = mode;

    if (isScreenMode(mode) && m_settings.ui.lastScreenSubMode != mode) {
        m_settings.ui.lastScreenSubMode = mode;
        saveSettingsNow();
    }

    if (mode == CaptureMode::Fullscreen && m_target.displayName.isEmpty()) {
        refreshPrimaryDisplayTarget();
    } else if (mode == CaptureMode::Rectangle) {
        m_target.regionRect = m_settings.ui.lastRegionRect;
    } else if (mode == CaptureMode::AroundMouse) {
        const QSize sz = m_settings.ui.aroundMouseSize;
        if (QScreen *scr = QGuiApplication::primaryScreen()) {
            const QRect g = scr->geometry();
            const qreal dpr = scr->devicePixelRatio();
            const int pw = qRound(g.width() * dpr);
            const int ph = qRound(g.height() * dpr);
            const int left = qBound(0, (pw - sz.width()) / 2, qMax(0, pw - sz.width()));
            const int top = qBound(0, (ph - sz.height()) / 2, qMax(0, ph - sz.height()));
            m_target.regionRect = QRect(left, top, qMin(sz.width(), pw), qMin(sz.height(), ph));
        }
    }

    ensureValidSettingsPageForMode();
    emit modeChanged(m_mode);
    emit targetChanged();
    recomputeReadiness();
}

void AppState::setModeIfIdle(CaptureMode mode)
{
    if (isSessionActive()) {
        showTransientStatus(QStringLiteral("Stop recording before switching capture mode."));
        return;
    }
    setMode(mode);
}

void AppState::setTarget(const CaptureTarget &target)
{
    m_target = target;
    emit targetChanged();
    recomputeReadiness();
}

bool AppState::stillCaptureReady() const
{
    if (m_mode == CaptureMode::None || m_mode == CaptureMode::AudioOnly) {
        return false;
    }
    return m_targetReady;
}

void AppState::setPhase(RecorderPhase phase)
{
    if (m_phase == phase) {
        return;
    }
    m_phase = phase;
    emit phaseChanged(m_phase);
}

bool AppState::isSessionActive() const
{
    return m_phase == RecorderPhase::Countdown || m_phase == RecorderPhase::Starting
           || m_phase == RecorderPhase::Recording || m_phase == RecorderPhase::Paused
           || m_phase == RecorderPhase::Stopping;
}

void AppState::setTelemetry(const RecordingTelemetry &telemetry)
{
    m_telemetry = telemetry;
    emit telemetryChanged();
}

void AppState::setSection(MainSection section)
{
    if (m_section == section) {
        return;
    }
    m_section = section;
    if (m_section == MainSection::Settings) {
        ensureValidSettingsPageForMode();
    }
    emit sectionChanged(m_section);
}

void AppState::setHomeTab(HomeTab tab)
{
    if (m_homeTab == tab) {
        return;
    }
    m_homeTab = tab;
    emit homeTabChanged(m_homeTab);
}

void AppState::setSettingsPage(SettingsPage page)
{
    if (m_settingsPage == page) {
        return;
    }
    m_settingsPage = page;
    emit settingsPageChanged(m_settingsPage);
}

void AppState::setCollapsed(bool collapsed)
{
    if (m_settings.ui.collapsed == collapsed) {
        return;
    }
    m_settings.ui.collapsed = collapsed;
    saveSettingsNow();
    emit collapsedChanged(collapsed);
}

void AppState::setElevated(bool elevated)
{
    m_elevated = elevated;
}

void AppState::refreshPrimaryDisplayTarget()
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        m_target.displayId = QStringLiteral("0");
        m_target.displayName = QStringLiteral("Display 1");
        return;
    }
    if (m_target.displayId == QStringLiteral("all")) {
        m_target.displayName = QStringLiteral("All displays");
        return;
    }
    QScreen *primary = QGuiApplication::primaryScreen();
    if (!primary) {
        primary = screens.first();
    }
    m_target.displayId = primary->name();
    m_target.displayName = QStringLiteral("Display 1");
}

QString AppState::statusStripText() const
{
    switch (m_mode) {
    case CaptureMode::None:
        return QStringLiteral("Please select a recording mode");
    case CaptureMode::Fullscreen: {
        const QList<QScreen *> screens = QGuiApplication::screens();
        if (m_target.displayId == QStringLiteral("all") && !screens.isEmpty()) {
            QRect bounds;
            for (QScreen *scr : screens) {
                const QRect g = scr->geometry();
                const qreal dpr = scr->devicePixelRatio();
                bounds = bounds.united(QRect(g.x(), g.y(), qRound(g.width() * dpr), qRound(g.height() * dpr)));
            }
            return QStringLiteral("%1x%2 - (%3, %4), (%5, %6) - All displays")
                .arg(bounds.width())
                .arg(bounds.height())
                .arg(bounds.left())
                .arg(bounds.top())
                .arg(bounds.left() + bounds.width())
                .arg(bounds.top() + bounds.height());
        }
        QScreen *chosen = QGuiApplication::primaryScreen();
        int idx = 1;
        for (int i = 0; i < screens.size(); ++i) {
            if (screens[i]->name() == m_target.displayId) {
                chosen = screens[i];
                idx = i + 1;
                break;
            }
        }
        if (!chosen && !screens.isEmpty()) {
            chosen = screens.first();
        }
        if (chosen) {
            const QRect g = chosen->geometry();
            const qreal dpr = chosen->devicePixelRatio();
            const int w = qRound(g.width() * dpr);
            const int h = qRound(g.height() * dpr);
            return QStringLiteral("%1x%2 - (%3, %4), (%5, %6) - Display %7")
                .arg(w)
                .arg(h)
                .arg(g.left())
                .arg(g.top())
                .arg(g.left() + w)
                .arg(g.top() + h)
                .arg(idx);
        }
        return QStringLiteral("No display detected");
    }
    case CaptureMode::Rectangle:
    case CaptureMode::AroundMouse: {
        const QRect r = m_target.regionRect;
        return QStringLiteral("%1x%2 - (%3, %4), (%5, %6)")
            .arg(r.width())
            .arg(r.height())
            .arg(r.left())
            .arg(r.top())
            .arg(r.left() + r.width())
            .arg(r.top() + r.height());
    }
    case CaptureMode::SpecificWindow:
        if (m_target.windowState == TargetWindowState::None || m_target.windowState == TargetWindowState::Lost) {
            return QStringLiteral("Please click on the recording target window");
        }
        if (m_target.windowState == TargetWindowState::Minimized) {
            return QStringLiteral("%1 - (Minimized)").arg(m_target.windowTitle);
        }
        return QStringLiteral("%1 - %2x%3")
            .arg(m_target.windowTitle)
            .arg(m_target.windowRect.width())
            .arg(m_target.windowRect.height());
    case CaptureMode::Device:
        if (m_target.deviceId.isEmpty()) {
            return QStringLiteral("Please select a video capture device");
        }
        return m_target.deviceFormat.isEmpty()
                   ? m_target.deviceName
                   : QStringLiteral("%1 - %2").arg(m_target.deviceName, m_target.deviceFormat);
    case CaptureMode::Game: {
        if (m_target.gameProcess.isEmpty()) {
            return QStringLiteral("Please click on the recording target window");
        }
        const QString base = m_target.gameApi.isEmpty()
                                 ? m_target.gameProcess
                                 : QStringLiteral("%1 (%2)").arg(m_target.gameProcess, m_target.gameApi);
        if (m_target.gameSize.width() > 0 && m_target.gameSize.height() > 0) {
            return QStringLiteral("%1 - %2x%3")
                .arg(base)
                .arg(m_target.gameSize.width())
                .arg(m_target.gameSize.height());
        }
        return base;
    }
    case CaptureMode::AudioOnly:
        if (!m_settings.audio.audioOnlySpeaker && !m_settings.audio.audioOnlyMic) {
            return QStringLiteral("Audio-only mode - no audio source selected");
        }
        return QStringLiteral("Audio-only mode - you can record only the audio.");
    }
    return {};
}

QString AppState::statusStripIcon() const
{
    switch (m_mode) {
    case CaptureMode::None:
    case CaptureMode::AudioOnly:
        return QStringLiteral("status-grid");
    case CaptureMode::Fullscreen:
    case CaptureMode::Rectangle:
    case CaptureMode::AroundMouse:
    case CaptureMode::SpecificWindow:
        return QStringLiteral("status-dashed-rect");
    case CaptureMode::Device:
        return QStringLiteral("webcam");
    case CaptureMode::Game:
        return QStringLiteral("search");
    }
    return QStringLiteral("status-grid");
}

void AppState::showTransientStatus(const QString &message)
{
    emit transientStatusRequested(message);
}

void AppState::setHotkeyFailures(const QHash<int, QString> &failures)
{
    if (m_hotkeyFailures == failures) {
        return;
    }
    m_hotkeyFailures = failures;
    emit hotkeyStatusChanged();
}

void AppState::requestRetryHotkeys()
{
    emit retryHotkeysRequested();
}

void AppState::recordRecentRegion(const QRect &rect)
{
    if (rect.width() < 16 || rect.height() < 16) {
        return;
    }
    const QString entry = QStringLiteral("%1x%2 - (%3, %4)")
                              .arg(rect.width())
                              .arg(rect.height())
                              .arg(rect.x())
                              .arg(rect.y());
    m_settings.ui.recentRegionSizes.removeAll(entry);
    m_settings.ui.recentRegionSizes.prepend(entry);
    while (m_settings.ui.recentRegionSizes.size() > 8) {
        m_settings.ui.recentRegionSizes.removeLast();
    }
    saveSettingsNow();
}

bool AppState::parseRecentRegion(const QString &entry, QRect *outRect)
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*(\d+)\s*x\s*(\d+)\s*-\s*\(\s*(-?\d+)\s*,\s*(-?\d+)\s*\)\s*$)"));
    const QRegularExpressionMatch m = re.match(entry);
    if (!m.hasMatch()) {
        return false;
    }
    const int w = m.captured(1).toInt();
    const int h = m.captured(2).toInt();
    const int x = m.captured(3).toInt();
    const int y = m.captured(4).toInt();
    if (w < 16 || h < 16) {
        return false;
    }
    if (outRect) {
        *outRect = QRect(x, y, w, h);
    }
    return true;
}

void AppState::recomputeReadiness()
{
    bool ready = false;
    QString reason;

    switch (m_mode) {
    case CaptureMode::None:
        ready = false;
        reason = QStringLiteral("Select a recording mode first.");
        break;
    case CaptureMode::Fullscreen:
        ready = !QGuiApplication::screens().isEmpty();
        if (!ready) {
            reason = QStringLiteral("No display available.");
        }
        break;
    case CaptureMode::Rectangle:
    case CaptureMode::AroundMouse:
        ready = m_target.regionRect.width() > 0 && m_target.regionRect.height() > 0;
        if (!ready) {
            reason = QStringLiteral("Select a valid capture area.");
        }
        break;
    case CaptureMode::SpecificWindow:
        ready = (m_target.windowState == TargetWindowState::Selected
                 || m_target.windowState == TargetWindowState::Minimized);
        if (!ready) {
            reason = QStringLiteral("Select a target window first.");
        }
        break;
    case CaptureMode::Device:
        ready = !m_target.deviceId.isEmpty();
        if (!ready) {
            reason = QStringLiteral("Select a video capture device first.");
        }
        break;
    case CaptureMode::Game:
        ready = !m_target.gameProcess.isEmpty();
        if (!ready) {
            reason = QStringLiteral("Waiting for a compatible game window.");
        }
        break;
    case CaptureMode::AudioOnly:
        ready = m_settings.audio.audioOnlySpeaker || m_settings.audio.audioOnlyMic;
        if (!ready) {
            reason = QStringLiteral("Enable at least one audio source (computer sound or microphone).");
        }
        break;
    }

    if (ready != m_targetReady || reason != m_notReadyReason) {
        m_targetReady = ready;
        m_notReadyReason = reason;
        emit readinessChanged(m_targetReady, m_notReadyReason);
    }
}

void AppState::ensureValidSettingsPageForMode()
{
    SettingsPage next = m_settingsPage;
    if (m_mode == CaptureMode::AudioOnly) {
        if (next == SettingsPage::Video || next == SettingsPage::Image || next == SettingsPage::Fps) {
            next = SettingsPage::Audio;
        }
    } else {
        if (next == SettingsPage::Audio) {
            next = SettingsPage::Video;
        }
        if (m_mode != CaptureMode::Game && next == SettingsPage::Fps) {
            next = SettingsPage::Video;
        }
    }
    if (next != m_settingsPage) {
        m_settingsPage = next;
        emit settingsPageChanged(m_settingsPage);
    }
}

} // namespace obscam
