#include "obs/MouseFxSource.h"

#include "core/Log.h"

#include <QHash>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include <graphics/graphics.h>
#include <graphics/vec4.h>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#ifndef DWMWA_EXTENDED_FRAME_BOUNDS
#define DWMWA_EXTENDED_FRAME_BOUNDS 9
#endif
#endif

namespace obscam {
namespace {

constexpr const char *kLogCategory = "mouse-fx";
constexpr double kRippleDurationMs = 420.0;
constexpr size_t kMaxActiveRipples = 16;
constexpr uint32_t kClickQueueCap = 64; // power of two
constexpr uint32_t kClickQueueMask = kClickQueueCap - 1u;

constexpr const char *kMouseFxEffectSource = R"EFFECT(
uniform float4x4 ViewProj;
uniform float4 color;
uniform float outer_radius;
uniform float inner_radius;
uniform float half_size;

struct VertInOut {
    float4 pos : POSITION;
    float2 uv  : TEXCOORD0;
};

VertInOut VSMouseFx(VertInOut v)
{
    VertInOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv  = v.uv;
    return o;
}

float4 PSMouseFx(VertInOut v) : TARGET
{
    float2 p = (v.uv - float2(0.5, 0.5)) * (2.0 * half_size);
    float d = length(p);
    float outerAlpha = 1.0 - smoothstep(outer_radius - 0.75, outer_radius + 0.75, d);
    float innerAlpha = (inner_radius > 0.001)
        ? smoothstep(inner_radius - 0.75, inner_radius + 0.75, d)
        : 1.0;
    return float4(color.rgb, color.a * outerAlpha * innerAlpha);
}

technique Draw
{
    pass
    {
        vertex_shader = VSMouseFx(v);
        pixel_shader  = PSMouseFx(v);
    }
}
)EFFECT";

struct RawClick {
    int button = 0;
    int physX = 0;
    int physY = 0;
    int64_t timeNs = 0;
};

struct ClickRingBuffer {
    std::array<RawClick, kClickQueueCap> entries{};
    std::atomic<uint32_t> writeIdx{0};
    std::atomic<uint32_t> readIdx{0};

    void push(const RawClick &ev)
    {
        const uint32_t w = writeIdx.load(std::memory_order_relaxed);
        const uint32_t next = (w + 1u) & kClickQueueMask;
        if (next == readIdx.load(std::memory_order_acquire)) {
            return; // full; drop rather than block WH_MOUSE_LL
        }
        entries[w] = ev;
        writeIdx.store(next, std::memory_order_release);
    }

    bool pop(RawClick *out)
    {
        const uint32_t r = readIdx.load(std::memory_order_relaxed);
        if (r == writeIdx.load(std::memory_order_acquire)) {
            return false;
        }
        *out = entries[r];
        readIdx.store((r + 1u) & kClickQueueMask, std::memory_order_release);
        return true;
    }

    void discardAll()
    {
        const uint32_t w = writeIdx.load(std::memory_order_acquire);
        readIdx.store(w, std::memory_order_release);
    }
};

ClickRingBuffer &clickQueue()
{
    static ClickRingBuffer q;
    return q;
}

inline uint64_t packI32Pair(int32_t a, int32_t b)
{
    return (static_cast<uint64_t>(static_cast<uint32_t>(a)) << 32)
           | static_cast<uint64_t>(static_cast<uint32_t>(b));
}

inline void unpackI32Pair(uint64_t v, int32_t *a, int32_t *b)
{
    *a = static_cast<int32_t>(static_cast<uint32_t>(v >> 32));
    *b = static_cast<int32_t>(static_cast<uint32_t>(v & 0xffffffffu));
}

inline uint32_t colorToRgba(const QColor &c, int alphaOverride = -1)
{
    const uint32_t r = static_cast<uint32_t>(std::clamp(c.red(), 0, 255));
    const uint32_t g = static_cast<uint32_t>(std::clamp(c.green(), 0, 255));
    const uint32_t b = static_cast<uint32_t>(std::clamp(c.blue(), 0, 255));
    const uint32_t a = static_cast<uint32_t>(std::clamp(alphaOverride >= 0 ? alphaOverride : c.alpha(), 0, 255));
    return r | (g << 8) | (b << 16) | (a << 24);
}

struct CachedCursorTex {
    uint32_t cx = 0;
    uint32_t cy = 0;
    gs_texture_t *texture = nullptr;
};

struct ActiveRipple {
    int button = 0;
    int physX = 0;
    int physY = 0;
    int64_t timeNs = 0;
};

struct MouseFxData {
    obs_source_t *context = nullptr;

