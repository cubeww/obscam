#pragma once

#include <QElapsedTimer>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QWidget>
#include <functional>
#include <memory>

class QEvent;
class QLabel;
class QMenu;
class QTimer;
class QToolButton;

namespace obscam {
class AppState;
}

namespace obscam::platform {
struct DisplayDescriptor;
}

namespace obscam::ui {

class MeteredIconButton;
class ResizeLensOverlay;

// Floating capture-region frame overlay with an exact 3 px outer border drawn
// outside the inner capture rectangle and a completely click-through interior.
//
// Operates in three modes:
// - Interactive: Rectangle mode — edge/corner drag resize (including reversed
//   drags and odd dimensions), keyboard nudge, and collapsible 29 px toolbar.
// - PassiveAroundMouse: click-through 3 px border following the mouse cursor.
// - PassiveWindow: click-through 3 px border hugging a bound window's visible
//   DWMWA_EXTENDED_FRAME_BOUNDS rectangle.
class RegionFrameWindow final : public QWidget {
    Q_OBJECT

public:
    enum class DisplayMode {
        Hidden,
        Interactive,
        PassiveAroundMouse,
        PassiveWindow,
    };

    static constexpr int kBorderWidth = 3;
    static constexpr int kToolbarHeight = 29;
    static constexpr int kMinToolbarWidth = 428;

    explicit RegionFrameWindow(AppState *state, QWidget *parent = nullptr);
    ~RegionFrameWindow() override;

    void setDisplayMode(DisplayMode mode);
    DisplayMode displayMode() const { return m_mode; }

    void setInnerRect(const QRect &physicalInnerRect);
    QRect innerRect() const { return m_innerRect; }

    void setToolbarFolded(bool folded, bool persist = true);
    bool isToolbarFolded() const { return m_toolbarFolded; }

    void setFullscreenExpanded(bool expanded);
    bool isFullscreenExpanded() const { return m_fullscreenExpanded; }

    void setBlurActive(bool active);
    bool isBlurActive() const { return m_blurActive; }

    void applyExclusion(bool exclude);
    void setAudioLevels(float speakerLevel, float micLevel);
    void flashCaptureBorder(int durationMs = 220);
    void refreshFromState();

    // Opens the shared Size preset/recent/aspect/custom menu at globalPos.
    void showSizeMenuAt(const QPoint &globalPos);

signals:
    void regionChanged(const QRect &newInnerRect, bool finished, bool persist = true);
    void selectAreaRequested();
    void pickWindowRequested();
    void fullscreenRequested();
    void customSizeRequested();
    void startStopRequested();
    void pauseRequested();
    void captureImageRequested();
    void copyClipboardRequested();
    void blurToggled(bool enabled);
    void hideFrameRequested();
    void openOutputFolderRequested();
    void openFileListRequested();
    void exitModeRequested();
    void exitAppRequested();
    void drawingPendingRequested();
    void webcamPreviewPendingRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    enum EdgeFlag {
        EdgeNone = 0,
        EdgeLeft = 1 << 0,
        EdgeRight = 1 << 1,
        EdgeTop = 1 << 2,
        EdgeBottom = 1 << 3,
    };

    void buildToolbar();
    void updateGeometryAndMask();
    void applyWindowGeometryForDisplay(const QRect &logicalGeom,
                                       const platform::DisplayDescriptor &disp,
                                       bool singleDisplay,
                                       bool dragging);
    int hitTestBorder(const QPoint &localPos) const;
    void updateCursorForEdges(int edges);
    void showHamburgerMenu();
    void populateSizeMenu(QMenu *menu, const QString &selectShortcut);
    void applyPresetSize(const QSize &size, bool centerOnDisplay = false);
    void fitAspectRatio(int numW, int numH);
    void centerOnCurrentDisplay();
    void installHoverHint(QWidget *control, std::function<QString()> textFn);
    void clearHoverHint();
    void refreshReadoutText();
    void updateResizeLens(const QPoint &cursorPhys);
    void hideResizeLens();
    void ensureDragDisplay(const QPoint &physPt);
    void clearDragDisplay();
    QPoint physToLogFast(const QPoint &phys) const;
    QRect physToLogFast(const QRect &phys) const;
    QPoint logToPhysFast(const QPoint &log) const;
    void applyDragStep(const QPoint &gpPhys, Qt::KeyboardModifiers mods);
    void cancelActiveDrag();
    QMenu *createDarkMenu();

    AppState *m_state = nullptr;
    DisplayMode m_mode = DisplayMode::Hidden;
    QRect m_innerRect{320, 180, 1280, 720};
    QRect m_borderRectLocal;
    QRect m_toolbarRectLocal;
    bool m_toolbarFolded = false;
    bool m_fullscreenExpanded = false;
    bool m_hasFloatingBarPos = false;
    QRect m_savedRectBeforeFullscreen;
    QPoint m_floatingBarPosLog;
    QPoint m_dragAnchorBarLog;
    bool m_blurActive = false;
    bool m_excluded = true;
    bool m_captureFlash = false;
    QTimer *m_captureFlashTimer = nullptr;
    int m_opacityPct = 100;
    QWidget *m_hoveredControl = nullptr;
    std::function<QString()> m_hoveredHintFn;

    // Drag / resize state
    bool m_draggingMove = false;
    bool m_draggingResize = false;
    int m_resizeEdges = EdgeNone;
    QPoint m_dragStartPhys;
    QRect m_dragAnchorInner;
    bool m_dragDispValid = false;
    QRect m_dragDispPhys;
    QRect m_dragDispLog;
    qreal m_dragDpr = 1.0;
    QTimer *m_dragCoalesceTimer = nullptr;
    QElapsedTimer m_lastDragApply;
    bool m_hasPendingDrag = false;
    QPoint m_pendingDragPhys;
    Qt::KeyboardModifiers m_pendingDragMods = Qt::NoModifier;
    bool m_hasMask = false;
    bool m_lastMaskShowBar = false;
    QRect m_lastMaskBorderLocal;
    QRect m_lastMaskToolbarLocal;
    QString m_lastReadoutText;
    QTimer *m_dpiSettleTimer = nullptr;
    bool m_repositioning = false;
    std::unique_ptr<ResizeLensOverlay> m_resizeLens;

    // Toolbar widgets
    QWidget *m_toolbar = nullptr;
    QToolButton *m_menuBtn = nullptr;
    QToolButton *m_sizeBtn = nullptr;
    QToolButton *m_pickAreaBtn = nullptr;
    QToolButton *m_adjustBtn = nullptr;
    QToolButton *m_blurBtn = nullptr;
    QToolButton *m_webcamBtn = nullptr;
    QLabel *m_readoutLabel = nullptr;
    MeteredIconButton *m_speakerBtn = nullptr;
    MeteredIconButton *m_micBtn = nullptr;
    QToolButton *m_pauseBtn = nullptr;
    QToolButton *m_recBtn = nullptr;
    QToolButton *m_captureBtn = nullptr;
    QToolButton *m_drawBtn = nullptr;
    QToolButton *m_foldBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;
};

} // namespace obscam::ui
