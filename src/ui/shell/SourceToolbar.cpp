#include "ui/shell/SourceToolbar.h"

#include "core/AppState.h"
#include "obs/AudioRouter.h"
#include "platform/DisplayInfo.h"
#include "platform/HotkeyManager.h"
#include "platform/WindowTracker.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"
#include "ui/widgets/LevelMeter.h"

#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QProxyStyle>
#include <QScreen>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>
#include <functional>
#include <memory>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace obscam::ui {
namespace {

QString screenModeIconName(CaptureMode mode)
{
    switch (mode) {
    case CaptureMode::Fullscreen:
        return QStringLiteral("mode-fullscreen");
    case CaptureMode::SpecificWindow:
        return QStringLiteral("mode-window");
    case CaptureMode::AroundMouse:
        return QStringLiteral("mode-mouse");
    case CaptureMode::Device:
        return QStringLiteral("mode-device");
    case CaptureMode::Rectangle:
    default:
        return QStringLiteral("mode-rectangle");
    }
}

constexpr qreal kPopupOpacity = 245.0 / 255.0;

class ScreenMenuStyle final : public QProxyStyle {
public:
    ScreenMenuStyle(int iconPx, int subOverlap, QStyle *base = nullptr)
        : QProxyStyle(base)
        , m_iconPx(iconPx)
        , m_subOverlap(subOverlap)
    {
    }

    int pixelMetric(PixelMetric metric, const QStyleOption *opt, const QWidget *w) const override
    {
        if (metric == PM_SmallIconSize && m_iconPx > 0) {
            return m_iconPx;
        }
        if (metric == PM_SubMenuOverlap) {
            return m_subOverlap;
        }
        if (metric == PM_MenuHMargin || metric == PM_MenuVMargin || metric == PM_MenuPanelWidth) {
            return 0;
        }
        return QProxyStyle::pixelMetric(metric, opt, w);
    }

    int styleHint(StyleHint hint, const QStyleOption *opt, const QWidget *w, QStyleHintReturn *ret) const override
    {
        if (hint == SH_Menu_SubMenuPopupDelay) {
            return 100;
        }
        if (hint == SH_Menu_FadeOutOnHide) {
            return 0;
        }
        return QProxyStyle::styleHint(hint, opt, w, ret);
    }

private:
    int m_iconPx = 0;
    int m_subOverlap = 0;
};

class SquareTranslucentMenu final : public QMenu {
public:
    explicit SquareTranslucentMenu(bool allowClickParent = false, QWidget *parent = nullptr)
        : QMenu(parent)
        , m_allowClickParent(allowClickParent)
    {
        setWindowOpacity(kPopupOpacity);
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QMenu::showEvent(event);
#ifdef _WIN32
        if (auto *hwnd = reinterpret_cast<HWND>(winId())) {
            // DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_DONOTROUND = 1
            const DWORD pref = 1;
            DwmSetWindowAttribute(hwnd, 33, &pref, sizeof(pref));
        }
#endif
        setWindowOpacity(kPopupOpacity);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_allowClickParent && event->button() == Qt::LeftButton) {
            if (QAction *a = actionAt(event->pos()); a && a->menu() && a->isEnabled()) {
                const QPointer<QAction> actGuard(a);
                const QPointer<QMenu> subGuard(a->menu());
                if (subGuard && subGuard->isVisible()) {
                    subGuard->close();
                }
                close();
                if (actGuard) {
                    actGuard->trigger();
                }
                event->accept();
                return;
            }
        }
        QMenu::mouseReleaseEvent(event);
    }

private:
    bool m_allowClickParent = false;
};

QFrame *makeVerticalSep(QWidget *parent, int height = 30)
{
    auto *sep = new QFrame(parent);
    sep->setObjectName(QStringLiteral("ToolbarSep"));
    sep->setFixedSize(1, height);
    return sep;
}

class AudioMenuHeader final : public QWidget {
public:
    explicit AudioMenuHeader(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("AudioMenuHeader"));
        setAttribute(Qt::WA_StyledBackground, true);
        setAutoFillBackground(true);
        setFixedHeight(43);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override { event->accept(); }
    void mouseReleaseEvent(QMouseEvent *event) override { event->accept(); }
};

QPoint clampMenuToScreen(const QPoint &desired, const QSize &menuSize)
{
    QScreen *scr = QGuiApplication::screenAt(desired);
    if (!scr) {
        scr = QGuiApplication::primaryScreen();
    }
    if (!scr) {
        return desired;
    }
    const QRect avail = scr->availableGeometry();
    const int x = qBound(avail.left(), desired.x(), qMax(avail.left(), avail.right() - menuSize.width() + 1));
    const int y = qBound(avail.top(), desired.y(), qMax(avail.top(), avail.bottom() - menuSize.height() + 1));
    return {x, y};
}

} // namespace

// Transparent toolbar glyph button that turns bright white on hover (or while
// its popup menu is open), optionally showing a centered bottom chevron and a
// tiny bottom-right 'x' badge when disabled.
class DropdownIconButton final : public QToolButton {
public:
    DropdownIconButton(int iconPx, bool showChevron, int chevronBottomInset = 10, QWidget *parent = nullptr)
        : QToolButton(parent)
        , m_iconPx(iconPx)
        , m_showChevron(showChevron)
        , m_chevronBottomInset(chevronBottomInset)
    {
        setObjectName(QStringLiteral("ToolbarGlyphBtn"));
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::PointingHandCursor);
        if (m_showChevron) {
            m_chevronPm = loadTintedSvg(QStringLiteral("chevron-down"), {10, 10}, Qt::white, 2.0);
        }
    }

    void setGlyphState(const QString &iconName, const QColor &idleColor, bool showOffBadge = false)
    {
        if (m_iconName == iconName && m_idleColor == idleColor && m_showOffBadge == showOffBadge) {
            return;
        }
        const bool nameChanged = (m_iconName != iconName);
        m_iconName = iconName;
        m_idleColor = idleColor;
        m_showOffBadge = showOffBadge;
        m_idlePm = loadTintedSvg(m_iconName, {m_iconPx, m_iconPx}, m_idleColor, 2.0);
        if (nameChanged || m_hoverPm.isNull()) {
            m_hoverPm = loadTintedSvg(m_iconName, {m_iconPx, m_iconPx}, Qt::white, 2.0);
            m_disabledPm = loadTintedSvg(m_iconName, {m_iconPx, m_iconPx}, QColor(0x47, 0x55, 0x69), 2.0);
        }
        if (m_showOffBadge && m_badgeIdlePm.isNull()) {
            m_badgeIdlePm = loadTintedSvg(QStringLiteral("x-tiny"), {8, 8}, QColor(0xcb, 0xd5, 0xe1), 2.0);
            m_badgeHoverPm = loadTintedSvg(QStringLiteral("x-tiny"), {8, 8}, Qt::white, 2.0);
        }
        update();
    }

    void setIconYOffset(int dy)
    {
        m_iconYOffset = dy;
        update();
    }

    void setMenuOpen(bool open)
    {
        if (m_menuOpen != open) {
            m_menuOpen = open;
            update();
        }
    }