    // Graphics-thread resources
    gs_effect_t *effect = nullptr;
    gs_eparam_t *colorParam = nullptr;
    gs_eparam_t *outerRadiusParam = nullptr;
    gs_eparam_t *innerRadiusParam = nullptr;
    gs_eparam_t *halfSizeParam = nullptr;

    std::vector<CachedCursorTex> cursorCache;
    gs_texture_t *cursorTex = nullptr;
    uint32_t cursorTexW = 0;
    uint32_t cursorTexH = 0;
    int cursorHotX = 0;
    int cursorHotY = 0;
    bool cursorMono = false;
    bool cursorTexValid = false;
#ifdef _WIN32
    HCURSOR uploadedCursor = nullptr;
    HCURSOR sampledCursor = nullptr;
#endif

    // Cross-thread config written on UI thread, read in video_tick
    std::mutex cfgMutex;
    MouseFxConfig pendingCfg;
    std::atomic<uint64_t> cfgGen{0};
    uint64_t appliedCfgGen = 0;
    std::atomic<uint64_t> clearRipplesGen{0};
    uint64_t appliedClearGen = 0;

    std::atomic<uint64_t> packedOrigin{0};
    std::atomic<uint64_t> packedCanvas{packI32Pair(1920, 1080)};

    // Video-thread working state (touched exclusively in video_tick / video_render)
    MouseFxConfig cfg;
    std::vector<ActiveRipple> ripples;
    int64_t frameTimeNs = 0;
    int originX = 0;
    int originY = 0;
    int cursorPhysX = 0;
    int cursorPhysY = 0;
    bool cursorSampled = false;
    bool cursorShowing = false;
    bool cursorOverTarget = true;
};

std::mutex &registryMutex()
{
    static std::mutex m;
    return m;
}

QHash<obs_source_t *, MouseFxData *> &registry()
{
    static QHash<obs_source_t *, MouseFxData *> r;
    return r;
}

#ifdef _WIN32
bool readBitmapBytes(HBITMAP hbmp, BITMAP *bmp, std::vector<uint8_t> *out)
{
    if (!hbmp || GetObjectW(hbmp, sizeof(*bmp), bmp) == 0) {
        return false;
    }
    const long h = std::abs(bmp->bmHeight);
    if (bmp->bmWidth <= 0 || h <= 0 || bmp->bmWidthBytes <= 0) {
        return false;
    }
    const size_t size = static_cast<size_t>(h) * static_cast<size_t>(bmp->bmWidthBytes);
    out->resize(size);
    return GetBitmapBits(hbmp, static_cast<LONG>(size), out->data()) == static_cast<LONG>(size);
}

inline uint8_t maskBitToAlpha(const uint8_t *data, size_t pixel, bool invert)
{
    const bool bit = ((data[pixel >> 3] >> (7u - (pixel & 7u))) & 1u) != 0u;
    if (invert) {
        return bit ? 0xffu : 0x00u;
    }
    return bit ? 0x00u : 0xffu;
}

bool decodeColorCursor(const ICONINFO &ii, uint32_t *wOut, uint32_t *hOut, std::vector<uint8_t> *bgra)
{
    BITMAP bmpColor{};
    std::vector<uint8_t> rawColor;
    if (!readBitmapBytes(ii.hbmColor, &bmpColor, &rawColor) || bmpColor.bmBitsPixel < 32) {
        return false;
    }
    const uint32_t w = static_cast<uint32_t>(bmpColor.bmWidth);
    const uint32_t h = static_cast<uint32_t>(std::abs(bmpColor.bmHeight));
    const size_t stride = static_cast<size_t>(bmpColor.bmWidthBytes);
    bgra->resize(static_cast<size_t>(w) * h * 4u);
    for (uint32_t y = 0; y < h; ++y) {
        std::memcpy(bgra->data() + static_cast<size_t>(y) * w * 4u,
                    rawColor.data() + static_cast<size_t>(y) * stride,
                    static_cast<size_t>(w) * 4u);
    }

    BITMAP bmpMask{};
    std::vector<uint8_t> rawMask;
    if (readBitmapBytes(ii.hbmMask, &bmpMask, &rawMask)
        && static_cast<uint32_t>(bmpMask.bmWidth) == w
        && static_cast<uint32_t>(std::abs(bmpMask.bmHeight)) == h) {
        bool hasAlpha = false;
        const size_t pixels = static_cast<size_t>(w) * h;
        for (size_t i = 0; i < pixels; ++i) {
            if ((*bgra)[i * 4u + 3u] != 0u) {
                hasAlpha = true;
                break;
            }
        }
        if (!hasAlpha) {
            const size_t maskRowBits = static_cast<size_t>(bmpMask.bmWidthBytes) * 8u;
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    const size_t bitIdx = static_cast<size_t>(y) * maskRowBits + x;
                    (*bgra)[(static_cast<size_t>(y) * w + x) * 4u + 3u] = maskBitToAlpha(rawMask.data(), bitIdx, false);
                }
            }
        }
    }

    *wOut = w;
    *hOut = h;
    return true;
}

