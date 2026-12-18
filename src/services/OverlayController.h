#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QVector>

class QTimer;

namespace obscam {

class AppState;
class ObsEngine;

namespace platform {
class InputHook;
}

// Coordinates all live composited recording overlays in SceneGraph: webcam PiP,
// mouse highlight/ripples/scaled cursor, keystroke badges, video logo, and
// multi-item dynamic text overlays (with live macro expansion).
class OverlayController final : public QObject {
    Q_OBJECT

public:
    OverlayController(AppState *state, ObsEngine *obsEngine, QObject *parent = nullptr);
    ~OverlayController() override;

    void setWebcamPreviewVisible(bool visible);
    void syncAll();
    void shutdown();

    static QPoint captureOriginPhysical(const AppState *state);

private:
    struct KeyEntry {
        QString label;
        qint64 startMs = 0;
    };

    void syncHooks();
    void syncWebcam();
    void syncLogo();
    void syncText();
    void onFxTick();
    void renderKeystrokes();
    void onMousePressed(int button, const QPoint &physicalPos);
    void onKeyPressed(const QString &label, quint32 vk);
    QSize currentCanvasSize() const;

    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    platform::InputHook *m_hook = nullptr;
    QTimer *m_fxTimer = nullptr;
    QTimer *m_macroTimer = nullptr;
    QElapsedTimer m_clock;

    bool m_webcamPreviewVisible = false;
    bool m_shuttingDown = false;

    QString m_cachedLogoPath;
    QImage m_cachedLogo;
    QString m_lastLogoKey;
    QString m_lastTextKey;

    bool m_keyDirty = false;
    QVector<KeyEntry> m_keys;
    int m_webcamRefreshCounter = 0;
};

} // namespace obscam