protected:
    void enterEvent(QEnterEvent *event) override
    {
        QToolButton::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent *event) override
    {
        QToolButton::leaveEvent(event);
        update();
    }

    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        const bool hot = isEnabled() && (underMouse() || m_menuOpen);
        const QPixmap &pm = !isEnabled() ? m_disabledPm : (hot ? m_hoverPm : m_idlePm);

        const QRect iconRect((width() - m_iconPx) / 2, (height() - m_iconPx) / 2 + m_iconYOffset, m_iconPx, m_iconPx);
        if (!pm.isNull()) {
            p.drawPixmap(iconRect, pm);
        }
        if (m_showOffBadge) {
            const QPixmap &badge = hot ? m_badgeHoverPm : m_badgeIdlePm;
            if (!badge.isNull()) {
                const QRect badgeRect(iconRect.right() - 1, iconRect.bottom() - 7, 8, 8);
                p.drawPixmap(badgeRect, badge);
            }
        }
        if (m_showChevron && hot && !m_chevronPm.isNull()) {
            const QRect chevRect((width() - 10) / 2, height() - m_chevronBottomInset, 10, 10);
            p.drawPixmap(chevRect, m_chevronPm);
        }
    }

private:
    int m_iconPx = 20;
    int m_iconYOffset = 0;
    bool m_showChevron = false;
    int m_chevronBottomInset = 10;
    bool m_menuOpen = false;
    bool m_showOffBadge = false;
    QString m_iconName;
    QColor m_idleColor;
    QPixmap m_idlePm;
    QPixmap m_hoverPm;
    QPixmap m_disabledPm;
    QPixmap m_chevronPm;
    QPixmap m_badgeIdlePm;
    QPixmap m_badgeHoverPm;
};

// Horizontal 0..200% volume slider (100% centered) whose dark groove fills with
// the live normalized audio peak level underneath the rectangular thumb.
class MeteredVolumeSlider final : public QWidget {
public:
    static constexpr int kMinVal = 0;
    static constexpr int kMaxVal = 200;
    static constexpr int kThumbW = 8;
    static constexpr int kThumbH = 20;
    static constexpr int kTrackH = 8;

    MeteredVolumeSlider(int initialValue, const QColor &meterColor, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_value(qBound(kMinVal, initialValue, kMaxVal))
        , m_meterColor(meterColor)
    {
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(24);
        setMinimumWidth(148);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    std::function<void(int)> onChanged;
    std::function<void()> onCommitted;

    int value() const { return m_value; }
    bool isDragging() const { return m_dragging; }

    void setValue(int v)
    {
        const int clamped = qBound(kMinVal, v, kMaxVal);
        if (m_value != clamped) {
            m_value = clamped;
            update();
        }
    }

    void setMeterActive(bool active)
    {
        if (m_meterActive != active) {
            m_meterActive = active;
            if (!m_meterActive) {
                m_level = 0.0f;
                m_lastFillPx = 0;
            }
            update();
        }
    }

    void setLevel(float level)
    {
        const float clamped = m_meterActive ? qBound(0.0f, level, 1.0f) : 0.0f;
        const int px = qRound(clamped * static_cast<float>(qMax(1, width())));
        m_level = clamped;
        if (px != m_lastFillPx) {
            m_lastFillPx = px;
            update();
        }
    }

protected:
    void enterEvent(QEnterEvent *event) override
    {
        QWidget::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent *event) override
    {
        QWidget::leaveEvent(event);
        update();
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && isEnabled()) {
            m_dragging = true;
            applyPosX(event->position().x());
            update();
        }
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging && isEnabled()) {
            applyPosX(event->position().x());
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && m_dragging) {
            m_dragging = false;
            update();
            if (onCommitted) {
                onCommitted();
            }
        }
        event->accept();
    }

    void wheelEvent(QWheelEvent *event) override
    {
        if (isEnabled()) {
            const int delta = event->angleDelta().y();
            if (delta != 0) {
                const int step = (delta > 0) ? 5 : -5;
                const int next = qBound(kMinVal, m_value + step, kMaxVal);
                if (next != m_value) {
                    m_value = next;
                    update();
                    if (onChanged) {
                        onChanged(m_value);
                    }
                    if (onCommitted) {
                        onCommitted();
                    }
                }
            }
        }
        event->accept();
    }

    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        const qreal trackY = (height() - kTrackH) * 0.5;
        const QRectF trackRect(0.0, trackY, width(), kTrackH);
        p.fillRect(trackRect, QColor(0x23, 0x2a, 0x36));

        if (m_meterActive && m_level > 0.005f) {
            const qreal fillW = trackRect.width() * static_cast<qreal>(m_level);
            p.fillRect(QRectF(trackRect.left(), trackRect.top(), fillW, trackRect.height()), m_meterColor);
        }

        const qreal travel = qMax<qreal>(1.0, width() - kThumbW);
        const qreal ratio = static_cast<qreal>(m_value - kMinVal) / static_cast<qreal>(kMaxVal - kMinVal);
        const qreal thumbX = travel * ratio;
        const qreal thumbY = (height() - kThumbH) * 0.5;
        const QColor thumbColor = !isEnabled()
                                      ? QColor(0x78, 0x86, 0x99)
                                      : ((m_dragging || underMouse()) ? Qt::white : QColor(0xcf, 0xd8, 0xe3));
        p.fillRect(QRectF(thumbX, thumbY, kThumbW, kThumbH), thumbColor);
    }

private:
    void applyPosX(qreal x)
    {
        const qreal half = kThumbW * 0.5;
        const qreal travel = qMax<qreal>(1.0, width() - kThumbW);
        const qreal ratio = qBound<qreal>(0.0, (x - half) / travel, 1.0);
        const int next = kMinVal + qRound(ratio * (kMaxVal - kMinVal));
        if (next != m_value) {
            m_value = next;
            update();
            if (onChanged) {
                onChanged(m_value);
            }
        }
    }

    int m_value = 100;
    QColor m_meterColor;
    bool m_meterActive = false;
    bool m_dragging = false;
    float m_level = 0.0f;
    int m_lastFillPx = 0;
};

SourceToolbar::~SourceToolbar() = default;

