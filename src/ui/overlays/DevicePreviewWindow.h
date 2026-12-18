#pragma once

#include <QWidget>

class QLabel;
class QMenu;
class QStackedWidget;
class QToolButton;

namespace obscam {
class AppState;
class ObsEngine;
}

namespace obscam::ui {

class LevelMeter;
class ObsDisplayWidget;

// Resizable frameless dark-chrome preview window for Device Recording Mode.
// Shows an empty blue prompt page when no device is chosen and a live
// obs_display viewport once a DirectShow source is active.
class DevicePreviewWindow final : public QWidget {
    Q_OBJECT

public:
    static constexpr int kDefaultWidth = 646;
    static constexpr int kDefaultHeight = 515;
    static constexpr int kToolbarHeight = 29;

    DevicePreviewWindow(AppState *state, ObsEngine *obsEngine, QWidget *parent = nullptr);
    ~DevicePreviewWindow() override;

    void showPreview(const QWidget *anchorWindow = nullptr);
    void hidePreview();
    void destroyDisplay();
    void setAudioLevels(float left, float right);
    void applyZoomPercent(int percent);
    void toggleFullscreen();
    void refreshFromState();

signals:
    void selectDeviceRequested();
    void startStopRequested();
    void pauseRequested();
    void captureImageRequested();
    void openOutputFolderRequested();
    void closedByUser();

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void buildToolbar();
    QWidget *buildEmptyPage();
    void showHamburgerMenu();
    void showZoomMenuAt(const QPoint &globalPos);
    void populateZoomMenu(QMenu *menu);
    QMenu *createDarkMenu();
    bool isInteractiveToolbarPoint(const QPoint &localPos) const;

    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    bool m_suppressCloseSignal = false;
    bool m_positionedOnce = false;

    QWidget *m_toolbar = nullptr;
    QToolButton *m_menuBtn = nullptr;
    QToolButton *m_zoomBtn = nullptr;
    QToolButton *m_settingsBtn = nullptr;
    QToolButton *m_speakerBtn = nullptr;
    LevelMeter *m_levelMeter = nullptr;
    QLabel *m_statusLabel = nullptr;
    QToolButton *m_pauseBtn = nullptr;
    QToolButton *m_recBtn = nullptr;
    QToolButton *m_captureBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;

    QStackedWidget *m_viewportStack = nullptr;
    QWidget *m_emptyPage = nullptr;
    ObsDisplayWidget *m_displayWidget = nullptr;
};

} // namespace obscam::ui