bool decodeMonoCursor(const ICONINFO &ii, uint32_t *wOut, uint32_t *hOut, std::vector<uint8_t> *bgra)
{
    BITMAP bmp{};
    std::vector<uint8_t> rawMask;
    if (!readBitmapBytes(ii.hbmMask, &bmp, &rawMask)) {
        return false;
    }
    const uint32_t w = static_cast<uint32_t>(bmp.bmWidth);
    const uint32_t fullH = static_cast<uint32_t>(std::abs(bmp.bmHeight));
    const uint32_t h = fullH / 2u;
    if (w == 0 || h == 0) {
        return false;
    }
    const size_t rowBytes = static_cast<size_t>(bmp.bmWidthBytes);
    const size_t xorOffset = rowBytes * h;
    bgra->assign(static_cast<size_t>(w) * h * 4u, 0u);

    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const size_t bitIdx = static_cast<size_t>(y) * rowBytes * 8u + x;
            const bool andBit = maskBitToAlpha(rawMask.data(), bitIdx, true) != 0u;
            const bool xorBit = maskBitToAlpha(rawMask.data() + xorOffset, bitIdx, true) != 0u;
            uint32_t px = 0u;
            if (!andBit) {
                px = xorBit ? 0x00ffffffu : 0xff000000u; // always white / always black
            } else {
                px = xorBit ? 0xffffffffu : 0x00000000u; // inverted / transparent
            }
            std::memcpy(bgra->data() + (static_cast<size_t>(y) * w + x) * 4u, &px, 4u);
        }
    }

    *wOut = w;
    *hOut = h;
    return true;
}

gs_texture_t *acquireCachedCursorTex(MouseFxData *d, uint32_t cx, uint32_t cy)
{
    for (const auto &entry : d->cursorCache) {
        if (entry.cx == cx && entry.cy == cy) {
            return entry.texture;
        }
    }
    gs_texture_t *tex = gs_texture_create(cx, cy, GS_BGRA, 1, nullptr, GS_DYNAMIC);
    if (tex) {
        d->cursorCache.push_back(CachedCursorTex{cx, cy, tex});
    }
    return tex;
}

void ensureCursorTextureUploaded(MouseFxData *d)
{
    if (!d->sampledCursor) {
        d->uploadedCursor = nullptr;
        d->cursorTexValid = false;
        return;
    }
    if (d->sampledCursor == d->uploadedCursor && d->cursorTexValid) {
        return;
    }
    d->uploadedCursor = d->sampledCursor;
    d->cursorTexValid = false;

    HICON icon = CopyIcon(d->sampledCursor);
    if (!icon) {
        return;
    }
    ICONINFO ii{};
    const BOOL gotInfo = GetIconInfo(icon, &ii);
    DestroyIcon(icon);
    if (!gotInfo) {
        return;
    }

    uint32_t w = 0;
    uint32_t h = 0;
    bool mono = false;
    std::vector<uint8_t> bgra;
    bool ok = false;
    if (ii.hbmColor) {
        ok = decodeColorCursor(ii, &w, &h, &bgra);
    }
    if (!ok) {
        mono = true;
        ok = decodeMonoCursor(ii, &w, &h, &bgra);
    }

    const int hotX = static_cast<int>(ii.xHotspot);
    const int hotY = static_cast<int>(ii.yHotspot);
    if (ii.hbmColor) {
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) {
        DeleteObject(ii.hbmMask);
    }
    if (!ok || w == 0 || h == 0) {
        return;
    }

    gs_texture_t *tex = acquireCachedCursorTex(d, w, h);
    if (!tex) {
        return;
    }
    gs_texture_set_image(tex, bgra.data(), w * 4u, false);
    d->cursorTex = tex;
    d->cursorTexW = w;
    d->cursorTexH = h;
    d->cursorHotX = hotX;
    d->cursorHotY = hotY;
    d->cursorMono = mono;
    d->cursorTexValid = true;
}
#endif

