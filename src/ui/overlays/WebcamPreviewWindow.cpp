#include "ui/overlays/WebcamPreviewWindow.h"

#include "core/AppState.h"
#include "obs/ObsEngine.h"
#include "platform/WindowUtils.h"

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>
#include <atomic>

#include <graphics/graphics.h>
#include <graphics/matrix4.h>
#include <obs.h>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kResizeBorderPx = 6;
constexpr int kDefaultW = 320;
constexpr int kDefaultH = 180;

} // namespace

class WebcamDisplayWidget final : public QWidget {
    Q_OBJECT

public:
    explicit WebcamDisplayWidget(ObsEngine *obsEngine, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_obs(obsEngine)
    {
        setAttribute(Qt::WA_NativeWindow, true);
        setAttribute(Qt::WA_PaintOnScreen, true);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
    }

    ~WebcamDisplayWidget() override
    {
        destroyDisplay();
    }

    QPaintEngine *paintEngine() const override { return nullptr; }

    void setRotateDeg(int deg) { m_rotateDeg.store(((deg % 360) + 360) % 360, std::memory_order_relaxed); }

    void ensureDisplay()
    {
        if (m_display || !obs_initialized() || !isVisible()) {
            return;
        }
        const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
        gs_init_data init{};
        init.cx = static_cast<uint32_t>(qMax(1, qRound(width() * dpr)));
        init.cy = static_cast<uint32_t>(qMax(1, qRound(height() * dpr)));
        init.format = GS_BGRA;
        init.zsformat = GS_ZS_NONE;
        init.window.hwnd = reinterpret_cast<void *>(winId());
        m_display = obs_display_create(&init, 0xFF221810u);
        if (m_display) {
            obs_display_add_draw_callback(m_display, drawCallback, this);
        }
    }

    void destroyDisplay()
    {
        if (!m_display) {
            return;
        }
        if (obs_initialized()) {
            obs_display_remove_draw_callback(m_display, drawCallback, this);
            obs_display_destroy(m_display);
        }
        m_display = nullptr;
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        ensureDisplay();
    }

    void hideEvent(QHideEvent *event) override
    {
        destroyDisplay();
        QWidget::hideEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        if (!m_display) {
            ensureDisplay();
            return;
        }
        if (obs_initialized()) {
            const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
            obs_display_resize(m_display,
                               static_cast<uint32_t>(qMax(1, qRound(width() * dpr))),
                               static_cast<uint32_t>(qMax(1, qRound(height() * dpr))));
        }
    }

    void paintEvent(QPaintEvent * /*event*/) override {}

private:
    static void drawCallback(void *param, uint32_t cx, uint32_t cy)
    {
        auto *self = static_cast<WebcamDisplayWidget *>(param);
        if (!self || !self->m_obs || !obs_initialized() || cx == 0 || cy == 0) {
            return;
        }
        obs_source_t *ref = self->m_obs->sceneGraph().acquireWebcamOverlaySource();
        if (!ref) {
            return;
        }
        const uint32_t sw = obs_source_get_width(ref);
        const uint32_t sh = obs_source_get_height(ref);
        if (sw > 0 && sh > 0) {
            const int rot = self->m_rotateDeg.load(std::memory_order_relaxed);
            const bool swapped = (rot == 90 || rot == 270);
            const float effW = static_cast<float>(swapped ? sh : sw);
            const float effH = static_cast<float>(swapped ? sw : sh);
            const float scale = qMin(static_cast<float>(cx) / effW, static_cast<float>(cy) / effH);

            gs_viewport_push();
            gs_projection_push();
            gs_matrix_push();
            gs_set_viewport(0, 0, static_cast<int>(cx), static_cast<int>(cy));
            gs_ortho(0.0f, static_cast<float>(cx), 0.0f, static_cast<float>(cy), -100.0f, 100.0f);
            gs_matrix_identity();
            gs_matrix_translate3f(cx * 0.5f, cy * 0.5f, 0.0f);
            if (rot != 0) {
                gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, static_cast<float>(qDegreesToRadians(static_cast<double>(rot))));
            }
            gs_matrix_scale3f(scale, scale, 1.0f);
            gs_matrix_translate3f(-static_cast<float>(sw) * 0.5f, -static_cast<float>(sh) * 0.5f, 0.0f);
            obs_source_video_render(ref);
            gs_matrix_pop();
            gs_projection_pop();
            gs_viewport_pop();
        }
        obs_source_release(ref);
    }

    ObsEngine *m_obs = nullptr;
    obs_display_t *m_display = nullptr;
    std::atomic<int> m_rotateDeg{0};
};

