#pragma once

#include <QWidget>

namespace obscam {
class AppState;
class ObsEngine;
}

namespace obscam::ui {

class WebcamDisplayWidget;

// Floating frameless always-on-top webcam preview excluded from capture so the
// user can monitor their camera while recording. Supports drag, resize, context
// menu sizing, and Shift+Tab maximize/restore.
class WebcamPreviewWindow final : public QWidget {
    Q_OBJECT

public:
    WebcamPreviewWindow(AppState *state, ObsEngine *obsEngine, QWidget *parent = nullptr);
    ~WebcamPreviewWindow() override;

    void showPreview();
    void hidePreview();
    void togglePreview();
    void toggleMaximize();
    void destroyDisplay();
    void refreshFromState();

signals:
    void visibilityChanged(bool visible);

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    WebcamDisplayWidget *m_display = nullptr;
    bool m_positionedOnce = false;
    bool m_maximized = false;
    QRect m_normalGeometry;
};

} // namespace obscam::ui
