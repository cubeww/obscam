#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <functional>

namespace obscam {

class SettingsStore;

// Single authoritative runtime state shared by the shell, floating overlays,
// dialogs, and recorder controller.
class AppState final : public QObject {
    Q_OBJECT

public:
    explicit AppState(SettingsStore *store, QObject *parent = nullptr);

    const Settings &settings() const { return m_settings; }
    void updateSettings(const std::function<void(Settings &)> &mutator, bool persist = true);
    void saveSettingsNow();

    CaptureMode mode() const { return m_mode; }
    void setMode(CaptureMode mode);
    void setModeIfIdle(CaptureMode mode);

    const CaptureTarget &target() const { return m_target; }
    void setTarget(const CaptureTarget &target);

    bool targetReady() const { return m_targetReady; }
    QString notReadyReason() const { return m_notReadyReason; }
    bool stillCaptureReady() const;

    RecorderPhase phase() const { return m_phase; }
    void setPhase(RecorderPhase phase);
    bool isSessionActive() const;

    const RecordingTelemetry &telemetry() const { return m_telemetry; }
    void setTelemetry(const RecordingTelemetry &telemetry);

    MainSection section() const { return m_section; }
    void setSection(MainSection section);

    HomeTab homeTab() const { return m_homeTab; }
    void setHomeTab(HomeTab tab);

    SettingsPage settingsPage() const { return m_settingsPage; }
    void setSettingsPage(SettingsPage page);

    bool isCollapsed() const { return m_settings.ui.collapsed; }
    void setCollapsed(bool collapsed);

    bool isElevated() const { return m_elevated; }
    void setElevated(bool elevated);

    const QHash<int, QString> &hotkeyFailures() const { return m_hotkeyFailures; }
    QString hotkeyFailure(int actionId) const { return m_hotkeyFailures.value(actionId); }
    void setHotkeyFailures(const QHash<int, QString> &failures);
    void requestRetryHotkeys();

    QString statusStripText() const;
    QString statusStripIcon() const;

    void showTransientStatus(const QString &message);
    void refreshPrimaryDisplayTarget();
    void recordRecentRegion(const QRect &rect);
    static bool parseRecentRegion(const QString &entry, QRect *outRect);

signals:
    void settingsChanged();
    void modeChanged(obscam::CaptureMode mode);
    void targetChanged();
    void readinessChanged(bool ready, const QString &reason);
    void phaseChanged(obscam::RecorderPhase phase);
    void telemetryChanged();
    void sectionChanged(obscam::MainSection section);
    void homeTabChanged(obscam::HomeTab tab);
    void settingsPageChanged(obscam::SettingsPage page);
    void collapsedChanged(bool collapsed);
    void transientStatusRequested(const QString &message);
    void hotkeyStatusChanged();
    void retryHotkeysRequested();

private:
    void recomputeReadiness();
    void ensureValidSettingsPageForMode();

    SettingsStore *m_store = nullptr;
    Settings m_settings;
    CaptureMode m_mode = CaptureMode::None;
    CaptureTarget m_target;
    bool m_targetReady = false;
    QString m_notReadyReason;
    RecorderPhase m_phase = RecorderPhase::Idle;
    RecordingTelemetry m_telemetry;
    MainSection m_section = MainSection::Home;
    HomeTab m_homeTab = HomeTab::GetStarted;
    SettingsPage m_settingsPage = SettingsPage::Video;
    bool m_elevated = false;
    QHash<int, QString> m_hotkeyFailures;
};

} // namespace obscam
