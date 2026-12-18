#include "ui/overlays/DevicePreviewWindow.h"

#include "core/AppState.h"
#include "obs/ObsEngine.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"
#include "ui/widgets/LevelMeter.h"

#include <QCloseEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QShowEvent>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <graphics/graphics.h>
#include <obs.h>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kResizeBorderPx = 6;
constexpr int kMinWindowW = 420;
constexpr int kMinWindowH = 290;

QFrame *makeToolbarSep(QWidget *parent)
{
    auto *sep = new QFrame(parent);
    sep->setFixedSize(1, 16);
    sep->setStyleSheet(QStringLiteral("background-color: #2f3e52; border: none;"));
    return sep;
}

class EmptyDevicePage final : public QWidget {
public:
    explicit EmptyDevicePage(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent, true);
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        QLinearGradient grad(0.0, 0.0, 0.0, static_cast<qreal>(height()));
        grad.setColorAt(0.0, QColor(0x1b, 0x4b, 0x86));
        grad.setColorAt(1.0, QColor(0x27, 0x62, 0xaa));
        p.fillRect(rect(), grad);
    }
};

} // namespace

class ObsDisplayWidget final : public QWidget {
    Q_OBJECT

public:
    explicit ObsDisplayWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("ObsDisplayWidget"));
        setAttribute(Qt::WA_NativeWindow, true);
        setAttribute(Qt::WA_PaintOnScreen, true);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
    }

    ~ObsDisplayWidget() override
    {
        destroyDisplay();
    }

    QPaintEngine *paintEngine() const override { return nullptr; }

    void ensureDisplay()
    {
        if (m_display || !obs_initialized() || !isVisible()) {
            return;
        }
        const qreal dpr = devicePixelRatioF();
        const uint32_t cx = static_cast<uint32_t>(qMax(1, qRound(width() * dpr)));
        const uint32_t cy = static_cast<uint32_t>(qMax(1, qRound(height() * dpr)));

        gs_init_data init{};
        init.cx = cx;
        init.cy = cy;
        init.format = GS_BGRA;
        init.zsformat = GS_ZS_NONE;
        init.window.hwnd = reinterpret_cast<void *>(winId());

        // obs_display_create takes 0xAABBGGRR (matches #101822 window chrome).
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

signals:
    void doubleClicked();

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
            const qreal dpr = devicePixelRatioF();
            const uint32_t cx = static_cast<uint32_t>(qMax(1, qRound(width() * dpr)));
            const uint32_t cy = static_cast<uint32_t>(qMax(1, qRound(height() * dpr)));
            obs_display_resize(m_display, cx, cy);
        }
    }

    void paintEvent(QPaintEvent * /*event*/) override {}

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            emit doubleClicked();
            event->accept();
            return;
        }
        QWidget::mouseDoubleClickEvent(event);
    }

private:
    static void drawCallback(void * /*param*/, uint32_t cx, uint32_t cy)
    {
        if (!obs_initialized() || cx == 0 || cy == 0) {
            return;
        }
        obs_video_info ovi{};
        if (!obs_get_video_info(&ovi) || ovi.base_width == 0 || ovi.base_height == 0) {
            return;
        }

        const float targetAspect = static_cast<float>(cx) / static_cast<float>(cy);
        const float baseAspect = static_cast<float>(ovi.base_width) / static_cast<float>(ovi.base_height);
        int vx = 0;
        int vy = 0;
        int vw = static_cast<int>(cx);
        int vh = static_cast<int>(cy);
        if (targetAspect > baseAspect) {
            vw = qMax(1, static_cast<int>(static_cast<float>(cy) * baseAspect));
            vx = (static_cast<int>(cx) - vw) / 2;
        } else {
            vh = qMax(1, static_cast<int>(static_cast<float>(cx) / baseAspect));
            vy = (static_cast<int>(cy) - vh) / 2;
        }

        gs_viewport_push();
        gs_projection_push();
        gs_set_viewport(vx, vy, vw, vh);
        gs_ortho(0.0f, static_cast<float>(ovi.base_width),
                 0.0f, static_cast<float>(ovi.base_height),
                 -100.0f, 100.0f);
        obs_render_main_texture();
        gs_projection_pop();
        gs_viewport_pop();
    }

    obs_display_t *m_display = nullptr;
};