void drawSdfCircle(MouseFxData *d, float cx, float cy, float outerR, float innerR, uint32_t rgba, bool linearSrgb)
{
    if (!d->effect || outerR <= 0.1f) {
        return;
    }
    const float halfSize = outerR + 2.0f;
    const float quadSize = halfSize * 2.0f;

    vec4 col{};
    if (linearSrgb) {
        vec4_from_rgba_srgb(&col, rgba);
    } else {
        vec4_from_rgba(&col, rgba);
    }

    gs_effect_set_vec4(d->colorParam, &col);
    gs_effect_set_float(d->outerRadiusParam, outerR);
    gs_effect_set_float(d->innerRadiusParam, innerR);
    gs_effect_set_float(d->halfSizeParam, halfSize);

    gs_matrix_push();
    gs_matrix_translate3f(cx - halfSize, cy - halfSize, 0.0f);
    while (gs_effect_loop(d->effect, "Draw")) {
        gs_draw_quadf(nullptr, 0, quadSize, quadSize);
    }
    gs_matrix_pop();
}

const char *mouseFxGetName(void * /*unused*/)
{
    return "Obscam Mouse Effects";
}

void *mouseFxCreate(obs_data_t * /*settings*/, obs_source_t *context)
{
    auto *d = new MouseFxData();
    d->context = context;
    d->ripples.reserve(kMaxActiveRipples);

    char *err = nullptr;
    obs_enter_graphics();
    d->effect = gs_effect_create(kMouseFxEffectSource, "obscam_mouse_fx.effect", &err);
    if (d->effect) {
        d->colorParam = gs_effect_get_param_by_name(d->effect, "color");
        d->outerRadiusParam = gs_effect_get_param_by_name(d->effect, "outer_radius");
        d->innerRadiusParam = gs_effect_get_param_by_name(d->effect, "inner_radius");
        d->halfSizeParam = gs_effect_get_param_by_name(d->effect, "half_size");
    }
    obs_leave_graphics();

    if (err) {
        if (!d->effect) {
            Log::error(kLogCategory, QStringLiteral("Failed to compile mouse-fx shader: %1").arg(QString::fromUtf8(err)));
        }
        bfree(err);
    }

    std::lock_guard<std::mutex> lock(registryMutex());
    registry().insert(context, d);
    return d;
}

void mouseFxDestroy(void *data)
{
    auto *d = static_cast<MouseFxData *>(data);
    if (!d) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(registryMutex());
        registry().remove(d->context);
    }
    if (d->effect || !d->cursorCache.empty()) {
        obs_enter_graphics();
        if (d->effect) {
            gs_effect_destroy(d->effect);
            d->effect = nullptr;
        }
        for (auto &entry : d->cursorCache) {
            if (entry.texture) {
                gs_texture_destroy(entry.texture);
            }
        }
        d->cursorCache.clear();
        d->cursorTex = nullptr;
        obs_leave_graphics();
    }
    delete d;
}

uint32_t mouseFxGetWidth(void *data)
{
    auto *d = static_cast<MouseFxData *>(data);
    if (!d) {
        return 0;
    }
    int32_t w = 0;
    int32_t h = 0;
    unpackI32Pair(d->packedCanvas.load(std::memory_order_relaxed), &w, &h);
    return w > 0 ? static_cast<uint32_t>(w) : 0u;
}

uint32_t mouseFxGetHeight(void *data)
{
    auto *d = static_cast<MouseFxData *>(data);
    if (!d) {
        return 0;
    }
    int32_t w = 0;
    int32_t h = 0;
    unpackI32Pair(d->packedCanvas.load(std::memory_order_relaxed), &w, &h);
    return h > 0 ? static_cast<uint32_t>(h) : 0u;
}

