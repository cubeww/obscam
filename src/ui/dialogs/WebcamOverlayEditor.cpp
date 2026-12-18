#include "ui/dialogs/WebcamOverlayEditor.h"

#include "obs/ObsEngine.h"
#include "obs/RgbaImageSource.h"
#include "obs/WebcamMaskFilter.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"

#include <QButtonGroup>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <QtMath>
#include <functional>
#include <mutex>

#include <graphics/graphics.h>
#include <graphics/matrix4.h>
#include <obs.hpp>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kDialogW = 900;
constexpr int kDialogH = 600;
constexpr int kHeaderH = 34;

QIcon makePresetIcon(int index, bool active)
{
    QPixmap pm(68, 42);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor fg = active ? Qt::white : QColor(0xc8, 0xd4, 0xe3);

    auto drawBust = [&](const QRectF &box) {
        p.setPen(Qt::NoPen);
        p.setBrush(fg);
        p.drawRoundedRect(box, 3.0, 3.0);
        const QColor cut = active ? QColor(0x25, 0x63, 0xeb) : QColor(0x25, 0x33, 0x45);
        p.setBrush(cut);
        const double r = box.height() * 0.21;
        p.drawEllipse(QPointF(box.center().x(), box.top() + box.height() * 0.38), r, r);
        p.drawChord(QRectF(box.left() + box.width() * 0.16, box.top() + box.height() * 0.62,
                           box.width() * 0.68, box.height() * 0.68),
                    0, 180 * 16);
    };

    const double sw = 20.0, sh = 18.0, pad = 4.0;
    if (index == 0) drawBust({pad, pad, sw, sh});
    else if (index == 1) drawBust({pm.width() - sw - pad, pad, sw, sh});
    else if (index == 2) drawBust({pad, pm.height() - sh - pad, sw, sh});
    else if (index == 3) drawBust({pm.width() - sw - pad, pm.height() - sh - pad, sw, sh});
    else if (index == 4) drawBust({(pm.width() - 36.0) * 0.5, 4.0, 36.0, 34.0});
    else {
        drawBust({6.0, 6.0, 28.0, 30.0});
        p.setPen(QPen(fg, 2.0, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 3; ++i) {
            const double y = 13.0 + i * 8.0;
            p.drawLine(QPointF(40.0, y), QPointF(60.0, y));
            p.drawEllipse(QPointF(46.0 + (i % 2) * 8.0, y), 2.2, 2.2);
        }
    }
    return QIcon(pm);
}

QIcon makeShapeIcon(int shapeIndex)
{
    QPixmap pm(46, 38);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double asp = WebcamMaskFilter::shapeAspect(shapeIndex, 16.0 / 9.0);
    double w = 32.0;
    double h = 32.0;
    if (asp > 1.0) {
        h = w / asp;
    } else {
        w = h * asp;
    }
    const QRectF r((pm.width() - w) * 0.5, (pm.height() - h) * 0.5, w, h);
    const QPainterPath path = WebcamMaskFilter::buildShapePath(shapeIndex, r);
    p.fillPath(path, QColor(0xe5, 0xeb, 0xf2));
    return QIcon(pm);
}

void styleSwatch(QPushButton *btn, const QColor &c)
{
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: 1px solid #94a3b8; border-radius: 2px; }"
        "QPushButton:hover { border-color: #ffffff; }"
        "QPushButton:disabled { opacity: 0.4; }").arg(c.name()));
}

} // namespace

