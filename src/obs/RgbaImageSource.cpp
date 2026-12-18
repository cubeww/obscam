#include "obs/RgbaImageSource.h"

#include <QHash>
#include <atomic>
#include <cstdint>
#include <mutex>

#include <graphics/graphics.h>

namespace obscam {
namespace {

struct RgbaSourceData {
    obs_source_t *context = nullptr;
    gs_texture_t *texture = nullptr;
    uint32_t texWidth = 0;
    uint32_t texHeight = 0;

    std::mutex mutex;
    QImage pending;
    uint64_t pendingGen = 0;
    uint64_t uploadedGen = 0;

    std::atomic<uint32_t> width{0};
    std::atomic<uint32_t> height{0};
};

std::mutex &registryMutex()
{
    static std::mutex m;
    return m;
}

QHash<obs_source_t *, RgbaSourceData *> &registry()
{
    static QHash<obs_source_t *, RgbaSourceData *> r;
    return r;
}

const char *rgbaGetName(void * /*unused*/)
{
    return "Obscam RGBA Overlay";
}

void *rgbaCreate(obs_data_t * /*settings*/, obs_source_t *context)
{
    auto *d = new RgbaSourceData();
    d->context = context;
    std::lock_guard<std::mutex> lock(registryMutex());
    registry().insert(context, d);
    return d;
}

void rgbaDestroy(void *data)
{
    auto *d = static_cast<RgbaSourceData *>(data);
    if (!d) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(registryMutex());
        registry().remove(d->context);
    }
    if (d->texture) {
        obs_enter_graphics();
        gs_texture_destroy(d->texture);
        obs_leave_graphics();
    }
    delete d;
}

uint32_t rgbaGetWidth(void *data)
{
    auto *d = static_cast<RgbaSourceData *>(data);
    return d ? d->width.load(std::memory_order_relaxed) : 0;
}

uint32_t rgbaGetHeight(void *data)
{
    auto *d = static_cast<RgbaSourceData *>(data);
    return d ? d->height.load(std::memory_order_relaxed) : 0;
}

void rgbaRender(void *data, gs_effect_t * /*effect*/)
{
    auto *d = static_cast<RgbaSourceData *>(data);
    if (!d) {
        return;
    }

    bool needUpload = false;
    QImage frame;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        if (d->pendingGen != d->uploadedGen) {
            frame = std::move(d->pending);
            d->uploadedGen = d->pendingGen;
            needUpload = true;
        }
    }

    if (needUpload) {
        if (frame.isNull() || frame.width() <= 0 || frame.height() <= 0) {
            if (d->texture) {
                gs_texture_destroy(d->texture);
                d->texture = nullptr;
                d->texWidth = 0;
                d->texHeight = 0;
            }
            return;
        }
        const uint32_t w = static_cast<uint32_t>(frame.width());
        const uint32_t h = static_cast<uint32_t>(frame.height());
        const uint8_t *bits = frame.constBits();
        if (!d->texture || d->texWidth != w || d->texHeight != h) {
            if (d->texture) {
                gs_texture_destroy(d->texture);
            }
            d->texture = gs_texture_create(w, h, GS_BGRA, 1, &bits, GS_DYNAMIC);
            d->texWidth = w;
            d->texHeight = h;
        } else {
            gs_texture_set_image(d->texture, bits, static_cast<uint32_t>(frame.bytesPerLine()), false);
        }
    }

    if (!d->texture) {
        return;
    }

    gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT);
    if (!def) {
        return;
    }
    gs_eparam_t *imgParam = gs_effect_get_param_by_name(def, "image");
    gs_effect_set_texture_srgb(imgParam, d->texture);

    gs_blend_state_push();
    gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
    while (gs_effect_loop(def, "Draw")) {
        gs_draw_sprite(d->texture, 0, d->texWidth, d->texHeight);
    }
    gs_blend_state_pop();
}

enum gs_color_space rgbaGetColorSpace(void * /*data*/, size_t /*count*/, const enum gs_color_space * /*preferred*/)
{
    return GS_CS_SRGB;
}

} // namespace

void RgbaImageSource::registerSource()
{
    obs_source_info info{};
    info.id = kSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
    info.get_name = rgbaGetName;
    info.create = rgbaCreate;
    info.destroy = rgbaDestroy;
    info.get_width = rgbaGetWidth;
    info.get_height = rgbaGetHeight;
    info.video_render = rgbaRender;
    info.video_get_color_space = rgbaGetColorSpace;
    obs_register_source_s(&info, sizeof(info));
}