void mouseFxTick(void *data, float /*seconds*/)
{
    auto *d = static_cast<MouseFxData *>(data);
    if (!d) {
        return;
    }

    const uint64_t gen = d->cfgGen.load(std::memory_order_acquire);
    if (gen != d->appliedCfgGen) {
        std::lock_guard<std::mutex> lock(d->cfgMutex);
        d->cfg = d->pendingCfg;
        d->appliedCfgGen = d->cfgGen.load(std::memory_order_relaxed);
    }

    const uint64_t clr = d->clearRipplesGen.load(std::memory_order_acquire);
    if (clr != d->appliedClearGen) {
        d->ripples.clear();
        clickQueue().discardAll();
        d->appliedClearGen = clr;
    }

    if (!d->cfg.active || (!d->cfg.addHighlight && !d->cfg.addClicks && !d->cfg.showCursor)) {
        d->ripples.clear();
        clickQueue().discardAll();
        d->cursorSampled = false;
        d->cursorShowing = false;
        return;
    }

    d->frameTimeNs = MouseFxSource::monotonicNowNs();

    int32_t ox = 0;
    int32_t oy = 0;
    unpackI32Pair(d->packedOrigin.load(std::memory_order_relaxed), &ox, &oy);
    d->originX = ox;
    d->originY = oy;
    d->cursorOverTarget = true;

#ifdef _WIN32
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (GetCursorInfo(&ci)) {
        d->cursorPhysX = ci.ptScreenPos.x;
        d->cursorPhysY = ci.ptScreenPos.y;
        d->cursorShowing = (ci.flags & CURSOR_SHOWING) != 0;
        d->sampledCursor = d->cursorShowing ? ci.hCursor : nullptr;
        d->cursorSampled = true;
    } else {
        d->cursorSampled = false;
        d->cursorShowing = false;
        d->sampledCursor = nullptr;
    }

    if (d->cfg.targetHwnd != 0) {
        HWND hwnd = reinterpret_cast<HWND>(d->cfg.targetHwnd);
        if (!IsWindow(hwnd) || IsIconic(hwnd)) {
            d->cursorOverTarget = false;
        } else {
            RECT r{};
            if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))
                && r.right > r.left && r.bottom > r.top) {
                d->originX = r.left;
                d->originY = r.top;
            } else if (GetWindowRect(hwnd, &r) && r.right > r.left && r.bottom > r.top) {
                d->originX = r.left;
                d->originY = r.top;
            }
            if (d->cursorSampled) {
                POINT pt{d->cursorPhysX, d->cursorPhysY};
                HWND under = WindowFromPoint(pt);
                HWND root = under ? GetAncestor(under, GA_ROOT) : nullptr;
                d->cursorOverTarget = (root == hwnd) || (root != nullptr && GetWindow(root, GW_OWNER) == hwnd);
            }
        }
    }
#endif

    if (d->cfg.addClicks) {
        RawClick raw{};
        while (clickQueue().pop(&raw)) {
            if (d->cfg.targetHwnd != 0) {
                // Only spawn ripples when the click actually landed inside the target window.
#ifdef _WIN32
                HWND hwnd = reinterpret_cast<HWND>(d->cfg.targetHwnd);
                if (!IsWindow(hwnd) || IsIconic(hwnd)) {
                    continue;
                }
                POINT pt{raw.physX, raw.physY};
                HWND under = WindowFromPoint(pt);
                HWND root = under ? GetAncestor(under, GA_ROOT) : nullptr;
                if (root != hwnd && !(root != nullptr && GetWindow(root, GW_OWNER) == hwnd)) {
                    continue;
                }
#endif
            }
            d->ripples.push_back(ActiveRipple{raw.button, raw.physX, raw.physY, raw.timeNs});
            if (d->ripples.size() > kMaxActiveRipples) {
                d->ripples.erase(d->ripples.begin());
            }
        }
    } else {
        d->ripples.clear();
        clickQueue().discardAll();
    }

    const int64_t expireNs = static_cast<int64_t>(kRippleDurationMs * 1e6);
    for (size_t i = d->ripples.size(); i > 0; --i) {
        if (d->frameTimeNs - d->ripples[i - 1].timeNs >= expireNs) {
            d->ripples.erase(d->ripples.begin() + static_cast<std::ptrdiff_t>(i - 1));
        }
    }
}