class WebcamEditorCanvas final : public QWidget {
    Q_OBJECT

public:
    explicit WebcamEditorCanvas(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_NativeWindow, true);
        setAttribute(Qt::WA_PaintOnScreen, true);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
    }

    ~WebcamEditorCanvas() override
    {
        destroyDisplay();
    }

    QPaintEngine *paintEngine() const override { return nullptr; }

    void setState(obs_source_t *source, const WebcamOverlaySettings &cfg)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_sourceWeak) {
            obs_weak_source_release(m_sourceWeak);
            m_sourceWeak = nullptr;
        }
        if (source && obs_initialized()) {
            m_sourceWeak = obs_source_get_weak_source(source);
        }
        m_cfg = cfg;
    }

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
        m_display = obs_display_create(&init, 0xFF140F0Cu);
        if (m_display) {
            obs_display_add_draw_callback(m_display, drawCallback, this);
        }
    }

    void destroyDisplay()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_sourceWeak) {
                obs_weak_source_release(m_sourceWeak);
                m_sourceWeak = nullptr;
            }
        }
        if (m_display) {
            if (obs_initialized()) {
                obs_display_remove_draw_callback(m_display, drawCallback, this);
                obs_display_destroy(m_display);
            }
            m_display = nullptr;
        }
        if (m_checkerTex) {
            if (obs_initialized()) {
                obs_enter_graphics();
                gs_texture_destroy(m_checkerTex);
                obs_leave_graphics();
            }
            m_checkerTex = nullptr;
        }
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
        auto *self = static_cast<WebcamEditorCanvas *>(param);
        if (!self || !obs_initialized() || cx == 0 || cy == 0) {
            return;
        }

        // Lazy-create a crisp dark checkerboard texture matching the editor canvas.
        if (!self->m_checkerTex) {
            constexpr int kTile = 16;
            constexpr int kDim = kTile * 2;
            uint32_t pixels[kDim * kDim];
            for (int y = 0; y < kDim; ++y) {
                for (int x = 0; x < kDim; ++x) {
                    const bool light = (((x / kTile) + (y / kTile)) & 1) == 0;
                    // GS_RGBA little-endian: 0xAABBGGRR
                    pixels[y * kDim + x] = light ? 0xFF281F17u : 0xFF140F0Cu;
                }
            }
            const uint8_t *bits = reinterpret_cast<const uint8_t *>(pixels);
            self->m_checkerTex = gs_texture_create(kDim, kDim, GS_RGBA, 1, &bits, 0);
        }

        gs_viewport_push();
        gs_projection_push();
        gs_matrix_push();
        gs_set_viewport(0, 0, static_cast<int>(cx), static_cast<int>(cy));
        gs_ortho(0.0f, static_cast<float>(cx), 0.0f, static_cast<float>(cy), -100.0f, 100.0f);
        gs_matrix_identity();

        if (self->m_checkerTex) {
            if (gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT)) {
                gs_eparam_t *img = gs_effect_get_param_by_name(def, "image");
                gs_effect_set_texture(img, self->m_checkerTex);
                while (gs_effect_loop(def, "Draw")) {
                    for (uint32_t y = 0; y < cy; y += 32) {
                        for (uint32_t x = 0; x < cx; x += 32) {
                            gs_matrix_push();
                            gs_matrix_translate3f(static_cast<float>(x), static_cast<float>(y), 0.0f);
                            gs_draw_sprite(self->m_checkerTex, 0, 32, 32);
                            gs_matrix_pop();
                        }
                    }
                }
            }
        }

        obs_source_t *src = nullptr;
        WebcamOverlaySettings cfg;
        {
            std::lock_guard<std::mutex> lock(self->m_mutex);
            if (self->m_sourceWeak) src = obs_weak_source_get_source(self->m_sourceWeak);
            cfg = self->m_cfg;
        }

        if (src) {
            const uint32_t sw = obs_source_get_width(src);
            const uint32_t sh = obs_source_get_height(src);
            if (sw > 0 && sh > 0) {
                const int rot = ((cfg.rotateDeg % 360) + 360) % 360;
                const bool swapped = (rot == 90 || rot == 270);
                const double srcAsp = static_cast<double>(sw) / static_cast<double>(sh);
                const double effAsp = swapped ? (1.0 / srcAsp) : srcAsp;

                const double cw = static_cast<double>(cx);
                const double ch = static_cast<double>(cy);
                double targetH = ch * (qBound(10.0, cfg.sizePct, 100.0) / 100.0);
                double targetW = targetH * effAsp;
                if (targetW > cw) {
                    targetW = cw;
                    targetH = targetW / effAsp;
                }
                const double left = (cw - targetW) * (qBound(0.0, cfg.posXPct, 100.0) / 100.0);
                const double top = (ch - targetH) * (qBound(0.0, cfg.posYPct, 100.0) / 100.0);
                const float scaleX = static_cast<float>((swapped ? targetH : targetW) / static_cast<double>(sw));
                const float scaleY = static_cast<float>((swapped ? targetW : targetH) / static_cast<double>(sh));

                gs_matrix_push();
                gs_matrix_translate3f(static_cast<float>(left + targetW * 0.5),
                                      static_cast<float>(top + targetH * 0.5), 0.0f);
                if (rot != 0) {
                    gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, static_cast<float>(qDegreesToRadians(static_cast<double>(rot))));
                }
                gs_matrix_scale3f(scaleX, scaleY, 1.0f);
                gs_matrix_translate3f(-static_cast<float>(sw) * 0.5f, -static_cast<float>(sh) * 0.5f, 0.0f);
                obs_source_video_render(src);
                gs_matrix_pop();
            }
            obs_source_release(src);
        }

        gs_matrix_pop();
        gs_projection_pop();
        gs_viewport_pop();
    }

    obs_display_t *m_display = nullptr;
    gs_texture_t *m_checkerTex = nullptr;
    std::mutex m_mutex;
    obs_weak_source_t *m_sourceWeak = nullptr;
    WebcamOverlaySettings m_cfg;
};

