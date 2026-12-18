#include "obs/BlurRegionFilter.h"

#include "core/Log.h"

#include <QString>
#include <graphics/graphics.h>
#include <obs.h>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "blur-filter";

constexpr const char *kBlurEffectSource = R"EFFECT(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float tex_width;
uniform float tex_height;
uniform float radius;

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

float4 PSBlur(VertInOut v) : TARGET
{
    float2 px = float2(1.0 / max(tex_width, 1.0), 1.0 / max(tex_height, 1.0));
    // Step <= 2.0 texels so hardware linear filtering covers every pixel with zero ring ghosting.
    float step = clamp(radius / 4.0, 0.5, 1.85);
    float invTwoSigmaSq = 1.0 / (2.0 * 2.4 * 2.4);

    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float wSum = 0.0;
    for (int y = -4; y <= 4; ++y) {
        for (int x = -4; x <= 4; ++x) {
            float d2 = float(x * x + y * y);
            float w = exp(-d2 * invTwoSigmaSq);
            sum += image.Sample(linear_clamp, v.uv + float2(float(x), float(y)) * step * px) * w;
            wSum += w;
        }
    }
    return sum / max(wSum, 0.0001);
}

technique Draw
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader  = PSBlur(v);
    }
}
)EFFECT";

struct BlurFilterData {
    obs_source_t *context = nullptr;
    gs_effect_t *effect = nullptr;
    gs_eparam_t *texWidthParam = nullptr;
    gs_eparam_t *texHeightParam = nullptr;
    gs_eparam_t *radiusParam = nullptr;
    float radius = 14.0f;
};

const char *blurGetName(void * /*unused*/)
{
    return "Obscam Region Blur";
}

void blurDefaults(obs_data_t *settings)
{
    obs_data_set_default_double(settings, "radius", 14.0);
}

void blurUpdate(void *data, obs_data_t *settings)
{
    auto *f = static_cast<BlurFilterData *>(data);
    f->radius = static_cast<float>(obs_data_get_double(settings, "radius"));
    if (f->radius < 0.0f) {
        f->radius = 0.0f;
    }
}

void blurDestroy(void *data)
{
    auto *f = static_cast<BlurFilterData *>(data);
    if (!f) {
        return;
    }
    if (f->effect) {
        obs_enter_graphics();
        gs_effect_destroy(f->effect);
        obs_leave_graphics();
    }
    delete f;
}

void *blurCreate(obs_data_t *settings, obs_source_t *context)
{
    auto *f = new BlurFilterData();
    f->context = context;

    char *err = nullptr;
    obs_enter_graphics();
    f->effect = gs_effect_create(kBlurEffectSource, "obscam_region_blur.effect", &err);
    if (f->effect) {
        f->texWidthParam = gs_effect_get_param_by_name(f->effect, "tex_width");
        f->texHeightParam = gs_effect_get_param_by_name(f->effect, "tex_height");
        f->radiusParam = gs_effect_get_param_by_name(f->effect, "radius");
    }
    obs_leave_graphics();

    if (err) {
        if (!f->effect) {
            Log::error(kLogCategory, QStringLiteral("Failed to compile blur shader: %1").arg(QString::fromUtf8(err)));
        }
        bfree(err);
    }

    if (!f->effect) {
        delete f;
        return nullptr;
    }

    blurUpdate(f, settings);
    return f;
}

void blurRender(void *data, gs_effect_t * /*effect*/)
{
    auto *f = static_cast<BlurFilterData *>(data);
    obs_source_t *target = obs_filter_get_target(f->context);
    if (!target || f->radius <= 0.01f) {
        obs_source_skip_video_filter(f->context);
        return;
    }

    const enum gs_color_space preferred[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
    const enum gs_color_space space = obs_source_get_color_space(target, OBS_COUNTOF(preferred), preferred);
    const enum gs_color_format fmt = gs_get_format_from_space(space);

    if (obs_source_process_filter_begin_with_color_space(f->context, fmt, space, OBS_ALLOW_DIRECT_RENDERING)) {
        const float w = static_cast<float>(obs_source_get_width(target));
        const float h = static_cast<float>(obs_source_get_height(target));
        gs_effect_set_float(f->texWidthParam, w);
        gs_effect_set_float(f->texHeightParam, h);
        gs_effect_set_float(f->radiusParam, f->radius);

        gs_blend_state_push();
        gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
        obs_source_process_filter_end(f->context, f->effect, 0, 0);
        gs_blend_state_pop();
    }
}

enum gs_color_space blurGetColorSpace(void *data, size_t /*count*/, const enum gs_color_space * /*preferred*/)
{
    auto *f = static_cast<BlurFilterData *>(data);
    const enum gs_color_space potential[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
    return obs_source_get_color_space(obs_filter_get_target(f->context), OBS_COUNTOF(potential), potential);
}

} // namespace

void BlurRegionFilter::registerFilter()
{
    obs_source_info info{};
    info.id = kFilterId;
    info.type = OBS_SOURCE_TYPE_FILTER;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
    info.get_name = blurGetName;
    info.create = blurCreate;
    info.destroy = blurDestroy;
    info.update = blurUpdate;
    info.get_defaults = blurDefaults;
    info.video_render = blurRender;
    info.video_get_color_space = blurGetColorSpace;
    obs_register_source_s(&info, sizeof(info));
}

} // namespace obscam