void mouseFxRender(void *data, gs_effect_t * /*effect*/)
{
    auto *d = static_cast<MouseFxData *>(data);
    if (!d || !d->cfg.active) {
        return;
    }

    const float curX = static_cast<float>(d->cursorPhysX - d->originX);
    const float curY = static_cast<float>(d->cursorPhysY - d->originY);
    const bool drawHalo = d->cfg.addHighlight && d->cursorSampled && d->cursorOverTarget;
    const bool drawCursor = d->cfg.showCursor && d->cursorSampled && d->cursorShowing && d->cursorOverTarget;
    const bool drawRipples = d->cfg.addClicks && !d->ripples.empty();
    if (!drawHalo && !drawCursor && !drawRipples) {
        return;
    }

    // 1. Highlight halo + click ripples (analytic SDF quads with linear-sRGB alpha blending).
    if ((drawHalo || drawRipples) && d->effect) {
        const bool prevSrgb = gs_framebuffer_srgb_enabled();
        const bool linearSrgb = true;
        gs_enable_framebuffer_srgb(linearSrgb);
        gs_blend_state_push();
        gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA,
                                   GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

        if (drawHalo) {
            const float haloR = 24.0f * (static_cast<float>(std::clamp(d->cfg.highlightSizePct, 50, 300)) / 100.0f);
            const int alpha = std::clamp(static_cast<int>(std::lround(d->cfg.highlightOpacityPct * 255.0 / 100.0)), 10, 255);
            drawSdfCircle(d, curX, curY, haloR, 0.0f, colorToRgba(d->cfg.highlightColor, alpha), linearSrgb);
        }

        if (drawRipples) {
            const float clickMaxR = 34.0f * (static_cast<float>(std::clamp(d->cfg.clickSizePct, 50, 300)) / 100.0f);
            for (const auto &rp : d->ripples) {
                const double ageMs = static_cast<double>(std::max<int64_t>(0, d->frameTimeNs - rp.timeNs)) * 1e-6;
                const double t = std::clamp(ageMs / kRippleDurationMs, 0.0, 1.0);
                const double ease = 1.0 - (1.0 - t) * (1.0 - t);
                const QColor &baseCol = (rp.button == 1) ? d->cfg.rightClickColor : d->cfg.leftClickColor;
                const int alpha = std::clamp(static_cast<int>(std::lround((1.0 - t) * 235.0)), 0, 235);
                if (alpha <= 0) {
                    continue;
                }
                const float rx = static_cast<float>(rp.physX - d->originX);
                const float ry = static_cast<float>(rp.physY - d->originY);
                const float rOuter = static_cast<float>(6.0 + (clickMaxR - 6.0) * ease);
                const float stroke = static_cast<float>(std::max(1.5, 3.2 * (1.0 - t * 0.4)));
                drawSdfCircle(d, rx, ry, rOuter + stroke * 0.5f, std::max(0.0f, rOuter - stroke * 0.5f),
                              colorToRgba(baseCol, alpha), linearSrgb);
                if (ease > 0.2) {
                    const float rInner = rOuter * 0.62f;
                    drawSdfCircle(d, rx, ry, rInner + 0.9f, std::max(0.0f, rInner - 0.9f),
                                  colorToRgba(baseCol, alpha / 2), linearSrgb);
                }
            }
        }

        gs_blend_state_pop();
        gs_enable_framebuffer_srgb(prevSrgb);
    }

    // 2. Real OS cursor drawn crisp on top of the halo and ripples at the exact same sampled position.
#ifdef _WIN32
    if (drawCursor) {
        ensureCursorTextureUploaded(d);
        if (d->cursorTexValid && d->cursorTex && d->cursorTexW > 0 && d->cursorTexH > 0) {
            gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT);
            if (def) {
                const float scale = static_cast<float>(std::clamp(d->cfg.cursorSizePct, 50, 300)) / 100.0f;
                const float drawX = curX - static_cast<float>(d->cursorHotX) * scale;
                const float drawY = curY - static_cast<float>(d->cursorHotY) * scale;
                const float drawW = static_cast<float>(d->cursorTexW) * scale;
                const float drawH = static_cast<float>(d->cursorTexH) * scale;

                const bool prevSrgb = gs_framebuffer_srgb_enabled();
                gs_enable_framebuffer_srgb(true);
                gs_eparam_t *imgParam = gs_effect_get_param_by_name(def, "image");
                gs_effect_set_texture_srgb(imgParam, d->cursorTex);

                gs_blend_state_push();
                const enum gs_blend_type srcBlend = d->cursorMono ? GS_BLEND_INVDSTCOLOR : GS_BLEND_SRCALPHA;
                gs_blend_function_separate(srcBlend, GS_BLEND_INVSRCALPHA,
                                           GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
                gs_matrix_push();
                gs_matrix_translate3f(drawX, drawY, 0.0f);
                while (gs_effect_loop(def, "Draw")) {
                    gs_draw_quadf(d->cursorTex, 0, drawW, drawH);
                }
                gs_matrix_pop();
                gs_blend_state_pop();
                gs_enable_framebuffer_srgb(prevSrgb);
            }
        }
    }
#endif
}