WebcamOverlayEditor::WebcamOverlayEditor(const WebcamOverlaySettings &current, ObsEngine *obsEngine, QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(current)
    , m_obs(obsEngine)
{
    setObjectName(QStringLiteral("WebcamOverlayEditor"));
    setWindowTitle(QStringLiteral("Webcam overlay settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(kDialogW, kDialogH);

    setStyleSheet(QStringLiteral(
        "QDialog#WebcamOverlayEditor { background-color: #1c2633; border: 1px solid #38495e; color: #e2e8f0; }"
        "QWidget#EditorHeader { background-color: #161f2b; border-bottom: 1px solid #263344; }"
        "QWidget#EditorLeft { background-color: #202c3b; }"
        "QWidget#EditorRight { background-color: #1c2633; }"
        "QWidget#BgTabPage, QWidget#BlurGroup, QWidget#ChromaGroup { background: transparent; }"
        "QLabel { color: #cbd5e1; font-family: \"Segoe UI\"; font-size: 12px; background: transparent; }"
        "QComboBox { background-color: #f8fafc; color: #0f172a; border: 1px solid #64748b; border-radius: 2px; padding: 2px 24px 2px 8px; font-size: 12px; min-height: 20px; }"
        "QComboBox:hover:enabled { border-color: #47a3ff; }"
        "QComboBox:disabled { background-color: #cbd5e1; color: #64748b; border-color: #475569; }"
        "QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: top right; width: 22px; border: none; background: transparent; }"
        "QComboBox::down-arrow { image: url(:/icons/combo-arrow-dark.svg); width: 12px; height: 12px; }"
        "QComboBox::down-arrow:disabled { image: url(:/icons/combo-arrow-disabled.svg); }"
        "QComboBox QAbstractItemView { background-color: #ffffff; color: #0f172a; border: 1px solid #64748b; selection-background-color: #2d5f9e; selection-color: #ffffff; outline: none; }"
        "QLineEdit { background-color: #121a24; color: #e2e8f0; border: 1px solid #38495e; border-radius: 2px; padding: 3px 6px; font-size: 12px; }"
        "QRadioButton { color: #e2e8f0; font-size: 12px; spacing: 7px; background: transparent; }"
        "QRadioButton::indicator { width: 14px; height: 14px; border-radius: 8px; border: 1.5px solid #8c9db5; background-color: transparent; }"
        "QRadioButton::indicator:hover { border-color: #cbd5e1; }"
        "QRadioButton::indicator:checked { border: 1.5px solid #47a3ff; background-color: qradialgradient(cx:0.5, cy:0.5, radius:0.45, fx:0.5, fy:0.5, stop:0 #47a3ff, stop:0.65 #47a3ff, stop:0.75 transparent, stop:1 transparent); }"
        "QSlider { background: transparent; }"
        "QSlider::groove:horizontal { height: 4px; background: #0f1722; border-radius: 2px; }"
        "QSlider::handle:horizontal { width: 10px; height: 18px; margin: -7px 0; background: #e2e8f0; border: 1px solid #475569; border-radius: 1px; }"
        "QScrollBar:vertical { background: #161f2b; width: 7px; margin: 2px 0; border-radius: 3px; }"
        "QScrollBar::handle:vertical { background: #3b4d63; min-height: 24px; border-radius: 3px; }"
        "QScrollBar::handle:vertical:hover { background: #526985; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; height: 0px; }"
        "QToolButton#PresetBtn { background-color: #253345; border: 1px solid #334356; border-radius: 2px; }"
        "QToolButton#PresetBtn:hover { background-color: #2f4056; }"
        "QToolButton#PresetBtn[active=\"true\"] { background-color: #2d92fe; border-color: #60a5fa; }"
        "QToolButton#ShapeBtn { background-color: #253345; border: 2px solid #2c3c50; border-radius: 8px; }"
        "QToolButton#ShapeBtn:hover { background-color: #2e3f55; }"
        "QToolButton#ShapeBtn[active=\"true\"] { border-color: #3b9cff; background-color: #29415e; }"
        "QPushButton#SubTabBtn { background: transparent; border: none; color: #94a3b8; font-size: 12.5px; font-weight: 600; padding: 4px 10px; }"
        "QPushButton#SubTabBtn[active=\"true\"] { color: #47a3ff; }"
        "QPushButton#DarkActionBtn { background-color: #2a3a4e; color: #f1f5f9; border: 1px solid #41556e; border-radius: 3px; font-size: 12px; padding: 0 12px; }"
        "QPushButton#DarkActionBtn:hover { background-color: #344760; }"
        "QPushButton#DarkPrimaryBtn { background-color: #2d7be5; color: #ffffff; border: 1px solid #4790f0; border-radius: 3px; font-size: 12px; font-weight: 600; padding: 0 12px; }"
        "QPushButton#DarkPrimaryBtn:hover { background-color: #3b88f0; }"
        "QToolButton#CloseBtn { background: transparent; border: none; }"
        "QToolButton#CloseBtn:hover { background-color: #c42b1c; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);

    // Header
    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("EditorHeader"));
    header->setFixedHeight(kHeaderH);
    auto *hl = new QHBoxLayout(header);
    hl->setContentsMargins(12, 0, 2, 0);
    hl->addWidget(makeObscamWordmark(header));
    hl->addStretch();
    auto *closeBtn = new QToolButton(header);
    closeBtn->setObjectName(QStringLiteral("CloseBtn"));
    closeBtn->setFixedSize(36, kHeaderH - 1);
    closeBtn->setIcon(makeTintedIcon(QStringLiteral("win-close"), {12, 12}, QColor(0xcb, 0xd5, 0xe1)));
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QToolButton::clicked, this, &QDialog::reject);
    hl->addWidget(closeBtn);
    root->addWidget(header);

    // Body (left preview + presets/sliders, right settings + tabs)
    auto *body = new QHBoxLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);

    // Left column
    auto *left = new QWidget(this);
    left->setObjectName(QStringLiteral("EditorLeft"));
    left->setFixedWidth(532);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 18);
    ll->setSpacing(0);

    m_canvas = new WebcamEditorCanvas(left);
    m_canvas->setFixedSize(532, 356);
    ll->addWidget(m_canvas);
    ll->addSpacing(14);

    auto *presetRow = new QHBoxLayout();
    presetRow->setContentsMargins(16, 0, 16, 0);
    presetRow->setSpacing(10);
    static const char *kPresetTips[6] = {
        "Top-left", "Top-right", "Bottom-left", "Bottom-right", "Full screen center", "Right center",
    };
    for (int i = 0; i < 6; ++i) {
        auto *btn = new QToolButton(left);
        btn->setObjectName(QStringLiteral("PresetBtn"));
        btn->setFixedSize(75, 52);
        btn->setIconSize({68, 42});
        btn->setToolTip(QString::fromLatin1(kPresetTips[i]));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::clicked, this, [this, i]() { applyPreset(i); });
        presetRow->addWidget(btn);
        m_presetBtns[static_cast<size_t>(i)] = btn;
    }
    ll->addLayout(presetRow);
    ll->addSpacing(22);

    auto *sg = new QGridLayout();
    sg->setContentsMargins(24, 0, 24, 0);
    sg->setHorizontalSpacing(14);
    sg->setVerticalSpacing(14);
    sg->setColumnMinimumWidth(0, 88);
    sg->setColumnStretch(1, 1);
    sg->setColumnMinimumWidth(2, 42);

    auto addSliderRow = [&](int row, const QString &label, int minV, int maxV, double initial,
                            QSlider **outSlider, QLabel **outVal, const std::function<void(double)> &onChange) {
        sg->addWidget(new QLabel(label, left), row, 0);
        auto *sl = new QSlider(Qt::Horizontal, left);
        sl->setRange(minV, maxV);
        sl->setValue(qRound(initial * 10.0));
        auto *vl = new QLabel(QString::number(initial, 'f', 1), left);
        vl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(sl, &QSlider::valueChanged, this, [this, vl, onChange](int v) {
            const double d = static_cast<double>(v) / 10.0;
            vl->setText(QString::number(d, 'f', 1));
            if (!m_syncing) {
                onChange(d);
                updatePresetHighlights();
                m_canvas->setState(m_mirrorSource, m_draft);
            }
        });
        sg->addWidget(sl, row, 1);
        sg->addWidget(vl, row, 2);
        *outSlider = sl;
        *outVal = vl;
    };

    addSliderRow(0, QStringLiteral("Overlay size"), 100, 1000, m_draft.sizePct, &m_sizeSlider, &m_sizeVal,
                 [this](double d) { m_draft.sizePct = d; });
    addSliderRow(1, QStringLiteral("X Position"), 0, 1000, m_draft.posXPct, &m_xSlider, &m_xVal,
                 [this](double d) { m_draft.posXPct = d; });
    addSliderRow(2, QStringLiteral("Y Position"), 0, 1000, m_draft.posYPct, &m_ySlider, &m_yVal,
                 [this](double d) { m_draft.posYPct = d; });
    ll->addLayout(sg);
    ll->addStretch();
    body->addWidget(left);

    // Right column
    auto *right = new QWidget(this);
    right->setObjectName(QStringLiteral("EditorRight"));
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(20, 16, 20, 14);
    rl->setSpacing(10);

    auto *fg = new QGridLayout();
    fg->setHorizontalSpacing(10);
    fg->setVerticalSpacing(8);
    fg->setColumnMinimumWidth(0, 62);
    fg->setColumnStretch(1, 1);

    fg->addWidget(new QLabel(QStringLiteral("Device"), right), 0, 0);
    auto *devRow = new QHBoxLayout();
    devRow->setSpacing(6);
    m_deviceCombo = new QComboBox(right);
    m_deviceCombo->setObjectName(QStringLiteral("WebcamEditorDeviceCombo"));
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0 || idx >= m_devices.size()) return;
        m_draft.deviceId = m_devices[idx].id;
        m_draft.deviceName = m_devices[idx].name;
        m_draft.useCustomFormat = false;
        m_draft.resolution.clear();
        m_draft.frameInterval = 0;
        m_draft.videoFormat = 0;
        reloadFormats(false);
        rebuildPreviewSource();
    });
    devRow->addWidget(m_deviceCombo, 1);

    m_deviceGearBtn = new QToolButton(right);
    m_deviceGearBtn->setFixedSize(26, 26);
    m_deviceGearBtn->setIcon(makeTintedIcon(QStringLiteral("gear"), {16, 16}, QColor(0xcb, 0xd5, 0xe1)));
    m_deviceGearBtn->setStyleSheet(QStringLiteral("QToolButton { background: transparent; border: none; } QToolButton:hover { background: rgba(255,255,255,0.1); }"));
    m_deviceGearBtn->setToolTip(QStringLiteral("Configure video device"));
    connect(m_deviceGearBtn, &QToolButton::clicked, this, [this]() {
        obs_source_t *raw = m_tempRawSource;
        if (!raw && m_obs && m_obs->isInitialized()) {
            if (m_obs->sceneGraph().activeWebcamDeviceId() == m_activePreviewDevId) {
                raw = m_obs->sceneGraph().webcamRawSource();
            } else if (m_obs->sceneGraph().activeDeviceId() == m_activePreviewDevId) {
                raw = m_obs->sceneGraph().primarySource();
            }
        }
        if (!raw || !SceneGraph::openDeviceConfigDialog(raw, "video_config")) {
            QMessageBox::information(this, QStringLiteral("Webcam settings"),
                                     QStringLiteral("No driver configuration dialog is available for this device."));
        }
    });
    devRow->addWidget(m_deviceGearBtn);
    fg->addLayout(devRow, 0, 1);

    fg->addWidget(new QLabel(QStringLiteral("Format"), right), 1, 0);
    m_formatCombo = new QComboBox(right);
    connect(m_formatCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0 || idx >= m_formats.size()) return;
        const auto &f = m_formats[idx];
        m_draft.useCustomFormat = !f.isDefault;
        m_draft.resolution = f.resolution;
        m_draft.frameInterval = f.frameInterval;
        m_draft.videoFormat = f.videoFormat;
        m_draft.formatLabel = f.label;
        rebuildPreviewSource();
    });
    fg->addWidget(m_formatCombo, 1, 1);

    fg->addWidget(new QLabel(QStringLiteral("Flip"), right), 2, 0);
    m_flipCombo = new QComboBox(right);
    m_flipCombo->setFixedWidth(186);
    m_flipCombo->addItem(QStringLiteral("None"), 0);
    m_flipCombo->addItem(QStringLiteral("Horizontal"), 1);
    m_flipCombo->addItem(QStringLiteral("Vertical"), 2);
    m_flipCombo->addItem(QStringLiteral("Horizontal+Vertical"), 3);
    const int flipIdx = (m_draft.flipH ? 1 : 0) | (m_draft.flipV ? 2 : 0);
    m_flipCombo->setCurrentIndex(flipIdx);
    connect(m_flipCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.flipH = (idx & 1) != 0;
        m_draft.flipV = (idx & 2) != 0;
        syncPreviewFilter();
    });
    fg->addWidget(m_flipCombo, 2, 1, Qt::AlignLeft);

    fg->addWidget(new QLabel(QStringLiteral("Rotate"), right), 3, 0);
    m_rotateCombo = new QComboBox(right);
    m_rotateCombo->setFixedWidth(186);
    m_rotateCombo->addItem(QStringLiteral("(None)"), 0);
    m_rotateCombo->addItem(QStringLiteral("90\u00B0"), 90);
    m_rotateCombo->addItem(QStringLiteral("180\u00B0"), 180);
    m_rotateCombo->addItem(QStringLiteral("270\u00B0"), 270);
    const int rotIdx = m_rotateCombo->findData(m_draft.rotateDeg);
    m_rotateCombo->setCurrentIndex(rotIdx >= 0 ? rotIdx : 0);
    connect(m_rotateCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.rotateDeg = m_rotateCombo->itemData(idx).toInt();
        m_canvas->setState(m_mirrorSource, m_draft);
    });
    fg->addWidget(m_rotateCombo, 3, 1, Qt::AlignLeft);

    fg->addWidget(new QLabel(QStringLiteral("Border"), right), 4, 0);
    auto *borderRow = new QHBoxLayout();
    borderRow->setSpacing(8);
    m_borderCombo = new QComboBox(right);
    m_borderCombo->setFixedWidth(186);
    m_borderCombo->addItem(QStringLiteral("None"), 0);
    for (int px = 1; px <= 10; ++px) {
        m_borderCombo->addItem(QStringLiteral("Solid - %1px").arg(px), 100 + px);
    }
    for (int px = 1; px <= 10; ++px) {
        m_borderCombo->addItem(QStringLiteral("Faded - %1px").arg(px), 200 + px);
    }
    const int curBorderCode = (m_draft.borderStyle == 0) ? 0 : (m_draft.borderStyle * 100 + m_draft.borderWidthPx);
    const int bIdx = m_borderCombo->findData(curBorderCode);
    m_borderCombo->setCurrentIndex(bIdx >= 0 ? bIdx : 3);
    connect(m_borderCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        const int code = m_borderCombo->itemData(idx).toInt();
        if (code == 0) {
            m_draft.borderStyle = 0;
        } else {
            m_draft.borderStyle = code / 100;
            m_draft.borderWidthPx = qBound(1, code % 100, 10);
        }
        updateBorderSwatch();
        syncPreviewFilter();
    });
    borderRow->addWidget(m_borderCombo);

    m_borderColorBtn = new QPushButton(right);
    m_borderColorBtn->setFixedSize(26, 26);
    m_borderColorBtn->setCursor(Qt::PointingHandCursor);
    connect(m_borderColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.borderColor, this, QStringLiteral("Border color"));
        if (c.isValid()) {
            m_draft.borderColor = c;
            updateBorderSwatch();
            syncPreviewFilter();
        }
    });
    borderRow->addWidget(m_borderColorBtn);
    borderRow->addStretch();
    fg->addLayout(borderRow, 4, 1);
    rl->addLayout(fg);

    // Sub-tabs: Background | Shape
    rl->addSpacing(8);
    auto *tabRow = new QHBoxLayout();
    tabRow->setSpacing(6);
    m_bgTabBtn = new QPushButton(QStringLiteral("Background"), right);
    m_bgTabBtn->setObjectName(QStringLiteral("SubTabBtn"));
    m_bgTabBtn->setCursor(Qt::PointingHandCursor);
    auto *pipe = new QLabel(QStringLiteral("|"), right);
    pipe->setStyleSheet(QStringLiteral("color: #38495e;"));
    m_shapeTabBtn = new QPushButton(QStringLiteral("Shape"), right);
    m_shapeTabBtn->setObjectName(QStringLiteral("SubTabBtn"));
    m_shapeTabBtn->setCursor(Qt::PointingHandCursor);
    tabRow->addWidget(m_bgTabBtn);
    tabRow->addWidget(pipe);
    tabRow->addWidget(m_shapeTabBtn);
    tabRow->addStretch();
    rl->addLayout(tabRow);

    auto *sep = new QFrame(right);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral("background-color: #29384a; border: none;"));
    rl->addWidget(sep);

    m_rightStack = new QStackedWidget(right);
    m_rightStack->addWidget(buildBackgroundTab()); // 0
    m_rightStack->addWidget(buildShapeTab());      // 1
    rl->addWidget(m_rightStack, 1);

    auto selectSubTab = [this](int idx) {
        m_rightStack->setCurrentIndex(idx);
        m_bgTabBtn->setProperty("active", idx == 0);
        m_shapeTabBtn->setProperty("active", idx == 1);
        m_bgTabBtn->style()->unpolish(m_bgTabBtn);
        m_bgTabBtn->style()->polish(m_bgTabBtn);
        m_shapeTabBtn->style()->unpolish(m_shapeTabBtn);
        m_shapeTabBtn->style()->polish(m_shapeTabBtn);
    };
    connect(m_bgTabBtn, &QPushButton::clicked, this, [=]() { selectSubTab(0); });
    connect(m_shapeTabBtn, &QPushButton::clicked, this, [=]() { selectSubTab(1); });
    selectSubTab(1); // Open directly on unlocked 16-shape grid or switchable cleanly

    // OK / Cancel row
    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), right);
    okBtn->setObjectName(QStringLiteral("DarkPrimaryBtn"));
    okBtn->setFixedSize(82, 28);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), right);
    cancelBtn->setObjectName(QStringLiteral("DarkActionBtn"));
    cancelBtn->setFixedSize(82, 28);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btnRow->addWidget(okBtn);
    btnRow->addSpacing(8);
    btnRow->addWidget(cancelBtn);
    rl->addLayout(btnRow);

    body->addWidget(right, 1);
    root->addLayout(body, 1);

    populateDevices();
    updatePresetHighlights();
    updateShapeHighlights();
    updateBorderSwatch();
    updateBackgroundUiState();
    rebuildPreviewSource();

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