WebcamPreviewWindow::WebcamPreviewWindow(AppState *state, ObsEngine *obsEngine, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
    , m_obs(obsEngine)
{
    setObjectName(QStringLiteral("WebcamPreviewWindow"));
    setWindowTitle(tr("Obscam Webcam Preview"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setMinimumSize(160, 120);
    resize(kDefaultW, kDefaultH);
    setStyleSheet(QStringLiteral("QWidget#WebcamPreviewWindow { background-color: #101822; border: 1px solid #38495e; }"));

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(1, 1, 1, 1);
    l->setSpacing(0);
    m_display = new WebcamDisplayWidget(m_obs, this);
    l->addWidget(m_display, 1);

    connect(m_state, &AppState::settingsChanged, this, &WebcamPreviewWindow::refreshFromState);
    refreshFromState();
}

WebcamPreviewWindow::~WebcamPreviewWindow()
{
    destroyDisplay();
}

void WebcamPreviewWindow::showPreview()
{
    if (!m_positionedOnce) {
        m_positionedOnce = true;
        if (QScreen *scr = QGuiApplication::primaryScreen()) {
            const QRect avail = scr->availableGeometry();
            move(avail.right() - width() - 24, avail.bottom() - height() - 24);
        }
    }
    refreshFromState();
    const bool wasVis = isVisible();
    show();
    raise();
    m_display->ensureDisplay();
    if (!wasVis) {
        emit visibilityChanged(true);
    }
}

void WebcamPreviewWindow::hidePreview()
{
    const bool wasVis = isVisible();
    m_maximized = false;
    destroyDisplay();
    if (isVisible()) {
        hide();
    }
    if (wasVis) {
        emit visibilityChanged(false);
    }
}

void WebcamPreviewWindow::togglePreview()
{
    if (isVisible()) {
        hidePreview();
    } else {
        showPreview();
    }
}

void WebcamPreviewWindow::toggleMaximize()
{
    if (!isVisible()) {
        return;
    }
    if (!m_maximized) {
        m_normalGeometry = geometry();
        if (QScreen *scr = screen() ? screen() : QGuiApplication::primaryScreen()) {
            setGeometry(scr->availableGeometry());
            m_maximized = true;
        }
    } else {
        if (m_normalGeometry.isValid()) {
            setGeometry(m_normalGeometry);
        }
        m_maximized = false;
    }
}

void WebcamPreviewWindow::destroyDisplay()
{
    if (m_display) {
        m_display->destroyDisplay();
    }
}

void WebcamPreviewWindow::refreshFromState()
{
    if (m_display) {
        m_display->setRotateDeg(m_state->settings().recording.webcam.rotateDeg);
    }
}

void WebcamPreviewWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::applyWindows11RoundedCorners(this, true);
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowExcludeFromCapture(this, true);
}

void WebcamPreviewWindow::closeEvent(QCloseEvent *event)
{
    destroyDisplay();
    m_maximized = false;
    QWidget::closeEvent(event);
    emit visibilityChanged(false);
}

void WebcamPreviewWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        toggleMaximize();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void WebcamPreviewWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && m_maximized) {
        toggleMaximize();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void WebcamPreviewWindow::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background-color: #1f2b3a; border: 1px solid #38495e; color: #e2e8f0; padding: 4px 0; font-size: 12px; }"
        "QMenu::item { padding: 5px 22px; }"
        "QMenu::item:selected { background-color: #2d5f9e; color: #ffffff; }"
        "QMenu::separator { height: 1px; background: #334356; margin: 4px 0; }"));

    connect(menu.addAction(m_maximized ? (tr("Restore") + QStringLiteral("\tShift+Tab"))
                                       : (tr("Maximize") + QStringLiteral("\tShift+Tab"))),
            &QAction::triggered, this, &WebcamPreviewWindow::toggleMaximize);
    menu.addSeparator();
    auto addSize = [&](const QString &lbl, int w, int h) {
        connect(menu.addAction(lbl), &QAction::triggered, this, [this, w, h]() {
            m_maximized = false;
            resize(w, h);
        });
    };
    addSize(tr("Small (240x135)"), 240, 135);
    addSize(tr("Medium (360x202)"), 360, 202);
    addSize(tr("Large (480x270)"), 480, 270);
    menu.addSeparator();
    connect(menu.addAction(tr("Close preview")), &QAction::triggered, this, &WebcamPreviewWindow::hidePreview);
    menu.exec(event->globalPos());
}

bool WebcamPreviewWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST && !m_maximized) {
            RECT wr{};
            if (GetWindowRect(msg->hwnd, &wr)) {
                const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
                const int lx = qRound((GET_X_LPARAM(msg->lParam) - wr.left) / dpr);
                const int ly = qRound((GET_Y_LPARAM(msg->lParam) - wr.top) / dpr);
                const int w = width();
                const int h = height();
                const bool left = (lx >= 0 && lx < kResizeBorderPx);
                const bool right = (lx <= w && lx >= w - kResizeBorderPx);
                const bool top = (ly >= 0 && ly < kResizeBorderPx);
                const bool bottom = (ly <= h && ly >= h - kResizeBorderPx);
                if (top && left) { *result = HTTOPLEFT; return true; }
                if (top && right) { *result = HTTOPRIGHT; return true; }
                if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
                if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
                if (left) { *result = HTLEFT; return true; }
                if (right) { *result = HTRIGHT; return true; }
                if (top) { *result = HTTOP; return true; }
                if (bottom) { *result = HTBOTTOM; return true; }
                *result = HTCAPTION;
                return true;
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

} // namespace obscam::ui

#include "WebcamPreviewWindow.moc"