enum gs_color_space mouseFxGetColorSpace(void * /*data*/, size_t /*count*/, const enum gs_color_space * /*preferred*/)
{
    return GS_CS_SRGB;
}

} // namespace

void MouseFxSource::registerSource()
{
    obs_source_info info{};
    info.id = kSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
    info.get_name = mouseFxGetName;
    info.create = mouseFxCreate;
    info.destroy = mouseFxDestroy;
    info.get_width = mouseFxGetWidth;
    info.get_height = mouseFxGetHeight;
    info.video_tick = mouseFxTick;
    info.video_render = mouseFxRender;
    info.video_get_color_space = mouseFxGetColorSpace;
    obs_register_source_s(&info, sizeof(info));
}

void MouseFxSource::applyConfig(obs_source_t *source, const MouseFxConfig &cfg)
{
    if (!source) {
        return;
    }
    std::lock_guard<std::mutex> regLock(registryMutex());
    MouseFxData *d = registry().value(source, nullptr);
    if (!d) {
        return;
    }
    d->packedOrigin.store(packI32Pair(cfg.origin.x(), cfg.origin.y()), std::memory_order_relaxed);
    d->packedCanvas.store(packI32Pair(std::max(1, cfg.canvasSize.width()), std::max(1, cfg.canvasSize.height())),
                          std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(d->cfgMutex);
        d->pendingCfg = cfg;
        d->cfgGen.fetch_add(1u, std::memory_order_release);
    }
}

void MouseFxSource::setOrigin(obs_source_t *source, int physX, int physY)
{
    if (!source) {
        return;
    }
    std::lock_guard<std::mutex> regLock(registryMutex());
    MouseFxData *d = registry().value(source, nullptr);
    if (!d) {
        return;
    }
    d->packedOrigin.store(packI32Pair(physX, physY), std::memory_order_relaxed);
}

void MouseFxSource::setCanvasSize(obs_source_t *source, int width, int height)
{
    if (!source) {
        return;
    }
    std::lock_guard<std::mutex> regLock(registryMutex());
    MouseFxData *d = registry().value(source, nullptr);
    if (!d) {
        return;
    }
    d->packedCanvas.store(packI32Pair(std::max(1, width), std::max(1, height)), std::memory_order_relaxed);
}

void MouseFxSource::clearRipples(obs_source_t *source)
{
    clickQueue().discardAll();
    if (!source) {
        return;
    }
    std::lock_guard<std::mutex> regLock(registryMutex());
    MouseFxData *d = registry().value(source, nullptr);
    if (!d) {
        return;
    }
    d->clearRipplesGen.fetch_add(1u, std::memory_order_release);
}

void MouseFxSource::pushClick(int button, int physX, int physY, int64_t timeNs)
{
    clickQueue().push(RawClick{button, physX, physY, timeNs});
}

void MouseFxSource::discardPendingClicks()
{
    clickQueue().discardAll();
}

int64_t MouseFxSource::monotonicNowNs()
{
#ifdef _WIN32
    static const uint64_t freq = []() -> uint64_t {
        LARGE_INTEGER f{};
        return (QueryPerformanceFrequency(&f) && f.QuadPart > 0) ? static_cast<uint64_t>(f.QuadPart) : 1ULL;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const uint64_t ticks = static_cast<uint64_t>(now.QuadPart);
    return static_cast<int64_t>((ticks / freq) * 1000000000ULL + ((ticks % freq) * 1000000000ULL) / freq);
#else
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}

} // namespace obscam