WebcamOverlayEditor::~WebcamOverlayEditor()
{
    destroyPreviewSource();
}

QWidget *WebcamOverlayEditor::buildBackgroundTab()
{
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("BgTabPage"));
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(4, 10, 4, 4);
    l->setSpacing(8);

    m_bgModeGroup = new QButtonGroup(page);
    m_bgNoneRadio = new QRadioButton(QStringLiteral("None (original background)"), page);
    m_bgBlurRadio = new QRadioButton(QStringLiteral("Soft-edge background blur"), page);
    m_bgChromaTransRadio = new QRadioButton(QStringLiteral("Chroma key - Transparent"), page);
    m_bgChromaColorRadio = new QRadioButton(QStringLiteral("Chroma key - Solid color"), page);
    m_bgChromaImageRadio = new QRadioButton(QStringLiteral("Chroma key - Custom image"), page);
    m_bgModeGroup->addButton(m_bgNoneRadio, 0);
    m_bgModeGroup->addButton(m_bgBlurRadio, 1);
    m_bgModeGroup->addButton(m_bgChromaTransRadio, 2);
    m_bgModeGroup->addButton(m_bgChromaColorRadio, 3);
    m_bgModeGroup->addButton(m_bgChromaImageRadio, 4);

    if (m_draft.backgroundMode == QLatin1String("blur")) m_bgBlurRadio->setChecked(true);
    else if (m_draft.backgroundMode == QLatin1String("chroma_transparent")) m_bgChromaTransRadio->setChecked(true);
    else if (m_draft.backgroundMode == QLatin1String("chroma_color")) m_bgChromaColorRadio->setChecked(true);
    else if (m_draft.backgroundMode == QLatin1String("chroma_image")) m_bgChromaImageRadio->setChecked(true);
    else m_bgNoneRadio->setChecked(true);

    connect(m_bgModeGroup, &QButtonGroup::idClicked, this, [this](int id) {
        static const char *kModes[5] = {"none", "blur", "chroma_transparent", "chroma_color", "chroma_image"};
        m_draft.backgroundMode = QString::fromLatin1(kModes[qBound(0, id, 4)]);
        updateBackgroundUiState();
        syncPreviewFilter();
    });

    l->addWidget(m_bgNoneRadio);
    l->addWidget(m_bgBlurRadio);

    m_blurGroup = new QWidget(page);
    m_blurGroup->setObjectName(QStringLiteral("BlurGroup"));
    auto *bl = new QHBoxLayout(m_blurGroup);
    bl->setContentsMargins(20, 0, 4, 2);
    bl->addWidget(new QLabel(QStringLiteral("Strength"), m_blurGroup));
    m_blurSlider = new QSlider(Qt::Horizontal, m_blurGroup);
    m_blurSlider->setRange(0, 100);
    m_blurSlider->setValue(m_draft.blurStrength);
    m_blurVal = new QLabel(QStringLiteral("%1%").arg(m_draft.blurStrength), m_blurGroup);
    m_blurVal->setFixedWidth(36);
    m_blurVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_blurSlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.blurStrength = v;
        m_blurVal->setText(QStringLiteral("%1%").arg(v));
        syncPreviewFilter();
    });
    bl->addWidget(m_blurSlider, 1);
    bl->addWidget(m_blurVal);
    l->addWidget(m_blurGroup);

    l->addWidget(m_bgChromaTransRadio);
    l->addWidget(m_bgChromaColorRadio);
    l->addWidget(m_bgChromaImageRadio);

    m_chromaGroup = new QWidget(page);
    m_chromaGroup->setObjectName(QStringLiteral("ChromaGroup"));
    auto *cg = new QGridLayout(m_chromaGroup);
    cg->setContentsMargins(20, 4, 4, 0);
    cg->setHorizontalSpacing(8);
    cg->setVerticalSpacing(6);
    cg->setColumnStretch(1, 1);

    cg->addWidget(new QLabel(QStringLiteral("Key color"), m_chromaGroup), 0, 0);
    m_keyColorBtn = new QPushButton(m_chromaGroup);
    m_keyColorBtn->setFixedSize(46, 22);
    styleSwatch(m_keyColorBtn, m_draft.chromaKeyColor);
    connect(m_keyColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.chromaKeyColor, this, QStringLiteral("Chroma key color"));
        if (c.isValid()) {
            m_draft.chromaKeyColor = c;
            styleSwatch(m_keyColorBtn, c);
            syncPreviewFilter();
        }
    });
    cg->addWidget(m_keyColorBtn, 0, 1, Qt::AlignLeft);

    cg->addWidget(new QLabel(QStringLiteral("Similarity"), m_chromaGroup), 1, 0);
    m_simSlider = new QSlider(Qt::Horizontal, m_chromaGroup);
    m_simSlider->setRange(1, 1000);
    m_simSlider->setValue(m_draft.chromaSimilarity);
    m_simVal = new QLabel(QString::number(m_draft.chromaSimilarity), m_chromaGroup);
    m_simVal->setFixedWidth(34);
    m_simVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_simSlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.chromaSimilarity = v;
        m_simVal->setText(QString::number(v));
        syncPreviewFilter();
    });
    cg->addWidget(m_simSlider, 1, 1);
    cg->addWidget(m_simVal, 1, 2);

    cg->addWidget(new QLabel(QStringLiteral("Blend"), m_chromaGroup), 2, 0);
    m_blendSlider = new QSlider(Qt::Horizontal, m_chromaGroup);
    m_blendSlider->setRange(1, 1000);
    m_blendSlider->setValue(m_draft.chromaBlend);
    m_blendVal = new QLabel(QString::number(m_draft.chromaBlend), m_chromaGroup);
    m_blendVal->setFixedWidth(34);
    m_blendVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_blendSlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.chromaBlend = v;
        m_blendVal->setText(QString::number(v));
        syncPreviewFilter();
    });
    cg->addWidget(m_blendSlider, 2, 1);
    cg->addWidget(m_blendVal, 2, 2);

    m_bgColorRow = new QWidget(m_chromaGroup);
    auto *bcr = new QHBoxLayout(m_bgColorRow);
    bcr->setContentsMargins(0, 2, 0, 0);
    bcr->addWidget(new QLabel(QStringLiteral("Fill color"), m_bgColorRow));
    m_bgColorBtn = new QPushButton(m_bgColorRow);
    m_bgColorBtn->setFixedSize(46, 22);
    styleSwatch(m_bgColorBtn, m_draft.backgroundColor);
    connect(m_bgColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.backgroundColor, this, QStringLiteral("Background color"));
        if (c.isValid()) {
            m_draft.backgroundColor = c;
            styleSwatch(m_bgColorBtn, c);
            syncPreviewFilter();
        }
    });
    bcr->addWidget(m_bgColorBtn);
    bcr->addStretch();
    cg->addWidget(m_bgColorRow, 3, 0, 1, 3);

    m_bgImageRow = new QWidget(m_chromaGroup);
    auto *bir = new QHBoxLayout(m_bgImageRow);
    bir->setContentsMargins(0, 2, 0, 0);
    m_bgImageEdit = new QLineEdit(m_draft.backgroundImagePath, m_bgImageRow);
    m_bgImageEdit->setReadOnly(true);
    m_bgImageEdit->setPlaceholderText(QStringLiteral("Select background image..."));
    auto *browse = new QPushButton(QStringLiteral("..."), m_bgImageRow);
    browse->setObjectName(QStringLiteral("DarkActionBtn"));
    browse->setFixedSize(32, 24);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString start = m_bgImageEdit->text().isEmpty()
                                  ? QDir::homePath()
                                  : QFileInfo(m_bgImageEdit->text()).absolutePath();
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Select Background Image"), start,
                                                       QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp)"));
        if (!f.isEmpty()) {
            m_draft.backgroundImagePath = QDir::toNativeSeparators(f);
            m_bgImageEdit->setText(m_draft.backgroundImagePath);
            syncPreviewFilter();
        }
    });
    bir->addWidget(m_bgImageEdit, 1);
    bir->addWidget(browse);
    cg->addWidget(m_bgImageRow, 4, 0, 1, 3);

    l->addWidget(m_chromaGroup);
    l->addStretch();
    return page;
}

