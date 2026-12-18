#include "obs/WebcamMaskFilter.h"

#include "core/Log.h"

#include <QColor>
#include <QCoreApplication>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QtMath>
#include <cstdint>
#include <mutex>

#include <graphics/graphics.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "webcam-mask";

constexpr const char *kMaskEffectSource = R"EFFECT(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d mask_tex;
uniform texture2d bg_tex;

uniform float2 uv_min;
uniform float2 uv_size;
uniform float2 tex_size;
uniform float4 border_color;
uniform int bg_mode; // 0=none, 1=blur, 2=chroma_transparent, 3=chroma_color, 4=chroma_image
uniform float blur_strength;
uniform float2 key_cbcr;
uniform float key_similarity;
uniform float key_smoothness;
uniform float4 bg_color;
uniform int has_bg_tex;
uniform int flip_h;
uniform int flip_v;

sampler_state linear_clamp {
    Filter   = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

struct VertInOut {
    float4 pos : POSITION;
    float2 uv  : TEXCOORD0;
};

VertInOut VSDefault(VertInOut v)
{
    VertInOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv  = v.uv;
    return o;
}

float2 rgbToCbCr(float3 rgb)
{
    float cb = -0.114572 * rgb.r - 0.385428 * rgb.g + 0.500000 * rgb.b;
    float cr =  0.500000 * rgb.r - 0.454153 * rgb.g - 0.045847 * rgb.b;
    return float2(cb, cr);
}

float4 sampleBlurred(float2 uv, float radiusPx)
{
    float2 px = radiusPx / max(tex_size, float2(1.0, 1.0));
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);
    float wSum = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            float w = exp(-float(x * x + y * y) * 0.28);
            acc += image.Sample(linear_clamp, uv + float2(float(x), float(y)) * px) * w;
            wSum += w;
        }
    }
    return acc / max(wSum, 0.0001);
}

float4 PSMask(VertInOut v) : TARGET
{
    float2 muv = v.uv;
    float2 fuv = muv;
    if (flip_h != 0) fuv.x = 1.0 - fuv.x;
    if (flip_v != 0) fuv.y = 1.0 - fuv.y;
    float2 suv = uv_min + fuv * uv_size;

    float4 cam = image.Sample(linear_clamp, suv);
    float4 col = cam;

    if (bg_mode == 1 && blur_strength > 0.01) {
        // Portrait-centered soft-edge background blur (no heavy ML dependency).
        float2 d = (muv - float2(0.5, 0.48)) * float2(1.15, 0.95);
        float dist = length(d);
        float t = smoothstep(0.30, 0.56, dist) * blur_strength;
        if (t > 0.005) {
            float4 blurred = sampleBlurred(suv, 2.5 + 8.0 * t);
            col = lerp(cam, blurred, t);
        }
    } else if (bg_mode >= 2) {
        float2 cbcr = rgbToCbCr(cam.rgb);
        float dist = distance(cbcr, key_cbcr);
        float sim = max(key_similarity, 0.001);
        float sm = max(key_smoothness, 0.001);
        float fg = smoothstep(sim, sim + sm, dist);
        if (bg_mode == 2) {
            col.a *= fg;
        } else if (bg_mode == 3) {
            col = float4(lerp(bg_color.rgb, cam.rgb, fg), 1.0);
        } else if (bg_mode == 4) {
            float4 rep = (has_bg_tex != 0) ? bg_tex.Sample(linear_clamp, muv) : bg_color;
            col = float4(lerp(rep.rgb, cam.rgb, fg), 1.0);
        }
    }

    float4 mask = mask_tex.Sample(linear_clamp, muv);
    float inside = mask.r;
    float border = mask.g;

    float outA = saturate(max(col.a * inside, border * border_color.a));
    if (outA <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float3 innerRgb = col.rgb;
    float3 mixedRgb = lerp(innerRgb, border_color.rgb, border * border_color.a);
    return float4(mixedRgb, outA);
}

technique Draw
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader  = PSMask(v);
    }
}
)EFFECT";