SourceToolbar::SourceToolbar(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    setObjectName(QStringLiteral("SourceToolbar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(60);

    // Use explicit pixel positioning for the primary tiles and transport slots
    // so coordinates align 1:1 with the reference shell and overhanging RecButton.
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // x 0..71: Screen/Device primary tile
    m_screenTile = new QToolButton(this);
    m_screenTile->setObjectName(QStringLiteral("ModeTile"));
    m_screenTile->setFixedSize(72, 60);
    m_screenTile->setIconSize({28, 28});
    m_screenTile->setCursor(Qt::PointingHandCursor);
    m_screenTile->setToolTip(QStringLiteral("Screen Recording Mode"));
    connect(m_screenTile, &QToolButton::clicked, this, [this]() {
        const CaptureMode sub = m_state->settings().ui.lastScreenSubMode;
        m_state->setModeIfIdle(isScreenMode(sub) ? sub : CaptureMode::Rectangle);
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::GetStarted);
    });
    root->addWidget(m_screenTile);

    auto *tileDiv1 = new QFrame(this);
    tileDiv1->setStyleSheet(QStringLiteral("background:#101924;"));
    tileDiv1->setFixedSize(1, 60);
    root->addWidget(tileDiv1);

    // x 73..87: Split dropdown arrow
    m_screenSplit = new QToolButton(this);
    m_screenSplit->setObjectName(QStringLiteral("ModeSplitBtn"));
    m_screenSplit->setFixedSize(15, 60);
    m_screenSplit->setIcon(makeTintedIcon(QStringLiteral("chevron-down"), {10, 10}, QColor(0xd8, 0xe6, 0xf8)));
    m_screenSplit->setIconSize({10, 10});
    m_screenSplit->setCursor(Qt::PointingHandCursor);
    m_screenSplit->setToolTip(QStringLiteral("Select screen or device recording mode"));
    connect(m_screenSplit, &QToolButton::clicked, this, &SourceToolbar::showScreenMenu);
    root->addWidget(m_screenSplit);

    auto *tileDiv2 = new QFrame(this);
    tileDiv2->setStyleSheet(QStringLiteral("background:#101924;"));
    tileDiv2->setFixedSize(1, 60);
    root->addWidget(tileDiv2);

    // x 89..233 (width 145): Audio + Game tiles when idle, replaced by live telemetry when recording.
    m_leftSlot = new QStackedWidget(this);
    m_leftSlot->setFixedSize(145, 60);

    auto *tilesPage = new QWidget(m_leftSlot);
    auto *tl = new QHBoxLayout(tilesPage);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(0);

    m_audioTile = new QToolButton(tilesPage);
    m_audioTile->setObjectName(QStringLiteral("ModeTile"));
    m_audioTile->setFixedSize(72, 60);
    m_audioTile->setIconSize({28, 28});
    m_audioTile->setCursor(Qt::PointingHandCursor);
    m_audioTile->setToolTip(QStringLiteral("Audio-only Recording Mode"));
    connect(m_audioTile, &QToolButton::clicked, this, [this]() {
        m_state->setModeIfIdle(CaptureMode::AudioOnly);
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::GetStarted);
    });
    tl->addWidget(m_audioTile);

    auto *tileDiv3 = new QFrame(tilesPage);
    tileDiv3->setStyleSheet(QStringLiteral("background:#101924;"));
    tileDiv3->setFixedSize(1, 60);
    tl->addWidget(tileDiv3);

    m_gameTile = new QToolButton(tilesPage);
    m_gameTile->setObjectName(QStringLiteral("ModeTile"));
    m_gameTile->setFixedSize(72, 60);
    m_gameTile->setIconSize({28, 28});
    m_gameTile->setCursor(Qt::PointingHandCursor);
    m_gameTile->setToolTip(QStringLiteral("Game Recording Mode"));
    connect(m_gameTile, &QToolButton::clicked, this, [this]() {
        m_state->setModeIfIdle(CaptureMode::Game);
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::GetStarted);
    });
    tl->addWidget(m_gameTile);
    m_leftSlot->addWidget(tilesPage);

    auto *telemetryPage = new QWidget(m_leftSlot);
    auto *telL = new QVBoxLayout(telemetryPage);
    telL->setContentsMargins(6, 7, 6, 7);
    telL->setSpacing(0);
    telL->setAlignment(Qt::AlignCenter);

    m_liveTimer = new QLabel(QStringLiteral("00:00:00"), telemetryPage);
    m_liveTimer->setObjectName(QStringLiteral("LiveTimer"));
    m_liveTimer->setAlignment(Qt::AlignCenter);
    m_liveSize = new QLabel(QStringLiteral("0.0KB / 0.0GB"), telemetryPage);
    m_liveSize->setObjectName(QStringLiteral("LiveSize"));
    m_liveSize->setAlignment(Qt::AlignCenter);
    telL->addWidget(m_liveTimer);
    telL->addWidget(m_liveSize);
    m_leftSlot->addWidget(telemetryPage);

    root->addWidget(m_leftSlot);

    // x 234..502 (width 268): Quick overlay shortcuts or expanded audio meters.
    m_centerSlot = new QStackedWidget(this);
    m_centerSlot->setFixedSize(268, 60);

    // Page 0: standard video/screen quick bar
    auto *stdPage = new QWidget(m_centerSlot);
    auto *sl = new QHBoxLayout(stdPage);
    sl->setContentsMargins(6, 0, 4, 0);
    sl->setSpacing(0);

    m_webcamSlot = new QWidget(stdPage);
    m_webcamSlot->setObjectName(QStringLiteral("WebcamSlot"));
    m_webcamSlot->setAttribute(Qt::WA_StyledBackground, true);
    m_webcamSlot->setAttribute(Qt::WA_Hover, true);
    m_webcamSlot->setFixedSize(76, 50);
    auto *wl = new QHBoxLayout(m_webcamSlot);
    wl->setContentsMargins(4, 0, 2, 0);
    wl->setSpacing(2);

    auto *wcMiniCol = new QVBoxLayout();
    wcMiniCol->setContentsMargins(0, 3, 0, 3);
    wcMiniCol->setSpacing(2);
    m_wcPersonBtn = new DropdownIconButton(13, false, 0, m_webcamSlot);
    m_wcPersonBtn->setFixedSize(20, 20);
    m_wcPersonBtn->setToolTip(QStringLiteral("Webcam preview on screen"));
    m_wcPersonBtn->setAccessibleName(QStringLiteral("Webcam preview on screen"));
    connect(m_wcPersonBtn, &QToolButton::clicked, this, &SourceToolbar::openWebcamPreviewRequested);

    m_wcDocBtn = new DropdownIconButton(13, false, 0, m_webcamSlot);
    m_wcDocBtn->setFixedSize(20, 20);
    m_wcDocBtn->setToolTip(QStringLiteral("Save webcam video as separate file"));
    m_wcDocBtn->setAccessibleName(QStringLiteral("Save webcam video as separate file"));
    connect(m_wcDocBtn, &QToolButton::clicked, this, &SourceToolbar::openWebcamSettingsRequested);

    wcMiniCol->addWidget(m_wcPersonBtn);
    wcMiniCol->addWidget(m_wcDocBtn);
    wl->addLayout(wcMiniCol);

    m_webcamBtn = new DropdownIconButton(24, true, 11, m_webcamSlot);
    m_webcamBtn->setFixedSize(46, 48);
    m_webcamBtn->setIconYOffset(-2);
    m_webcamBtn->setToolTip(QStringLiteral("Add webcam overlay"));
    m_webcamBtn->setAccessibleName(QStringLiteral("Add webcam overlay"));
    connect(m_webcamBtn, &QToolButton::clicked, this, &SourceToolbar::showWebcamMenu);
    wl->addWidget(m_webcamBtn);

    sl->addWidget(m_webcamSlot, 0, Qt::AlignVCenter);
    sl->addSpacing(6);

    m_speakerBtn = new DropdownIconButton(20, true, 10, stdPage);
    m_speakerBtn->setFixedSize(30, 44);
    m_speakerBtn->setToolTip(QStringLiteral("Add Speaker"));
    m_speakerBtn->setAccessibleName(QStringLiteral("Add Speaker"));
    connect(m_speakerBtn, &QToolButton::clicked, this, [this]() {
        showAudioMenu(true, m_speakerBtn);
    });
    sl->addWidget(m_speakerBtn, 0, Qt::AlignVCenter);

    m_speakerMeterV = new LevelMeter(LevelMeter::Orientation::Vertical, QColor(0x38, 0xa3, 0xff), QColor(0x28, 0x3f, 0x5c), stdPage);
    m_speakerMeterV->setFixedSize(10, 44);
    sl->addWidget(m_speakerMeterV, 0, Qt::AlignVCenter);
    sl->addSpacing(4);

    m_micBtn = new DropdownIconButton(20, true, 10, stdPage);
    m_micBtn->setFixedSize(30, 44);
    m_micBtn->setToolTip(QStringLiteral("Add Microphone"));
    m_micBtn->setAccessibleName(QStringLiteral("Add Microphone"));
    connect(m_micBtn, &QToolButton::clicked, this, [this]() {
        showAudioMenu(false, m_micBtn);
    });
    sl->addWidget(m_micBtn, 0, Qt::AlignVCenter);

    m_micMeterV = new LevelMeter(LevelMeter::Orientation::Vertical, QColor(0xf5, 0x9e, 0x0b), QColor(0x52, 0x3c, 0x22), stdPage);
    m_micMeterV->setFixedSize(10, 44);
    sl->addWidget(m_micMeterV, 0, Qt::AlignVCenter);
    sl->addSpacing(4);

    m_mouseFxBtn = new QToolButton(stdPage);
    m_mouseFxBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_mouseFxBtn->setFixedSize(36, 44);
    m_mouseFxBtn->setIconSize({20, 20});
    m_mouseFxBtn->setCursor(Qt::PointingHandCursor);
    m_mouseFxBtn->setToolTip(QStringLiteral("Mouse cursor and click effects"));
    connect(m_mouseFxBtn, &QToolButton::clicked, this, &SourceToolbar::openMouseSettingsRequested);
    sl->addWidget(m_mouseFxBtn, 0, Qt::AlignVCenter);

    sl->addWidget(makeVerticalSep(stdPage), 0, Qt::AlignVCenter);

    m_textBtn = new QToolButton(stdPage);
    m_textBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_textBtn->setFixedSize(38, 44);
    m_textBtn->setIconSize({19, 19});
    m_textBtn->setCursor(Qt::PointingHandCursor);
    m_textBtn->setToolTip(QStringLiteral("Text overlay effects"));
    connect(m_textBtn, &QToolButton::clicked, this, &SourceToolbar::openTextSettingsRequested);
    sl->addWidget(m_textBtn, 0, Qt::AlignVCenter);

    sl->addStretch();
    sl->addWidget(makeVerticalSep(stdPage), 0, Qt::AlignVCenter);
    m_centerSlot->addWidget(stdPage);

    // Page 1: Audio-only wide horizontal meters (matching B027)
    auto *audioPage = new QWidget(m_centerSlot);
    auto *al = new QHBoxLayout(audioPage);
    al->setContentsMargins(18, 0, 12, 0);
    al->setSpacing(6);

    m_audioSpeakerBtn = new DropdownIconButton(20, true, 10, audioPage);
    m_audioSpeakerBtn->setFixedSize(30, 44);
    m_audioSpeakerBtn->setToolTip(QStringLiteral("Add Speaker"));
    m_audioSpeakerBtn->setAccessibleName(QStringLiteral("Add Speaker"));
    connect(m_audioSpeakerBtn, &QToolButton::clicked, this, [this]() {
        showAudioMenu(true, m_audioSpeakerBtn);
    });
    al->addWidget(m_audioSpeakerBtn, 0, Qt::AlignVCenter);

    m_speakerMeterH = new LevelMeter(LevelMeter::Orientation::Horizontal, QColor(0x38, 0xa3, 0xff), QColor(0x28, 0x3f, 0x5c), audioPage);
    m_speakerMeterH->setFixedSize(62, 24);
    al->addWidget(m_speakerMeterH, 0, Qt::AlignVCenter);
    al->addSpacing(10);

    m_audioMicBtn = new DropdownIconButton(20, true, 10, audioPage);
    m_audioMicBtn->setFixedSize(30, 44);
    m_audioMicBtn->setToolTip(QStringLiteral("Add Microphone"));
    m_audioMicBtn->setAccessibleName(QStringLiteral("Add Microphone"));
    connect(m_audioMicBtn, &QToolButton::clicked, this, [this]() {
        showAudioMenu(false, m_audioMicBtn);
    });
    al->addWidget(m_audioMicBtn, 0, Qt::AlignVCenter);

    m_micMeterH = new LevelMeter(LevelMeter::Orientation::Horizontal, QColor(0xf5, 0x9e, 0x0b), QColor(0x52, 0x3c, 0x22), audioPage);
    m_micMeterH->setFixedSize(62, 24);
    al->addWidget(m_micMeterH, 0, Qt::AlignVCenter);
    al->addStretch();
    m_centerSlot->addWidget(audioPage);

    root->addWidget(m_centerSlot);

    // x 502..648: Pause (center 525), spacer for overhanging RecButton (center 577), Camera (center 629)
    root->addSpacing(4);
    m_pauseBtn = new QToolButton(this);
    m_pauseBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_pauseBtn->setFixedSize(36, 44);
    m_pauseBtn->setIconSize({20, 20});
    m_pauseBtn->setCursor(Qt::PointingHandCursor);
    m_pauseBtn->setToolTip(QStringLiteral("Pause / Resume recording"));
    connect(m_pauseBtn, &QToolButton::clicked, this, &SourceToolbar::pauseClicked);
    root->addWidget(m_pauseBtn, 0, Qt::AlignVCenter);

    // Reserve horizontal space for the 62px overhanging RecButton centered at x=577.
    root->addSpacing(68);

    m_cameraBtn = new QToolButton(this);
    m_cameraBtn->setObjectName(QStringLiteral("ToolbarIconBtn"));
    m_cameraBtn->setFixedSize(34, 44);
    m_cameraBtn->setIconSize({20, 20});
    m_cameraBtn->setCursor(Qt::PointingHandCursor);
    m_cameraBtn->setToolTip(QStringLiteral("Capture image (F11)"));
    connect(m_cameraBtn, &QToolButton::clicked, this, &SourceToolbar::captureImageClicked);
    root->addWidget(m_cameraBtn, 0, Qt::AlignVCenter);
    root->addStretch();

    connect(m_state, &AppState::modeChanged, this, &SourceToolbar::refreshFromState);
    connect(m_state, &AppState::phaseChanged, this, &SourceToolbar::refreshFromState);
    connect(m_state, &AppState::readinessChanged, this, &SourceToolbar::refreshFromState);
    connect(m_state, &AppState::settingsChanged, this, &SourceToolbar::refreshFromState);
    connect(m_state, &AppState::telemetryChanged, this, &SourceToolbar::refreshFromState);
    connect(m_state, &AppState::hotkeyStatusChanged, this, &SourceToolbar::refreshFromState);
    refreshFromState();
}

