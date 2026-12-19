#pragma once

#include <QWidget>

class QAbstractButton;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QStackedWidget;
class QToolButton;

namespace obscam::ui {

class TrimTimeline;

namespace detail {
class PlayerSlider;
class HwToggleSwitch;
}

// Bottom control deck for PlayerWindow:
// - Normal mode: seek bar + mute/volume + fullscreen, Play/Stop, whole-second
//   clock, 10-rate speed menu (0.25x-3x), and Edit (no Upload button).
// - Edit mode: TrimTimeline + stacked mute/fullscreen, Play/Stop, yellow trim
//   span clock, speed menu, HW switch (video only), Export, and Cancel.
class TransportBar final : public QWidget {
    Q_OBJECT

public:
    explicit TransportBar(QWidget *parent = nullptr);

    void setLoaded(bool loaded, bool isVideo, double durationSec, double frameDurationSec);
    void setPlaying(bool playing);
    void setPosition(double positionSec);
    void setVolume(int effectiveVolume, bool muted);
    void setPlaybackRate(double rate);
    void setEditMode(bool editing);
    void setHardwareAvailable(bool available);
    void setHardwareEnabled(bool enabled);
    void setLosslessExport(bool lossless);
    void setFullscreen(bool fullscreen);

    bool isEditMode() const { return m_editMode; }
    bool isHardwareEnabled() const;
    bool isLosslessExport() const { return m_losslessExport; }
    TrimTimeline *trimTimeline() const { return m_timeline; }

signals:
    void playPauseRequested();
    void stopRequested();
    void seekRequested(double positionSec);
    void volumeChangedByUser(int volume);
    void muteToggled();
    void playbackRateSelected(double rate);
    void fullscreenToggled();
    void editRequested();
    void exportRequested();
    void cancelEditRequested();
    void trimChanged(double inSec, double outSec);
    void hardwareToggled(bool enabled);

private:
    void showRateMenu();
    void showExportModeMenu();
    void refreshExportControls();
    void refreshTimeLabel();
    void refreshIcons();

    QStackedWidget *m_topStack = nullptr;
    detail::PlayerSlider *m_seekSlider = nullptr;
    QToolButton *m_muteBtn = nullptr;
    detail::PlayerSlider *m_volSlider = nullptr;
    QToolButton *m_fsBtn = nullptr;

    TrimTimeline *m_timeline = nullptr;
    QToolButton *m_editMuteBtn = nullptr;
    QToolButton *m_editFsBtn = nullptr;

    QHBoxLayout *m_ctrlRow = nullptr;
    QToolButton *m_playBtn = nullptr;
    QToolButton *m_stopBtn = nullptr;
    QLabel *m_timeLabel = nullptr;
    QPushButton *m_rateBtn = nullptr;

    QPushButton *m_modeBtn = nullptr;
    QWidget *m_hwGroup = nullptr;
    detail::HwToggleSwitch *m_hwSwitch = nullptr;
    QPushButton *m_editBtn = nullptr;
    QPushButton *m_exportBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;

    bool m_loaded = false;
    bool m_isVideo = false;
    bool m_playing = false;
    bool m_muted = false;
    bool m_fullscreen = false;
    bool m_editMode = false;
    bool m_losslessExport = true;
    bool m_hwAvailable = false;
    double m_durationSec = 0.0;
    double m_positionSec = 0.0;
    double m_rate = 1.0;
};

} // namespace obscam::ui