int bgModeToInt(const QString &mode)
{
    if (mode == QLatin1String("blur")) return 1;
    if (mode == QLatin1String("chroma_transparent")) return 2;
    if (mode == QLatin1String("chroma_color")) return 3;
    if (mode == QLatin1String("chroma_image")) return 4;
    return 0;
}

QImage rasterizeMaskAndBorder(int shapeIndex, int borderStyle, int borderWidthPx, double aspect)
{
    const double clampedAspect = qBound(0.4, aspect, 2.5);
    const int baseDim = 512;
    const int w = (clampedAspect >= 1.0) ? baseDim : qMax(64, qRound(baseDim * clampedAspect));
    const int h = (clampedAspect >= 1.0) ? qMax(64, qRound(baseDim / clampedAspect)) : baseDim;

    // Reference border thickness scaled from a ~320px webcam preview to 512px mask space.
    const double bw = (borderStyle == 0) ? 0.0 : qBound(1.0, static_cast<double>(borderWidthPx), 10.0) * (baseDim / 300.0);
    const double pad = (borderStyle == 2) ? (bw * 1.4 + 3.0) : (bw + 2.0);
    const QRectF innerRect(pad, pad, qMax(8.0, w - pad * 2.0), qMax(8.0, h - pad * 2.0));
    const QPainterPath path = WebcamMaskFilter::buildShapePath(shapeIndex, innerRect);

    QImage insideImg(w, h, QImage::Format_Grayscale8);
    insideImg.fill(0);
    {
        QPainter p(&insideImg);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.fillPath(path, Qt::white);
    }

    QImage borderImg(w, h, QImage::Format_Grayscale8);
    borderImg.fill(0);
    if (borderStyle == 1 && bw > 0.1) {
        QPainter p(&borderImg);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPen pen(Qt::white, bw * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.strokePath(path, pen);
    } else if (borderStyle == 2 && bw > 0.1) {
        // Multi-ring soft faded border.
        QPainter p(&borderImg);
        p.setRenderHint(QPainter::Antialiasing, true);
        const int steps = 7;
        for (int i = steps; i >= 1; --i) {
            const double frac = static_cast<double>(i) / static_cast<double>(steps);
            const double sw = bw * 2.4 * frac;
            const int alpha = qBound(12, qRound(255.0 * (1.0 - frac * 0.85) * 0.48), 255);
            QPen pen(QColor(255, 255, 255, alpha), sw, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.strokePath(path, pen);
        }
    }

    QImage packed(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        const uchar *inRow = insideImg.constScanLine(y);
        const uchar *bdRow = borderImg.constScanLine(y);
        uchar *dst = packed.scanLine(y);
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = inRow[x];
            dst[x * 4 + 1] = bdRow[x];
            dst[x * 4 + 2] = 0;
            dst[x * 4 + 3] = 255;
        }
    }
    return packed;
}

struct MaskFilterData {
    obs_source_t *context = nullptr;
    gs_effect_t *effect = nullptr;
    gs_texture_t *maskTex = nullptr;
    gs_texture_t *bgTex = nullptr;
    uint32_t bgTexW = 0;
    uint32_t bgTexH = 0;

    gs_eparam_t *pMaskTex = nullptr;
    gs_eparam_t *pBgTex = nullptr;
    gs_eparam_t *pUvMin = nullptr;
    gs_eparam_t *pUvSize = nullptr;
    gs_eparam_t *pTexSize = nullptr;
    gs_eparam_t *pBorderColor = nullptr;
    gs_eparam_t *pBgMode = nullptr;
    gs_eparam_t *pBlurStrength = nullptr;
    gs_eparam_t *pKeyCbCr = nullptr;
    gs_eparam_t *pKeySim = nullptr;
    gs_eparam_t *pKeySmooth = nullptr;
    gs_eparam_t *pBgColor = nullptr;
    gs_eparam_t *pHasBgTex = nullptr;
    gs_eparam_t *pFlipH = nullptr;
    gs_eparam_t *pFlipV = nullptr;

    std::mutex mutex;
    WebcamOverlaySettings cfg;
    bool maskDirty = true;
    bool bgDirty = false;
    QString loadedBgPath;
    QImage pendingBg;
    uint32_t lastSrcW = 0;
    uint32_t lastSrcH = 0;
    uint32_t outW = 0;
    uint32_t outH = 0;
};

std::mutex &filterRegistryMutex()
{
    static std::mutex m;
    return m;
}

QHash<obs_source_t *, MaskFilterData *> &filterRegistry()
{
    static QHash<obs_source_t *, MaskFilterData *> r;
    return r;
}

const char *maskGetName(void * /*unused*/)
{
    return "Obscam Webcam Mask";
}

void *maskCreate(obs_data_t * /*settings*/, obs_source_t *context)
{
    auto *f = new MaskFilterData();
    f->context = context;

    char *err = nullptr;
    obs_enter_graphics();
    f->effect = gs_effect_create(kMaskEffectSource, "obscam_webcam_mask.effect", &err);
    if (f->effect) {
        f->pMaskTex = gs_effect_get_param_by_name(f->effect, "mask_tex");
        f->pBgTex = gs_effect_get_param_by_name(f->effect, "bg_tex");
        f->pUvMin = gs_effect_get_param_by_name(f->effect, "uv_min");
        f->pUvSize = gs_effect_get_param_by_name(f->effect, "uv_size");
        f->pTexSize = gs_effect_get_param_by_name(f->effect, "tex_size");
        f->pBorderColor = gs_effect_get_param_by_name(f->effect, "border_color");
        f->pBgMode = gs_effect_get_param_by_name(f->effect, "bg_mode");
        f->pBlurStrength = gs_effect_get_param_by_name(f->effect, "blur_strength");
        f->pKeyCbCr = gs_effect_get_param_by_name(f->effect, "key_cbcr");
        f->pKeySim = gs_effect_get_param_by_name(f->effect, "key_similarity");
        f->pKeySmooth = gs_effect_get_param_by_name(f->effect, "key_smoothness");
        f->pBgColor = gs_effect_get_param_by_name(f->effect, "bg_color");
        f->pHasBgTex = gs_effect_get_param_by_name(f->effect, "has_bg_tex");
        f->pFlipH = gs_effect_get_param_by_name(f->effect, "flip_h");
        f->pFlipV = gs_effect_get_param_by_name(f->effect, "flip_v");
    }
    obs_leave_graphics();

    if (err) {
        if (!f->effect) {
            Log::error(kLogCategory, QStringLiteral("Failed to compile webcam mask shader: %1").arg(QString::fromUtf8(err)));
        }
        bfree(err);
    }
    if (!f->effect) {
        delete f;
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(filterRegistryMutex());
    filterRegistry().insert(context, f);
    return f;
}

void maskDestroy(void *data)
{
    auto *f = static_cast<MaskFilterData *>(data);
    if (!f) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(filterRegistryMutex());
        filterRegistry().remove(f->context);
    }
    obs_enter_graphics();
    if (f->maskTex) gs_texture_destroy(f->maskTex);
    if (f->bgTex) gs_texture_destroy(f->bgTex);
    if (f->effect) gs_effect_destroy(f->effect);
    obs_leave_graphics();
    delete f;
}

uint32_t maskGetWidth(void *data)
{
    auto *f = static_cast<MaskFilterData *>(data);
    if (!f) return 0;
    obs_source_t *target = obs_filter_get_target(f->context);
    if (!target) return 0;
    const uint32_t sw = obs_source_get_base_width(target);
    const uint32_t sh = obs_source_get_base_height(target);
    if (sw == 0 || sh == 0) return 0;
    int shape = 0;
    {
        std::lock_guard<std::mutex> lock(f->mutex);
        shape = f->cfg.shapeIndex;
    }
    const double native = static_cast<double>(sw) / static_cast<double>(sh);
    const double targetAspect = WebcamMaskFilter::shapeAspect(shape, native);
    if (targetAspect < native) {
        return qMax(1u, static_cast<uint32_t>(qRound(static_cast<double>(sh) * targetAspect)));
    }
    return sw;
}

uint32_t maskGetHeight(void *data)
{
    auto *f = static_cast<MaskFilterData *>(data);
    if (!f) return 0;
    obs_source_t *target = obs_filter_get_target(f->context);
    if (!target) return 0;
    const uint32_t sw = obs_source_get_base_width(target);
    const uint32_t sh = obs_source_get_base_height(target);
    if (sw == 0 || sh == 0) return 0;
    int shape = 0;
    {
        std::lock_guard<std::mutex> lock(f->mutex);
        shape = f->cfg.shapeIndex;
    }
    const double native = static_cast<double>(sw) / static_cast<double>(sh);
    const double targetAspect = WebcamMaskFilter::shapeAspect(shape, native);
    if (targetAspect > native) {
        return qMax(1u, static_cast<uint32_t>(qRound(static_cast<double>(sw) / targetAspect)));
    }
    return sh;
}

void maskRender(void *data, gs_effect_t * /*effect*/)
{
    auto *f = static_cast<MaskFilterData *>(data);
    obs_source_t *target = obs_filter_get_target(f->context);
    if (!target) {
        obs_source_skip_video_filter(f->context);
        return;
    }
    const uint32_t sw = obs_source_get_base_width(target);
    const uint32_t sh = obs_source_get_base_height(target);
    if (sw == 0 || sh == 0) {
        obs_source_skip_video_filter(f->context);
        return;
    }

    WebcamOverlaySettings cfg;
    bool rebuildMask = false;
    bool uploadBg = false;
    QImage bgImg;
    {
        std::lock_guard<std::mutex> lock(f->mutex);
        cfg = f->cfg;
        if (f->maskDirty || (cfg.shapeIndex == 0 && (f->lastSrcW != sw || f->lastSrcH != sh))) {
            rebuildMask = true;
            f->maskDirty = false;
            f->lastSrcW = sw;
            f->lastSrcH = sh;
        }
        if (f->bgDirty) {
            uploadBg = true;
            f->bgDirty = false;
            bgImg = std::move(f->pendingBg);
        }
    }

    const double nativeAspect = static_cast<double>(sw) / static_cast<double>(sh);
    const double targetAspect = WebcamMaskFilter::shapeAspect(cfg.shapeIndex, nativeAspect);

    if (rebuildMask) {
        const QImage maskImg = rasterizeMaskAndBorder(cfg.shapeIndex, cfg.borderStyle, cfg.borderWidthPx, targetAspect);
        if (f->maskTex) {
            gs_texture_destroy(f->maskTex);
            f->maskTex = nullptr;
        }
        const uint8_t *bits = maskImg.constBits();
        f->maskTex = gs_texture_create(static_cast<uint32_t>(maskImg.width()),
                                       static_cast<uint32_t>(maskImg.height()),
                                       GS_RGBA, 1, &bits, 0);
    }

    if (uploadBg) {
        if (f->bgTex) {
            gs_texture_destroy(f->bgTex);
            f->bgTex = nullptr;
            f->bgTexW = 0;
            f->bgTexH = 0;
        }
        if (!bgImg.isNull() && bgImg.width() > 0 && bgImg.height() > 0) {
            const uint8_t *bits = bgImg.constBits();
            f->bgTexW = static_cast<uint32_t>(bgImg.width());
            f->bgTexH = static_cast<uint32_t>(bgImg.height());
            f->bgTex = gs_texture_create(f->bgTexW, f->bgTexH, GS_RGBA, 1, &bits, 0);
        }
    }

    if (!f->maskTex) {
        obs_source_skip_video_filter(f->context);
        return;
    }

    float uvW = 1.0f;
    float uvH = 1.0f;
    uint32_t outW = sw;
    uint32_t outH = sh;
    if (targetAspect < nativeAspect) {
        uvW = static_cast<float>(targetAspect / nativeAspect);
        outW = qMax(1u, static_cast<uint32_t>(qRound(static_cast<double>(sh) * targetAspect)));
    } else if (targetAspect > nativeAspect) {
        uvH = static_cast<float>(nativeAspect / targetAspect);
        outH = qMax(1u, static_cast<uint32_t>(qRound(static_cast<double>(sw) / targetAspect)));
    }
    const vec2 uvMin{(1.0f - uvW) * 0.5f, (1.0f - uvH) * 0.5f};
    const vec2 uvSize{uvW, uvH};
    const vec2 texSize{static_cast<float>(sw), static_cast<float>(sh)};

    const vec4 bCol{cfg.borderColor.redF(), cfg.borderColor.greenF(), cfg.borderColor.blueF(), 1.0f};
    const vec4 bgCol{cfg.backgroundColor.redF(), cfg.backgroundColor.greenF(), cfg.backgroundColor.blueF(), 1.0f};
    const float kr = cfg.chromaKeyColor.redF();
    const float kg = cfg.chromaKeyColor.greenF();
    const float kb = cfg.chromaKeyColor.blueF();
    const vec2 keyCbCr{
        -0.114572f * kr - 0.385428f * kg + 0.500000f * kb,
         0.500000f * kr - 0.454153f * kg - 0.045847f * kb,
    };

    if (obs_source_process_filter_begin_with_color_space(f->context, GS_RGBA, GS_CS_SRGB, OBS_NO_DIRECT_RENDERING)) {
        gs_effect_set_texture(f->pMaskTex, f->maskTex);
        if (f->bgTex) {
            gs_effect_set_texture_srgb(f->pBgTex, f->bgTex);
        } else {
            gs_effect_set_texture(f->pBgTex, f->maskTex);
        }
        gs_effect_set_vec2(f->pUvMin, &uvMin);
        gs_effect_set_vec2(f->pUvSize, &uvSize);
        gs_effect_set_vec2(f->pTexSize, &texSize);
        gs_effect_set_vec4(f->pBorderColor, &bCol);
        gs_effect_set_int(f->pBgMode, bgModeToInt(cfg.backgroundMode));
        gs_effect_set_float(f->pBlurStrength, static_cast<float>(qBound(0, cfg.blurStrength, 100)) / 100.0f);
        gs_effect_set_vec2(f->pKeyCbCr, &keyCbCr);
        gs_effect_set_float(f->pKeySim, static_cast<float>(qBound(1, cfg.chromaSimilarity, 1000)) / 1000.0f * 0.55f);
        gs_effect_set_float(f->pKeySmooth, static_cast<float>(qBound(1, cfg.chromaBlend, 1000)) / 1000.0f * 0.35f);
        gs_effect_set_vec4(f->pBgColor, &bgCol);
        gs_effect_set_int(f->pHasBgTex, f->bgTex ? 1 : 0);
        gs_effect_set_int(f->pFlipH, cfg.flipH ? 1 : 0);
        gs_effect_set_int(f->pFlipV, cfg.flipV ? 1 : 0);

        gs_blend_state_push();
        gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
        obs_source_process_filter_end(f->context, f->effect, outW, outH);
        gs_blend_state_pop();
    }
}

enum gs_color_space maskGetColorSpace(void * /*data*/, size_t /*count*/, const enum gs_color_space * /*preferred*/)
{
    return GS_CS_SRGB;
}

} // namespace