void SourceToolbar::showScreenMenu()
{
    if (m_state->isSessionActive()) {
        return;
    }

    auto *menu = new SquareTranslucentMenu(true, this);
    menu->setObjectName(QStringLiteral("ScreenModeMenu"));
    menu->setFixedWidth(235);
    auto *mainStyle = new ScreenMenuStyle(28, 1);
    mainStyle->setParent(menu);
    menu->setStyle(mainStyle);

    auto makeSub = [&](const QString &icon, const QString &label, int minWidth, bool fixedW,
                       bool hasGutter, auto onParentClick) {
        auto *sub = new SquareTranslucentMenu(false, menu);
        sub->setObjectName(hasGutter ? QStringLiteral("ScreenModeSubMenu")
                                     : QStringLiteral("ScreenModeSubMenuPlain"));
        if (fixedW) {
            sub->setFixedWidth(minWidth);
        } else {
            sub->setMinimumWidth(minWidth);
        }
        auto *subStyle = new ScreenMenuStyle(16, 1);
        subStyle->setParent(sub);
        sub->setStyle(subStyle);

        QAction *act = menu->addMenu(sub);
        act->setIcon(makeTintedIcon(icon, {28, 28}, Qt::white));
        act->setText(label);
        connect(act, &QAction::triggered, this, onParentClick);
        return sub;
    };

    auto openHomeMode = [this](CaptureMode mode) {
        m_state->setModeIfIdle(mode);
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::GetStarted);
    };

    auto applyRectSize = [this, openHomeMode](const QSize &sz) {
        const QRect bounds = platform::DisplayInfo::primaryDisplay().physicalRect;
        const int w = qMax(16, qMin(sz.width(), qMax(16, bounds.width())));
        const int h = qMax(16, qMin(sz.height(), qMax(16, bounds.height())));
        const int x = bounds.x() + (bounds.width() - w) / 2;
        const int y = bounds.y() + (bounds.height() - h) / 2;
        const QRect rect(x, y, w, h);
        m_state->updateSettings([rect](Settings &s) { s.ui.lastRegionRect = rect; });
        m_state->recordRecentRegion(rect);
        openHomeMode(CaptureMode::Rectangle);
        CaptureTarget t = m_state->target();
        t.regionRect = rect;
        t.regionVisible = true;
        m_state->setTarget(t);
    };

    const Settings &s = m_state->settings();
    const CaptureTarget &curTarget = m_state->target();

    // 1. Select a recording area
    QAction *selectAreaAct = menu->addAction(
        makeTintedIcon(QStringLiteral("area-pick"), {28, 28}, Qt::white),
        QStringLiteral("Select a recording area"));
    connect(selectAreaAct, &QAction::triggered, this, &SourceToolbar::selectAreaRequested);

    // 2. Rectangle on a screen >
    QMenu *rectSub = makeSub(QStringLiteral("mode-rectangle"), QStringLiteral("Rectangle on a screen"), 200, true, false,
                             [openHomeMode]() { openHomeMode(CaptureMode::Rectangle); });
    connect(rectSub->addAction(QStringLiteral("Select a recording area")), &QAction::triggered,
            this, &SourceToolbar::selectAreaRequested);
    rectSub->addSeparator();
    connect(rectSub->addAction(QStringLiteral("1024x768 (4:3)")), &QAction::triggered, this,
            [applyRectSize]() { applyRectSize({1024, 768}); });
    connect(rectSub->addAction(QStringLiteral("1280x720 (16:9)")), &QAction::triggered, this,
            [applyRectSize]() { applyRectSize({1280, 720}); });
    connect(rectSub->addAction(QStringLiteral("1920x1080 (16:9)")), &QAction::triggered, this,
            [applyRectSize]() { applyRectSize({1920, 1080}); });
    connect(rectSub->addAction(QStringLiteral("Custom size")), &QAction::triggered, this,
            [this]() { emit customRegionSizeRequested(false); });
    rectSub->addSeparator();
    {
        auto *hdrAct = new QWidgetAction(rectSub);
        auto *hdrLbl = new QLabel(QStringLiteral("Recently used size/area"), rectSub);
        hdrLbl->setFixedHeight(31);
        hdrLbl->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        hdrLbl->setStyleSheet(QStringLiteral(
            "background-color: #1c4a82;"
            "color: #ffffff;"
            "font-family: \"Segoe UI\";"
            "font-size: 13px;"
            "font-weight: 700;"
            "padding: 0 12px 0 26px;"));
        hdrAct->setDefaultWidget(hdrLbl);
        hdrAct->setEnabled(false);
        rectSub->addAction(hdrAct);

        bool addedAny = false;
        for (const QString &entry : s.ui.recentRegionSizes) {
            QRect r;
            if (AppState::parseRecentRegion(entry, &r)) {
                addedAny = true;
                connect(rectSub->addAction(entry), &QAction::triggered, this, [this, r, openHomeMode]() {
                    m_state->updateSettings([r](Settings &st) { st.ui.lastRegionRect = r; });
                    openHomeMode(CaptureMode::Rectangle);
                    CaptureTarget t = m_state->target();
                    t.regionRect = r;
                    t.regionVisible = true;
                    m_state->setTarget(t);
                });
            }
        }
        if (!addedAny) {
            rectSub->addAction(QStringLiteral("(None)"))->setEnabled(false);
        }
    }

    // 3. Fullscreen >
    QMenu *fullSub = makeSub(QStringLiteral("mode-fullscreen"), QStringLiteral("Fullscreen"), 200, true, true,
                             [openHomeMode]() { openHomeMode(CaptureMode::Fullscreen); });
    const QVector<platform::DisplayDescriptor> displays = platform::DisplayInfo::enumerate();
    {
        bool anyDisplayMatched = false;
        for (const auto &d : displays) {
            if (curTarget.displayId == d.deviceName) {
                anyDisplayMatched = true;
                break;
            }
        }
        QAction *allAct = fullSub->addAction(QStringLiteral("All display"));
        allAct->setCheckable(true);
        allAct->setChecked(curTarget.displayId == QLatin1String("all"));
        connect(allAct, &QAction::triggered, this, [this, openHomeMode]() {
            openHomeMode(CaptureMode::Fullscreen);
            CaptureTarget t = m_state->target();
            t.displayId = QStringLiteral("all");
            t.displayName = QStringLiteral("All display");
            m_state->setTarget(t);
        });
        for (int i = 0; i < displays.size(); ++i) {
            const auto &d = displays[i];
            QAction *a = fullSub->addAction(d.label);
            a->setCheckable(true);
            a->setChecked(curTarget.displayId == d.deviceName
                          || (curTarget.displayId != QLatin1String("all") && !anyDisplayMatched && i == 0));
            connect(a, &QAction::triggered, this, [this, id = d.deviceName, label = d.label, openHomeMode]() {
                openHomeMode(CaptureMode::Fullscreen);
                CaptureTarget t = m_state->target();
                t.displayId = id;
                t.displayName = label;
                m_state->setTarget(t);
            });
        }
        if (displays.isEmpty()) {
            QAction *a = fullSub->addAction(QStringLiteral("Display 1"));
            a->setCheckable(true);
            a->setChecked(curTarget.displayId != QLatin1String("all"));
        }
        fullSub->addSeparator();

        QAction *showBarAct = fullSub->addAction(QStringLiteral("Always show control bar"));
        showBarAct->setCheckable(true);
        showBarAct->setChecked(s.recording.alwaysShowFullscreenControlBar);
        connect(showBarAct, &QAction::triggered, this, [this]() {
            m_state->updateSettings([](Settings &st) {
                const bool next = !st.recording.alwaysShowFullscreenControlBar;
                st.recording.alwaysShowFullscreenControlBar = next;
                if (next) {
                    st.recording.alwaysHideFullscreenControlBar = false;
                }
            });
        });

        QAction *hideBarAct = fullSub->addAction(QStringLiteral("Always hide control bar"));
        hideBarAct->setCheckable(true);
        hideBarAct->setChecked(s.recording.alwaysHideFullscreenControlBar);
        connect(hideBarAct, &QAction::triggered, this, [this]() {
            m_state->updateSettings([](Settings &st) {
                const bool next = !st.recording.alwaysHideFullscreenControlBar;
                st.recording.alwaysHideFullscreenControlBar = next;
                if (next) {
                    st.recording.alwaysShowFullscreenControlBar = false;
                }
            });
        });
    }

    // 4. Specific window >
    QMenu *winSub = makeSub(QStringLiteral("mode-window"), QStringLiteral("Specific window"), 396, false, true,
                            [openHomeMode]() { openHomeMode(CaptureMode::SpecificWindow); });
    connect(winSub->addAction(QStringLiteral("Select a recording area on specific window")), &QAction::triggered,
            this, &SourceToolbar::pickWindowRequested);
    {
        QAction *exclAct = winSub->addAction(QStringLiteral("Capture audio exclusively from a specific window process"));
        exclAct->setCheckable(true);
        exclAct->setChecked(s.recording.captureWindowProcessAudioOnly);
        connect(exclAct, &QAction::triggered, this, [this]() {
            m_state->updateSettings([](Settings &st) {
                st.recording.captureWindowProcessAudioOnly = !st.recording.captureWindowProcessAudioOnly;
            });
        });
        winSub->addSeparator();

        const QVector<platform::WindowInfo> windows =
            platform::WindowTracker::enumerateTopLevelWindows(platform::WindowTracker::currentProcessId());
        QFont menuFont(QStringLiteral("Segoe UI"));
        menuFont.setPixelSize(13);
        const QFontMetrics fm(menuFont);
        for (const auto &w : windows) {
            const QString elided = fm.elidedText(w.title, Qt::ElideRight, 325);
            const bool selected = (m_state->mode() == CaptureMode::SpecificWindow
                                   && curTarget.windowState != TargetWindowState::None
                                   && curTarget.windowHandle == w.hwnd);
            QAction *a = winSub->addAction(elided);
            a->setCheckable(selected);
            a->setChecked(selected);
            if (!selected) {
                const QPixmap pm = platform::extractWindowIcon(w.hwnd, 16, devicePixelRatioF());
                if (!pm.isNull()) {
                    a->setIcon(QIcon(pm));
                }
            }
            connect(a, &QAction::triggered, this, [this, hwnd = w.hwnd]() {
                emit windowSelectedByHandle(hwnd);
            });
        }
        if (windows.isEmpty()) {
            winSub->addAction(QStringLiteral("(No open windows)"))->setEnabled(false);
        }
    }

    // 5. Around mouse >
    QMenu *mouseSub = makeSub(QStringLiteral("mode-mouse"), QStringLiteral("Around mouse"), 200, true, true,
                              [openHomeMode]() { openHomeMode(CaptureMode::AroundMouse); });
    {
        struct SizePreset {
            int w;
            int h;
            const char *label;
        };
        static constexpr SizePreset kPresets[] = {
            {320, 240, "320x240 (4:3)"},
            {480, 268, "480x268 (16:9)"},
            {480, 360, "480x360 (4:3)"},
            {640, 360, "640x360 (16:9)"},
            {640, 480, "640x480 (4:3)"},
            {848, 480, "848x480 (16:9)"},
            {1024, 768, "1024x768 (4:3)"},
            {1280, 720, "1280x720 (16:9)"},
            {1920, 1080, "1920x1080 (16:9)"},
        };
        for (const auto &pr : kPresets) {
            const QSize sz(pr.w, pr.h);
            QAction *a = mouseSub->addAction(QString::fromLatin1(pr.label));
            a->setCheckable(true);
            a->setChecked(s.ui.aroundMouseSize == sz);
            connect(a, &QAction::triggered, this, [this, sz, openHomeMode]() {
                m_state->updateSettings([sz](Settings &st) { st.ui.aroundMouseSize = sz; });
                openHomeMode(CaptureMode::AroundMouse);
                CaptureTarget t = m_state->target();
                t.regionRect.setSize(sz);
                t.regionVisible = true;
                m_state->setTarget(t);
            });
        }
        connect(mouseSub->addAction(QStringLiteral("Fullscreen")), &QAction::triggered, this,
                [openHomeMode]() { openHomeMode(CaptureMode::Fullscreen); });
        connect(mouseSub->addAction(QStringLiteral("Custom size")), &QAction::triggered, this,
                [this]() { emit customRegionSizeRequested(true); });
    }

    // 6. Device Recording Mode
    menu->addSeparator();
    QAction *devAct = menu->addAction(
        makeTintedIcon(QStringLiteral("mode-device"), {28, 28}, Qt::white),
        QStringLiteral("Device Recording Mode"));
    connect(devAct, &QAction::triggered, this, [openHomeMode]() { openHomeMode(CaptureMode::Device); });

    m_screenSplit->setProperty("menuOpen", true);
    m_screenSplit->style()->unpolish(m_screenSplit);
    m_screenSplit->style()->polish(m_screenSplit);

    const QPointer<QMenu> menuGuard(menu);
    const QPointer<SourceToolbar> selfGuard(this);
    menu->exec(m_screenTile->mapToGlobal(QPoint(0, m_screenTile->height())));
    if (menuGuard) {
        menuGuard->deleteLater();
    }
    if (selfGuard) {
        selfGuard->m_screenSplit->setProperty("menuOpen", false);
        selfGuard->m_screenSplit->style()->unpolish(selfGuard->m_screenSplit);
        selfGuard->m_screenSplit->style()->polish(selfGuard->m_screenSplit);
    }
}