void RgbaImageSource::submitImage(obs_source_t *source, const QImage &image)
{
    if (!source) {
        return;
    }
    QImage converted;
    if (!image.isNull() && image.width() > 0 && image.height() > 0) {
        // Little-endian Format_ARGB32 stores bytes as B,G,R,A matching GS_BGRA.
        converted = (image.format() == QImage::Format_ARGB32)
                        ? image.copy()
                        : image.convertToFormat(QImage::Format_ARGB32);
    }
    std::lock_guard<std::mutex> regLock(registryMutex());
    RgbaSourceData *d = registry().value(source, nullptr);
    if (!d) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        d->width.store(converted.isNull() ? 0u : static_cast<uint32_t>(converted.width()), std::memory_order_relaxed);
        d->height.store(converted.isNull() ? 0u : static_cast<uint32_t>(converted.height()), std::memory_order_relaxed);
        d->pending = std::move(converted);
        ++d->pendingGen;
    }
}

namespace {

struct MirrorData {
    obs_source_t *context = nullptr;
    std::mutex mutex;
    obs_weak_source_t *targetWeak = nullptr;
};

std::mutex &mirrorRegMutex()
{
    static std::mutex m;
    return m;
}

QHash<obs_source_t *, MirrorData *> &mirrorRegistry()
{
    static QHash<obs_source_t *, MirrorData *> r;
    return r;
}

void releaseMirrorTarget(MirrorData *d)
{
    if (!d->targetWeak) {
        return;
    }
    if (obs_initialized()) {
        if (obs_source_t *src = obs_weak_source_get_source(d->targetWeak)) {
            obs_source_dec_showing(src);
            obs_source_release(src);
        }
    }
    obs_weak_source_release(d->targetWeak);
    d->targetWeak = nullptr;
}

const char *mirrorGetName(void *) { return "Obscam Source Mirror"; }

void *mirrorCreate(obs_data_t *, obs_source_t *context)
{
    auto *d = new MirrorData();
    d->context = context;
    std::lock_guard<std::mutex> lock(mirrorRegMutex());
    mirrorRegistry().insert(context, d);
    return d;
}

void mirrorDestroy(void *data)
{
    auto *d = static_cast<MirrorData *>(data);
    if (!d) return;
    {
        std::lock_guard<std::mutex> lock(mirrorRegMutex());
        mirrorRegistry().remove(d->context);
    }
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        releaseMirrorTarget(d);
    }
    delete d;
}

uint32_t mirrorGetWidth(void *data)
{
    auto *d = static_cast<MirrorData *>(data);
    if (!d || !obs_initialized()) return 0;
    obs_source_t *src = nullptr;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        if (d->targetWeak) src = obs_weak_source_get_source(d->targetWeak);
    }
    if (!src) return 0;
    const uint32_t w = obs_source_get_width(src);
    obs_source_release(src);
    return w;
}

uint32_t mirrorGetHeight(void *data)
{
    auto *d = static_cast<MirrorData *>(data);
    if (!d || !obs_initialized()) return 0;
    obs_source_t *src = nullptr;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        if (d->targetWeak) src = obs_weak_source_get_source(d->targetWeak);
    }
    if (!src) return 0;
    const uint32_t h = obs_source_get_height(src);
    obs_source_release(src);
    return h;
}

void mirrorRender(void *data, gs_effect_t *)
{
    auto *d = static_cast<MirrorData *>(data);
    if (!d || !obs_initialized()) return;
    obs_source_t *src = nullptr;
    {
        std::lock_guard<std::mutex> lock(d->mutex);
        if (d->targetWeak) src = obs_weak_source_get_source(d->targetWeak);
    }
    if (!src) return;
    if (obs_source_get_width(src) > 0 && obs_source_get_height(src) > 0) {
        obs_source_video_render(src);
    }
    obs_source_release(src);
}

enum gs_color_space mirrorGetColorSpace(void *, size_t, const enum gs_color_space *)
{
    return GS_CS_SRGB;
}

} // namespace

void SourceMirror::registerSource()
{
    obs_source_info info{};
    info.id = kSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
    info.get_name = mirrorGetName;
    info.create = mirrorCreate;
    info.destroy = mirrorDestroy;
    info.get_width = mirrorGetWidth;
    info.get_height = mirrorGetHeight;
    info.video_render = mirrorRender;
    info.video_get_color_space = mirrorGetColorSpace;
    obs_register_source_s(&info, sizeof(info));
}

void SourceMirror::setTarget(obs_source_t *mirror, obs_source_t *target)
{
    if (!mirror) return;
    std::lock_guard<std::mutex> regLock(mirrorRegMutex());
    MirrorData *d = mirrorRegistry().value(mirror, nullptr);
    if (!d) return;
    std::lock_guard<std::mutex> lock(d->mutex);
    releaseMirrorTarget(d);
    if (target && obs_initialized()) {
        obs_source_inc_showing(target);
        d->targetWeak = obs_source_get_weak_source(target);
    }
}

} // namespace obscam