QWidget *WebcamOverlayEditor::buildShapeTab()
{
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QWidget#ShapeGridHost { background: transparent; }"));

    auto *host = new QWidget(scroll);
    host->setObjectName(QStringLiteral("ShapeGridHost"));
    auto *grid = new QGridLayout(host);
    grid->setContentsMargins(2, 6, 4, 4);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);

    for (int i = 0; i < WebcamMaskFilter::kShapeCount; ++i) {
        auto *btn = new QToolButton(host);
        btn->setObjectName(QStringLiteral("ShapeBtn"));
        btn->setFixedSize(68, 52);
        btn->setIcon(makeShapeIcon(i));
        btn->setIconSize({46, 38});
        btn->setToolTip(WebcamMaskFilter::shapeName(i));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::clicked, this, [this, i]() {
            m_draft.shapeIndex = i;
            updateShapeHighlights();
            syncPreviewFilter();
        });
        grid->addWidget(btn, i / 4, i % 4);
        m_shapeBtns.push_back(btn);
    }
    grid->setRowStretch(4, 1);
    scroll->setWidget(host);
    return scroll;
}

void WebcamOverlayEditor::populateDevices()
{
    m_syncing = true;
    m_devices = SceneGraph::enumerateVideoDevices();
    m_deviceCombo->clear();
    if (m_devices.isEmpty()) {
        m_deviceCombo->addItem(QStringLiteral("(No webcam device found)"));
        m_deviceCombo->setEnabled(false);
        m_formatCombo->setEnabled(false);
        m_deviceGearBtn->setEnabled(false);
    } else {
        int sel = 0;
        for (int i = 0; i < m_devices.size(); ++i) {
            m_deviceCombo->addItem(m_devices[i].name, m_devices[i].id);
            if (m_devices[i].id == m_draft.deviceId) {
                sel = i;
            }
        }
        m_deviceCombo->setCurrentIndex(sel);
        m_draft.deviceId = m_devices[sel].id;
        m_draft.deviceName = m_devices[sel].name;
    }
    m_syncing = false;
    reloadFormats(true);
}