void SourceToolbar::showWebcamMenu()
{
    auto *menu = new SquareTranslucentMenu(false, this);
    menu->setObjectName(QStringLiteral("ScreenModeSubMenu"));
    menu->setFixedWidth(275);
    auto *menuStyle = new ScreenMenuStyle(16, 1);
    menuStyle->setParent(menu);
    menu->setStyle(menuStyle);

    const Settings &s = m_state->settings();
    const bool locked = m_state->isSessionActive();

    QAction *addOverlayAct = menu->addAction(QStringLiteral("Add webcam overlay to video"));
    addOverlayAct->setCheckable(true);
    addOverlayAct->setChecked(s.recording.addWebcamOverlay);
    connect(addOverlayAct, &QAction::triggered, this, [this]() {
        m_state->updateSettings([](Settings &st) {
            st.recording.addWebcamOverlay = !st.recording.addWebcamOverlay;
        });
    });

    QAction *saveMp4Act = menu->addAction(QStringLiteral("Save webcam recording as MP4"));
    saveMp4Act->setCheckable(true);
    saveMp4Act->setChecked(s.recording.saveWebcamSeparateMp4);
    saveMp4Act->setEnabled(!locked);
    connect(saveMp4Act, &QAction::triggered, this, [this]() {
        m_state->updateSettings([](Settings &st) {
            st.recording.saveWebcamSeparateMp4 = !st.recording.saveWebcamSeparateMp4;
        });
    });

    menu->addSeparator();

    QAction *settingsAct = menu->addAction(QStringLiteral("Webcam overlay settings"));
    connect(settingsAct, &QAction::triggered, this, &SourceToolbar::openWebcamSettingsRequested);

    m_webcamSlot->setProperty("menuOpen", true);
    m_webcamSlot->style()->unpolish(m_webcamSlot);
    m_webcamSlot->style()->polish(m_webcamSlot);
    m_webcamBtn->setMenuOpen(true);

    const QPoint desired = m_webcamSlot->mapToGlobal(QPoint(0, m_webcamSlot->height()));
    const QPointer<QMenu> menuGuard(menu);
    const QPointer<SourceToolbar> selfGuard(this);
    menu->exec(clampMenuToScreen(desired, menu->sizeHint()));
    if (menuGuard) {
        menuGuard->deleteLater();
    }
    if (selfGuard) {
        selfGuard->m_webcamBtn->setMenuOpen(false);
        selfGuard->m_webcamSlot->setProperty("menuOpen", false);
        selfGuard->m_webcamSlot->style()->unpolish(selfGuard->m_webcamSlot);
        selfGuard->m_webcamSlot->style()->polish(selfGuard->m_webcamSlot);
    }
}

