#include "ui/overlays/FullscreenControlBar.h"

#include "core/AppState.h"
#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"

#include <QAction>
#include <QCursor>
#include <QEasingCurve>
#include <QEnterEvent>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMargins>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>
#include <QPointer>
#include <QResizeEvent>
#include <QScreen>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>
#include <QWindow>
#include <QtMath>
#include <functional>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kProximityPollMs = 60;
constexpr int kInitialFadeDelayMs = 1500;
constexpr int kLeaveFadeDelayMs = 700;
constexpr int kFadeInMs = 160;
constexpr int kFadeOutMs = 380;
constexpr qreal kClickThroughAlphaThreshold = 0.05;
constexpr QMargins kProximityMargins{48, 24, 48, 48};

QFrame *makeSep(QWidget *parent)
{
    auto *sep = new QFrame(parent);
    sep->setFixedSize(1, 15);
    sep->setStyleSheet(QStringLiteral("background-color: #535c68; border: none;"));
    return sep;
}

class FsHoverHintFilter final : public QObject {
public:
    FsHoverHintFilter(std::function<void(bool)> onHover, QObject *parent)
        : QObject(parent)
        , m_onHover(std::move(onHover))
    {
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (ev->type() == QEvent::Enter && m_onHover) {
            m_onHover(true);
        } else if (ev->type() == QEvent::Leave && m_onHover) {
            m_onHover(false);
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    std::function<void(bool)> m_onHover;
};

QPoint queryMessagePhysicalPos()
{
#ifdef _WIN32
    const DWORD pos = GetMessagePos();
    return QPoint(static_cast<int>(static_cast<qint16>(LOWORD(pos))),
                  static_cast<int>(static_cast<qint16>(HIWORD(pos))));
#else
    return platform::DisplayInfo::logicalToPhysical(QCursor::pos());
#endif
}

platform::DisplayDescriptor resolveAnchorDisplay(const CaptureTarget &target)
{
    if (target.displayId == QLatin1String("all")) {
        return platform::DisplayInfo::primaryDisplay();
    }
    return platform::DisplayInfo::findByDeviceName(target.displayId);
}

} // namespace

FullscreenControlBar::FullscreenControlBar(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    setObjectName(QStringLiteral("FullscreenControlBar"));
    setWindowTitle(QStringLiteral("Obscam Fullscreen Control Bar"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setFixedSize(kBarWidth, kBarHeight);

    m_pinned = m_state->settings().recording.alwaysShowFullscreenControlBar;
    m_alwaysHidden = m_state->settings().recording.alwaysHideFullscreenControlBar;
    m_opacityPct = qBound(20, m_state->settings().ui.regionOpacityPct, 100);
    m_currentOpacity = peakOpacity();
    m_targetOpacity = m_currentOpacity;

    buildUi();

    m_proximityTimer = new QTimer(this);
    m_proximityTimer->setInterval(kProximityPollMs);
    connect(m_proximityTimer, &QTimer::timeout, this, [this]() { evaluateVisibility(false); });

    m_fadeDelayTimer = new QTimer(this);
    m_fadeDelayTimer->setSingleShot(true);
    connect(m_fadeDelayTimer, &QTimer::timeout, this, [this]() {
        if (m_active && !m_pinned && !m_menuOpen && !m_dragging && !isCursorNear()) {
            animateOpacityTo(0.0, kFadeOutMs);
        }
    });

    m_fadeAnim = new QVariantAnimation(this);
    connect(m_fadeAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        applyOpacity(v.toReal());
    });

    m_dpiSettleTimer = new QTimer(this);
    m_dpiSettleTimer->setSingleShot(true);
    m_dpiSettleTimer->setInterval(0);
    connect(m_dpiSettleTimer, &QTimer::timeout, this, &FullscreenControlBar::settleGeometryAfterDpiChange);

    connect(m_state, &AppState::phaseChanged, this, [this]() {
        refreshFromState();
        if (m_active && !m_alwaysHidden) {
            const RecorderPhase ph = m_state->phase();
            if (ph == RecorderPhase::Recording || ph == RecorderPhase::Paused) {
                evaluateVisibility(true);
            }
        }
    });
    connect(m_state, &AppState::readinessChanged, this, [this]() { refreshFromState(); });
    connect(m_state, &AppState::telemetryChanged, this, [this]() { refreshLabels(); });
    connect(m_state, &AppState::settingsChanged, this, [this]() {
        const Settings &s = m_state->settings();
        const bool nextPinned = s.recording.alwaysShowFullscreenControlBar;
        const bool nextHidden = s.recording.alwaysHideFullscreenControlBar;
        const int nextOp = qBound(20, s.ui.regionOpacityPct, 100);
        const bool pinChanged = (nextPinned != m_pinned);
        const bool hideChanged = (nextHidden != m_alwaysHidden);
        const bool opChanged = (nextOp != m_opacityPct);
        m_pinned = nextPinned;
        m_alwaysHidden = nextHidden;
        m_opacityPct = nextOp;
        if (pinChanged) {
            updatePinVisual();
            refreshLabels();
        }
        if (!m_active) {
            return;
        }
        if (m_alwaysHidden) {
            m_proximityTimer->stop();
            m_fadeDelayTimer->stop();
            m_dpiSettleTimer->stop();
            m_fadeAnim->stop();
            m_menuOpen = false;
            m_clickThrough = false;
            hide();
            return;
        }
        if (hideChanged) {
            refreshFromState();
            positionOnTargetDisplay(!m_hasCustomPos);
            m_fadeAnim->stop();
            m_fadeDelayTimer->stop();
            m_clickThrough = false;
            m_currentOpacity = peakOpacity();
            m_targetOpacity = m_currentOpacity;
            setWindowOpacity(m_currentOpacity);
            if (!isVisible()) {
                show();
            }
            platform::setWindowAlwaysOnTop(this, true);
            platform::setWindowClickThrough(this, false);
            platform::setWindowExcludeFromCapture(this, m_excluded);
            evaluateVisibility(true);
        } else if (pinChanged) {
            evaluateVisibility(false);
        } else if (opChanged && m_targetOpacity > 0.0) {
            animateOpacityTo(peakOpacity(), kFadeInMs);
        }
    });

    refreshFromState();
}

void FullscreenControlBar::buildUi()
{
    setStyleSheet(QStringLiteral(
        "QWidget#FullscreenControlBar {"
        "  background: transparent;"
        "  border: none;"
        "}"
        "QToolButton {"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 2px;"
        "  color: #ffffff;"
        "  padding: 0;"
        "}"
        "QToolButton:hover:enabled { background-color: #2d75ce; }"
        "QToolButton:disabled { color: #64748b; }"
        "QToolButton#FsBlurBtn[active=\"true\"] { background-color: #2d75ce; }"
        "QToolButton#FsBlurBtn[active=\"true\"]:hover { background-color: #3b86e0; }"
        "QToolButton#FsCloseBtn:hover:enabled { background-color: #c42b1c; }"
        "QToolButton#FsResBtn {"
        "  font-family: \"Segoe UI\";"
        "  font-size: 13px;"
        "  font-weight: 400;"
        "  padding: 0 5px;"
        "  color: #f1f5f9;"
        "}"
        "QToolButton#FsResBtn:disabled { color: #94a3b8; }"
        "QToolButton#FsRecBtn {"
        "  font-family: \"Segoe UI\";"
        "  font-size: 13px;"
        "  font-weight: 700;"
        "  padding: 0 6px;"
        "  color: #ffffff;"
        "}"
        "QLabel#FsCenterLabel {"
        "  background: transparent;"
        "  color: #f1f5f9;"
        "  font-family: \"Segoe UI\";"
        "  font-size: 13px;"
        "  font-weight: 400;"
        "}"));

    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(10, 0, 8, 0);
    l->setSpacing(0);

    auto makeBtn = [&](const QString &icon, const QString &accName, const QSize &iconSz, int w = 28) {
        auto *b = new QToolButton(this);
        b->setFixedSize(w, 27);
        b->setIconSize(iconSz);
        if (!icon.isEmpty()) {
            b->setIcon(makeTintedIcon(icon, iconSz, QColor(0xe2, 0xe8, 0xf0)));
        }
        b->setAccessibleName(accName);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_menuBtn = makeBtn(QStringLiteral("menu-hamburger"), tr("Menu"), {16, 16}, 28);
    connect(m_menuBtn, &QToolButton::clicked, this, &FullscreenControlBar::showHamburgerMenu);
    installHoverHint(m_menuBtn, []() { return tr("Menu"); });
    l->addWidget(m_menuBtn, 0, Qt::AlignVCenter);

    l->addSpacing(2);
    m_pinBtn = makeBtn(QString(), tr("Pin control bar"), {16, 16}, 28);
    connect(m_pinBtn, &QToolButton::clicked, this, [this]() {
        const bool next = !m_pinned;
        m_state->updateSettings([next](Settings &s) {
            s.recording.alwaysShowFullscreenControlBar = next;
            s.recording.alwaysHideFullscreenControlBar = false;
        });
    });
    installHoverHint(m_pinBtn, [this]() {
        return m_pinned ? tr("Unpin control bar") : tr("Pin control bar");
    });
    l->addWidget(m_pinBtn, 0, Qt::AlignVCenter);

    l->addSpacing(1);
    m_resBtn = new QToolButton(this);
    m_resBtn->setObjectName(QStringLiteral("FsResBtn"));
    m_resBtn->setFixedHeight(27);
    m_resBtn->setText(QStringLiteral("1920x1080"));
    m_resBtn->setAccessibleName(tr("Select display"));
    m_resBtn->setCursor(Qt::PointingHandCursor);
    connect(m_resBtn, &QToolButton::clicked, this, &FullscreenControlBar::showDisplayMenu);
    installHoverHint(m_resBtn, []() { return tr("Select a display"); });
    l->addWidget(m_resBtn, 0, Qt::AlignVCenter);

    l->addSpacing(5);
    l->addWidget(makeSep(this), 0, Qt::AlignVCenter);
    l->addSpacing(6);

    m_blurBtn = makeBtn(QStringLiteral("droplet"), tr("Add blur effect"), {16, 16}, 28);
    m_blurBtn->setObjectName(QStringLiteral("FsBlurBtn"));
    connect(m_blurBtn, &QToolButton::clicked, this, [this]() {
        setBlurActive(!m_blurActive);
        emit blurToggled(m_blurActive);
    });
    installHoverHint(m_blurBtn, [this]() {
        return m_blurActive ? tr("Remove blur effect") : tr("Add blur effect");
    });
    l->addWidget(m_blurBtn, 0, Qt::AlignVCenter);

    l->addSpacing(2);
    m_webcamBtn = makeBtn(QStringLiteral("webcam-circle"), tr("Webcam preview on screen"), {18, 18}, 28);
    connect(m_webcamBtn, &QToolButton::clicked, this, &FullscreenControlBar::webcamPreviewPendingRequested);
    installHoverHint(m_webcamBtn, []() { return tr("Webcam preview"); });
    l->addWidget(m_webcamBtn, 0, Qt::AlignVCenter);

    l->addSpacing(4);
    m_centerLabel = new QLabel(tr("Display 1"), this);
    m_centerLabel->setObjectName(QStringLiteral("FsCenterLabel"));
    m_centerLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_centerLabel->setMinimumWidth(0);
    m_centerLabel->setAlignment(Qt::AlignCenter);
    l->addWidget(m_centerLabel, 1, Qt::AlignVCenter);
    l->addSpacing(4);

    m_pauseBtn = makeBtn(QStringLiteral("pause"), tr("Pause / Resume"), {14, 14}, 26);
    m_pauseBtn->setVisible(false);
    connect(m_pauseBtn, &QToolButton::clicked, this, &FullscreenControlBar::pauseRequested);
    installHoverHint(m_pauseBtn, [this]() {
        return m_state->phase() == RecorderPhase::Paused ? tr("Resume recording")
                                                         : tr("Pause recording");
    });
    l->addWidget(m_pauseBtn, 0, Qt::AlignVCenter);

    m_recBtn = new QToolButton(this);
    m_recBtn->setObjectName(QStringLiteral("FsRecBtn"));
    m_recBtn->setFixedHeight(27);
    m_recBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_recBtn->setIconSize({14, 14});
    m_recBtn->setCursor(Qt::PointingHandCursor);
    m_recBtn->setAccessibleName(tr("Start or stop recording"));
    connect(m_recBtn, &QToolButton::clicked, this, &FullscreenControlBar::startStopRequested);
    installHoverHint(m_recBtn, [this]() {
        const RecorderPhase ph = m_state->phase();
        if (ph == RecorderPhase::Recording || ph == RecorderPhase::Paused || ph == RecorderPhase::Stopping) {
            return tr("Video record - stop");
        }
        if (ph == RecorderPhase::Countdown) {
            return tr("Cancel countdown");
        }
        return tr("Video record - start");
    });
    l->addWidget(m_recBtn, 0, Qt::AlignVCenter);

    l->addSpacing(2);
    m_captureBtn = makeBtn(QStringLiteral("camera"), tr("Capture image"), {18, 18}, 28);
    connect(m_captureBtn, &QToolButton::clicked, this, &FullscreenControlBar::captureImageRequested);
    installHoverHint(m_captureBtn, []() { return tr("Image capture"); });
    l->addWidget(m_captureBtn, 0, Qt::AlignVCenter);

    l->addSpacing(2);
    m_drawBtn = makeBtn(QStringLiteral("pencil"), tr("Drawing mode") + QStringLiteral(" (Ctrl+Alt+D)"), {16, 16}, 28);
    connect(m_drawBtn, &QToolButton::clicked, this, &FullscreenControlBar::drawingPendingRequested);
    installHoverHint(m_drawBtn, []() { return tr("Drawing mode"); });
    l->addWidget(m_drawBtn, 0, Qt::AlignVCenter);

    l->addSpacing(6);
    l->addWidget(makeSep(this), 0, Qt::AlignVCenter);
    l->addSpacing(4);

    m_closeBtn = makeBtn(QStringLiteral("win-close"), tr("Close fullscreen mode"), {14, 14}, 28);
    m_closeBtn->setObjectName(QStringLiteral("FsCloseBtn"));
    m_closeBtn->setIcon(makeTintedIcon(QStringLiteral("win-close"), {14, 14}, QColor(0xcb, 0xd5, 0xe1)));
    connect(m_closeBtn, &QToolButton::clicked, this, &FullscreenControlBar::exitModeRequested);
    installHoverHint(m_closeBtn, []() { return tr("Close"); });
    l->addWidget(m_closeBtn, 0, Qt::AlignVCenter);
}

void FullscreenControlBar::installHoverHint(QWidget *control, std::function<QString()> textFn)
{
    control->installEventFilter(new FsHoverHintFilter([this, control, fn = std::move(textFn)](bool entered) {
        if (entered) {
            m_hoveredControl = control;
            m_hoveredHintFn = fn;
            refreshLabels();
        } else if (m_hoveredControl == control) {
            clearHoverHint();
        }
    }, control));
}

void FullscreenControlBar::clearHoverHint()
{
    if (!m_hoveredControl && !m_hoveredHintFn) {
        return;
    }
    m_hoveredControl = nullptr;
    m_hoveredHintFn = {};
    refreshLabels();
}

void FullscreenControlBar::setActive(bool active)
{
    if (m_active == active) {
        if (m_active) {
            syncTargetDisplay();
            refreshFromState();
        }
        return;
    }
    m_active = active;
    if (!m_active) {
        m_proximityTimer->stop();
        m_fadeDelayTimer->stop();
        m_dpiSettleTimer->stop();
        m_fadeAnim->stop();
        if (m_dragging) {
            releaseMouse();
            m_dragging = false;
            unsetCursor();
        }
        m_menuOpen = false;
        m_clickThrough = false;
        clearHoverHint();
        hide();
        return;
    }

    m_pinned = m_state->settings().recording.alwaysShowFullscreenControlBar;
    m_alwaysHidden = m_state->settings().recording.alwaysHideFullscreenControlBar;
    m_opacityPct = qBound(20, m_state->settings().ui.regionOpacityPct, 100);
    const QString anchorDevice = resolveAnchorDisplay(m_state->target()).deviceName;
    if (anchorDevice.compare(m_lastAnchorDevice, Qt::CaseInsensitive) != 0) {
        m_hasCustomPos = false;
    }
    refreshFromState();
    positionOnTargetDisplay(!m_hasCustomPos);

    m_fadeAnim->stop();
    m_fadeDelayTimer->stop();
    if (m_alwaysHidden) {
        m_menuOpen = false;
        m_clickThrough = false;
        hide();
        return;
    }
    m_clickThrough = false;
    m_currentOpacity = peakOpacity();
    m_targetOpacity = m_currentOpacity;
    setWindowOpacity(m_currentOpacity);
    if (!isVisible()) {
        show();
    }
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowClickThrough(this, false);
    platform::setWindowExcludeFromCapture(this, m_excluded);
    evaluateVisibility(true);
}

void FullscreenControlBar::syncTargetDisplay()
{
    refreshLabels();
    if (!m_active) {
        return;
    }
    const QString anchorDevice = resolveAnchorDisplay(m_state->target()).deviceName;
    if (anchorDevice.compare(m_lastAnchorDevice, Qt::CaseInsensitive) != 0) {
        m_lastAnchorDevice = anchorDevice;
        m_hasCustomPos = false;
        positionOnTargetDisplay(true);
        if (!m_alwaysHidden && !m_menuOpen) {
            m_fadeDelayTimer->stop();
            animateOpacityTo(peakOpacity(), kFadeInMs);
            evaluateVisibility(true);
        }
    }
}

void FullscreenControlBar::applyExclusion(bool exclude)
{
    m_excluded = exclude;
    if (isVisible()) {
        platform::setWindowExcludeFromCapture(this, m_excluded);
    }
}

void FullscreenControlBar::setBlurActive(bool active)
{
    if (m_blurActive == active) {
        return;
    }
    m_blurActive = active;
    m_blurBtn->setProperty("active", m_blurActive);
    m_blurBtn->style()->unpolish(m_blurBtn);
    m_blurBtn->style()->polish(m_blurBtn);
    m_blurBtn->setIcon(makeTintedIcon(m_blurActive ? QStringLiteral("droplet-filled") : QStringLiteral("droplet"),
                                      {16, 16}, m_blurActive ? Qt::white : QColor(0xe2, 0xe8, 0xf0)));
    const QString tip = m_blurActive ? tr("Remove blur effect") : tr("Add blur effect");
    m_blurBtn->setAccessibleName(tip);
    if (m_hoveredControl == m_blurBtn) {
        refreshLabels();
    }
}

void FullscreenControlBar::updatePinVisual()
{
    if (m_pinned) {
        m_pinBtn->setIcon(makeTintedIcon(QStringLiteral("pin"), {16, 16}, QColor(0x31, 0x8e, 0xff)));
    } else {
        m_pinBtn->setIcon(makeTintedIcon(QStringLiteral("pin-unpinned"), {16, 16}, QColor(0xe2, 0xe8, 0xf0)));
    }
    m_pinBtn->setAccessibleName(tr("Pin control bar"));
}

void FullscreenControlBar::refreshFromState()
{
    updatePinVisual();

    const RecorderPhase phase = m_state->phase();
    const bool active = (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Stopping);
    const bool paused = (phase == RecorderPhase::Paused);

    const bool pauseVisChanged = (m_pauseBtn->isVisibleTo(this) != active);
    m_pauseBtn->setVisible(active);
    m_pauseBtn->setEnabled(phase == RecorderPhase::Recording || phase == RecorderPhase::Paused);
    m_pauseBtn->setIcon(makeTintedIcon(QStringLiteral("pause"), {14, 14},
                                       paused ? QColor(0x31, 0x8e, 0xff) : Qt::white));

    if (active) {
        m_recBtn->setText(tr("STOP"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {12, 12}, QColor(0xd5, 0x2a, 0x2a)));
        m_recBtn->setEnabled(phase != RecorderPhase::Stopping);
    } else if (phase == RecorderPhase::Countdown) {
        m_recBtn->setText(tr("CANCEL"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {12, 12}, QColor(0xd5, 0x2a, 0x2a)));
        m_recBtn->setEnabled(true);
    } else {
        m_recBtn->setText(QStringLiteral("REC"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("rec-solid"), {14, 14}, QColor(0xd5, 0x2a, 0x2a)));
        m_recBtn->setEnabled(phase != RecorderPhase::Starting && m_state->targetReady());
    }

    const bool sessionActive = m_state->isSessionActive();
    m_resBtn->setEnabled(!sessionActive);
    m_closeBtn->setEnabled(!sessionActive);
    if (pauseVisChanged && layout()) {
        layout()->activate();
    }
    refreshLabels();
}

void FullscreenControlBar::refreshLabels()
{
    const CaptureTarget &t = m_state->target();
    QRect bounds;
    QString targetLabel;
    if (t.displayId == QLatin1String("all")) {
        bounds = platform::DisplayInfo::virtualPhysicalBounds();
        targetLabel = tr("All display");
    } else {
        const auto d = resolveAnchorDisplay(t);
        bounds = d.physicalRect;
        targetLabel = d.label;
    }
    m_resBtn->setText(QStringLiteral("%1x%2").arg(bounds.width()).arg(bounds.height()));

    QString centerText;
    if (m_hoveredHintFn) {
        centerText = m_hoveredHintFn();
    } else {
        const RecorderPhase phase = m_state->phase();
        if (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused) {
            centerText = platform::formatDurationHms(m_state->telemetry().elapsedMs);
        } else {
            centerText = targetLabel;
        }
    }
    const int availW = (m_centerLabel->width() > 20) ? (m_centerLabel->width() - 4) : 132;
    m_centerLabel->setText(m_centerLabel->fontMetrics().elidedText(centerText, Qt::ElideRight, qMax(48, availW)));
}

int FullscreenControlBar::clampXForDisplay(int desiredX, const QRect &dispLog) const
{
    const int maxMargin = qMax(0, (dispLog.width() - kBarWidth) / 2);
    const int margin = qMin(kHorizontalEdgeMargin, maxMargin);
    const int minX = dispLog.x() + margin;
    const int maxX = qMax(minX, dispLog.x() + dispLog.width() - kBarWidth - margin);
    return qBound(minX, desiredX, maxX);
}

void FullscreenControlBar::positionOnTargetDisplay(bool forceRecenter)
{
    if (m_repositioning) {
        return;
    }
    const auto d = resolveAnchorDisplay(m_state->target());
    const QRect dispLog = d.logicalRect.isValid()
                              ? d.logicalRect
                              : platform::DisplayInfo::physicalToLogical(d.physicalRect);
    m_lastAnchorDevice = d.deviceName;
    const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
    const int fixedY = dispLog.y() + kTopMargin;

    const bool shouldCenter = forceRecenter || !dispLog.contains(geometry().center());
    int targetX = 0;
    if (shouldCenter) {
        const int centerX = dispLog.x() + (dispLog.width() - kBarWidth) / 2;
        targetX = clampXForDisplay(centerX, dispLog);
    } else {
        targetX = clampXForDisplay(x(), dispLog);
    }

    const QRect targetLogRect(targetX, fixedY, kBarWidth, kBarHeight);
    QScreen *targetScreen = platform::DisplayInfo::screenForDisplay(d);

    m_settleRetries = 0;
    m_repositioning = true;

#ifdef _WIN32
    const int barPhysW = qRound(kBarWidth * dpr);
    const int barPhysH = qRound(kBarHeight * dpr);
    const int marginPhys = qMin(qRound(kHorizontalEdgeMargin * dpr),
                                qMax(0, (d.physicalRect.width() - barPhysW) / 2));
    const int minPhysX = d.physicalRect.x() + marginPhys;
    const int maxPhysX = qMax(minPhysX, d.physicalRect.x() + d.physicalRect.width() - barPhysW - marginPhys);
    const int rawPhysX = shouldCenter
                             ? (d.physicalRect.x() + (d.physicalRect.width() - barPhysW) / 2)
                             : (d.physicalRect.x() + qRound((targetX - dispLog.x()) * dpr));
    const int physX = qBound(minPhysX, rawPhysX, maxPhysX);
    const int physY = d.physicalRect.y() + qRound(kTopMargin * dpr);

    bool crossMonitor = false;
    HWND hwnd = reinterpret_cast<HWND>(winId());
    const UINT zFlags = isVisible() ? SWP_NOACTIVATE : (SWP_NOZORDER | SWP_NOACTIVATE);
    HWND insertAfter = isVisible() ? HWND_TOPMOST : nullptr;

    if (hwnd) {
        RECT wr{};
        if (GetWindowRect(hwnd, &wr)) {
            const QPoint hwCenter((wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2);
            crossMonitor = !d.physicalRect.contains(hwCenter);
            if (crossMonitor) {
                // Move the native HWND onto the target monitor BEFORE calling
                // Qt setScreen/setGeometry so Windows fires WM_DPICHANGED
                // outside QWindowsWindow's WithinSetGeometry guard. Moving with
                // SWP_NOSIZE when the current width fits lets Windows scale the
                // old physical size cleanly by (newDpi / oldDpi) without a
                // double-scaled frame.
                const int curW = wr.right - wr.left;
                if (curW > 0 && curW <= d.physicalRect.width()) {
                    const int probeMaxX = qMax(d.physicalRect.x(),
                                               d.physicalRect.x() + d.physicalRect.width() - curW);
                    const int probeX = qBound(d.physicalRect.x(), physX, probeMaxX);
                    SetWindowPos(hwnd, insertAfter, probeX, physY, 0, 0, zFlags | SWP_NOSIZE);
                } else {
                    SetWindowPos(hwnd, insertAfter, physX, physY, barPhysW, barPhysH, zFlags);
                }
            }
        }
    }

    if (targetScreen) {
        if (QWindow *wh = windowHandle(); wh && wh->screen() != targetScreen) {
            wh->setScreen(targetScreen);
        }
    }
    setGeometry(targetLogRect);
    if (QWindow *wh = windowHandle(); wh && wh->geometry() != targetLogRect) {
        wh->setGeometry(targetLogRect);
    }

    if (hwnd) {
        RECT actual{};
        if (GetWindowRect(hwnd, &actual)) {
            const int actW = actual.right - actual.left;
            const int actH = actual.bottom - actual.top;
            if (qAbs(actual.left - physX) > 2 || qAbs(actual.top - physY) > 2
                || qAbs(actW - barPhysW) > 1 || qAbs(actH - barPhysH) > 1) {
                SetWindowPos(hwnd, insertAfter, physX, physY, barPhysW, barPhysH, zFlags);
            }
        }
    }
#else
    if (targetScreen) {
        if (!windowHandle()) {
            winId();
        }
        if (QWindow *wh = windowHandle(); wh && wh->screen() != targetScreen) {
            wh->setScreen(targetScreen);
        }
    }
    setGeometry(targetLogRect);
#endif

    m_repositioning = false;

    if (QLayout *lay = layout()) {
        lay->invalidate();
        lay->activate();
    }
    refreshLabels();
    update();

#ifdef _WIN32
    if (crossMonitor || size() != QSize(kBarWidth, kBarHeight)) {
        scheduleDpiSettle();
    }
#endif
}

void FullscreenControlBar::scheduleDpiSettle()
{
    if (!m_dpiSettleTimer || !m_active || m_alwaysHidden) {
        return;
    }
    if (!m_dpiSettleTimer->isActive()) {
        m_dpiSettleTimer->start();
    }
}

void FullscreenControlBar::settleGeometryAfterDpiChange()
{
    if (!m_active || m_alwaysHidden || m_dragging || m_repositioning) {
        return;
    }
    const auto d = resolveAnchorDisplay(m_state->target());
    const QRect dispLog = d.logicalRect.isValid()
                              ? d.logicalRect
                              : platform::DisplayInfo::physicalToLogical(d.physicalRect);
    const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
    const bool shouldCenter = !m_hasCustomPos || !dispLog.contains(geometry().center());
    const int targetX = shouldCenter
                            ? clampXForDisplay(dispLog.x() + (dispLog.width() - kBarWidth) / 2, dispLog)
                            : clampXForDisplay(x(), dispLog);
    const int fixedY = dispLog.y() + kTopMargin;
    const QRect targetLogRect(targetX, fixedY, kBarWidth, kBarHeight);

    bool corrected = false;
    m_repositioning = true;

    if (QScreen *targetScreen = platform::DisplayInfo::screenForDisplay(d)) {
        if (QWindow *wh = windowHandle(); wh && wh->screen() != targetScreen) {
            wh->setScreen(targetScreen);
            corrected = true;
        }
    }

    const bool logPosMismatch = (qAbs(x() - targetX) > 1 || qAbs(y() - fixedY) > 1);
    const bool logSizeMismatch = (size() != QSize(kBarWidth, kBarHeight));
    if (logPosMismatch || logSizeMismatch) {
        setGeometry(targetLogRect);
        corrected = true;
    }
    if (QWindow *wh = windowHandle()) {
        const QRect wg = wh->geometry();
        if (qAbs(wg.x() - targetX) > 1 || qAbs(wg.y() - fixedY) > 1
            || wg.size() != QSize(kBarWidth, kBarHeight)) {
            wh->setGeometry(targetLogRect);
            corrected = true;
        }
    }

#ifdef _WIN32
    if (HWND hwnd = reinterpret_cast<HWND>(winId())) {
        RECT wr{};
        if (GetWindowRect(hwnd, &wr)) {
            const int barPhysW = qRound(kBarWidth * dpr);
            const int barPhysH = qRound(kBarHeight * dpr);
            const int marginPhys = qMin(qRound(kHorizontalEdgeMargin * dpr),
                                        qMax(0, (d.physicalRect.width() - barPhysW) / 2));
            const int minPhysX = d.physicalRect.x() + marginPhys;
            const int maxPhysX = qMax(minPhysX, d.physicalRect.x() + d.physicalRect.width() - barPhysW - marginPhys);
            const int rawPhysX = shouldCenter
                                     ? (d.physicalRect.x() + (d.physicalRect.width() - barPhysW) / 2)
                                     : (d.physicalRect.x() + qRound((targetX - dispLog.x()) * dpr));
            const int physX = qBound(minPhysX, rawPhysX, maxPhysX);
            const int physY = d.physicalRect.y() + qRound(kTopMargin * dpr);
            const int curW = wr.right - wr.left;
            const int curH = wr.bottom - wr.top;
            if (qAbs(wr.left - physX) > 2 || qAbs(wr.top - physY) > 2
                || qAbs(curW - barPhysW) > 1 || qAbs(curH - barPhysH) > 1) {
                const UINT zFlags = isVisible() ? SWP_NOACTIVATE : (SWP_NOZORDER | SWP_NOACTIVATE);
                SetWindowPos(hwnd, isVisible() ? HWND_TOPMOST : nullptr,
                             physX, physY, barPhysW, barPhysH, zFlags);
                corrected = true;
            }
        }
    }
#endif

    m_repositioning = false;

    if (QLayout *lay = layout()) {
        lay->invalidate();
        lay->activate();
    }
    refreshLabels();
    update();

    if (corrected && m_settleRetries < 3 && size() != QSize(kBarWidth, kBarHeight)) {
        ++m_settleRetries;
        scheduleDpiSettle();
    } else {
        m_settleRetries = 0;
    }
}

bool FullscreenControlBar::isCursorNear() const
{
    if (!isVisible()) {
        return false;
    }
    return geometry().marginsAdded(kProximityMargins).contains(QCursor::pos());
}

qreal FullscreenControlBar::peakOpacity() const
{
    return static_cast<qreal>(qBound(20, m_opacityPct, 100)) / 100.0;
}

void FullscreenControlBar::evaluateVisibility(bool initialShow)
{
    if (!m_active || m_alwaysHidden) {
        return;
    }
    if (m_pinned) {
        m_proximityTimer->stop();
        m_fadeDelayTimer->stop();
        animateOpacityTo(peakOpacity(), kFadeInMs);
        return;
    }
    if (!m_proximityTimer->isActive()) {
        m_proximityTimer->start();
    }

    const bool wantVisible = m_menuOpen || m_dragging || isCursorNear();
    if (wantVisible) {
        m_fadeDelayTimer->stop();
        animateOpacityTo(peakOpacity(), kFadeInMs);
    } else if (m_targetOpacity > 0.0 || m_currentOpacity > 0.0) {
        if (!m_fadeDelayTimer->isActive()) {
            m_fadeDelayTimer->start(initialShow ? kInitialFadeDelayMs : kLeaveFadeDelayMs);
        }
    }
}

void FullscreenControlBar::animateOpacityTo(qreal target, int durationMs)
{
    const qreal clamped = qBound(0.0, target, 1.0);
    if (qAbs(m_targetOpacity - clamped) < 0.005 && qAbs(m_currentOpacity - clamped) < 0.005) {
        m_targetOpacity = clamped;
        applyOpacity(clamped);
        return;
    }
    if (m_fadeAnim->state() == QAbstractAnimation::Running && qAbs(m_targetOpacity - clamped) < 0.005) {
        return;
    }
    m_targetOpacity = clamped;
    m_fadeAnim->stop();
    const qreal dist = qAbs(clamped - m_currentOpacity);
    const int scaledMs = qMax(30, qRound(durationMs * qMin<qreal>(1.0, dist / qMax<qreal>(0.2, peakOpacity()))));
    m_fadeAnim->setDuration(scaledMs);
    m_fadeAnim->setEasingCurve(clamped > m_currentOpacity ? QEasingCurve::OutCubic : QEasingCurve::InOutQuad);
    m_fadeAnim->setStartValue(m_currentOpacity);
    m_fadeAnim->setEndValue(clamped);
    m_fadeAnim->start();
}

void FullscreenControlBar::applyOpacity(qreal alpha)
{
    const qreal clamped = qBound(0.0, alpha, 1.0);
    m_currentOpacity = clamped;
    if (!isVisible()) {
        return;
    }
    setWindowOpacity(clamped);
    const bool wantClickThrough = (!m_pinned && !m_menuOpen && !m_dragging && clamped <= kClickThroughAlphaThreshold);
    if (wantClickThrough != m_clickThrough) {
        m_clickThrough = wantClickThrough;
        platform::setWindowClickThrough(this, m_clickThrough);
    }
}

void FullscreenControlBar::mousePressEvent(QMouseEvent *event)
{
    if (m_active && !m_clickThrough && event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_dragStartPhys = queryMessagePhysicalPos();
        m_dragAnchorLog = pos();
        setCursor(Qt::SizeHorCursor);
        grabMouse();
        evaluateVisibility(false);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FullscreenControlBar::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging) {
        const QPoint curPhys = queryMessagePhysicalPos();
        const int deltaX = curPhys.x() - m_dragStartPhys.x();
        const auto d = resolveAnchorDisplay(m_state->target());
        const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : qMax<qreal>(1.0, devicePixelRatioF());
        const int desiredX = m_dragAnchorLog.x() + qRound(deltaX / dpr);
        const QRect dispLog = d.logicalRect.isValid()
                                  ? d.logicalRect
                                  : platform::DisplayInfo::physicalToLogical(d.physicalRect);
        const QPoint clamped(clampXForDisplay(desiredX, dispLog), dispLog.y() + kTopMargin);
        if (clamped != pos()) {
            move(clamped);
            m_hasCustomPos = true;
        }
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void FullscreenControlBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging && event->button() == Qt::LeftButton) {
        releaseMouse();
        m_dragging = false;
        unsetCursor();
        evaluateVisibility(false);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void FullscreenControlBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    // ~86% translucent fill (compositing to #161e2a over pure black) with
    // opaque text/icons/hover highlights, matching Bandicam at 100% opacity.
    p.setPen(QPen(QColor(0x40, 0x49, 0x57, 230), 1.0));
    p.setBrush(QColor(26, 35, 49, 219));
    p.drawRoundedRect(r, 8.0, 8.0);
}

void FullscreenControlBar::enterEvent(QEnterEvent *event)
{
    if (m_active && !m_pinned) {
        evaluateVisibility(false);
    }
    QWidget::enterEvent(event);
}

void FullscreenControlBar::keyPressEvent(QKeyEvent *event)
{
    if (m_active && event->modifiers().testFlag(Qt::ControlModifier) && event->key() == Qt::Key_C) {
        emit copyClipboardRequested();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void FullscreenControlBar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_active && !m_alwaysHidden) {
        if (!m_repositioning && !m_dragging && size() != QSize(kBarWidth, kBarHeight)) {
            scheduleDpiSettle();
        } else {
            refreshLabels();
        }
    }
}

bool FullscreenControlBar::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event
        && (event->type() == QEvent::DevicePixelRatioChange
            || event->type() == QEvent::ScreenChangeInternal)) {
        if (m_active && !m_alwaysHidden && !m_repositioning && !m_dragging) {
            m_settleRetries = 0;
            scheduleDpiSettle();
        }
    }
    return handled;
}

void FullscreenControlBar::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowClickThrough(this, m_clickThrough);
    platform::setWindowExcludeFromCapture(this, m_excluded);
    if (m_active && !m_alwaysHidden) {
        m_settleRetries = 0;
        scheduleDpiSettle();
    }
}

void FullscreenControlBar::hideEvent(QHideEvent *event)
{
    m_proximityTimer->stop();
    m_fadeDelayTimer->stop();
    m_dpiSettleTimer->stop();
    m_fadeAnim->stop();
    m_dragging = false;
    clearHoverHint();
    QWidget::hideEvent(event);
}

QMenu *FullscreenControlBar::createDarkMenu(int minWidth)
{
    auto *menu = new QMenu(this);
    menu->setStyleSheet(QStringLiteral(
        "QMenu {"
        "  background-color: #263244;"
        "  border: 1px solid #3a485c;"
        "  color: #f1f5f9;"
        "  padding: 4px 0;"
        "  font-family: \"Segoe UI\";"
        "  font-size: 13px;"
        "  min-width: %1px;"
        "}"
        "QMenu::item { padding: 4px 20px 4px 26px; }"
        "QMenu::item:selected { background-color: #33455e; color: #ffffff; }"
        "QMenu::item:disabled { color: #64748b; }"
        "QMenu::indicator { width: 14px; height: 14px; left: 8px; }"
        "QMenu::indicator:checked { image: url(:/icons/check.svg); }"
        "QMenu::separator { height: 1px; background: #435166; margin: 3px 8px; }").arg(minWidth));
    return menu;
}

void FullscreenControlBar::populateDisplayMenu(QMenu *dispMenu)
{
    const QVector<platform::DisplayDescriptor> displays = platform::DisplayInfo::enumerate();
    const QString curDispId = m_state->target().displayId;

    QAction *allAct = dispMenu->addAction(tr("All display"));
    allAct->setCheckable(true);
    allAct->setChecked(curDispId == QLatin1String("all"));
    connect(allAct, &QAction::triggered, this, [this]() {
        CaptureTarget t = m_state->target();
        t.displayId = QStringLiteral("all");
        t.displayName = tr("All display");
        m_state->setTarget(t);
    });
    dispMenu->addSeparator();

    bool anyDisplayMatched = false;
    for (const auto &d : displays) {
        if (curDispId.compare(d.deviceName, Qt::CaseInsensitive) == 0) {
            anyDisplayMatched = true;
            break;
        }
    }
    for (int i = 0; i < displays.size(); ++i) {
        const auto &d = displays[i];
        const QString text = QStringLiteral("%1 - %2x%3").arg(d.label).arg(d.physicalRect.width()).arg(d.physicalRect.height());
        QAction *a = dispMenu->addAction(text);
        a->setCheckable(true);
        a->setChecked(curDispId.compare(d.deviceName, Qt::CaseInsensitive) == 0
                      || (curDispId != QLatin1String("all") && !anyDisplayMatched && i == 0));
        connect(a, &QAction::triggered, this, [this, id = d.deviceName, label = d.label]() {
            CaptureTarget t = m_state->target();
            t.displayId = id;
            t.displayName = label;
            m_state->setTarget(t);
        });
    }
    if (displays.isEmpty()) {
        QAction *a = dispMenu->addAction(tr("Display 1"));
        a->setCheckable(true);
        a->setChecked(curDispId != QLatin1String("all"));
    }
}

void FullscreenControlBar::showDisplayMenu()
{
    if (!m_active || m_menuOpen || m_state->isSessionActive()) {
        return;
    }
    m_menuOpen = true;
    clearHoverHint();
    evaluateVisibility(false);

    QMenu *menu = createDarkMenu(200);
    const QPointer<QMenu> menuGuard(menu);
    populateDisplayMenu(menu);

    const QPointer<FullscreenControlBar> guard(this);
    const QString prevDevice = m_lastAnchorDevice;
    menu->exec(mapToGlobal(QPoint(m_resBtn->x(), height())));
    if (menuGuard) {
        menuGuard->deleteLater();
    }
    if (guard) {
        guard->m_menuOpen = false;
        const bool displayChanged = (guard->m_lastAnchorDevice.compare(prevDevice, Qt::CaseInsensitive) != 0);
        guard->evaluateVisibility(displayChanged);
    }
}

void FullscreenControlBar::showHamburgerMenu()
{
    if (!m_active || m_menuOpen) {
        return;
    }
    m_menuOpen = true;
    clearHoverHint();
    evaluateVisibility(false);

    QMenu *menu = createDarkMenu();
    const QPointer<QMenu> menuGuard(menu);
    const Settings &s = m_state->settings();

    connect(menu->addAction(tr("Drawing mode") + QStringLiteral("\tCtrl+Alt+D")), &QAction::triggered,
            this, &FullscreenControlBar::drawingPendingRequested);
    menu->addSeparator();
    connect(menu->addAction(tr("Copy to Clipboard") + QStringLiteral("\tCtrl+C, Ctrl+Alt+C")), &QAction::triggered,
            this, &FullscreenControlBar::copyClipboardRequested);
    menu->addSeparator();

    QAction *hideMainAct = menu->addAction(tr("Hide main window during recording"));
    hideMainAct->setCheckable(true);
    hideMainAct->setChecked(s.recording.hideMainWindowWhileRecording);
    connect(hideMainAct, &QAction::toggled, this, [this](bool on) {
        m_state->updateSettings([on](Settings &st) { st.recording.hideMainWindowWhileRecording = on; });
    });

    QMenu *cdMenu = menu->addMenu(tr("Countdown timer"));
    cdMenu->setStyleSheet(QStringLiteral(
        "QMenu { background-color: #263244; border: 1px solid #3a485c; color: #f1f5f9; padding: 4px 0; font-family: \"Segoe UI\"; font-size: 13px; }"
        "QMenu::item { padding: 4px 20px 4px 24px; }"
        "QMenu::item:selected { background-color: #33455e; color: #ffffff; }"
        "QMenu::indicator { width: 14px; height: 14px; left: 8px; }"
        "QMenu::indicator:checked { image: url(:/icons/check.svg); }"));
    QAction *cdOff = cdMenu->addAction(tr("Off"));
    cdOff->setCheckable(true);
    cdOff->setChecked(!s.recording.showCountdown);
    connect(cdOff, &QAction::triggered, this, [this]() {
        m_state->updateSettings([](Settings &st) { st.recording.showCountdown = false; });
    });
    for (int sec = 1; sec <= 10; ++sec) {
        QAction *a = cdMenu->addAction(tr("%1 sec").arg(sec));
        a->setCheckable(true);
        a->setChecked(s.recording.showCountdown && s.recording.countdownSeconds == sec);
        connect(a, &QAction::triggered, this, [this, sec]() {
            m_state->updateSettings([sec](Settings &st) {
                st.recording.showCountdown = true;
                st.recording.countdownSeconds = sec;
            });
        });
    }

    QMenu *opMenu = menu->addMenu(tr("Opacity"));
    opMenu->setStyleSheet(cdMenu->styleSheet());
    for (int pct = 20; pct <= 100; pct += 10) {
        QAction *a = opMenu->addAction(QStringLiteral("%1%").arg(pct));
        a->setCheckable(true);
        a->setChecked(m_opacityPct == pct);
        connect(a, &QAction::triggered, this, [this, pct]() {
            m_state->updateSettings([pct](Settings &st) { st.ui.regionOpacityPct = pct; });
        });
    }

    QMenu *dispMenu = menu->addMenu(tr("Display"));
    dispMenu->setStyleSheet(
        cdMenu->styleSheet() + QStringLiteral("QMenu::separator { height: 1px; background: #435166; margin: 3px 8px; }"));
    dispMenu->setEnabled(!m_state->isSessionActive());
    populateDisplayMenu(dispMenu);

    menu->addSeparator();
    connect(menu->addAction(tr("Open output folder")), &QAction::triggered,
            this, &FullscreenControlBar::openOutputFolderRequested);
    connect(menu->addAction(tr("Output file list")), &QAction::triggered,
            this, &FullscreenControlBar::openFileListRequested);
    menu->addSeparator();
    connect(menu->addAction(tr("Exit Obscam")), &QAction::triggered,
            this, &FullscreenControlBar::exitAppRequested);

    const QPointer<FullscreenControlBar> guard(this);
    const QString prevDevice = m_lastAnchorDevice;
    menu->exec(mapToGlobal(QPoint(10, height())));
    if (menuGuard) {
        menuGuard->deleteLater();
    }
    if (guard) {
        guard->m_menuOpen = false;
        const bool displayChanged = (guard->m_lastAnchorDevice.compare(prevDevice, Qt::CaseInsensitive) != 0);
        guard->evaluateVisibility(displayChanged);
    }
}

} // namespace obscam::ui