void WebcamOverlayEditor::reloadFormats(bool matchInitial)
{
    const QSignalBlocker b(m_formatCombo);
    m_formatCombo->clear();
    m_formats.clear();
    const int idx = m_deviceCombo->currentIndex();
    if (idx < 0 || idx >= m_devices.size()) {
        m_formatCombo->addItem(QStringLiteral("(Auto-detect Format)"));
        return;
    }
    m_formats = SceneGraph::enumerateDeviceFormats(m_devices[idx].id);
    if (!m_formats.isEmpty() && m_formats.first().isDefault) {
        m_formats.first().label = QStringLiteral("(Auto-detect Format)");
    }
    int sel = 0;
    for (int i = 0; i < m_formats.size(); ++i) {
        m_formatCombo->addItem(m_formats[i].label);
        if (matchInitial && m_draft.useCustomFormat && !m_formats[i].isDefault
            && m_formats[i].resolution == m_draft.resolution
            && m_formats[i].frameInterval == m_draft.frameInterval
            && m_formats[i].videoFormat == m_draft.videoFormat) {
            sel = i;
        }
    }
    m_formatCombo->setCurrentIndex(sel);
}

void WebcamOverlayEditor::rebuildPreviewSource()
{
    if (!m_obs || !m_obs->isInitialized() || m_draft.deviceId.isEmpty()) {
        destroyPreviewSource();
        return;
    }

    const QString key = QStringLiteral("%1|%2|%3|%4|%5")
                            .arg(m_draft.deviceId)
                            .arg(m_draft.useCustomFormat ? 1 : 0)
                            .arg(m_draft.resolution)
                            .arg(m_draft.frameInterval)
                            .arg(m_draft.videoFormat);
    if (key == m_activePreviewKey && m_mirrorSource) {
        syncPreviewFilter();
        return;
    }

    destroyPreviewSource();

    obs_source_t *raw = nullptr;
    if (m_obs->sceneGraph().activeWebcamDeviceId() == m_draft.deviceId) {
        raw = m_obs->sceneGraph().webcamRawSource();
    } else if (m_obs->sceneGraph().activeDeviceId() == m_draft.deviceId) {
        raw = m_obs->sceneGraph().primarySource();
    }
    if (!raw) {
        OBSDataAutoRelease s = obs_data_create();
        obs_data_set_string(s, "video_device_id", m_draft.deviceId.toUtf8().constData());
        obs_data_set_int(s, "res_type", m_draft.useCustomFormat ? 1 : 0);
        if (m_draft.useCustomFormat && !m_draft.resolution.isEmpty()) {
            obs_data_set_string(s, "resolution", m_draft.resolution.toUtf8().constData());
            if (m_draft.frameInterval != 0) obs_data_set_int(s, "frame_interval", m_draft.frameInterval);
            if (m_draft.videoFormat != 0) obs_data_set_int(s, "video_format", m_draft.videoFormat);
        }
        obs_data_set_bool(s, "flip_vertically", false);
        obs_data_set_bool(s, "deactivate_when_not_showing", false);
        obs_data_set_int(s, "audio_output_mode", 0);
        m_tempRawSource = obs_source_create_private("dshow_input", "obscam_webcam_editor_tmp", s);
        if (m_tempRawSource) {
            obs_source_set_audio_mixers(m_tempRawSource, 0u);
            obs_source_set_muted(m_tempRawSource, true);
        }
        raw = m_tempRawSource;
    }
    if (!raw) {
        return;
    }

    m_mirrorSource = obs_source_create_private(SourceMirror::kSourceId, "obscam_webcam_editor_mirror", nullptr);
    if (m_mirrorSource) {
        SourceMirror::setTarget(m_mirrorSource, raw);
        m_maskFilter = obs_source_create_private(WebcamMaskFilter::kFilterId, "obscam_webcam_editor_mask", nullptr);
        if (m_maskFilter) {
            obs_source_filter_add(m_mirrorSource, m_maskFilter);
        }
    }
    m_activePreviewKey = key;
    m_activePreviewDevId = m_draft.deviceId;
    syncPreviewFilter();
}