void SourceToolbar::showAudioMenu(bool isSpeaker, DropdownIconButton *anchor)
{
    if (!anchor) {
        return;
    }

    auto *menu = new SquareTranslucentMenu(false, this);
    menu->setObjectName(QStringLiteral("ScreenModeSubMenu"));
    menu->setMinimumWidth(275);
    auto *menuStyle = new ScreenMenuStyle(16, 1);
    menuStyle->setParent(menu);
    menu->setStyle(menuStyle);

    const bool audioOnly = (m_state->mode() == CaptureMode::AudioOnly);
    const QColor meterColor = isSpeaker ? QColor(0x41, 0x85, 0xe6) : QColor(0xff, 0x7e, 0x00);

    // Top volume header with static device icon, live-metered 0..200% slider, and readout.
    auto *headerAct = new QWidgetAction(menu);
    auto *header = new AudioMenuHeader(menu);
    auto *hl = new QHBoxLayout(header);
    hl->setContentsMargins(14, 0, 14, 0);
    hl->setSpacing(12);

    auto *iconLbl = new QLabel(header);
    iconLbl->setFixedSize(26, 28);
    iconLbl->setAlignment(Qt::AlignCenter);
    iconLbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    const AudioSettings &initAudio = m_state->settings().audio;
    const int initVol = isSpeaker ? initAudio.speakerVolume : initAudio.micVolume;
    auto *slider = new MeteredVolumeSlider(initVol, meterColor, header);
    slider->setAccessibleName(isSpeaker ? QStringLiteral("Speaker volume") : QStringLiteral("Microphone volume"));

    auto *pctLbl = new QLabel(QStringLiteral("%1%").arg(initVol), header);
    pctLbl->setFixedWidth(40);
    pctLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    pctLbl->setStyleSheet(QStringLiteral("font-family: \"Segoe UI\"; font-size: 12.5px; color: #f8fafc;"));

    hl->addWidget(iconLbl, 0, Qt::AlignVCenter);
    hl->addWidget(slider, 1, Qt::AlignVCenter);
    hl->addWidget(pctLbl, 0, Qt::AlignVCenter);
    headerAct->setDefaultWidget(header);
    menu->addAction(headerAct);

    menu->addSeparator();

    const QVector<AudioDeviceEntry> devices = isSpeaker ? AudioRouter::enumerateOutputDevices()
                                                        : AudioRouter::enumerateInputDevices();
    struct DeviceAction {
        QString id;
        QAction *action = nullptr;
    };
    QVector<DeviceAction> deviceActions;
    deviceActions.reserve(devices.size());

    QFont menuFont(QStringLiteral("Segoe UI"));
    menuFont.setPixelSize(13);
    const QFontMetrics fm(menuFont);
    for (const auto &dev : devices) {
        const QString label = fm.elidedText(dev.name, Qt::ElideRight, 310);
        QAction *act = menu->addAction(label);
        act->setCheckable(true);
        const QString devId = dev.id;
        connect(act, &QAction::triggered, this, [this, isSpeaker, audioOnly, devId]() {
            m_state->updateSettings([isSpeaker, audioOnly, devId](Settings &st) {
                if (isSpeaker) {
                    st.audio.speakerDeviceId = devId;
                    if (audioOnly) {
                        st.audio.audioOnlySpeaker = true;
                    } else {
                        st.audio.recordSound = true;
                        st.audio.speakerEnabled = true;
                    }
                } else {
                    st.audio.micDeviceId = devId;
                    if (audioOnly) {
                        st.audio.audioOnlyMic = true;
                    } else {
                        st.audio.recordSound = true;
                        st.audio.micEnabled = true;
                    }
                }
            });
        });
        deviceActions.push_back(DeviceAction{dev.id, act});
    }
    if (devices.isEmpty()) {
        menu->addAction(QStringLiteral("(None)"))->setEnabled(false);
    }

    menu->addSeparator();

    QAction *disableAct = menu->addAction(isSpeaker ? QStringLiteral("Disable speaker")
                                                    : QStringLiteral("Disable microphone"));
    disableAct->setCheckable(true);
    connect(disableAct, &QAction::triggered, this, [this, isSpeaker, audioOnly]() {
        m_state->updateSettings([isSpeaker, audioOnly](Settings &st) {
            if (isSpeaker) {
                if (audioOnly) {
                    st.audio.audioOnlySpeaker = false;
                } else {
                    st.audio.speakerEnabled = false;
                }
            } else {
                if (audioOnly) {
                    st.audio.audioOnlyMic = false;
                } else {
                    st.audio.micEnabled = false;
                }
            }
        });
    });

    QAction *advAct = menu->addAction(QStringLiteral("Advanced..."));
    connect(advAct, &QAction::triggered, this, &SourceToolbar::openSoundSettingsRequested);

    auto lastIconState = std::make_shared<int>(-1);
    auto syncPopup = [this, isSpeaker, audioOnly, iconLbl, lastIconState, slider, pctLbl, deviceActions, disableAct]() {
        const AudioSettings &a = m_state->settings().audio;
        const bool enabled = isSpeaker ? (audioOnly ? a.audioOnlySpeaker : (a.recordSound && a.speakerEnabled))
                                       : (audioOnly ? a.audioOnlyMic : (a.recordSound && a.micEnabled));
        const int vol = isSpeaker ? a.speakerVolume : a.micVolume;
        const QString rawId = isSpeaker ? a.speakerDeviceId : a.micDeviceId;
        const QString selectedId = rawId.isEmpty() ? QStringLiteral("default") : rawId;

        const int iconState = enabled ? 1 : 0;
        if (*lastIconState != iconState) {
            *lastIconState = iconState;
            const QString iconOn = isSpeaker ? QStringLiteral("speaker") : QStringLiteral("mic");
            const QString iconOff = isSpeaker ? QStringLiteral("speaker-muted") : QStringLiteral("mic-muted");
            const QColor tint = enabled ? Qt::white : QColor(0x64, 0x74, 0x8b);
            iconLbl->setPixmap(loadTintedSvg(enabled ? iconOn : iconOff, {20, 20}, tint, 2.0));
        }

        slider->setMeterActive(enabled);
        if (!slider->isDragging()) {
            slider->setValue(vol);
        }
        if (enabled) {
            slider->setLevel(isSpeaker ? m_lastSpeakerLevel : m_lastMicLevel);
        }
        pctLbl->setText(QStringLiteral("%1%").arg(vol));
        pctLbl->setStyleSheet(QStringLiteral("font-family: \"Segoe UI\"; font-size: 12.5px; color: %1;")
                                  .arg(enabled ? QStringLiteral("#f8fafc") : QStringLiteral("#94a3b8")));

        bool anyMatched = false;
        for (const auto &da : deviceActions) {
            const bool checked = enabled && (da.id == selectedId);
            da.action->setChecked(checked);
            if (checked) {
                anyMatched = true;
            }
        }
        if (enabled && !anyMatched && !deviceActions.isEmpty()) {
            deviceActions.first().action->setChecked(true);
        }
        disableAct->setChecked(!enabled);
    };

    auto volumeDirty = std::make_shared<bool>(false);
    slider->onChanged = [this, isSpeaker, pctLbl, volumeDirty](int v) {
        pctLbl->setText(QStringLiteral("%1%").arg(v));
        *volumeDirty = true;
        m_state->updateSettings([isSpeaker, v](Settings &st) {
            if (isSpeaker) {
                st.audio.speakerVolume = v;
            } else {
                st.audio.micVolume = v;
            }
        }, /*persist=*/false);
    };
    slider->onCommitted = [this, volumeDirty]() {
        if (*volumeDirty) {
            *volumeDirty = false;
            m_state->saveSettingsNow();
        }
    };

    connect(m_state, &AppState::settingsChanged, menu, syncPopup);
    syncPopup();

    if (isSpeaker) {
        m_activeSpeakerSlider = slider;
    } else {
        m_activeMicSlider = slider;
    }
    anchor->setMenuOpen(true);

    const QPoint desired(anchor->mapToGlobal(QPoint(0, 0)).x(), mapToGlobal(QPoint(0, 54)).y());
    const QPointer<QMenu> menuGuard(menu);
    const QPointer<SourceToolbar> selfGuard(this);
    const QPointer<DropdownIconButton> anchorGuard(anchor);
    menu->exec(clampMenuToScreen(desired, menu->sizeHint()));
    if (menuGuard) {
        menuGuard->deleteLater();
    }
    if (selfGuard) {
        if (*volumeDirty) {
            *volumeDirty = false;
            selfGuard->m_state->saveSettingsNow();
        }
        if (isSpeaker) {
            selfGuard->m_activeSpeakerSlider.clear();
        } else {
            selfGuard->m_activeMicSlider.clear();
        }
    }
    if (anchorGuard) {
        anchorGuard->setMenuOpen(false);
    }
}

