#include "ui/overlays/RegionFrameWindow.h"

#include "core/AppState.h"
#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"

#include <QContextMenuEvent>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QScreen>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTimer>
#include <QToolButton>
#include <QWindow>
#include <QtMath>
#include <algorithm>
#include <cstring>
#include <functional>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kMinRegionDim = 16;
constexpr int kCornerGrabPx = 10;
constexpr int kFloatingFullscreenToolbarWidth = 490;
constexpr int kLensDiameter = 200;
constexpr int kLensZoom = 5; // 40x40 physical sample -> 200x200 (3px border -> 15px)
constexpr int kLensSampleSpan = kLensDiameter / kLensZoom;
constexpr int kLensPad = 2;
constexpr int kLensPillGap = 8;
constexpr int kLensPillHeight = 24;
constexpr int kLensCursorOffset = 26;
constexpr qint64 kDragCoalesceMs = 6;

QImage grabPhysicalPatch(const QRect &sampleRect, const QRect &virtualBounds)
{
    QImage result(sampleRect.size(), QImage::Format_RGB32);
    result.fill(Qt::black);
    const QRect clipped = sampleRect.intersected(virtualBounds);
    if (!clipped.isValid()) {
        return result;
    }
#ifdef _WIN32
    if (HDC screenDc = GetDC(nullptr)) {
        HDC memDc = CreateCompatibleDC(screenDc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = clipped.width();
        bmi.bmiHeader.biHeight = -clipped.height();
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (dib && bits) {
            HGDIOBJ old = SelectObject(memDc, dib);
            // Omit CAPTUREBLT so layered overlays (including this lens) are skipped and DWM is not stalled.
            BitBlt(memDc, 0, 0, clipped.width(), clipped.height(), screenDc,
                   clipped.x(), clipped.y(), SRCCOPY);
            SelectObject(memDc, old);
            const int dstX = clipped.x() - sampleRect.x();
            const int dstY = clipped.y() - sampleRect.y();
            const size_t copyBytes = static_cast<size_t>(clipped.width()) * 4;
            const auto *src = static_cast<const uchar *>(bits);
            for (int y = 0; y < clipped.height(); ++y) {
                std::memcpy(result.scanLine(dstY + y) + static_cast<size_t>(dstX) * 4,
                            src + static_cast<size_t>(y) * copyBytes, copyBytes);
            }
        }
        if (dib) {
            DeleteObject(dib);
        }
        if (memDc) {
            DeleteDC(memDc);
        }
        ReleaseDC(nullptr, screenDc);
        return result;
    }
#endif
    if (QScreen *primary = QGuiApplication::primaryScreen()) {
        const QImage grabbed = primary->grabWindow(0, clipped.x(), clipped.y(), clipped.width(), clipped.height()).toImage();
        if (!grabbed.isNull()) {
            QPainter p(&result);
            p.drawImage(clipped.topLeft() - sampleRect.topLeft(), grabbed);
        }
    }
    return result;
}

QFrame *makeToolbarSep(QWidget *parent)
{
    auto *sep = new QFrame(parent);
    sep->setFixedSize(1, 16);
    sep->setStyleSheet(QStringLiteral("background-color: #2f3e52; border: none;"));
    return sep;
}

class HoverHintFilter final : public QObject {
public:
    HoverHintFilter(std::function<void(bool)> onHover, QObject *parent)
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

} // namespace

class MeteredIconButton final : public QToolButton {
public:
    MeteredIconButton(qreal glyphTopFrac, qreal glyphBottomFrac, const QColor &fillColor, QWidget *parent = nullptr)
        : QToolButton(parent)
        , m_glyphTopFrac(glyphTopFrac)
        , m_glyphBottomFrac(glyphBottomFrac)
        , m_fillColor(fillColor)
    {
    }

    void setGlyph(const QString &iconName, const QColor &baseColor, bool meterActive)
    {
        const bool dirty = (m_iconName != iconName || m_baseColor != baseColor);
        const bool actChanged = (m_meterActive != meterActive);
        if (!dirty && !actChanged) {
            return;
        }
        m_iconName = iconName;
        m_baseColor = baseColor;
        m_meterActive = meterActive;
        if (!m_meterActive) {
            m_level = 0.0f;
            m_lastFillPx = 0;
        }
        if (dirty) {
            m_basePm = loadTintedSvg(m_iconName, {15, 15}, m_baseColor, 2.0);
            m_fillPm = loadTintedSvg(m_iconName, {15, 15}, m_fillColor, 2.0);
        }
        update();
    }

    void setLevel(float level)
    {
        const float clamped = m_meterActive ? qBound(0.0f, level, 1.0f) : 0.0f;
        const int fillPx = qRound(clamped * 30.0f); // 0.5 logical px resolution
        m_level = clamped;
        if (fillPx != m_lastFillPx) {
            m_lastFillPx = fillPx;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QStylePainter sp(this);
        QStyleOptionToolButton opt;
        initStyleOption(&opt);
        opt.icon = QIcon();
        sp.drawComplexControl(QStyle::CC_ToolButton, opt);

        const QRect iconRect((width() - 15) / 2, (height() - 15) / 2, 15, 15);
        if (!m_basePm.isNull()) {
            sp.drawPixmap(iconRect, m_basePm);
        }
        if (m_meterActive && m_level > 0.01f && !m_fillPm.isNull()) {
            const qreal glyphTop = iconRect.y() + iconRect.height() * m_glyphTopFrac;
            const qreal glyphBot = iconRect.y() + iconRect.height() * m_glyphBottomFrac;
            const qreal fillTop = glyphBot - (glyphBot - glyphTop) * static_cast<qreal>(m_level);
            sp.save();
            sp.setClipRect(QRectF(iconRect.x(), fillTop, iconRect.width(), iconRect.bottom() + 1.0 - fillTop));
            sp.drawPixmap(iconRect, m_fillPm);
            sp.restore();
        }
    }

private:
    qreal m_glyphTopFrac = 0.0;
    qreal m_glyphBottomFrac = 1.0;
    QColor m_fillColor;
    QString m_iconName;
    QColor m_baseColor;
    QPixmap m_basePm;
    QPixmap m_fillPm;
    bool m_meterActive = false;
    float m_level = 0.0f;
    int m_lastFillPx = 0;
};

class ResizeLensOverlay final : public QWidget {
public:
    explicit ResizeLensOverlay(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("ResizeLensOverlay"));
        setWindowTitle(QStringLiteral("Obscam Resize Magnifier"));
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                       | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setFixedSize(kLensDiameter + 2 * kLensPad, kLensDiameter + 2 * kLensPad + kLensPillGap + kLensPillHeight);
    }

    void applyExclusion(bool exclude)
    {
        m_excluded = exclude;
        if (isVisible()) {
            platform::setWindowExcludeFromCapture(this, m_excluded);
        }
    }

    void beginDrag(const QRect &displayPhys)
    {
        ensureSnapshot(displayPhys);
    }

    void endDrag()
    {
        if (isVisible()) {
            hide();
        }
        m_snapshot = QImage();
        m_snapshotRectPhys = QRect();
    }

    void present(const QPoint &focusPhys, const QPoint &cursorPhys, const QRect &innerRectPhys,
                 const QColor &borderColor, bool showBorder,
                 const QRect &dispPhys, const QRect &dispLog, qreal dpr)
    {
        if (!m_snapshotRectPhys.isValid() || !m_snapshotRectPhys.contains(focusPhys)) {
            if (dispPhys.isValid() && dispPhys != m_snapshotRectPhys) {
                ensureSnapshot(dispPhys);
            }
        }
        m_sampleRectPhys = QRect(focusPhys.x() - kLensSampleSpan / 2,
                                 focusPhys.y() - kLensSampleSpan / 2,
                                 kLensSampleSpan, kLensSampleSpan);
        m_innerRectPhys = innerRectPhys;
        m_borderColor = borderColor;
        m_showBorder = showBorder;

        const qreal scale = (dpr > 0.0) ? dpr : 1.0;
        const QPoint curLog = dispPhys.isValid()
                                  ? QPoint(dispLog.x() + qRound((cursorPhys.x() - dispPhys.x()) / scale),
                                           dispLog.y() + qRound((cursorPhys.y() - dispPhys.y()) / scale))
                                  : platform::DisplayInfo::physicalToLogical(cursorPhys);
        int x = curLog.x() + kLensCursorOffset;
        int y = curLog.y() + kLensCursorOffset;
        if (x + width() > dispLog.x() + dispLog.width() - 4) {
            x = curLog.x() - kLensCursorOffset - width();
        }
        if (y + height() > dispLog.y() + dispLog.height() - 4) {
            y = curLog.y() - kLensCursorOffset - height();
        }
        const int maxX = qMax(dispLog.x(), dispLog.x() + dispLog.width() - width());
        const int maxY = qMax(dispLog.y(), dispLog.y() + dispLog.height() - height());
        const QPoint nextPos(qBound(dispLog.x(), x, maxX), qBound(dispLog.y(), y, maxY));
        if (pos() != nextPos) {
            move(nextPos);
        }

        if (!isVisible()) {
            show();
            platform::setWindowAlwaysOnTop(this, true);
            platform::setWindowClickThrough(this, true);
            platform::setWindowExcludeFromCapture(this, m_excluded);
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF circleRect(kLensPad, kLensPad, kLensDiameter, kLensDiameter);
        p.save();
        QPainterPath clip;
        clip.addEllipse(circleRect);
        p.setClipPath(clip);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.fillRect(circleRect, Qt::black);
        if (!m_snapshot.isNull() && m_snapshotRectPhys.isValid()) {
            const QRect clipped = m_sampleRectPhys.intersected(m_snapshotRectPhys);
            if (clipped.isValid()) {
                const QRect src(clipped.topLeft() - m_snapshotRectPhys.topLeft(), clipped.size());
                const QRectF dst(circleRect.x() + (clipped.x() - m_sampleRectPhys.x()) * kLensZoom,
                                 circleRect.y() + (clipped.y() - m_sampleRectPhys.y()) * kLensZoom,
                                 clipped.width() * kLensZoom,
                                 clipped.height() * kLensZoom);
                p.drawImage(dst, m_snapshot, src);
            }
        }

        // Overlay the exact zoomed 3 px outer frame border directly from m_innerRectPhys
        // so alignment stays locked to the target rectangle even when excluded from capture.
        if (m_showBorder && m_innerRectPhys.isValid()) {
            auto toLensRect = [&](const QRect &phys) -> QRectF {
                return QRectF(circleRect.x() + (phys.x() - m_sampleRectPhys.x()) * kLensZoom,
                              circleRect.y() + (phys.y() - m_sampleRectPhys.y()) * kLensZoom,
                              phys.width() * kLensZoom,
                              phys.height() * kLensZoom);
            };
            const int b = RegionFrameWindow::kBorderWidth;
            const QRect outer = m_innerRectPhys.adjusted(-b, -b, b, b);
            QPainterPath borderPath;
            borderPath.addRect(toLensRect(outer));
            borderPath.addRect(toLensRect(m_innerRectPhys));
            borderPath.setFillRule(Qt::OddEvenFill);
            p.setRenderHint(QPainter::Antialiasing, false);
            p.fillPath(borderPath, m_borderColor);
        }
        p.restore();

        p.setPen(QPen(QColor(0x2d, 0x92, 0xfe), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(circleRect);

        const QString text = QStringLiteral("%1x%2").arg(m_innerRectPhys.width()).arg(m_innerRectPhys.height());
        if (text != m_lastPillText) {
            m_lastPillText = text;
            const QFontMetrics fm(m_pillFont);
            m_lastPillWidth = qBound(104, fm.horizontalAdvance(text) + 32, kLensDiameter);
        }
        p.setFont(m_pillFont);
        const QRect pillRect((width() - m_lastPillWidth) / 2, kLensPad + kLensDiameter + kLensPillGap,
                             m_lastPillWidth, kLensPillHeight);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 240));
        p.drawRoundedRect(pillRect, kLensPillHeight / 2, kLensPillHeight / 2);
        p.setPen(Qt::white);
        p.drawText(pillRect, Qt::AlignCenter, text);
    }

private:
    void ensureSnapshot(const QRect &displayPhys)
    {
        if (!displayPhys.isValid()) {
            return;
        }
        m_snapshotRectPhys = displayPhys;
        m_snapshot = grabPhysicalPatch(displayPhys, displayPhys);
    }

    bool m_excluded = true;
    QRect m_sampleRectPhys;
    QRect m_snapshotRectPhys;
    QImage m_snapshot;
    QRect m_innerRectPhys;
    QColor m_borderColor{0x25, 0x63, 0xeb};
    bool m_showBorder = true;
    QFont m_pillFont{QStringLiteral("Segoe UI"), 10, QFont::DemiBold};
    QString m_lastPillText;
    int m_lastPillWidth = 104;
};

RegionFrameWindow::RegionFrameWindow(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    setObjectName(QStringLiteral("RegionFrameWindow"));
    setWindowTitle(QStringLiteral("Obscam Region Frame"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);

    m_toolbarFolded = m_state->settings().ui.regionToolbarFolded;
    m_opacityPct = qBound(20, m_state->settings().ui.regionOpacityPct, 100);
    m_innerRect = m_state->target().regionRect;

    buildToolbar();

    m_captureFlashTimer = new QTimer(this);
    m_captureFlashTimer->setSingleShot(true);
    connect(m_captureFlashTimer, &QTimer::timeout, this, [this]() {
        if (m_captureFlash) {
            m_captureFlash = false;
            if (isVisible()) {
                update();
            }
        }
    });

    m_dpiSettleTimer = new QTimer(this);
    m_dpiSettleTimer->setSingleShot(true);
    m_dpiSettleTimer->setInterval(0);
    connect(m_dpiSettleTimer, &QTimer::timeout, this, [this]() {
        if (!isVisible() || m_mode == DisplayMode::Hidden || m_draggingMove || m_draggingResize || m_repositioning) {
            return;
        }
        m_hasMask = false;
        updateGeometryAndMask();
        update();
    });

    m_dragCoalesceTimer = new QTimer(this);
    m_dragCoalesceTimer->setSingleShot(true);
    m_dragCoalesceTimer->setTimerType(Qt::PreciseTimer);
    connect(m_dragCoalesceTimer, &QTimer::timeout, this, [this]() {
        if (m_hasPendingDrag && (m_draggingMove || m_draggingResize)) {
            const QPoint pt = m_pendingDragPhys;
            const Qt::KeyboardModifiers mods = m_pendingDragMods;
            m_hasPendingDrag = false;
            applyDragStep(pt, mods);
        }
    });

    connect(m_state, &AppState::phaseChanged, this, [this]() { refreshFromState(); });
    connect(m_state, &AppState::readinessChanged, this, [this]() { refreshFromState(); });
    connect(m_state, &AppState::modeChanged, this, [this]() { refreshFromState(); });
    connect(m_state, &AppState::telemetryChanged, this, [this]() { refreshReadoutText(); });
    connect(m_state, &AppState::settingsChanged, this, [this]() {
        const auto &ui = m_state->settings().ui;
        const int nextOp = qBound(20, ui.regionOpacityPct, 100);
        if (nextOp != m_opacityPct) {
            m_opacityPct = nextOp;
            setWindowOpacity(static_cast<qreal>(m_opacityPct) / 100.0);
        }
        refreshFromState();
    });

    refreshFromState();
}

RegionFrameWindow::~RegionFrameWindow()
{
    hideResizeLens();
}

void RegionFrameWindow::buildToolbar()
{
    m_toolbar = new QWidget(this);
    m_toolbar->setObjectName(QStringLiteral("RegionToolbar"));
    m_toolbar->setFixedHeight(kToolbarHeight);
    m_toolbar->setMouseTracking(true);
    m_toolbar->setStyleSheet(QStringLiteral(
        "QWidget#RegionToolbar { background-color: #131b26; border: 1px solid #253244; border-bottom: none; }"
        "QWidget#RegionToolbar[dock=\"bottom\"] { border: 1px solid #253244; border-top: none; }"
        "QWidget#RegionToolbar[dock=\"floating\"] { border: 1px solid #253244; }"
        "QToolButton { background: transparent; border: none; color: #e2e8f0; padding: 0; }"
        "QToolButton:hover:enabled { background-color: #2d75ce; }"
        "QToolButton:disabled { color: #64748b; }"
        "QToolButton#BlurBtn[active=\"true\"] { background-color: #2d92fe; }"
        "QToolButton#BlurBtn[active=\"true\"]:hover { background-color: #3b9cff; }"
        "QToolButton#CloseBtn:hover { background-color: #c42b1c; }"
        "QToolButton#MiniRecBtn { font-family: \"Segoe UI\"; font-size: 11.5px; font-weight: 700; padding: 0 7px; color: #ffffff; }"
        "QLabel#ReadoutLabel { color: #e2e8f0; font-family: \"Segoe UI\"; font-size: 12px; font-weight: 600; background: transparent; padding: 0 6px; }"));

    auto *l = new QHBoxLayout(m_toolbar);
    l->setContentsMargins(2, 0, 1, 0);
    l->setSpacing(0);

    auto makeBtn = [&](const QString &icon, const QString &accName, int w = 27) {
        auto *b = new QToolButton(m_toolbar);
        b->setFixedSize(w, kToolbarHeight - 1);
        b->setIconSize({15, 15});
        if (!icon.isEmpty()) {
            b->setIcon(makeTintedIcon(icon, {15, 15}, QColor(0xcb, 0xd5, 0xe1)));
        }
        b->setAccessibleName(accName);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_menuBtn = makeBtn(QStringLiteral("menu-hamburger"), tr("Menu"));
    connect(m_menuBtn, &QToolButton::clicked, this, &RegionFrameWindow::showHamburgerMenu);
    installHoverHint(m_menuBtn, []() { return tr("Menu"); });
    l->addWidget(m_menuBtn);

    m_sizeBtn = makeBtn(QStringLiteral("rect-outline"), tr("Fullscreen"), 27);
    connect(m_sizeBtn, &QToolButton::clicked, this, [this]() {
        setFullscreenExpanded(!m_fullscreenExpanded);
    });
    installHoverHint(m_sizeBtn, [this]() {
        return m_fullscreenExpanded ? tr("Exit fullscreen") : tr("Fullscreen");
    });
    l->addWidget(m_sizeBtn);

    m_pickAreaBtn = makeBtn(QStringLiteral("area-pick"), tr("Select a recording area"));
    connect(m_pickAreaBtn, &QToolButton::clicked, this, &RegionFrameWindow::selectAreaRequested);
    installHoverHint(m_pickAreaBtn, []() { return tr("Select a recording area"); });
    l->addWidget(m_pickAreaBtn);

    m_adjustBtn = makeBtn(QStringLiteral("resize-arrows"), tr("Size"));
    connect(m_adjustBtn, &QToolButton::clicked, this, [this]() {
        showSizeMenuAt(m_adjustBtn->mapToGlobal(QPoint(0, m_adjustBtn->height())));
    });
    installHoverHint(m_adjustBtn, []() { return tr("Size"); });
    l->addWidget(m_adjustBtn);

    l->addSpacing(3);
    l->addWidget(makeToolbarSep(m_toolbar));
    l->addSpacing(3);

    m_blurBtn = makeBtn(QStringLiteral("droplet"), tr("Add blur effect"), 28);
    m_blurBtn->setObjectName(QStringLiteral("BlurBtn"));
    connect(m_blurBtn, &QToolButton::clicked, this, [this]() {
        setBlurActive(!m_blurActive);
        emit blurToggled(m_blurActive);
    });
    installHoverHint(m_blurBtn, [this]() {
        return m_blurActive ? tr("Remove blur effect") : tr("Add blur effect");
    });
    l->addWidget(m_blurBtn);

    m_webcamBtn = makeBtn(QStringLiteral("webcam-circle"), tr("Webcam preview on screen"), 28);
    connect(m_webcamBtn, &QToolButton::clicked, this, &RegionFrameWindow::webcamPreviewPendingRequested);
    installHoverHint(m_webcamBtn, []() { return tr("Webcam preview"); });
    l->addWidget(m_webcamBtn);

    l->addSpacing(3);
    l->addWidget(makeToolbarSep(m_toolbar));
    l->addSpacing(4);

    m_readoutLabel = new QLabel(m_toolbar);
    m_readoutLabel->setObjectName(QStringLiteral("ReadoutLabel"));
    m_readoutLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_readoutLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_readoutLabel->setMinimumWidth(0);
    m_readoutLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    l->addWidget(m_readoutLabel, 1);

    m_speakerBtn = new MeteredIconButton(5.5 / 24.0, 18.5 / 24.0, QColor(0x49, 0x9a, 0xff), m_toolbar);
    m_speakerBtn->setFixedSize(26, kToolbarHeight - 1);
    m_speakerBtn->setAccessibleName(tr("Enable / Disable speaker"));
    m_speakerBtn->setCursor(Qt::PointingHandCursor);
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
    installHoverHint(m_speakerBtn, [this]() {
        const auto &a = m_state->settings().audio;
        return (a.recordSound && a.speakerEnabled) ? tr("Disable speaker")
                                                   : tr("Enable speaker");
    });
    l->addWidget(m_speakerBtn);

    m_micBtn = new MeteredIconButton(3.1 / 24.0, 20.9 / 24.0, QColor(0xff, 0x7e, 0x00), m_toolbar);
    m_micBtn->setFixedSize(26, kToolbarHeight - 1);
    m_micBtn->setAccessibleName(tr("Enable / Disable microphone"));
    m_micBtn->setCursor(Qt::PointingHandCursor);
    connect(m_micBtn, &QToolButton::clicked, this, [this]() {
        m_state->updateSettings([](Settings &s) {
            if (s.audio.recordSound && s.audio.micEnabled) {
                s.audio.micEnabled = false;
            } else {
                s.audio.recordSound = true;
                s.audio.micEnabled = true;
                if (s.audio.micDeviceId.isEmpty()) {
                    s.audio.micDeviceId = QStringLiteral("default");
                }
            }
        });
    });
    installHoverHint(m_micBtn, [this]() {
        const auto &a = m_state->settings().audio;
        return (a.recordSound && a.micEnabled) ? tr("Disable microphone")
                                               : tr("Enable microphone");
    });
    l->addWidget(m_micBtn);

    l->addSpacing(3);
    l->addWidget(makeToolbarSep(m_toolbar));
    l->addSpacing(2);

    m_pauseBtn = makeBtn(QStringLiteral("pause"), tr("Pause / Resume"), 26);
    m_pauseBtn->setVisible(false);
    connect(m_pauseBtn, &QToolButton::clicked, this, &RegionFrameWindow::pauseRequested);
    installHoverHint(m_pauseBtn, [this]() {
        return m_state->phase() == RecorderPhase::Paused ? tr("Resume recording")
                                                         : tr("Pause recording");
    });
    l->addWidget(m_pauseBtn);

    m_recBtn = new QToolButton(m_toolbar);
    m_recBtn->setObjectName(QStringLiteral("MiniRecBtn"));
    m_recBtn->setFixedHeight(kToolbarHeight - 1);
    m_recBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_recBtn->setIconSize({14, 14});
    m_recBtn->setCursor(Qt::PointingHandCursor);
    m_recBtn->setAccessibleName(tr("Start or stop recording"));
    connect(m_recBtn, &QToolButton::clicked, this, &RegionFrameWindow::startStopRequested);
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
    l->addWidget(m_recBtn);

    m_captureBtn = makeBtn(QStringLiteral("camera"), tr("Capture image"), 26);
    connect(m_captureBtn, &QToolButton::clicked, this, &RegionFrameWindow::captureImageRequested);
    installHoverHint(m_captureBtn, []() { return tr("Image capture"); });
    l->addWidget(m_captureBtn);

    m_drawBtn = makeBtn(QStringLiteral("pencil"), tr("Drawing mode"), 26);
    connect(m_drawBtn, &QToolButton::clicked, this, &RegionFrameWindow::drawingPendingRequested);
    installHoverHint(m_drawBtn, []() { return tr("Drawing mode"); });
    l->addWidget(m_drawBtn);

    l->addSpacing(3);
    l->addWidget(makeToolbarSep(m_toolbar));
    l->addSpacing(1);

    m_foldBtn = makeBtn(QStringLiteral("chevrons-down"), tr("Move toolbar to bottom"), 25);
    connect(m_foldBtn, &QToolButton::clicked, this, [this]() { setToolbarFolded(!m_toolbarFolded, true); });
    installHoverHint(m_foldBtn, [this]() {
        return m_toolbarFolded ? tr("Move toolbar to top") : tr("Move toolbar to bottom");
    });
    l->addWidget(m_foldBtn);

    m_closeBtn = makeBtn(QStringLiteral("win-close"), tr("Close rectangle mode"), 25);
    m_closeBtn->setObjectName(QStringLiteral("CloseBtn"));
    connect(m_closeBtn, &QToolButton::clicked, this, &RegionFrameWindow::exitModeRequested);
    installHoverHint(m_closeBtn, []() { return tr("Close"); });
    l->addWidget(m_closeBtn);
}

void RegionFrameWindow::installHoverHint(QWidget *control, std::function<QString()> textFn)
{
    control->installEventFilter(new HoverHintFilter([this, control, fn = std::move(textFn)](bool entered) {
        if (entered) {
            m_hoveredControl = control;
            m_hoveredHintFn = fn;
            refreshReadoutText();
        } else if (m_hoveredControl == control) {
            clearHoverHint();
        }
    }, control));
}

void RegionFrameWindow::clearHoverHint()
{
    if (!m_hoveredControl && !m_hoveredHintFn) {
        return;
    }
    m_hoveredControl = nullptr;
    m_hoveredHintFn = {};
    refreshReadoutText();
}

void RegionFrameWindow::setDisplayMode(DisplayMode mode)
{
    if (m_mode == mode) {
        return;
    }
    m_mode = mode;
    cancelActiveDrag();
    clearHoverHint();

    if (m_mode == DisplayMode::Hidden) {
        if (m_captureFlashTimer) {
            m_captureFlashTimer->stop();
        }
        m_captureFlash = false;
        if (m_state->mode() != CaptureMode::Rectangle) {
            m_fullscreenExpanded = false;
            m_hasFloatingBarPos = false;
        }
        hide();
        return;
    }

    const bool passive = (m_mode != DisplayMode::Interactive);
    if (passive && m_fullscreenExpanded) {
        m_fullscreenExpanded = false;
        m_hasFloatingBarPos = false;
    }
    m_toolbar->setVisible(!passive);
    setWindowOpacity(passive ? 1.0 : (static_cast<qreal>(m_opacityPct) / 100.0));
    updateGeometryAndMask();
    if (!isVisible()) {
        show();
    }
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowClickThrough(this, passive);
    platform::setWindowExcludeFromCapture(this, m_excluded);
    update();
}

void RegionFrameWindow::setInnerRect(const QRect &physicalInnerRect)
{
    if (physicalInnerRect.width() < kMinRegionDim || physicalInnerRect.height() < kMinRegionDim) {
        return;
    }
    if (m_innerRect == physicalInnerRect) {
        return;
    }
    m_innerRect = physicalInnerRect;
    if (m_fullscreenExpanded) {
        const QRect dispRect = platform::DisplayInfo::displayContaining(m_innerRect.center()).physicalRect;
        if (m_innerRect != dispRect) {
            m_fullscreenExpanded = false;
            m_hasFloatingBarPos = false;
            refreshFromState();
        }
    }
    if (m_mode != DisplayMode::Hidden) {
        updateGeometryAndMask();
        update();
        if (m_mode != DisplayMode::Interactive) {
            refreshReadoutText();
        }
    } else {
        refreshReadoutText();
    }
}

void RegionFrameWindow::setFullscreenExpanded(bool expanded)
{
    if (m_mode != DisplayMode::Interactive || m_state->isSessionActive() || m_fullscreenExpanded == expanded) {
        return;
    }
    if (expanded) {
        m_savedRectBeforeFullscreen = m_innerRect;
        const QRect curBarGlobal = (m_toolbar && m_toolbar->isVisible())
                                       ? m_toolbar->geometry().translated(pos())
                                       : QRect();
        const auto disp = platform::DisplayInfo::displayContaining(m_innerRect.center());
        m_fullscreenExpanded = true;
        if (curBarGlobal.isValid()) {
            m_floatingBarPosLog = curBarGlobal.topLeft();
            m_hasFloatingBarPos = true;
        } else {
            m_hasFloatingBarPos = false;
        }
        m_innerRect = disp.physicalRect;
    } else {
        m_fullscreenExpanded = false;
        m_hasFloatingBarPos = false;
        QRect restore = m_savedRectBeforeFullscreen;
        if (!restore.isValid() || restore.width() < kMinRegionDim || restore.height() < kMinRegionDim) {
            restore = m_state->settings().ui.lastRegionRect;
        }
        const QRect dispRect = platform::DisplayInfo::displayContaining(m_innerRect.center()).physicalRect;
        if (!restore.isValid() || restore == dispRect) {
            restore = QRect(dispRect.x() + qMax(0, (dispRect.width() - 1280) / 2),
                            dispRect.y() + qMax(0, (dispRect.height() - 720) / 2),
                            qMin(1280, dispRect.width()),
                            qMin(720, dispRect.height()));
        }
        m_innerRect = restore;
    }
    clearHoverHint();
    refreshFromState();
    updateGeometryAndMask();
    update();
    emit regionChanged(m_innerRect, true, false);
}

void RegionFrameWindow::setToolbarFolded(bool folded, bool persist)
{
    if (m_toolbarFolded == folded) {
        return;
    }
    m_toolbarFolded = folded;
    if (persist) {
        m_state->updateSettings([folded](Settings &s) { s.ui.regionToolbarFolded = folded; });
    }
    refreshFromState();
    if (m_mode == DisplayMode::Interactive) {
        updateGeometryAndMask();
        update();
    }
}

void RegionFrameWindow::setBlurActive(bool active)
{
    if (m_blurActive == active) {
        return;
    }
    m_blurActive = active;
    m_blurBtn->setProperty("active", m_blurActive);
    m_blurBtn->style()->unpolish(m_blurBtn);
    m_blurBtn->style()->polish(m_blurBtn);
    m_blurBtn->setIcon(makeTintedIcon(m_blurActive ? QStringLiteral("droplet-filled") : QStringLiteral("droplet"),
                                      {15, 15}, m_blurActive ? Qt::white : QColor(0xcb, 0xd5, 0xe1)));
    m_blurBtn->setAccessibleName(m_blurActive ? tr("Remove blur effect") : tr("Add blur effect"));
    if (m_hoveredControl == m_blurBtn) {
        refreshReadoutText();
    }
}

void RegionFrameWindow::applyExclusion(bool exclude)
{
    m_excluded = exclude;
    if (isVisible()) {
        platform::setWindowExcludeFromCapture(this, m_excluded);
    }
    if (m_resizeLens) {
        m_resizeLens->applyExclusion(m_excluded);
    }
}

void RegionFrameWindow::setAudioLevels(float speakerLevel, float micLevel)
{
    if (m_mode != DisplayMode::Interactive || !m_toolbar || !m_toolbar->isVisible()) {
        return;
    }
    if (m_speakerBtn) {
        m_speakerBtn->setLevel(speakerLevel);
    }
    if (m_micBtn) {
        m_micBtn->setLevel(micLevel);
    }
}

void RegionFrameWindow::flashCaptureBorder(int durationMs)
{
    if (m_mode == DisplayMode::Hidden || !isVisible() || m_borderRectLocal.isEmpty()) {
        return;
    }
    m_captureFlash = true;
    m_captureFlashTimer->start(qMax(60, durationMs));
    update();
}

void RegionFrameWindow::refreshFromState()
{
    const auto &a = m_state->settings().audio;
    const bool spkOn = a.recordSound && a.speakerEnabled;
    m_speakerBtn->setGlyph(spkOn ? QStringLiteral("speaker") : QStringLiteral("speaker-muted"),
                           spkOn ? QColor(0xe2, 0xe8, 0xf0) : QColor(0x64, 0x74, 0x8b), spkOn);

    const bool micOn = a.recordSound && a.micEnabled;
    m_micBtn->setGlyph(micOn ? QStringLiteral("mic") : QStringLiteral("mic-muted"),
                       micOn ? QColor(0xe2, 0xe8, 0xf0) : QColor(0x64, 0x74, 0x8b), micOn);

    const RecorderPhase phase = m_state->phase();
    const bool active = (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Stopping);
    if (m_draggingResize && m_state->isSessionActive()) {
        cancelActiveDrag();
        setInnerRect(m_state->target().regionRect);
    }
    const bool paused = (phase == RecorderPhase::Paused);

    const bool pauseVisChanged = (m_pauseBtn->isVisibleTo(m_toolbar) != active);
    m_pauseBtn->setVisible(active);
    m_pauseBtn->setEnabled(phase == RecorderPhase::Recording || phase == RecorderPhase::Paused);
    m_pauseBtn->setIcon(makeTintedIcon(QStringLiteral("pause"), {14, 14},
                                       paused ? QColor(0x2d, 0x92, 0xfe) : Qt::white));

    if (active) {
        m_recBtn->setText(tr("STOP"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {11, 11}, QColor(0xff, 0x3b, 0x30)));
        m_recBtn->setEnabled(phase != RecorderPhase::Stopping);
    } else if (phase == RecorderPhase::Countdown) {
        m_recBtn->setText(tr("CANCEL"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {11, 11}, QColor(0xff, 0x3b, 0x30)));
        m_recBtn->setEnabled(true);
    } else {
        m_recBtn->setText(QStringLiteral("REC"));
        m_recBtn->setIcon(makeTintedIcon(QStringLiteral("rec-solid"), {14, 14}, QColor(0xd5, 0x2a, 0x2a)));
        m_recBtn->setEnabled(phase != RecorderPhase::Starting && m_state->targetReady());
    }

    const bool lockResize = m_state->isSessionActive();
    if (m_sizeBtn) {
        const QString fsTip = m_fullscreenExpanded ? tr("Exit fullscreen")
                                                   : tr("Fullscreen");
        m_sizeBtn->setIcon(makeTintedIcon(m_fullscreenExpanded ? QStringLiteral("fullscreen-exit")
                                                               : QStringLiteral("rect-outline"),
                                          {15, 15}, QColor(0xcb, 0xd5, 0xe1)));
        m_sizeBtn->setAccessibleName(fsTip);
        m_sizeBtn->setEnabled(!lockResize);
    }
    m_pickAreaBtn->setEnabled(!lockResize);
    m_adjustBtn->setEnabled(!lockResize);
    m_closeBtn->setEnabled(!lockResize);

    if (m_foldBtn) {
        m_foldBtn->setVisible(!m_fullscreenExpanded);
        const QString dockTip = m_toolbarFolded ? tr("Move toolbar to top")
                                                : tr("Move toolbar to bottom");
        m_foldBtn->setIcon(makeTintedIcon(m_toolbarFolded ? QStringLiteral("chevrons-up")
                                                          : QStringLiteral("chevrons-down"),
                                          {15, 15}, QColor(0xcb, 0xd5, 0xe1)));
        m_foldBtn->setAccessibleName(dockTip);
    }
    if (m_toolbar) {
        const QString dockVal = m_fullscreenExpanded ? QStringLiteral("floating")
                                                     : (m_toolbarFolded ? QStringLiteral("bottom") : QStringLiteral("top"));
        if (m_toolbar->property("dock").toString() != dockVal) {
            m_toolbar->setProperty("dock", dockVal);
            m_toolbar->style()->unpolish(m_toolbar);
            m_toolbar->style()->polish(m_toolbar);
        }
    }

    refreshReadoutText();
    if (pauseVisChanged && m_fullscreenExpanded && m_mode == DisplayMode::Interactive) {
        updateGeometryAndMask();
    }
    if (isVisible()) {
        update();
    }
}

void RegionFrameWindow::refreshReadoutText()
{
    QString text;
    if (m_hoveredHintFn) {
        text = m_hoveredHintFn();
    } else {
        const RecorderPhase phase = m_state->phase();
        if (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused) {
            text = platform::formatDurationHms(m_state->telemetry().elapsedMs);
        } else if (m_fullscreenExpanded) {
            text = tr("Fullscreen");
        } else {
            text = QStringLiteral("%1x%2").arg(m_innerRect.width()).arg(m_innerRect.height());
        }
    }
    const int availW = (m_readoutLabel->width() > 24) ? (m_readoutLabel->width() - 12) : 120;
    const QString elided = m_readoutLabel->fontMetrics().elidedText(text, Qt::ElideRight, qMax(40, availW));
    if (elided != m_lastReadoutText) {
        m_lastReadoutText = elided;
        m_readoutLabel->setText(elided);
    }
}

void RegionFrameWindow::applyWindowGeometryForDisplay(const QRect &logicalGeom,
                                                      const platform::DisplayDescriptor &disp,
                                                      bool singleDisplay,
                                                      bool dragging)
{
    if (dragging) {
        if (geometry() != logicalGeom) {
            setGeometry(logicalGeom);
        }
        return;
    }

    QScreen *targetScreen = platform::DisplayInfo::screenForDisplay(disp);
    bool screenOrDpiTransition = false;

    m_repositioning = true;

#ifdef _WIN32
    HWND hwnd = reinterpret_cast<HWND>(winId());
    const UINT zFlags = isVisible() ? SWP_NOACTIVATE : (SWP_NOZORDER | SWP_NOACTIVATE);
    HWND insertAfter = isVisible() ? HWND_TOPMOST : nullptr;
    const QRect dispLog = disp.logicalRect.isValid()
                              ? disp.logicalRect
                              : platform::DisplayInfo::physicalToLogical(disp.physicalRect);
    const qreal dpr = (disp.scaleFactor > 0.0) ? disp.scaleFactor : 1.0;

    if (hwnd && disp.physicalRect.isValid()) {
        RECT wr{};
        if (GetWindowRect(hwnd, &wr)) {
            const QPoint hwCenter((wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2);
            if (!disp.physicalRect.contains(hwCenter)) {
                const int probeW = qMin(64, qMax(1, disp.physicalRect.width()));
                const int probeH = qMin(64, qMax(1, disp.physicalRect.height()));
                SetWindowPos(hwnd, insertAfter, disp.physicalRect.x(), disp.physicalRect.y(),
                             probeW, probeH, zFlags);
                screenOrDpiTransition = true;
            }
        }
    }
#endif

    if (targetScreen) {
        if (!windowHandle()) {
            winId();
        }
        if (QWindow *wh = windowHandle(); wh && wh->screen() != targetScreen) {
            wh->setScreen(targetScreen);
            screenOrDpiTransition = true;
        }
    }
    if (geometry() != logicalGeom) {
        setGeometry(logicalGeom);
    }
    if (QWindow *wh = windowHandle(); wh && wh->geometry() != logicalGeom) {
        wh->setGeometry(logicalGeom);
    }

#ifdef _WIN32
    if (hwnd && singleDisplay && disp.physicalRect.isValid()) {
        const int physX = disp.physicalRect.x() + qRound((logicalGeom.x() - dispLog.x()) * dpr);
        const int physY = disp.physicalRect.y() + qRound((logicalGeom.y() - dispLog.y()) * dpr);
        const int physW = qMax(1, qRound(logicalGeom.width() * dpr));
        const int physH = qMax(1, qRound(logicalGeom.height() * dpr));
        RECT actual{};
        if (GetWindowRect(hwnd, &actual)) {
            const int actW = actual.right - actual.left;
            const int actH = actual.bottom - actual.top;
            if (qAbs(actual.left - physX) > 2 || qAbs(actual.top - physY) > 2
                || qAbs(actW - physW) > 2 || qAbs(actH - physH) > 2) {
                SetWindowPos(hwnd, insertAfter, physX, physY, physW, physH, zFlags);
                screenOrDpiTransition = true;
            }
        }
    }
#endif

    m_repositioning = false;

    if (screenOrDpiTransition) {
        m_hasMask = false;
        if (m_dpiSettleTimer && isVisible() && !m_dpiSettleTimer->isActive()) {
            m_dpiSettleTimer->start();
        }
    }
}

void RegionFrameWindow::updateGeometryAndMask()
{
    const bool showBar = (m_mode == DisplayMode::Interactive);
    const bool dragging = m_draggingMove || m_draggingResize;
    const platform::DisplayDescriptor targetDisp = dragging
                                                       ? platform::DisplayDescriptor{}
                                                       : platform::DisplayInfo::displayContaining(m_innerRect.center());
    if (showBar && m_fullscreenExpanded) {
        if (dragging) {
            ensureDragDisplay(m_innerRect.center());
        }
        const QRect dispLog = (dragging && m_dragDispValid)
                                  ? m_dragDispLog
                                  : (targetDisp.logicalRect.isValid()
                                         ? targetDisp.logicalRect
                                         : platform::DisplayInfo::physicalToLogical(targetDisp.physicalRect));
        const int barW = (m_pauseBtn && m_pauseBtn->isVisibleTo(m_toolbar))
                             ? (kFloatingFullscreenToolbarWidth + 26)
                             : kFloatingFullscreenToolbarWidth;
        const int maxX = qMax(dispLog.x(), dispLog.x() + dispLog.width() - barW);
        const int maxY = qMax(dispLog.y(), dispLog.y() + dispLog.height() - kToolbarHeight);
        if (!m_hasFloatingBarPos) {
            m_floatingBarPosLog = QPoint(dispLog.x() + (dispLog.width() - barW) / 2, dispLog.y() + 8);
            m_hasFloatingBarPos = true;
        }
        const int barX = qBound(dispLog.x(), m_floatingBarPosLog.x(), maxX);
        const int barY = qBound(dispLog.y(), m_floatingBarPosLog.y(), maxY);
        m_floatingBarPosLog = QPoint(barX, barY);

        m_borderRectLocal = QRect();
        m_toolbarRectLocal = QRect(0, 0, barW, kToolbarHeight);
        const QRect barGeom(barX, barY, barW, kToolbarHeight);
        applyWindowGeometryForDisplay(barGeom, targetDisp, true, dragging);
        if (m_toolbar->geometry() != m_toolbarRectLocal) {
            const bool widthChanged = (m_toolbar->width() != m_toolbarRectLocal.width());
            m_toolbar->setGeometry(m_toolbarRectLocal);
            if (widthChanged && m_toolbar->layout()) {
                m_toolbar->layout()->activate();
            }
        }
        if (m_hasMask) {
            clearMask();
            m_hasMask = false;
        }
        if (!dragging) {
            m_toolbar->raise();
        }
        refreshReadoutText();
        return;
    }
    if (dragging) {
        ensureDragDisplay(m_innerRect.center());
    }
    const QRect logicalInner = dragging ? physToLogFast(m_innerRect)
                                        : platform::DisplayInfo::physicalToLogical(m_innerRect);
    const int b = kBorderWidth;

    const QRect borderGlobal(logicalInner.x() - b, logicalInner.y() - b,
                             logicalInner.width() + 2 * b, logicalInner.height() + 2 * b);
    QRect toolbarGlobal;

    if (showBar) {
        const QRect dispLog = (dragging && m_dragDispValid)
                                  ? m_dragDispLog
                                  : (targetDisp.logicalRect.isValid()
                                         ? targetDisp.logicalRect
                                         : platform::DisplayInfo::physicalToLogical(targetDisp.physicalRect));
        const int barW = qMax(borderGlobal.width(), kMinToolbarWidth);
        int barX = borderGlobal.x();
        if (barX + barW > dispLog.x() + dispLog.width()) {
            barX = qMax(dispLog.x(), dispLog.x() + dispLog.width() - barW);
        }
        int barY = 0;
        if (m_toolbarFolded) {
            barY = borderGlobal.y() + borderGlobal.height();
            if (barY + kToolbarHeight > dispLog.y() + dispLog.height()) {
                // Dock inside the bottom of the frame when the rectangle sits flush with the bottom edge.
                barY = borderGlobal.y() + borderGlobal.height() - b - kToolbarHeight;
            }
        } else {
            barY = borderGlobal.y() - kToolbarHeight;
            if (barY < dispLog.y()) {
                // Dock inside the top of the frame when the rectangle sits flush with the top edge.
                barY = borderGlobal.y() + b;
            }
        }
        toolbarGlobal = QRect(barX, barY, barW, kToolbarHeight);
    }

    const QRect outerGlobal = showBar ? borderGlobal.united(toolbarGlobal) : borderGlobal;
    m_borderRectLocal = borderGlobal.translated(-outerGlobal.topLeft());
    m_toolbarRectLocal = showBar ? toolbarGlobal.translated(-outerGlobal.topLeft()) : QRect();

    const bool singleDisplay = !dragging && targetDisp.physicalRect.isValid()
                               && targetDisp.physicalRect.contains(m_innerRect);
    applyWindowGeometryForDisplay(outerGlobal, targetDisp, singleDisplay, dragging);
    if (showBar) {
        if (m_toolbar->geometry() != m_toolbarRectLocal) {
            const bool widthChanged = (m_toolbar->width() != m_toolbarRectLocal.width());
            m_toolbar->setGeometry(m_toolbarRectLocal);
            if (widthChanged && m_toolbar->layout()) {
                m_toolbar->layout()->activate();
            }
        }
        if (!dragging) {
            m_toolbar->raise();
        }
        refreshReadoutText();
    }

    // Punch out the interior rectangle so mouse events pass strictly through to
    // underlying desktop applications without sacrificing border/toolbar hit-testing.
    if (!m_hasMask || m_lastMaskShowBar != showBar
        || m_lastMaskBorderLocal != m_borderRectLocal
        || m_lastMaskToolbarLocal != m_toolbarRectLocal) {
        const QRect innerLocal = m_borderRectLocal.adjusted(b, b, -b, -b);
        QRegion mask(m_borderRectLocal);
        if (innerLocal.isValid()) {
            mask -= QRegion(innerLocal);
        }
        if (showBar && m_toolbarRectLocal.isValid()) {
            mask += QRegion(m_toolbarRectLocal);
        }
        setMask(mask);
        m_hasMask = true;
        m_lastMaskShowBar = showBar;
        m_lastMaskBorderLocal = m_borderRectLocal;
        m_lastMaskToolbarLocal = m_toolbarRectLocal;
    }
}

void RegionFrameWindow::paintEvent(QPaintEvent * /*event*/)
{
    if (m_borderRectLocal.isEmpty()) {
        return;
    }
    QPainter p(this);
    const RecorderPhase phase = m_state->phase();
    QColor borderColor(0x25, 0x63, 0xeb); // crisp blue idle border
    if (m_captureFlash) {
        borderColor = QColor(0xff, 0xff, 0x00); // bright yellow flash on image capture
    } else if (phase == RecorderPhase::Recording) {
        borderColor = QColor(0xe5, 0x22, 0x22);
    } else if (phase == RecorderPhase::Paused) {
        borderColor = QColor(0xc0, 0xc0, 0xc0); // light gray paused border
    }

    const int b = kBorderWidth;
    const QRect br = m_borderRectLocal;
    p.fillRect(br.x(), br.y(), br.width(), b, borderColor);                         // top
    p.fillRect(br.x(), br.y() + br.height() - b, br.width(), b, borderColor);       // bottom
    p.fillRect(br.x(), br.y() + b, b, br.height() - 2 * b, borderColor);            // left
    p.fillRect(br.x() + br.width() - b, br.y() + b, b, br.height() - 2 * b, borderColor); // right
}

int RegionFrameWindow::hitTestBorder(const QPoint &localPos) const
{
    if (m_mode != DisplayMode::Interactive || m_state->isSessionActive() || m_borderRectLocal.isEmpty()) {
        return EdgeNone;
    }
    if (!m_toolbarRectLocal.isEmpty() && m_toolbarRectLocal.contains(localPos)) {
        return EdgeNone;
    }
    const QRect br = m_borderRectLocal;
    if (!br.contains(localPos)) {
        return EdgeNone;
    }
    const QRect inner = br.adjusted(kBorderWidth, kBorderWidth, -kBorderWidth, -kBorderWidth);
    if (inner.contains(localPos)) {
        return EdgeNone;
    }

    int edges = EdgeNone;
    const int dxL = localPos.x() - br.left();
    const int dxR = br.right() - localPos.x();
    const int dyT = localPos.y() - br.top();
    const int dyB = br.bottom() - localPos.y();
    if (dxL < kCornerGrabPx) {
        edges |= EdgeLeft;
    } else if (dxR < kCornerGrabPx) {
        edges |= EdgeRight;
    }
    if (dyT < kCornerGrabPx) {
        edges |= EdgeTop;
    } else if (dyB < kCornerGrabPx) {
        edges |= EdgeBottom;
    }
    return edges;
}

void RegionFrameWindow::updateCursorForEdges(int edges)
{
    switch (edges) {
    case EdgeLeft:
    case EdgeRight:
        setCursor(Qt::SizeHorCursor);
        break;
    case EdgeTop:
    case EdgeBottom:
        setCursor(Qt::SizeVerCursor);
        break;
    case EdgeLeft | EdgeTop:
    case EdgeRight | EdgeBottom:
        setCursor(Qt::SizeFDiagCursor);
        break;
    case EdgeRight | EdgeTop:
    case EdgeLeft | EdgeBottom:
        setCursor(Qt::SizeBDiagCursor);
        break;
    default:
        unsetCursor();
        break;
    }
}

void RegionFrameWindow::mousePressEvent(QMouseEvent *event)
{
    if (m_mode != DisplayMode::Interactive || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    activateWindow();
    setFocus(Qt::MouseFocusReason);
    const QPoint lp = event->position().toPoint();
    const QPoint gpPhys = platform::DisplayInfo::logicalToPhysical(event->globalPosition().toPoint());

    const int edges = hitTestBorder(lp);
    if (edges != EdgeNone) {
        m_draggingResize = true;
        m_resizeEdges = edges;
        m_dragStartPhys = gpPhys;
        m_dragAnchorInner = m_innerRect;
        m_hasPendingDrag = false;
        m_lastDragApply.start();
        ensureDragDisplay(gpPhys);
        if (!m_resizeLens) {
            m_resizeLens = std::make_unique<ResizeLensOverlay>();
            m_resizeLens->applyExclusion(m_excluded);
        }
        m_resizeLens->beginDrag(m_dragDispPhys);
        grabMouse();
        updateResizeLens(gpPhys);
        event->accept();
        return;
    }

    // Dragging the empty stretch of the toolbar moves the whole region frame
    // (or only the floating toolbar when expanded to borderless fullscreen).
    if (!m_toolbarRectLocal.isEmpty() && m_toolbarRectLocal.contains(lp)) {
        m_draggingMove = true;
        m_dragStartPhys = gpPhys;
        m_dragAnchorInner = m_innerRect;
        m_dragAnchorBarLog = m_floatingBarPosLog;
        m_hasPendingDrag = false;
        m_lastDragApply.start();
        ensureDragDisplay(gpPhys);
        setCursor(Qt::SizeAllCursor);
        grabMouse();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void RegionFrameWindow::mouseMoveEvent(QMouseEvent *event)
{
    if (m_mode != DisplayMode::Interactive) {
        return;
    }

    if (m_draggingMove || m_draggingResize) {
        const QPoint gpPhys = logToPhysFast(event->globalPosition().toPoint());
        const Qt::KeyboardModifiers mods = event->modifiers();
        const qint64 elapsed = m_lastDragApply.isValid() ? m_lastDragApply.elapsed() : kDragCoalesceMs;
        if (elapsed >= kDragCoalesceMs) {
            m_hasPendingDrag = false;
            if (m_dragCoalesceTimer && m_dragCoalesceTimer->isActive()) {
                m_dragCoalesceTimer->stop();
            }
            applyDragStep(gpPhys, mods);
        } else {
            m_pendingDragPhys = gpPhys;
            m_pendingDragMods = mods;
            m_hasPendingDrag = true;
            if (m_dragCoalesceTimer && !m_dragCoalesceTimer->isActive()) {
                m_dragCoalesceTimer->start(static_cast<int>(kDragCoalesceMs - elapsed));
            }
        }
        event->accept();
        return;
    }

    updateCursorForEdges(hitTestBorder(event->position().toPoint()));
}

void RegionFrameWindow::applyDragStep(const QPoint &gpPhys, Qt::KeyboardModifiers mods)
{
    m_lastDragApply.restart();
    if (m_draggingMove) {
        const QPoint delta = gpPhys - m_dragStartPhys;
        if (m_fullscreenExpanded) {
            const qreal dpr = (m_dragDispValid && m_dragDpr > 0.0) ? m_dragDpr : qMax<qreal>(1.0, devicePixelRatioF());
            const QPoint nextPos(m_dragAnchorBarLog.x() + qRound(delta.x() / dpr),
                                 m_dragAnchorBarLog.y() + qRound(delta.y() / dpr));
            if (nextPos != m_floatingBarPosLog) {
                m_floatingBarPosLog = nextPos;
                updateGeometryAndMask();
            }
            return;
        }
        QRect next = m_dragAnchorInner.translated(delta);
        if (next != m_innerRect) {
            setInnerRect(next);
            emit regionChanged(m_innerRect, false);
        }
        return;
    }

    if (m_draggingResize) {
        const QPoint delta = gpPhys - m_dragStartPhys;
        int l = m_dragAnchorInner.x();
        int t = m_dragAnchorInner.y();
        int r = m_dragAnchorInner.x() + m_dragAnchorInner.width();
        int b = m_dragAnchorInner.y() + m_dragAnchorInner.height();

        if (m_resizeEdges & EdgeLeft) {
            l += delta.x();
        }
        if (m_resizeEdges & EdgeRight) {
            r += delta.x();
        }
        if (m_resizeEdges & EdgeTop) {
            t += delta.y();
        }
        if (m_resizeEdges & EdgeBottom) {
            b += delta.y();
        }

        // Support reversed drags when one edge crosses past the opposite edge.
        if (l > r) {
            std::swap(l, r);
        }
        if (t > b) {
            std::swap(t, b);
        }

        int w = qMax(kMinRegionDim, r - l);
        int h = qMax(kMinRegionDim, b - t);
        if ((m_resizeEdges & EdgeLeft) && !(m_resizeEdges & EdgeRight) && (r - l) < kMinRegionDim) {
            l = r - kMinRegionDim;
        }
        if ((m_resizeEdges & EdgeTop) && !(m_resizeEdges & EdgeBottom) && (b - t) < kMinRegionDim) {
            t = b - kMinRegionDim;
        }

        const bool isCorner = ((m_resizeEdges & (EdgeLeft | EdgeRight)) != 0)
                              && ((m_resizeEdges & (EdgeTop | EdgeBottom)) != 0);
        if (isCorner && (mods & Qt::ShiftModifier)
            && m_dragAnchorInner.width() > 0 && m_dragAnchorInner.height() > 0) {
            const double aspect = static_cast<double>(m_dragAnchorInner.width()) / m_dragAnchorInner.height();
            h = qMax(kMinRegionDim, qRound(static_cast<double>(w) / aspect));
        }

        const QRect next(l, t, w, h);
        if (next != m_innerRect) {
            setInnerRect(next);
            emit regionChanged(m_innerRect, false);
        }
        updateResizeLens(gpPhys);
    }
}

void RegionFrameWindow::cancelActiveDrag()
{
    if (m_dragCoalesceTimer && m_dragCoalesceTimer->isActive()) {
        m_dragCoalesceTimer->stop();
    }
    m_hasPendingDrag = false;
    if (m_draggingMove || m_draggingResize) {
        releaseMouse();
        m_draggingMove = false;
        m_draggingResize = false;
        m_resizeEdges = EdgeNone;
        unsetCursor();
    }
    hideResizeLens();
    clearDragDisplay();
}

void RegionFrameWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if ((m_draggingMove || m_draggingResize) && event->button() == Qt::LeftButton) {
        if (m_dragCoalesceTimer && m_dragCoalesceTimer->isActive()) {
            m_dragCoalesceTimer->stop();
        }
        m_hasPendingDrag = false;
        applyDragStep(logToPhysFast(event->globalPosition().toPoint()), event->modifiers());
        const bool movedFloatingBarOnly = (m_draggingMove && m_fullscreenExpanded);
        releaseMouse();
        m_draggingMove = false;
        m_draggingResize = false;
        m_resizeEdges = EdgeNone;
        hideResizeLens();
        clearDragDisplay();
        unsetCursor();
        if (!movedFloatingBarOnly && m_innerRect != m_dragAnchorInner) {
            emit regionChanged(m_innerRect, true);
        }
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void RegionFrameWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (m_mode == DisplayMode::Interactive && event->button() == Qt::LeftButton
        && !m_toolbarRectLocal.isEmpty() && m_toolbarRectLocal.contains(event->position().toPoint())) {
        setFullscreenExpanded(!m_fullscreenExpanded);
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void RegionFrameWindow::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_mode != DisplayMode::Interactive) {
        return;
    }
    if (event->modifiers() & Qt::ShiftModifier) {
        showSizeMenuAt(event->globalPos());
    } else {
        QMenu *menu = createDarkMenu();
        if (!m_fullscreenExpanded) {
            connect(menu->addAction(m_toolbarFolded ? tr("Move toolbar to top")
                                                    : tr("Move toolbar to bottom")),
                    &QAction::triggered, this, [this]() { setToolbarFolded(!m_toolbarFolded, true); });
            menu->addSeparator();
        }
        connect(menu->addAction(tr("Select a recording area") + QStringLiteral("\tCtrl+Shift+F")), &QAction::triggered,
                this, &RegionFrameWindow::selectAreaRequested);
        QMenu *sizeSub = menu->addMenu(tr("Size"));
        populateSizeMenu(sizeSub, QStringLiteral("Ctrl+F"));
        menu->addSeparator();
        connect(menu->addAction(tr("Hide frame") + QStringLiteral("\tCtrl+Alt+H")), &QAction::triggered,
                this, &RegionFrameWindow::hideFrameRequested);
        menu->exec(event->globalPos());
        menu->deleteLater();
    }
}

void RegionFrameWindow::keyPressEvent(QKeyEvent *event)
{
    if (m_mode != DisplayMode::Interactive) {
        QWidget::keyPressEvent(event);
        return;
    }
    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool shift = mods.testFlag(Qt::ShiftModifier);
    const bool ctrl = mods.testFlag(Qt::ControlModifier);
    const int step = shift ? 10 : 1;
    const bool locked = m_state->isSessionActive();

    QRect next = m_innerRect;
    bool handled = false;

    switch (event->key()) {
    case Qt::Key_Left:
        if (m_fullscreenExpanded) {
            return;
        }
        if (ctrl && !locked) {
            next.setWidth(qMax(kMinRegionDim, next.width() - step));
        } else {
            next.translate(-step, 0);
        }
        handled = true;
        break;
    case Qt::Key_Right:
        if (m_fullscreenExpanded) {
            return;
        }
        if (ctrl && !locked) {
            next.setWidth(next.width() + step);
        } else {
            next.translate(step, 0);
        }
        handled = true;
        break;
    case Qt::Key_Up:
        if (m_fullscreenExpanded) {
            return;
        }
        if (ctrl && !locked) {
            next.setHeight(qMax(kMinRegionDim, next.height() - step));
        } else {
            next.translate(0, -step);
        }
        handled = true;
        break;
    case Qt::Key_Down:
        if (m_fullscreenExpanded) {
            return;
        }
        if (ctrl && !locked) {
            next.setHeight(next.height() + step);
        } else {
            next.translate(0, step);
        }
        handled = true;
        break;
    case Qt::Key_1:
        if (ctrl && !locked) { applyPresetSize({1024, 768}); return; }
        break;
    case Qt::Key_2:
        if (ctrl && !locked) { applyPresetSize({1280, 720}); return; }
        break;
    case Qt::Key_3:
        if (ctrl && !locked) { applyPresetSize({1920, 1080}); return; }
        break;
    case Qt::Key_4:
        if (ctrl && !locked) { applyPresetSize({608, 1080}); return; }
        break;
    case Qt::Key_5:
        if (ctrl && !locked) { applyPresetSize({720, 1280}); return; }
        break;
    case Qt::Key_F:
        if (ctrl && !locked) { emit selectAreaRequested(); return; }
        break;
    case Qt::Key_U:
        if (ctrl && !locked) { emit customSizeRequested(); return; }
        break;
    case Qt::Key_C:
        if (ctrl) { emit copyClipboardRequested(); return; }
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (ctrl && !locked) { emit fullscreenRequested(); return; }
        break;
    default:
        break;
    }

    if (handled && next != m_innerRect) {
        setInnerRect(next);
        emit regionChanged(m_innerRect, true);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool RegionFrameWindow::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event
        && (event->type() == QEvent::DevicePixelRatioChange
            || event->type() == QEvent::ScreenChangeInternal)) {
        if (isVisible() && m_mode != DisplayMode::Hidden
            && !m_draggingMove && !m_draggingResize && !m_repositioning) {
            m_hasMask = false;
            if (m_dpiSettleTimer && !m_dpiSettleTimer->isActive()) {
                m_dpiSettleTimer->start();
            }
        }
    }
    return handled;
}

void RegionFrameWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowClickThrough(this, m_mode != DisplayMode::Interactive);
    platform::setWindowExcludeFromCapture(this, m_excluded);
}

void RegionFrameWindow::hideEvent(QHideEvent *event)
{
    if (m_captureFlashTimer) {
        m_captureFlashTimer->stop();
    }
    if (m_dpiSettleTimer) {
        m_dpiSettleTimer->stop();
    }
    m_captureFlash = false;
    cancelActiveDrag();
    QWidget::hideEvent(event);
}

void RegionFrameWindow::ensureDragDisplay(const QPoint &physPt)
{
    if (m_dragDispValid && m_dragDispPhys.contains(physPt)) {
        return;
    }
    const auto disp = platform::DisplayInfo::displayContaining(physPt);
    m_dragDispPhys = disp.physicalRect;
    m_dragDpr = (disp.scaleFactor > 0.0) ? disp.scaleFactor : 1.0;
    m_dragDispLog = platform::DisplayInfo::physicalToLogical(m_dragDispPhys);
    m_dragDispValid = m_dragDispPhys.isValid();
}

void RegionFrameWindow::clearDragDisplay()
{
    m_dragDispValid = false;
}

QPoint RegionFrameWindow::physToLogFast(const QPoint &phys) const
{
    if (m_dragDispValid && m_dragDispPhys.contains(phys)) {
        return QPoint(m_dragDispLog.x() + qRound((phys.x() - m_dragDispPhys.x()) / m_dragDpr),
                      m_dragDispLog.y() + qRound((phys.y() - m_dragDispPhys.y()) / m_dragDpr));
    }
    return platform::DisplayInfo::physicalToLogical(phys);
}

QRect RegionFrameWindow::physToLogFast(const QRect &phys) const
{
    if (m_dragDispValid && m_dragDispPhys.contains(phys.center())) {
        const int lx = m_dragDispLog.x() + qRound((phys.x() - m_dragDispPhys.x()) / m_dragDpr);
        const int ly = m_dragDispLog.y() + qRound((phys.y() - m_dragDispPhys.y()) / m_dragDpr);
        return QRect(lx, ly, qMax(1, qRound(phys.width() / m_dragDpr)), qMax(1, qRound(phys.height() / m_dragDpr)));
    }
    return platform::DisplayInfo::physicalToLogical(phys);
}

QPoint RegionFrameWindow::logToPhysFast(const QPoint &log) const
{
    if (m_dragDispValid && m_dragDispLog.contains(log)) {
        return QPoint(m_dragDispPhys.x() + qRound((log.x() - m_dragDispLog.x()) * m_dragDpr),
                      m_dragDispPhys.y() + qRound((log.y() - m_dragDispLog.y()) * m_dragDpr));
    }
    return platform::DisplayInfo::logicalToPhysical(log);
}

void RegionFrameWindow::updateResizeLens(const QPoint &cursorPhys)
{
    if (!m_draggingResize || m_mode != DisplayMode::Interactive || m_fullscreenExpanded) {
        hideResizeLens();
        return;
    }
    if (!m_resizeLens) {
        m_resizeLens = std::make_unique<ResizeLensOverlay>();
        m_resizeLens->applyExclusion(m_excluded);
    }

    const int leftX = m_innerRect.x();
    const int rightX = m_innerRect.x() + m_innerRect.width();
    const int topY = m_innerRect.y();
    const int bottomY = m_innerRect.y() + m_innerRect.height();

    int focusX = cursorPhys.x();
    int focusY = cursorPhys.y();
    if (m_resizeEdges & (EdgeLeft | EdgeRight)) {
        focusX = (qAbs(cursorPhys.x() - leftX) <= qAbs(cursorPhys.x() - rightX)) ? leftX : rightX;
    }
    if (m_resizeEdges & (EdgeTop | EdgeBottom)) {
        focusY = (qAbs(cursorPhys.y() - topY) <= qAbs(cursorPhys.y() - bottomY)) ? topY : bottomY;
    }

    ensureDragDisplay(QPoint(focusX, focusY));
    const QColor borderColor(0x25, 0x63, 0xeb);
    m_resizeLens->present(QPoint(focusX, focusY), cursorPhys, m_innerRect, borderColor, !m_borderRectLocal.isEmpty(),
                          m_dragDispPhys, m_dragDispLog, m_dragDpr);
}

void RegionFrameWindow::hideResizeLens()
{
    if (m_resizeLens) {
        m_resizeLens->endDrag();
    }
}

QMenu *RegionFrameWindow::createDarkMenu()
{
    auto *menu = new QMenu(this);
    menu->setStyleSheet(QStringLiteral(
        "QMenu { background-color: #1f2b3a; border: 1px solid #38495e; color: #e2e8f0; padding: 4px 0; font-size: 12px; }"
        "QMenu::item { padding: 6px 26px 6px 24px; }"
        "QMenu::item:selected { background-color: #2d5f9e; color: #ffffff; }"
        "QMenu::item:disabled { color: #64748b; }"
        "QMenu::separator { height: 1px; background: #334356; margin: 4px 0; }"));
    return menu;
}

void RegionFrameWindow::showHamburgerMenu()
{
    clearHoverHint();
    QMenu *menu = createDarkMenu();
    const Settings &s = m_state->settings();

    connect(menu->addAction(tr("Drawing mode") + QStringLiteral("\tCtrl+Alt+D")), &QAction::triggered,
            this, &RegionFrameWindow::drawingPendingRequested);
    QAction *selAct = menu->addAction(tr("Select a recording area") + QStringLiteral("\tCtrl+Shift+F"));
    selAct->setEnabled(!m_state->isSessionActive());
    connect(selAct, &QAction::triggered, this, &RegionFrameWindow::selectAreaRequested);
    connect(menu->addAction(tr("Copy to Clipboard") + QStringLiteral("\tCtrl+C, Ctrl+Alt+C")), &QAction::triggered,
            this, &RegionFrameWindow::copyClipboardRequested);

    menu->addSeparator();
    connect(menu->addAction(tr("Show / Hide") + QStringLiteral("\tCtrl+Alt+H")), &QAction::triggered,
            this, &RegionFrameWindow::hideFrameRequested);

    QAction *topAct = menu->addAction(tr("Always on top"));
    topAct->setCheckable(true);
    topAct->setChecked(s.general.alwaysOnTop);
    connect(topAct, &QAction::toggled, this, [this](bool on) {
        m_state->updateSettings([on](Settings &st) { st.general.alwaysOnTop = on; });
    });

    QAction *hideMainAct = menu->addAction(tr("Hide main window during recording"));
    hideMainAct->setCheckable(true);
    hideMainAct->setChecked(s.recording.hideMainWindowWhileRecording);
    connect(hideMainAct, &QAction::toggled, this, [this](bool on) {
        m_state->updateSettings([on](Settings &st) { st.recording.hideMainWindowWhileRecording = on; });
    });

    QMenu *cdMenu = menu->addMenu(tr("Countdown timer"));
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

    QMenu *sizeMenu = menu->addMenu(tr("Size"));
    sizeMenu->setEnabled(!m_state->isSessionActive());
    populateSizeMenu(sizeMenu, QStringLiteral("Ctrl+F"));

    QMenu *opMenu = menu->addMenu(tr("Opacity"));
    for (int pct = 20; pct <= 100; pct += 10) {
        QAction *a = opMenu->addAction(QStringLiteral("%1%").arg(pct));
        a->setCheckable(true);
        a->setChecked(m_opacityPct == pct);
        connect(a, &QAction::triggered, this, [this, pct]() {
            m_state->updateSettings([pct](Settings &st) { st.ui.regionOpacityPct = pct; });
        });
    }

    QMenu *adjMenu = menu->addMenu(tr("Adjust"));
    connect(adjMenu->addAction(tr("Center on screen")), &QAction::triggered,
            this, &RegionFrameWindow::centerOnCurrentDisplay);
    QAction *findWinAct = adjMenu->addAction(tr("Find window..."));
    findWinAct->setEnabled(!m_state->isSessionActive());
    connect(findWinAct, &QAction::triggered, this, &RegionFrameWindow::pickWindowRequested);
    QAction *resetAct = adjMenu->addAction(tr("Reset to 1280x720"));
    resetAct->setEnabled(!m_state->isSessionActive());
    connect(resetAct, &QAction::triggered, this, [this]() { applyPresetSize({1280, 720}, true); });

    menu->addSeparator();
    connect(menu->addAction(tr("Open output folder")), &QAction::triggered,
            this, &RegionFrameWindow::openOutputFolderRequested);
    connect(menu->addAction(tr("Output file list")), &QAction::triggered,
            this, &RegionFrameWindow::openFileListRequested);

    menu->addSeparator();
    connect(menu->addAction(tr("Exit Obscam")), &QAction::triggered,
            this, &RegionFrameWindow::exitAppRequested);

    menu->exec(m_menuBtn->mapToGlobal(QPoint(0, m_menuBtn->height())));
    menu->deleteLater();
}

void RegionFrameWindow::showSizeMenuAt(const QPoint &globalPos)
{
    clearHoverHint();
    if (m_state->isSessionActive()) {
        return;
    }
    QMenu *menu = createDarkMenu();
    populateSizeMenu(menu, QStringLiteral("Ctrl+F"));
    menu->exec(globalPos);
    menu->deleteLater();
}

void RegionFrameWindow::populateSizeMenu(QMenu *menu, const QString &selectShortcut)
{
    connect(menu->addAction(tr("Select a recording area") + QStringLiteral("\t") + selectShortcut),
            &QAction::triggered, this, &RegionFrameWindow::selectAreaRequested);
    connect(menu->addAction(tr("Fullscreen") + QStringLiteral("\tCtrl+Enter")),
            &QAction::triggered, this, &RegionFrameWindow::fullscreenRequested);
    menu->addSeparator();

    QMenu *presetSub = menu->addMenu(tr("Size Preset"));
    const QList<QSize> allPresets = {
        {320, 240}, {480, 268}, {480, 360}, {640, 360}, {640, 480},
        {800, 600}, {848, 480}, {1024, 768}, {1280, 720}, {1600, 900},
        {1920, 1080}, {2560, 1440},
    };
    for (const QSize &sz : allPresets) {
        QAction *a = presetSub->addAction(QStringLiteral("%1x%2").arg(sz.width()).arg(sz.height()));
        connect(a, &QAction::triggered, this, [this, sz]() { applyPresetSize(sz); });
    }

    QMenu *recentSub = menu->addMenu(tr("Recently used size"));
    const QStringList &recents = m_state->settings().ui.recentRegionSizes;
    if (recents.isEmpty()) {
        recentSub->addAction(tr("(None)"))->setEnabled(false);
    } else {
        for (const QString &entry : recents) {
            QRect r;
            if (AppState::parseRecentRegion(entry, &r)) {
                connect(recentSub->addAction(entry), &QAction::triggered, this, [this, r]() {
                    setInnerRect(r);
                    emit regionChanged(m_innerRect, true);
                });
            }
        }
    }

    menu->addSeparator();
    connect(menu->addAction(QStringLiteral("1024x768 (4:3)\tCtrl+1")), &QAction::triggered, this,
            [this]() { applyPresetSize({1024, 768}); });
    connect(menu->addAction(QStringLiteral("1280x720 (16:9)\tCtrl+2")), &QAction::triggered, this,
            [this]() { applyPresetSize({1280, 720}); });
    connect(menu->addAction(QStringLiteral("1920x1080 (16:9)\tCtrl+3")), &QAction::triggered, this,
            [this]() { applyPresetSize({1920, 1080}); });
    connect(menu->addAction(QStringLiteral("608x1080 (9:16)\tCtrl+4")), &QAction::triggered, this,
            [this]() { applyPresetSize({608, 1080}); });
    connect(menu->addAction(QStringLiteral("720x1280 (9:16)\tCtrl+5")), &QAction::triggered, this,
            [this]() { applyPresetSize({720, 1280}); });
    connect(menu->addAction(tr("Custom size") + QStringLiteral("\tCtrl+U")), &QAction::triggered,
            this, &RegionFrameWindow::customSizeRequested);

    menu->addSeparator();
    connect(menu->addAction(tr("Fit to 4:3")), &QAction::triggered, this,
            [this]() { fitAspectRatio(4, 3); });
    connect(menu->addAction(tr("Fit to 16:9")), &QAction::triggered, this,
            [this]() { fitAspectRatio(16, 9); });
}

void RegionFrameWindow::applyPresetSize(const QSize &size, bool centerOnDisplay)
{
    const auto disp = platform::DisplayInfo::displayContaining(m_innerRect.center());
    const QPoint origin = (m_fullscreenExpanded && m_savedRectBeforeFullscreen.isValid())
                              ? m_savedRectBeforeFullscreen.topLeft()
                              : m_innerRect.topLeft();
    QRect next(origin, size);
    if (centerOnDisplay) {
        next.moveCenter(disp.physicalRect.center());
    }
    setInnerRect(next);
    emit regionChanged(m_innerRect, true);
}

void RegionFrameWindow::fitAspectRatio(int numW, int numH)
{
    if (numW <= 0 || numH <= 0) {
        return;
    }
    const int newH = qMax(kMinRegionDim, qRound(static_cast<double>(m_innerRect.width()) * numH / numW));
    QRect next(m_innerRect.x(), m_innerRect.y(), m_innerRect.width(), newH);
    setInnerRect(next);
    emit regionChanged(m_innerRect, true);
}

void RegionFrameWindow::centerOnCurrentDisplay()
{
    const auto disp = platform::DisplayInfo::displayContaining(m_innerRect.center());
    QRect next = m_innerRect;
    next.moveCenter(disp.physicalRect.center());
    setInnerRect(next);
    emit regionChanged(m_innerRect, true);
}

} // namespace obscam::ui
