#pragma once

#include <QPoint>
#include <QRect>
#include <QString>
#include <QWidget>
#include <functional>

class QEnterEvent;
class QEvent;
class QKeyEvent;
class QLabel;
class QMenu;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QShowEvent;
class QTimer;
class QToolButton;
class QVariantAnimation;

namespace obscam {
class AppState;
}

namespace obscam::ui {

// Floating dark rounded-pill control bar displayed at the top of the target
// display in Fullscreen recording mode.
//
// When pinned (settings.recording.alwaysShowFullscreenControlBar == true), it
// stays visible at the configured opacity. When unpinned, it smoothly fades out
// to transparent (becoming click-through) once the cursor leaves its proximity
// zone, and fades back in as the cursor approaches.
class FullscreenControlBar final : public QWidget {
    Q_OBJECT

public:
    static constexpr int kBarWidth = 530;
    static constexpr int kBarHeight = 37;
    static constexpr int kTopMargin = 5;
    static constexpr int kHorizontalEdgeMargin = 16;

    explicit FullscreenControlBar(AppState *state, QWidget *parent = nullptr);

    void setActive(bool active);
    bool isActive() const { return m_active; }

    void syncTargetDisplay();
    void applyExclusion(bool exclude);
    void setBlurActive(bool active);
    bool isBlurActive() const { return m_blurActive; }
    void refreshFromState();

signals:
    void startStopRequested();
    void pauseRequested();
    void captureImageRequested();
    void copyClipboardRequested();
    void blurToggled(bool enabled);
    void openOutputFolderRequested();
    void openFileListRequested();
    void exitModeRequested();
    void exitAppRequested();
    void drawingPendingRequested();
    void webcamPreviewPendingRequested();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void buildUi();
    void installHoverHint(QWidget *control, std::function<QString()> textFn);
    void clearHoverHint();
    void updatePinVisual();
    void refreshLabels();
    int clampXForDisplay(int desiredX, const QRect &dispLog) const;
    void positionOnTargetDisplay(bool forceRecenter);
    void scheduleDpiSettle();
    void settleGeometryAfterDpiChange();
    bool isCursorNear() const;
    qreal peakOpacity() const;
    void evaluateVisibility(bool initialShow);
    void animateOpacityTo(qreal target, int durationMs);
    void applyOpacity(qreal alpha);
    void showHamburgerMenu();
    void showDisplayMenu();
    void populateDisplayMenu(QMenu *dispMenu);
    QMenu *createDarkMenu(int minWidth = 340);

    AppState *m_state = nullptr;
    bool m_active = false;
    bool m_pinned = false;
    bool m_alwaysHidden = false;
    bool m_blurActive = false;
    bool m_excluded = true;
    int m_opacityPct = 100;
    qreal m_currentOpacity = 1.0;
    qreal m_targetOpacity = 1.0;
    bool m_clickThrough = false;
    bool m_menuOpen = false;
    bool m_dragging = false;
    bool m_hasCustomPos = false;
    bool m_repositioning = false;
    int m_settleRetries = 0;
    QPoint m_dragStartPhys;
    QPoint m_dragAnchorLog;
    QString m_lastAnchorDevice;
    QWidget *m_hoveredControl = nullptr;
    std::function<QString()> m_hoveredHintFn;

    QTimer *m_proximityTimer = nullptr;
    QTimer *m_fadeDelayTimer = nullptr;
    QTimer *m_dpiSettleTimer = nullptr;
    QVariantAnimation *m_fadeAnim = nullptr;

    QToolButton *m_menuBtn = nullptr;
    QToolButton *m_pinBtn = nullptr;
    QToolButton *m_resBtn = nullptr;
    QToolButton *m_blurBtn = nullptr;
    QToolButton *m_webcamBtn = nullptr;
    QLabel *m_centerLabel = nullptr;
    QToolButton *m_pauseBtn = nullptr;
    QToolButton *m_recBtn = nullptr;
    QToolButton *m_captureBtn = nullptr;
    QToolButton *m_drawBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;
};

} // namespace obscam::ui