void WebcamOverlayEditor::destroyPreviewSource()
{
    if (m_canvas) {
        m_canvas->setState(nullptr, m_draft);
    }
    if (m_mirrorSource && m_maskFilter && obs_initialized()) {
        obs_source_filter_remove(m_mirrorSource, m_maskFilter);
    }
    if (m_maskFilter) {
        obs_source_release(m_maskFilter);
        m_maskFilter = nullptr;
    }
    if (m_mirrorSource) {
        SourceMirror::setTarget(m_mirrorSource, nullptr);
        obs_source_release(m_mirrorSource);
        m_mirrorSource = nullptr;
    }
    if (m_tempRawSource) {
        obs_source_release(m_tempRawSource);
        m_tempRawSource = nullptr;
    }
    m_activePreviewKey.clear();
    m_activePreviewDevId.clear();
}

void WebcamOverlayEditor::syncPreviewFilter()
{
    if (m_maskFilter) {
        WebcamMaskFilter::applySettings(m_maskFilter, m_draft);
    }
    if (m_canvas) {
        m_canvas->setState(m_mirrorSource, m_draft);
    }
}

void WebcamOverlayEditor::applyPreset(int idx)
{
    struct Preset { double size, x, y; };
    static const Preset kPresets[6] = {
        {30.0, 2.0, 2.0},
        {30.0, 98.0, 2.0},
        {30.0, 2.0, 98.0},
        {30.0, 98.0, 98.0},
        {100.0, 50.0, 50.0},
        {40.0, 98.0, 50.0},
    };
    const Preset &p = kPresets[qBound(0, idx, 5)];
    m_syncing = true;
    m_draft.sizePct = p.size;
    m_draft.posXPct = p.x;
    m_draft.posYPct = p.y;
    m_sizeSlider->setValue(qRound(p.size * 10.0));
    m_xSlider->setValue(qRound(p.x * 10.0));
    m_ySlider->setValue(qRound(p.y * 10.0));
    m_sizeVal->setText(QString::number(p.size, 'f', 1));
    m_xVal->setText(QString::number(p.x, 'f', 1));
    m_yVal->setText(QString::number(p.y, 'f', 1));
    m_syncing = false;
    updatePresetHighlights();
    m_canvas->setState(m_mirrorSource, m_draft);
}

