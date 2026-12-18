#include "services/OverlayController.h"

#include "core/AppState.h"
#include "core/TextMacros.h"
#include "obs/ObsEngine.h"
#include "platform/DisplayInfo.h"
#include "platform/InputHook.h"

#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QRect>
#include <QTimer>
#include <QtMath>

namespace obscam {
namespace {

constexpr qint64 kRippleDurationMs = 420;
constexpr qint64 kKeyHoldMs = 1500;
constexpr qint64 kKeyFadeMs = 400;
constexpr int kMaxKeyPills = 4;

void drawScaledCursor(QPainter &p, const QPointF &tip, double scale)
{
    static const QPolygonF kArrow = {
        {0.0, 0.0}, {0.0, 17.5}, {4.2, 13.5}, {7.3, 20.2},
        {9.8, 19.0}, {6.8, 12.4}, {12.5, 12.4},
    };
    p.save();
    p.translate(tip);
    p.scale(scale, scale);
    p.setPen(QPen(Qt::black, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::white);
    p.drawPolygon(kArrow);
    p.restore();
}

} // namespace

OverlayController::OverlayController(AppState *state, ObsEngine *obsEngine, QObject *parent)
    : QObject(parent)
    , m_state(state)
    , m_obs(obsEngine)
{
    m_clock.start();

    m_hook = new platform::InputHook(this);
    connect(m_hook, &platform::InputHook::mousePressed, this, &OverlayController::onMousePressed);
    connect(m_hook, &platform::InputHook::keyPressed, this, &OverlayController::onKeyPressed);
    connect(m_hook, &platform::InputHook::pttStateChanged, this, [this](bool pressed) {
        if (m_shuttingDown || !m_obs || !m_obs->isInitialized()) return;
        const auto &aud = m_state->settings().audio;
        const bool wantPtt = (m_state->mode() != CaptureMode::AudioOnly && aud.recordSound && aud.pushToTalkEnabled);
        m_obs->audioRouter().setPttState(wantPtt, aud.pushToMuteMode, pressed);
    });

    m_fxTimer = new QTimer(this);
    m_fxTimer->setInterval(33);
    connect(m_fxTimer, &QTimer::timeout, this, &OverlayController::onFxTick);

    m_macroTimer = new QTimer(this);
    m_macroTimer->setInterval(500);
    connect(m_macroTimer, &QTimer::timeout, this, [this]() {
        if (!m_shuttingDown) {
            syncText();
        }
    });

    connect(m_state, &AppState::modeChanged, this, &OverlayController::syncAll);
    connect(m_state, &AppState::targetChanged, this, &OverlayController::syncAll);
    connect(m_state, &AppState::settingsChanged, this, &OverlayController::syncAll);
    connect(m_state, &AppState::phaseChanged, this, [this]() {
        if (!m_shuttingDown) {
            m_lastTextKey.clear();
            syncLogo();
            syncText();
            syncWebcam();
        }
    });

    syncAll();
}

OverlayController::~OverlayController()
{
    shutdown();
}

void OverlayController::shutdown()
{
    if (m_shuttingDown) {
        return;
    }
    m_shuttingDown = true;
    m_fxTimer->stop();
    m_macroTimer->stop();
    if (m_hook) {
        m_hook->setMouseEnabled(false);
        m_hook->setKeyboardEnabled(false);
        m_hook->setPttKey(false, {});
    }
}

void OverlayController::setWebcamPreviewVisible(bool visible)
{
    if (m_webcamPreviewVisible == visible) {
        return;
    }
    m_webcamPreviewVisible = visible;
    syncAll();
}

QSize OverlayController::currentCanvasSize() const
{
    if (m_obs && m_obs->isInitialized()) {
        const QSize bs = m_obs->baseSize();
        if (bs.width() >= 16 && bs.height() >= 16) {
            return bs;
        }
    }
    return {1920, 1080};
}

QPoint OverlayController::captureOriginPhysical(const AppState *state)
{
    if (!state) {
        return {0, 0};
    }
    const CaptureMode mode = state->mode();
    const CaptureTarget &t = state->target();
    if (mode == CaptureMode::Rectangle || mode == CaptureMode::AroundMouse) {
        return t.regionRect.topLeft();
    }
    if (mode == CaptureMode::SpecificWindow) {
        return t.windowRect.topLeft();
    }
    if (mode == CaptureMode::Fullscreen) {
        if (t.displayId == QLatin1String("all")) {
            return platform::DisplayInfo::virtualPhysicalBounds().topLeft();
        }
        const auto displays = platform::DisplayInfo::enumerate();
        for (const auto &d : displays) {
            if (d.deviceName == t.displayId) {
                return d.physicalRect.topLeft();
            }
        }
        if (!displays.isEmpty()) {
            return displays.first().physicalRect.topLeft();
        }
    }
    return {0, 0};
}

void OverlayController::syncAll()
{
    if (m_shuttingDown || !m_obs || !m_obs->isInitialized()) {
        return;
    }
    syncWebcam();
    syncLogo();
    syncText();
    syncHooks();
}

void OverlayController::syncHooks()
{
    const CaptureMode mode = m_state->mode();
    const auto &rec = m_state->settings().recording;
    const bool screen = isScreenMode(mode);
    const bool wantScaledCursor = screen && rec.showCursor && rec.cursorSizePct != 100;
    const bool wantMouse = (screen && (rec.addHighlightEffect || rec.addClickEffects || wantScaledCursor))
                           || (mode != CaptureMode::None && mode != CaptureMode::AudioOnly
                               && (rec.leftClickSound || rec.rightClickSound));
    const bool wantKeys = screen && rec.addKeystrokeOverlay;

    const auto &aud = m_state->settings().audio;
    const bool wantPtt = (mode != CaptureMode::AudioOnly && aud.recordSound && aud.pushToTalkEnabled
                          && (aud.micEnabled || !aud.secondaryDeviceId.isEmpty()));
    m_hook->setMouseEnabled(wantMouse);
    m_hook->setKeyboardEnabled(wantKeys);
    m_hook->setPttKey(wantPtt, aud.pushToTalkKey);
    m_obs->audioRouter().setPttState(wantPtt, aud.pushToMuteMode, m_hook->isPttPressed());

    if (!screen || (!rec.addHighlightEffect && !rec.addClickEffects && !wantScaledCursor)) {
        m_ripples.clear();
        m_obs->sceneGraph().clearOverlay(OverlayLayer::MouseFx);
    } else {
        m_mouseDirty = true;
    }

    if (!wantKeys) {
        m_keys.clear();
        m_keyDirty = false;
        m_obs->sceneGraph().clearOverlay(OverlayLayer::Keystroke);
    } else if (!m_keys.isEmpty()) {
        m_keyDirty = true;
    }

    const bool hasWebcam = (m_obs->sceneGraph().webcamRawSource() != nullptr);
    const bool needFxTimer = wantMouse || wantKeys || hasWebcam;
    if (needFxTimer && !m_fxTimer->isActive()) {
        m_fxTimer->start();
    } else if (!needFxTimer && m_fxTimer->isActive()) {
        m_fxTimer->stop();
    }
}

void OverlayController::syncWebcam()
{
    const CaptureMode mode = m_state->mode();
    const auto &rec = m_state->settings().recording;
    const bool allowed = (mode != CaptureMode::None && mode != CaptureMode::AudioOnly && mode != CaptureMode::Device);
    const bool visibleInScene = allowed && rec.addWebcamOverlay;
    const bool keepRaw = visibleInScene
                         || (allowed && rec.saveWebcamSeparateMp4)
                         || (mode != CaptureMode::Device && m_webcamPreviewVisible);
    m_obs->sceneGraph().configureWebcamOverlay(visibleInScene, keepRaw, rec.webcam,
                                               currentCanvasSize(), mode == CaptureMode::Device);
}

void OverlayController::syncLogo()
{
    const CaptureMode mode = m_state->mode();
    const auto &rec = m_state->settings().recording;
    const bool enabled = (mode != CaptureMode::None && mode != CaptureMode::AudioOnly
                          && rec.addLogoOverlay && !rec.logo.imagePath.isEmpty());
    if (!enabled) {
        if (!m_lastLogoKey.isEmpty()) {
            m_lastLogoKey.clear();
            m_obs->sceneGraph().clearOverlay(OverlayLayer::Logo);
        }
        return;
    }

    const QSize canvas = currentCanvasSize();
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6x%7")
                            .arg(rec.logo.imagePath)
                            .arg(rec.logo.opacityPct)
                            .arg(rec.logo.positionIndex)
                            .arg(rec.logo.marginXPct)
                            .arg(rec.logo.marginYPct)
                            .arg(canvas.width())
                            .arg(canvas.height());
    if (key == m_lastLogoKey) {
        return;
    }
    m_lastLogoKey = key;

    if (m_cachedLogoPath != rec.logo.imagePath) {
        m_cachedLogoPath = rec.logo.imagePath;
        QImage raw(m_cachedLogoPath);
        m_cachedLogo = raw.isNull() ? QImage() : raw.convertToFormat(QImage::Format_ARGB32);
    }
    if (m_cachedLogo.isNull()) {
        m_obs->sceneGraph().clearOverlay(OverlayLayer::Logo);
        return;
    }

    const int opacity = qBound(0, rec.logo.opacityPct, 100);
    QImage tinted(m_cachedLogo.size(), QImage::Format_ARGB32);
    tinted.fill(Qt::transparent);
    {
        QPainter p(&tinted);
        p.setOpacity(static_cast<qreal>(opacity) / 100.0);
        p.drawImage(0, 0, m_cachedLogo);
    }

    const int idx = qBound(0, rec.logo.positionIndex, 8);
    const int col = idx % 3;
    const int row = idx / 3;
    const double mx = canvas.width() * (qBound(0, rec.logo.marginXPct, 50) / 100.0);
    const double my = canvas.height() * (qBound(0, rec.logo.marginYPct, 50) / 100.0);
    double x = mx;
    if (col == 1) x = (canvas.width() - tinted.width()) * 0.5;
    else if (col == 2) x = canvas.width() - tinted.width() - mx;
    double y = my;
    if (row == 1) y = (canvas.height() - tinted.height()) * 0.5;
    else if (row == 2) y = canvas.height() - tinted.height() - my;

    m_obs->sceneGraph().setOverlayImage(OverlayLayer::Logo, tinted, QPointF(x, y));
}

void OverlayController::syncText()
{
    const CaptureMode mode = m_state->mode();
    const auto &rec = m_state->settings().recording;
    const bool enabled = (mode != CaptureMode::None && mode != CaptureMode::AudioOnly
                          && rec.addTextOverlay && !rec.textOverlays.isEmpty());
    if (!enabled) {
        if (m_macroTimer->isActive()) {
            m_macroTimer->stop();
        }
        if (!m_lastTextKey.isEmpty()) {
            m_lastTextKey.clear();
            m_obs->sceneGraph().clearOverlay(OverlayLayer::Text);
        }
        return;
    }

    bool anyMacro = false;
    bool anyEnabled = false;
    for (const auto &it : rec.textOverlays) {
        if (it.enabled) {
            anyEnabled = true;
            if (TextMacros::containsMacro(it.text)) {
                anyMacro = true;
            }
        }
    }
    if (!anyEnabled) {
        m_macroTimer->stop();
        m_lastTextKey.clear();
        m_obs->sceneGraph().clearOverlay(OverlayLayer::Text);
        return;
    }

    if (anyMacro && !m_macroTimer->isActive()) {
        m_macroTimer->start();
    } else if (!anyMacro && m_macroTimer->isActive()) {
        m_macroTimer->stop();
    }

    const QSize canvas = currentCanvasSize();
    const qint64 elapsed = m_state->isSessionActive() ? m_state->telemetry().elapsedMs : 0;
    QString key = QStringLiteral("%1x%2|").arg(canvas.width()).arg(canvas.height());
    for (const auto &it : rec.textOverlays) {
        key += QStringLiteral("[%1|%2|%3|%4|%5|%6|%7|%8|%9|%10|%11|%12|%13|%14]")
                   .arg(it.enabled ? 1 : 0)
                   .arg(TextMacros::expand(it.text, elapsed, canvas))
                   .arg(it.hAlign).arg(it.vAlign)
                   .arg(it.fontFamily).arg(it.bold ? 1 : 0).arg(it.italic ? 1 : 0)
                   .arg(it.fontSize)
                   .arg(it.marginPct, 0, 'f', 1)
                   .arg(it.transparencyPct)
                   .arg(it.textColor.name())
                   .arg(it.outline ? it.outlineColor.name() : QStringLiteral("-"))
                   .arg(it.shadow ? it.shadowColor.name() : QStringLiteral("-"))
                   .arg(QStringLiteral(";"));
    }
    if (key == m_lastTextKey) {
        return;
    }
    m_lastTextKey = key;

    QImage img(canvas, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        TextMacros::paintAll(p, QRectF(0, 0, canvas.width(), canvas.height()),
                             rec.textOverlays, elapsed, canvas);
    }
    m_obs->sceneGraph().setOverlayImage(OverlayLayer::Text, img, QPointF(0.0, 0.0));
}

void OverlayController::onMousePressed(int button, const QPoint &physicalPos)
{
    if (m_shuttingDown) {
        return;
    }
    const auto &rec = m_state->settings().recording;
    if (m_state->phase() == RecorderPhase::Recording) {
        if (button == 0 && rec.leftClickSound) {
            platform::InputHook::playClickCue(false);
        } else if (button == 1 && rec.rightClickSound) {
            platform::InputHook::playClickCue(true);
        }
    }
    if (isScreenMode(m_state->mode()) && rec.addClickEffects) {
        const QPoint local = physicalPos - captureOriginPhysical(m_state);
        m_ripples.push_back(ClickRipple{local, button, m_clock.elapsed()});
        if (m_ripples.size() > 12) {
            m_ripples.removeFirst();
        }
        m_mouseDirty = true;
    }
}

void OverlayController::onKeyPressed(const QString &label, quint32 /*vk*/)
{
    if (m_shuttingDown || !isScreenMode(m_state->mode())
        || !m_state->settings().recording.addKeystrokeOverlay) {
        return;
    }
    m_keys.push_back(KeyEntry{label, m_clock.elapsed()});
    while (m_keys.size() > kMaxKeyPills) {
        m_keys.removeFirst();
    }
    m_keyDirty = true;
    renderKeystrokes();
}

void OverlayController::onFxTick()
{
    if (m_shuttingDown || !m_obs || !m_obs->isInitialized()) {
        return;
    }
    if (++m_webcamRefreshCounter >= 10) {
        m_webcamRefreshCounter = 0;
        if (m_obs->sceneGraph().webcamRawSource()) {
            m_obs->sceneGraph().refreshWebcamTransform(currentCanvasSize());
        }
    }

    const CaptureMode mode = m_state->mode();
    const auto &rec = m_state->settings().recording;
    if (isScreenMode(mode)) {
        const bool wantScaledCursor = rec.showCursor && rec.cursorSizePct != 100;
        if (rec.addHighlightEffect || rec.addClickEffects || wantScaledCursor) {
            const QPoint local = m_hook->latestMousePos() - captureOriginPhysical(m_state);
            if (local != m_lastMouseLocal || !m_ripples.isEmpty()) {
                m_lastMouseLocal = local;
                m_mouseDirty = true;
            }
            if (m_mouseDirty) {
                renderMouseFx();
                m_mouseDirty = false;
            }
        }
        if (rec.addKeystrokeOverlay && (!m_keys.isEmpty() || m_keyDirty)) {
            renderKeystrokes();
        }
    }
}

void OverlayController::renderMouseFx()
{
    const auto &rec = m_state->settings().recording;
    const QSize canvas = currentCanvasSize();
    const QRect canvasRect(0, 0, canvas.width(), canvas.height());
    const qint64 now = m_clock.elapsed();

    for (int i = m_ripples.size() - 1; i >= 0; --i) {
        if (now - m_ripples[i].startMs >= kRippleDurationMs) {
            m_ripples.removeAt(i);
        }
    }

    const bool wantHighlight = rec.addHighlightEffect;
    const bool wantScaledCursor = rec.showCursor && rec.cursorSizePct != 100;
    const double haloR = 24.0 * (qBound(50, rec.highlightSizePct, 300) / 100.0);
    const double clickMaxR = 34.0 * (qBound(50, rec.clickEffectSizePct, 300) / 100.0);
    const double curScale = qBound(50, rec.cursorSizePct, 300) / 100.0;

    QRect bbox;
    const bool cursorInside = canvasRect.adjusted(-40, -40, 40, 40).contains(m_lastMouseLocal);
    if (cursorInside && wantHighlight) {
        const int r = qCeil(haloR) + 4;
        bbox = bbox.united(QRect(m_lastMouseLocal.x() - r, m_lastMouseLocal.y() - r, r * 2, r * 2));
    }
    if (cursorInside && wantScaledCursor) {
        const int cw = qCeil(18.0 * curScale) + 6;
        const int ch = qCeil(24.0 * curScale) + 6;
        bbox = bbox.united(QRect(m_lastMouseLocal.x() - 3, m_lastMouseLocal.y() - 3, cw, ch));
    }
    for (const auto &rp : m_ripples) {
        const int r = qCeil(clickMaxR) + 6;
        bbox = bbox.united(QRect(rp.localPos.x() - r, rp.localPos.y() - r, r * 2, r * 2));
    }

    bbox = bbox.intersected(canvasRect);
    if (bbox.isEmpty()) {
        m_obs->sceneGraph().clearOverlay(OverlayLayer::MouseFx);
        return;
    }

    QImage img(bbox.size(), QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.translate(-bbox.topLeft());

        if (cursorInside && wantHighlight) {
            QColor hc = rec.highlightColor;
            hc.setAlpha(qBound(10, qRound(rec.highlightOpacityPct * 255.0 / 100.0), 255));
            p.setPen(Qt::NoPen);
            p.setBrush(hc);
            p.drawEllipse(QPointF(m_lastMouseLocal), haloR, haloR);
        }

        if (rec.addClickEffects) {
            for (const auto &rp : m_ripples) {
                const double t = qBound(0.0, static_cast<double>(now - rp.startMs) / kRippleDurationMs, 1.0);
                const double ease = 1.0 - (1.0 - t) * (1.0 - t);
                QColor cc = (rp.button == 1) ? rec.rightClickColor : rec.leftClickColor;
                const int alpha = qBound(0, qRound((1.0 - t) * 235.0), 235);
                cc.setAlpha(alpha);
                const double rOuter = 6.0 + (clickMaxR - 6.0) * ease;
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(cc, qMax(1.5, 3.2 * (1.0 - t * 0.4))));
                p.drawEllipse(QPointF(rp.localPos), rOuter, rOuter);
                if (ease > 0.2) {
                    QColor c2 = cc;
                    c2.setAlpha(alpha / 2);
                    p.setPen(QPen(c2, 1.8));
                    p.drawEllipse(QPointF(rp.localPos), rOuter * 0.62, rOuter * 0.62);
                }
            }
        }

        if (cursorInside && wantScaledCursor) {
            drawScaledCursor(p, QPointF(m_lastMouseLocal), curScale);
        }
    }