void WebcamMaskFilter::registerFilter()
{
    obs_source_info info{};
    info.id = kFilterId;
    info.type = OBS_SOURCE_TYPE_FILTER;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
    info.get_name = maskGetName;
    info.create = maskCreate;
    info.destroy = maskDestroy;
    info.get_width = maskGetWidth;
    info.get_height = maskGetHeight;
    info.video_render = maskRender;
    info.video_get_color_space = maskGetColorSpace;
    obs_register_source_s(&info, sizeof(info));
}

void WebcamMaskFilter::applySettings(obs_source_t *filter, const WebcamOverlaySettings &cfg)
{
    if (!filter) {
        return;
    }
    std::lock_guard<std::mutex> regLock(filterRegistryMutex());
    MaskFilterData *f = filterRegistry().value(filter, nullptr);
    if (!f) {
        return;
    }
    QImage loadedBg;
    bool bgChanged = false;
    {
        std::lock_guard<std::mutex> lock(f->mutex);
        const bool shapeChanged = (f->cfg.shapeIndex != cfg.shapeIndex
                                   || f->cfg.borderStyle != cfg.borderStyle
                                   || f->cfg.borderWidthPx != cfg.borderWidthPx);
        if (shapeChanged) {
            f->maskDirty = true;
        }
        if (cfg.backgroundMode == QLatin1String("chroma_image") && cfg.backgroundImagePath != f->loadedBgPath) {
            bgChanged = true;
            f->loadedBgPath = cfg.backgroundImagePath;
        } else if (cfg.backgroundMode != QLatin1String("chroma_image") && !f->loadedBgPath.isEmpty()) {
            bgChanged = true;
            f->loadedBgPath.clear();
        }
        f->cfg = cfg;
    }
    if (bgChanged) {
        if (!cfg.backgroundImagePath.isEmpty() && cfg.backgroundMode == QLatin1String("chroma_image")) {
            QImage img(cfg.backgroundImagePath);
            if (!img.isNull()) {
                loadedBg = img.convertToFormat(QImage::Format_RGBA8888);
                if (loadedBg.width() > 1920 || loadedBg.height() > 1080) {
                    loadedBg = loadedBg.scaled(1920, 1080, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
            }
        }
        std::lock_guard<std::mutex> lock(f->mutex);
        f->pendingBg = std::move(loadedBg);
        f->bgDirty = true;
    }
}

QString WebcamMaskFilter::shapeName(int shapeIndex)
{
    const QString names[kShapeCount] = {
        QCoreApplication::translate("Obscam", "Original"),
        QCoreApplication::translate("Obscam", "Square"),
        QCoreApplication::translate("Obscam", "Rounded Square"),
        QStringLiteral("4:3"),
        QCoreApplication::translate("Obscam", "Rounded 4:3"),
        QCoreApplication::translate("Obscam", "Portrait 3:4"),
        QCoreApplication::translate("Obscam", "Rounded Portrait"),
        QCoreApplication::translate("Obscam", "Circle"),
        QCoreApplication::translate("Obscam", "Horizontal Oval"),
        QCoreApplication::translate("Obscam", "Vertical Oval"),
        QCoreApplication::translate("Obscam", "Star"),
        QCoreApplication::translate("Obscam", "Scallop"),
        QCoreApplication::translate("Obscam", "Heart"),
        QCoreApplication::translate("Obscam", "Pentagon"),
        QCoreApplication::translate("Obscam", "Hexagon"),
        QCoreApplication::translate("Obscam", "Arch"),
    };
    return names[qBound(0, shapeIndex, kShapeCount - 1)];
}

double WebcamMaskFilter::shapeAspect(int shapeIndex, double nativeAspect)
{
    const double safeNative = (nativeAspect > 0.1 && nativeAspect < 5.0) ? nativeAspect : (16.0 / 9.0);
    switch (qBound(0, shapeIndex, kShapeCount - 1)) {
    case 0: return safeNative;
    case 1:
    case 2:
    case 7:
    case 10:
    case 11:
    case 12:
    case 13:
    case 14: return 1.0;
    case 3:
    case 4:
    case 8: return 4.0 / 3.0;
    case 5:
    case 6:
    case 9: return 3.0 / 4.0;
    case 15: return 0.82;
    default: return 1.0;
    }
}

QPainterPath WebcamMaskFilter::buildShapePath(int shapeIndex, const QRectF &r)
{
    QPainterPath path;
    const QPointF c = r.center();
    const double rx = r.width() * 0.5;
    const double ry = r.height() * 0.5;

    auto regularPoly = [&](int sides, double startDeg) {
        QPolygonF poly;
        for (int i = 0; i < sides; ++i) {
            const double rad = qDegreesToRadians(startDeg + i * (360.0 / sides));
            poly << QPointF(c.x() + rx * std::cos(rad), c.y() + ry * std::sin(rad));
        }
        path.addPolygon(poly);
        path.closeSubpath();
    };

    switch (qBound(0, shapeIndex, kShapeCount - 1)) {
    case 0:
    case 1:
    case 3:
    case 5:
        path.addRect(r);
        break;
    case 2:
    case 4:
    case 6: {
        const double rad = qMin(r.width(), r.height()) * 0.16;
        path.addRoundedRect(r, rad, rad);
        break;
    }
    case 7:
    case 8:
    case 9:
        path.addEllipse(r);
        break;
    case 10: { // 5-point star
        QPolygonF poly;
        for (int i = 0; i < 10; ++i) {
            const double rad = qDegreesToRadians(-90.0 + i * 36.0);
            const double scale = (i % 2 == 0) ? 1.0 : 0.46;
            poly << QPointF(c.x() + rx * scale * std::cos(rad), c.y() + ry * scale * std::sin(rad));
        }
        path.addPolygon(poly);
        path.closeSubpath();
        break;
    }
    case 11: { // 10-point scallop badge
        QPolygonF poly;
        for (int i = 0; i < 20; ++i) {
            const double rad = qDegreesToRadians(-90.0 + i * 18.0);
            const double scale = (i % 2 == 0) ? 1.0 : 0.80;
            poly << QPointF(c.x() + rx * scale * std::cos(rad), c.y() + ry * scale * std::sin(rad));
        }
        path.addPolygon(poly);
        path.closeSubpath();
        break;
    }
    case 12: { // Heart
        const double w = r.width();
        const double h = r.height();
        const double x = r.left();
        const double y = r.top();
        path.moveTo(x + w * 0.5, y + h * 0.92);
        path.cubicTo(x + w * 0.05, y + h * 0.62, x + w * 0.02, y + h * 0.24, x + w * 0.27, y + h * 0.14);
        path.cubicTo(x + w * 0.41, y + h * 0.09, x + w * 0.49, y + h * 0.20, x + w * 0.50, y + h * 0.28);
        path.cubicTo(x + w * 0.51, y + h * 0.20, x + w * 0.59, y + h * 0.09, x + w * 0.73, y + h * 0.14);
        path.cubicTo(x + w * 0.98, y + h * 0.24, x + w * 0.95, y + h * 0.62, x + w * 0.50, y + h * 0.92);
        path.closeSubpath();
        break;
    }
    case 13:
        regularPoly(5, -90.0);
        break;
    case 14:
        regularPoly(6, -90.0);
        break;
    case 15: { // Arch (rounded top, flat bottom)
        const double arcH = r.width();
        path.moveTo(r.left(), r.bottom());
        path.lineTo(r.left(), r.top() + arcH * 0.5);
        path.arcTo(QRectF(r.left(), r.top(), r.width(), arcH), 180.0, -180.0);
        path.lineTo(r.right(), r.bottom());
        path.closeSubpath();
        break;
    }
    default:
        path.addRect(r);
        break;
    }
    return path;
}

} // namespace obscam