void WebcamOverlayEditor::updatePresetHighlights()
{
    struct Preset { double size, x, y; };
    static const Preset kPresets[6] = {
        {30.0, 2.0, 2.0}, {30.0, 98.0, 2.0}, {30.0, 2.0, 98.0},
        {30.0, 98.0, 98.0}, {100.0, 50.0, 50.0}, {40.0, 98.0, 50.0},
    };
    int match = -1;
    for (int i = 0; i < 6; ++i) {
        if (qAbs(m_draft.sizePct - kPresets[i].size) < 0.2
            && qAbs(m_draft.posXPct - kPresets[i].x) < 0.2
            && qAbs(m_draft.posYPct - kPresets[i].y) < 0.2) {
            match = i;
            break;
        }
    }
    for (int i = 0; i < 6; ++i) {
        const bool active = (i == match);
        QToolButton *b = m_presetBtns[static_cast<size_t>(i)];
        b->setProperty("active", active);
        b->setIcon(makePresetIcon(i, active));
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
}

void WebcamOverlayEditor::updateShapeHighlights()
{
    for (int i = 0; i < m_shapeBtns.size(); ++i) {
        const bool active = (i == m_draft.shapeIndex);
        QToolButton *b = m_shapeBtns[i];
        b->setProperty("active", active);
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
}

void WebcamOverlayEditor::updateBorderSwatch()
{
    m_borderColorBtn->setEnabled(m_draft.borderStyle != 0);
    styleSwatch(m_borderColorBtn, m_draft.borderColor);
}

void WebcamOverlayEditor::updateBackgroundUiState()
{
    const bool isBlur = (m_draft.backgroundMode == QLatin1String("blur"));
    const bool isChroma = m_draft.backgroundMode.startsWith(QLatin1String("chroma_"));
    const bool isColor = (m_draft.backgroundMode == QLatin1String("chroma_color"));
    const bool isImg = (m_draft.backgroundMode == QLatin1String("chroma_image"));
    m_blurGroup->setVisible(isBlur);
    m_chromaGroup->setVisible(isChroma);
    m_bgColorRow->setVisible(isColor);
    m_bgImageRow->setVisible(isImg);
}

void WebcamOverlayEditor::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    platform::applyWindows11RoundedCorners(this, true);
    if (m_canvas) {
        m_canvas->ensureDisplay();
    }
}

void WebcamOverlayEditor::done(int r)
{
    if (m_canvas) {
        m_canvas->destroyDisplay();
    }
    destroyPreviewSource();
    QDialog::done(r);
}

bool WebcamOverlayEditor::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST) {
            RECT wr{};
            if (GetWindowRect(msg->hwnd, &wr)) {
                const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
                const int lx = qRound((GET_X_LPARAM(msg->lParam) - wr.left) / dpr);
                const int ly = qRound((GET_Y_LPARAM(msg->lParam) - wr.top) / dpr);
                if (ly >= 0 && ly < kHeaderH && lx < width() - 40) {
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
    return QDialog::nativeEvent(eventType, message, result);
}

} // namespace obscam::ui

#include "WebcamOverlayEditor.moc"