    m_obs->sceneGraph().setOverlayImage(OverlayLayer::MouseFx, img, QPointF(bbox.topLeft()));
}

void OverlayController::renderKeystrokes()
{
    const qint64 now = m_clock.elapsed();
    const qint64 totalLife = kKeyHoldMs + kKeyFadeMs;
    bool changed = m_keyDirty;
    for (int i = m_keys.size() - 1; i >= 0; --i) {
        const qint64 age = now - m_keys[i].startMs;
        if (age >= totalLife) {
            m_keys.removeAt(i);
            changed = true;
        } else if (age >= kKeyHoldMs) {
            changed = true;
        }
    }
    m_keyDirty = false;
    if (!changed) {
        return;
    }
    if (m_keys.isEmpty()) {
        m_obs->sceneGraph().clearOverlay(OverlayLayer::Keystroke);
        return;
    }

    const auto &ks = m_state->settings().recording.keystroke;
    const int pxSize = (ks.sizeIndex == 0) ? 14 : (ks.sizeIndex == 2 ? 28 : 20);
    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(pxSize);
    font.setBold(true);
    const QFontMetrics fm(font);

    const int padX = pxSize * 65 / 100;
    const int padY = pxSize * 38 / 100;
    const int gap = 8;
    const int pillH = fm.height() + padY * 2;
    QVector<int> widths;
    int totalW = 0;
    for (const auto &k : m_keys) {
        const int pw = fm.horizontalAdvance(k.label) + padX * 2;
        widths.push_back(pw);
        totalW += pw;
    }
    totalW += gap * (m_keys.size() - 1);

    QImage img(totalW + 4, pillH + 4, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setFont(font);
        int x = 2;
        for (int i = 0; i < m_keys.size(); ++i) {
            const qint64 age = now - m_keys[i].startMs;
            double alpha = 1.0;
            if (age > kKeyHoldMs) {
                alpha = qBound(0.0, 1.0 - static_cast<double>(age - kKeyHoldMs) / kKeyFadeMs, 1.0);
            }
            p.setOpacity(alpha);
            const QRectF r(x, 2, widths[i], pillH);
            p.setBrush(QColor(16, 24, 34, 218));
            p.setPen(QPen(QColor(255, 255, 255, 85), 1.5));
            p.drawRoundedRect(r, 7.0, 7.0);
            p.setPen(Qt::white);
            p.drawText(r, Qt::AlignCenter, m_keys[i].label);
            x += widths[i] + gap;
        }
    }

    const QSize canvas = currentCanvasSize();
    const int idx = qBound(0, ks.positionIndex, 8);
    const int col = idx % 3;
    const int row = idx / 3;
    constexpr double kInset = 20.0;
    double px = kInset;
    if (col == 1) px = (canvas.width() - img.width()) * 0.5;
    else if (col == 2) px = canvas.width() - img.width() - kInset;
    double py = kInset;
    if (row == 1) py = (canvas.height() - img.height()) * 0.5;
    else if (row == 2) py = canvas.height() - img.height() - kInset;

    m_obs->sceneGraph().setOverlayImage(OverlayLayer::Keystroke, img, QPointF(px, py));
}

} // namespace obscam