void SourceToolbar::setSpeakerLevels(float left, float right)
{
    m_lastSpeakerLevel = qBound(0.0f, qMax(left, right), 1.0f);
    m_speakerMeterV->setLevels(left, right);
    m_speakerMeterH->setLevels(left, right);
    if (m_activeSpeakerSlider) {
        static_cast<MeteredVolumeSlider *>(m_activeSpeakerSlider.data())->setLevel(m_lastSpeakerLevel);
    }
}

void SourceToolbar::setMicLevels(float left, float right)
{
    m_lastMicLevel = qBound(0.0f, qMax(left, right), 1.0f);
    m_micMeterV->setLevels(left, right);
    m_micMeterH->setLevels(left, right);
    if (m_activeMicSlider) {
        static_cast<MeteredVolumeSlider *>(m_activeMicSlider.data())->setLevel(m_lastMicLevel);
    }
}

void SourceToolbar::setButtonActive(QToolButton *btn, bool active)
{
    if (btn->property("active").toBool() != active) {
        btn->setProperty("active", active);
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    }
}

void SourceToolbar::refreshFromState()
{
    const CaptureMode mode = m_state->mode();
    const RecorderPhase phase = m_state->phase();
    const Settings &s = m_state->settings();

    const bool screenOrDevice = isScreenMode(mode) || mode == CaptureMode::Device;
    setButtonActive(m_screenTile, screenOrDevice);
    setButtonActive(m_screenSplit, screenOrDevice);
    setButtonActive(m_audioTile, mode == CaptureMode::AudioOnly);
    setButtonActive(m_gameTile, mode == CaptureMode::Game);

    const QColor activeGlyph(0xff, 0xff, 0xff);
    const QColor idleGlyph(0xb9, 0xd0, 0xec);

    const CaptureMode shownScreenMode = screenOrDevice ? mode : s.ui.lastScreenSubMode;
    m_screenTile->setIcon(makeTintedIcon(screenModeIconName(shownScreenMode), {28, 28}, screenOrDevice ? activeGlyph : idleGlyph));
    m_audioTile->setIcon(makeTintedIcon(QStringLiteral("mode-audio"), {28, 28}, mode == CaptureMode::AudioOnly ? activeGlyph : idleGlyph));
    m_gameTile->setIcon(makeTintedIcon(QStringLiteral("mode-game"), {28, 28}, mode == CaptureMode::Game ? activeGlyph : idleGlyph));

    const bool locked = m_state->isSessionActive();
    m_screenTile->setEnabled(!locked);
    m_screenSplit->setEnabled(!locked);
    m_audioTile->setEnabled(!locked);
    m_gameTile->setEnabled(!locked);

    const bool showTelemetry = (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Stopping);
    m_leftSlot->setCurrentIndex(showTelemetry ? 1 : 0);
    if (showTelemetry) {
        const RecordingTelemetry &t = m_state->telemetry();
        const qint64 shownMs = (t.remainingMs >= 0) ? t.remainingMs : t.elapsedMs;
        m_liveTimer->setText(platform::formatDurationHms(shownMs));
        m_liveSize->setText(QStringLiteral("%1 / %2")
                                .arg(platform::formatByteSize(t.bytesWritten), platform::formatByteSize(t.freeDiskBytes)));
    }

    m_centerSlot->setCurrentIndex(mode == CaptureMode::AudioOnly ? 1 : 0);

    const QColor onColor(0xe2, 0xe8, 0xf0);
    const QColor audioOnColor(0xc8, 0xd0, 0xda);
    const QColor offColor(0x52, 0x62, 0x77);
    const QColor miniOffColor(0x5c, 0x6b, 0x7e);
    const QColor accentBlue(0x47, 0xa3, 0xff);

    m_wcPersonBtn->setGlyphState(QStringLiteral("person"), s.recording.webcamPreviewOnScreen ? onColor : miniOffColor);
    m_wcDocBtn->setGlyphState(QStringLiteral("doc"), s.recording.saveWebcamSeparateMp4 ? onColor : miniOffColor);
    m_webcamBtn->setGlyphState(QStringLiteral("webcam"),
                               s.recording.addWebcamOverlay ? onColor : miniOffColor,
                               !s.recording.addWebcamOverlay);

    const bool spkActive = (mode == CaptureMode::AudioOnly)
                               ? s.audio.audioOnlySpeaker
                               : (s.audio.recordSound && s.audio.speakerEnabled);
    const bool micActive = (mode == CaptureMode::AudioOnly)
                               ? s.audio.audioOnlyMic
                               : (s.audio.recordSound && s.audio.micEnabled);

    const QString spkName = spkActive ? QStringLiteral("speaker") : QStringLiteral("speaker-muted");
    const QString micName = micActive ? QStringLiteral("mic") : QStringLiteral("mic-muted");
    const QColor spkColor = spkActive ? audioOnColor : offColor;
    const QColor micColor = micActive ? audioOnColor : offColor;
    m_speakerBtn->setGlyphState(spkName, spkColor);
    m_audioSpeakerBtn->setGlyphState(spkName, spkColor);
    m_micBtn->setGlyphState(micName, micColor);
    m_audioMicBtn->setGlyphState(micName, micColor);
    m_speakerMeterV->setMuted(!spkActive);
    m_speakerMeterH->setMuted(!spkActive);
    m_micMeterV->setMuted(!micActive);
    m_micMeterH->setMuted(!micActive);

    const bool mouseActive = s.recording.showCursor || s.recording.addClickEffects || s.recording.addHighlightEffect;
    m_mouseFxBtn->setIcon(makeTintedIcon(QStringLiteral("mouse-fx"), {20, 20}, mouseActive ? accentBlue : offColor));
    m_textBtn->setIcon(makeTintedIcon(QStringLiteral("text-t"), {19, 19}, s.recording.addTextOverlay ? accentBlue : offColor));

    const bool canPause = (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused);
    m_pauseBtn->setEnabled(canPause);
    QColor pauseColor = onColor;
    if (phase == RecorderPhase::Paused) {
        pauseColor = accentBlue;
    }
    m_pauseBtn->setIcon(makeStatefulIcon(QStringLiteral("pause"), {19, 19}, pauseColor, offColor));
    m_pauseBtn->setToolTip(phase == RecorderPhase::Paused ? QStringLiteral("Resume recording") : QStringLiteral("Pause recording"));

    auto tooltipWithHotkey = [this](const QString &base, const HotkeyBinding &b, platform::HotkeyAction act) -> QString {
        if (!b.enabled || b.sequence.trimmed().isEmpty()) {
            return base;
        }
        const QString err = m_state->hotkeyFailure(static_cast<int>(act));
        if (!err.isEmpty()) {
            return QStringLiteral("%1 (%2 unavailable)").arg(base, b.sequence.trimmed());
        }
        return QStringLiteral("%1 (%2)").arg(base, b.sequence.trimmed());
    };
    const QString spkTip = QStringLiteral("Add Speaker");
    const QString micTip = QStringLiteral("Add Microphone");
    m_speakerBtn->setToolTip(spkTip);
    m_audioSpeakerBtn->setToolTip(spkTip);
    m_micBtn->setToolTip(micTip);
    m_audioMicBtn->setToolTip(micTip);

    const bool stillReady = m_state->stillCaptureReady();
    m_cameraBtn->setEnabled(stillReady);
    m_cameraBtn->setIcon(makeStatefulIcon(QStringLiteral("camera"), {20, 20}, onColor, offColor));
    m_cameraBtn->setToolTip(stillReady
                                ? tooltipWithHotkey(QStringLiteral("Capture image"), s.image.captureHotkey, platform::HotkeyAction::CaptureImage)
                                : QStringLiteral("Capture image unavailable in current mode"));
}

} // namespace obscam::ui