DevicePreviewWindow::DevicePreviewWindow(AppState *state, ObsEngine *obsEngine, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
    , m_obs(obsEngine)
{
    setObjectName(QStringLiteral("DevicePreviewWindow"));
    setWindowTitle(QStringLiteral("Obscam - Device"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowSystemMenuHint);
    setMinimumSize(kMinWindowW, kMinWindowH);
    resize(kDefaultWidth, kDefaultHeight);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(QStringLiteral("QWidget#DevicePreviewWindow { background-color: #101822; border: 1px solid #2b3a4e; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);

    buildToolbar();
    root->addWidget(m_toolbar);

    m_viewportStack = new QStackedWidget(this);
    m_emptyPage = buildEmptyPage();
    m_displayWidget = new ObsDisplayWidget(m_viewportStack);
    connect(m_displayWidget, &ObsDisplayWidget::doubleClicked, this, &DevicePreviewWindow::toggleFullscreen);
    m_viewportStack->addWidget(m_emptyPage);     // 0
    m_viewportStack->addWidget(m_displayWidget); // 1
    root->addWidget(m_viewportStack, 1);

    connect(m_state, &AppState::targetChanged, this, &DevicePreviewWindow::refreshFromState);
    connect(m_state, &AppState::phaseChanged, this, &DevicePreviewWindow::refreshFromState);
    connect(m_state, &AppState::readinessChanged, this, &DevicePreviewWindow::refreshFromState);
    connect(m_state, &AppState::settingsChanged, this, &DevicePreviewWindow::refreshFromState);
    connect(m_state, &AppState::telemetryChanged, this, [this]() {
        const RecorderPhase p = m_state->phase();
        if (p == RecorderPhase::Recording || p == RecorderPhase::Paused) {
            m_statusLabel->setText(platform::formatDurationHms(m_state->telemetry().elapsedMs));
        }
    });

    refreshFromState();
}

DevicePreviewWindow::~DevicePreviewWindow()
{
    destroyDisplay();
}

void DevicePreviewWindow::buildToolbar()
{
    m_toolbar = new QWidget(this);
    m_toolbar->setObjectName(QStringLiteral("DeviceToolbar"));
    m_toolbar->setFixedHeight(kToolbarHeight);
    m_toolbar->setStyleSheet(QStringLiteral(
        "QWidget#DeviceToolbar { background-color: #131b26; border-bottom: 1px solid #253244; }"
        "QToolButton { background: transparent; border: none; color: #e2e8f0; padding: 0; }"
        "QToolButton:hover:enabled { background-color: rgba(255, 255, 255, 0.10); }"
        "QToolButton:disabled { color: #64748b; }"
        "QToolButton#CloseBtn:hover { background-color: #c42b1c; }"
        "QToolButton#MiniRecBtn { font-family: \"Segoe UI\"; font-size: 11.5px; font-weight: 700; padding: 0 7px; }"
        "QLabel#DeviceStatusLabel { color: #cbd5e1; font-family: \"Segoe UI\"; font-size: 11.5px; background: transparent; padding: 0 8px; }"));

    auto *l = new QHBoxLayout(m_toolbar);
    l->setContentsMargins(2, 0, 1, 0);
    l->setSpacing(0);

    auto makeBtn = [&](const QString &icon, const QString &tip, int w = 27) {
        auto *b = new QToolButton(m_toolbar);
        b->setFixedSize(w, kToolbarHeight - 1);
        b->setIconSize({15, 15});
        if (!icon.isEmpty()) {
            b->setIcon(makeTintedIcon(icon, {15, 15}, QColor(0xcb, 0xd5, 0xe1)));
        }
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_menuBtn = makeBtn(QStringLiteral("menu-hamburger"), QStringLiteral("Menu"));
    m_menuBtn->setObjectName(QStringLiteral("DeviceMenuBtn"));
    connect(m_menuBtn, &QToolButton::clicked, this, &DevicePreviewWindow::showHamburgerMenu);
    l->addWidget(m_menuBtn);

    m_zoomBtn = makeBtn(QStringLiteral("rect-outline"), QStringLiteral("Preview size"));
    m_zoomBtn->setObjectName(QStringLiteral("DeviceZoomBtn"));
    connect(m_zoomBtn, &QToolButton::clicked, this, [this]() {
        showZoomMenuAt(m_zoomBtn->mapToGlobal(QPoint(0, m_zoomBtn->height())));
    });
    l->addWidget(m_zoomBtn);

    m_settingsBtn = makeBtn(QStringLiteral("gear"), QStringLiteral("Device settings"));
    m_settingsBtn->setObjectName(QStringLiteral("DeviceSettingsBtn"));
    connect(m_settingsBtn, &QToolButton::clicked, this, &DevicePreviewWindow::selectDeviceRequested);
    l->addWidget(m_settingsBtn);

    l->addSpacing(3);
    l->addWidget(makeToolbarSep(m_toolbar));
    l->addSpacing(2);

    m_speakerBtn = makeBtn(QStringLiteral("speaker"), QStringLiteral("Enable / Disable sound"), 26);
    connect(m_speakerBtn, &QToolButton::clicked, this, [this]() {
        m_state->updateSettings([](Settings &s) {
            if (s.audio.recordSound && s.audio.speakerEnabled) {
                s.audio.speakerEnabled = false;
            } else {
                s.audio.recordSound = true;
                s.audio.speakerEnabled = true;
                if (s.audio.speakerDeviceId.isEmpty()) {
                    s.audio.speakerDeviceId = QStringLiteral("default");
                }
            }
        });
    });
    l->addWidget(m_speakerBtn);

    m_levelMeter = new LevelMeter(LevelMeter::Orientation::Horizontal,
                                  QColor(0x22, 0xc5, 0x5e), QColor(0x2a, 0x38, 0x4b), m_toolbar);
    m_levelMeter->setFixedSize(56, 12);
    l->addSpacing(4);
    l->addWidget(m_levelMeter, 0, Qt::AlignVCenter);

    m_statusLabel = new QLabel(m_toolbar);
    m_statusLabel->setObjectName(QStringLiteral("DeviceStatusLabel"));
    l->addWidget(m_statusLabel);

    l->addStretch(1);

    m_pauseBtn = makeBtn(QStringLiteral("pause"), QStringLiteral("Pause / Resume"), 26);
    m_pauseBtn->setVisible(false);
    connect(m_pauseBtn, &QToolButton::clicked, this, &DevicePreviewWindow::pauseRequested);
    l->addWidget(m_pauseBtn);

    m_recBtn = new QToolButton(m_toolbar);
    m_recBtn->setObjectName(QStringLiteral("MiniRecBtn"));
    m_recBtn->setFixedHeight(kToolbarHeight - 1);
    m_recBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_recBtn->setIconSize({14, 14});
    m_recBtn->setCursor(Qt::PointingHandCursor);
    connect(m_recBtn, &QToolButton::clicked, this, &DevicePreviewWindow::startStopRequested);
    l->addWidget(m_recBtn);

    m_captureBtn = makeBtn(QStringLiteral("camera"), QStringLiteral("Capture image"), 26);
    connect(m_captureBtn, &QToolButton::clicked, this, &DevicePreviewWindow::captureImageRequested);
    l->addWidget(m_captureBtn);

    l->addSpacing(3);
    l->addWidget(makeToolbarSep(m_toolbar));
    l->addSpacing(1);

    m_closeBtn = makeBtn(QStringLiteral("win-close"), QStringLiteral("Close device preview"), 26);
    m_closeBtn->setObjectName(QStringLiteral("CloseBtn"));
    connect(m_closeBtn, &QToolButton::clicked, this, &QWidget::close);
    l->addWidget(m_closeBtn);
}

QWidget *DevicePreviewWindow::buildEmptyPage()
{
    auto *page = new EmptyDevicePage(m_viewportStack);
    page->setObjectName(QStringLiteral("DeviceEmptyPage"));

    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(24, 24, 24, 24);
    v->setSpacing(18);
    v->addStretch(1);

    auto *iconsRow = new QHBoxLayout();
    iconsRow->setSpacing(28);
    iconsRow->addStretch(1);
    const QColor tint(255, 255, 255, 200);
    for (const char *name : {"mode-device", "webcam", "mode-game"}) {
        auto *lbl = new QLabel(page);
        lbl->setPixmap(makeTintedIcon(QString::fromLatin1(name), {44, 44}, tint).pixmap(44, 44));
        lbl->setStyleSheet(QStringLiteral("background: transparent;"));
        iconsRow->addWidget(lbl);
    }
    iconsRow->addStretch(1);
    v->addLayout(iconsRow);

    auto *promptBtn = new QPushButton(QStringLiteral("Please select device!"), page);
    promptBtn->setObjectName(QStringLiteral("SelectDevicePromptBtn"));
    promptBtn->setFlat(true);
    promptBtn->setCursor(Qt::PointingHandCursor);
    promptBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; border: none; color: #ffffff; "
        "font-family: \"Segoe UI\"; font-size: 14px; text-decoration: underline; padding: 4px 10px; }"
        "QPushButton:hover { color: #bfdbfe; }"));
    connect(promptBtn, &QPushButton::clicked, this, &DevicePreviewWindow::selectDeviceRequested);
    v->addWidget(promptBtn, 0, Qt::AlignHCenter);

    v->addStretch(1);
    return page;
}

void DevicePreviewWindow::showPreview(const QWidget *anchorWindow)
{
    if (!m_positionedOnce) {
        m_positionedOnce = true;
        QRect avail(0, 0, 1920, 1080);
        if (QScreen *scr = (anchorWindow ? anchorWindow->screen() : QGuiApplication::primaryScreen())) {
            avail = scr->availableGeometry();
        }
        int x = avail.center().x() - width() / 2;
        int y = avail.center().y() - height() / 2;
        if (anchorWindow && anchorWindow->isVisible()) {
            const QRect ag = anchorWindow->frameGeometry();
            if (ag.right() + 14 + width() <= avail.right()) {
                x = ag.right() + 14;
                y = qBound(avail.top(), ag.top(), avail.bottom() - height());
            } else if (ag.left() - 14 - width() >= avail.left()) {
                x = ag.left() - 14 - width();
                y = qBound(avail.top(), ag.top(), avail.bottom() - height());
            }
        }
        move(x, y);
    }
    refreshFromState();
    if (!isVisible()) {
        show();
    } else {
        raise();
    }
    if (m_viewportStack->currentWidget() == m_displayWidget) {
        m_displayWidget->ensureDisplay();
    }
}

void DevicePreviewWindow::hidePreview()
{
    m_suppressCloseSignal = true;
    destroyDisplay();
    if (isFullScreen()) {
        showNormal();
    }
    if (isVisible()) {
        hide();
    }
    m_suppressCloseSignal = false;
}

void DevicePreviewWindow::destroyDisplay()
{
    if (m_displayWidget) {
        m_displayWidget->destroyDisplay();
    }
}

void DevicePreviewWindow::setAudioLevels(float left, float right)
{
    if (m_levelMeter) {
        m_levelMeter->setLevels(left, right);
    }
}

void DevicePreviewWindow::applyZoomPercent(int percent)
{
    if (percent <= 0) {
        return;
    }
    if (isFullScreen()) {
        showNormal();
        platform::applyWindows11RoundedCorners(this, true);
    }
    QSize base(640, 480);
    if (m_obs && m_obs->isInitialized() && !m_state->target().deviceId.isEmpty()) {
        const QSize bs = m_obs->baseSize();
        if (bs.width() >= 16 && bs.height() >= 16) {
            base = bs;
        }
    }
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
    int targetW = qRound((base.width() / dpr) * (percent / 100.0)) + 2;
    int targetH = qRound((base.height() / dpr) * (percent / 100.0)) + kToolbarHeight + 2;

    if (QScreen *scr = screen() ? screen() : QGuiApplication::primaryScreen()) {
        const QRect avail = scr->availableGeometry();
        targetW = qBound(kMinWindowW, targetW, avail.width());
        targetH = qBound(kMinWindowH, targetH, avail.height());
    } else {
        targetW = qMax(kMinWindowW, targetW);
        targetH = qMax(kMinWindowH, targetH);
    }
    resize(targetW, targetH);
}

void DevicePreviewWindow::toggleFullscreen()
{
    if (isFullScreen()) {
        showNormal();
        platform::applyWindows11RoundedCorners(this, true);
    } else {
        showFullScreen();
    }
}

void DevicePreviewWindow::refreshFromState()
{
    const CaptureTarget &t = m_state->target();
    const auto &a = m_state->settings().audio;
    const bool hasDevice = !t.deviceId.isEmpty();

    if (hasDevice) {
        m_viewportStack->setCurrentWidget(m_displayWidget);
        if (isVisible()) {
            m_displayWidget->ensureDisplay();
        }
        setWindowTitle(QStringLiteral("%1 - Obscam").arg(t.deviceName));
    } else {
        m_displayWidget->destroyDisplay();
        m_viewportStack->setCurrentWidget(m_emptyPage);
        setWindowTitle(QStringLiteral("Obscam - Device"));
    }

    const bool spkOn = a.recordSound && a.speakerEnabled;
    m_speakerBtn->setIcon(makeTintedIcon(spkOn ? QStringLiteral("speaker") : QStringLiteral("speaker-muted"),
                                         {15, 15}, spkOn ? QColor(0xe2, 0xe8, 0xf0) : QColor(0x64, 0x74, 0x8b)));
    m_levelMeter->setMuted(!spkOn);

    const RecorderPhase phase = m_state->phase();
    const bool active = (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Stopping);
    const bool paused = (phase == RecorderPhase::Paused);
    const bool ready = (m_state->mode() == CaptureMode::Device && hasDevice && m_state->targetReady());

    m_pauseBtn->setVisible(active);
    m_pauseBtn->setEnabled(phase == RecorderPhase::Recording || phase == RecorderPhase::Paused);
    m_pauseBtn->setIcon(makeTintedIcon(QStringLiteral("pause"), {14, 14},
                                       paused ? QColor(0x2d, 0x92, 0xfe) : Qt::white));

    if (active) {
        m_recBtn->setText(QStringLiteral("STOP"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {11, 11}, QColor(0xff, 0x3b, 0x30)));
        m_recBtn->setEnabled(phase != RecorderPhase::Stopping);
        m_statusLabel->setText(platform::formatDurationHms(m_state->telemetry().elapsedMs));
    } else if (phase == RecorderPhase::Countdown) {
        m_recBtn->setText(QStringLiteral("CANCEL"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {11, 11}, QColor(0xff, 0x3b, 0x30)));
        m_recBtn->setEnabled(true);
        m_statusLabel->setText(QStringLiteral("Starting..."));
    } else {
        m_recBtn->setText(QStringLiteral("REC"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("rec-dot"), {14, 14},
                                         ready ? QColor(0xff, 0x2a, 0x24) : QColor(0x64, 0x74, 0x8b)));
        m_recBtn->setEnabled(phase != RecorderPhase::Starting && ready);
        m_statusLabel->setText(hasDevice ? t.deviceName : QString());
    }

    const bool canCapture = hasDevice && m_state->stillCaptureReady();
    m_captureBtn->setEnabled(canCapture);
    m_captureBtn->setIcon(makeTintedIcon(QStringLiteral("camera"), {15, 15},
                                         canCapture ? QColor(0xcb, 0xd5, 0xe1) : QColor(0x64, 0x74, 0x8b)));
    m_settingsBtn->setEnabled(!m_state->isSessionActive());
}

QMenu *DevicePreviewWindow::createDarkMenu()
{
    auto *menu = new QMenu(this);
    menu->setStyleSheet(QStringLiteral(
        "QMenu { background-color: #1f2b3a; border: 1px solid #38495e; color: #e2e8f0; padding: 4px 0; font-size: 12px; }"
        "QMenu::item { padding: 5px 24px 5px 20px; }"
        "QMenu::item:selected { background-color: #2d5f9e; color: #ffffff; }"
        "QMenu::item:disabled { color: #64748b; }"
        "QMenu::separator { height: 1px; background: #334356; margin: 4px 0; }"));
    return menu;
}

void DevicePreviewWindow::populateZoomMenu(QMenu *menu)
{
    connect(menu->addAction(QStringLiteral("50%\tAlt+1")), &QAction::triggered, this, [this]() { applyZoomPercent(50); });
    connect(menu->addAction(QStringLiteral("100%\tAlt+2")), &QAction::triggered, this, [this]() { applyZoomPercent(100); });
    connect(menu->addAction(QStringLiteral("150%\tAlt+3")), &QAction::triggered, this, [this]() { applyZoomPercent(150); });
    connect(menu->addAction(QStringLiteral("200%\tAlt+4")), &QAction::triggered, this, [this]() { applyZoomPercent(200); });
    menu->addSeparator();
    connect(menu->addAction(isFullScreen() ? QStringLiteral("Exit fullscreen\tEsc") : QStringLiteral("Fullscreen\tEnter")),
            &QAction::triggered, this, &DevicePreviewWindow::toggleFullscreen);
}

void DevicePreviewWindow::showHamburgerMenu()
{
    QMenu *menu = createDarkMenu();
    QAction *selAct = menu->addAction(QStringLiteral("Device settings..."));
    selAct->setEnabled(!m_state->isSessionActive());
    connect(selAct, &QAction::triggered, this, &DevicePreviewWindow::selectDeviceRequested);

    menu->addSeparator();
    QMenu *sizeSub = menu->addMenu(QStringLiteral("Size"));
    populateZoomMenu(sizeSub);

    menu->addSeparator();
    connect(menu->addAction(QStringLiteral("Open output folder")), &QAction::triggered,
            this, &DevicePreviewWindow::openOutputFolderRequested);
    connect(menu->addAction(QStringLiteral("Close")), &QAction::triggered, this, &QWidget::close);

    menu->exec(m_menuBtn->mapToGlobal(QPoint(0, m_menuBtn->height())));
    menu->deleteLater();
}

void DevicePreviewWindow::showZoomMenuAt(const QPoint &globalPos)
{
    QMenu *menu = createDarkMenu();
    populateZoomMenu(menu);
    menu->exec(globalPos);
    menu->deleteLater();
}

bool DevicePreviewWindow::isInteractiveToolbarPoint(const QPoint &localPos) const
{
    if (!m_toolbar || !m_toolbar->geometry().contains(localPos)) {
        return false;
    }
    const QPoint tbPos = m_toolbar->mapFromParent(localPos);
    for (QWidget *child = m_toolbar->childAt(tbPos); child && child != m_toolbar; child = child->parentWidget()) {
        if (qobject_cast<QToolButton *>(child) || qobject_cast<QPushButton *>(child)) {
            return true;
        }
    }
    return false;
}

void DevicePreviewWindow::keyPressEvent(QKeyEvent *event)
{
    const Qt::KeyboardModifiers mods = event->modifiers();
    if (mods.testFlag(Qt::AltModifier)) {
        switch (event->key()) {
        case Qt::Key_1: applyZoomPercent(50); event->accept(); return;
        case Qt::Key_2: applyZoomPercent(100); event->accept(); return;
        case Qt::Key_3: applyZoomPercent(150); event->accept(); return;
        case Qt::Key_4: applyZoomPercent(200); event->accept(); return;
        default: break;
        }
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        toggleFullscreen();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && isFullScreen()) {
        toggleFullscreen();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void DevicePreviewWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::applyWindows11RoundedCorners(this, !isFullScreen());
}

void DevicePreviewWindow::closeEvent(QCloseEvent *event)
{
    destroyDisplay();
    QWidget::closeEvent(event);
    if (!m_suppressCloseSignal) {
        emit closedByUser();
    }
}

bool DevicePreviewWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result && !isFullScreen()) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST) {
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

                if (ly >= 0 && ly < kToolbarHeight + 2 && !isInteractiveToolbarPoint(QPoint(lx, ly))) {
                    *result = HTCAPTION;
                    return true;
                }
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

#include "DevicePreviewWindow.moc"
