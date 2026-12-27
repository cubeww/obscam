#include "media/D3d11HwDecode.h"

#ifdef _WIN32

#include <QByteArray>
#include <cstring>
#include <dxgi.h>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/pixdesc.h>
}

namespace obscam::media {
namespace {

using Microsoft::WRL::ComPtr;

// Exact DXVA / D3D11 decoder profile GUIDs from Windows SDK (<d3d11.h> / <dxva.h>).
constexpr GUID kGuidH264NoFgt   = {0x1b81be68, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}};
constexpr GUID kGuidHevcMain    = {0x5b11d51b, 0x2f4c, 0x4452, {0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0}};
constexpr GUID kGuidHevcMain10  = {0x107af0e0, 0xef1a, 0x4d19, {0xab, 0xa8, 0x67, 0xa1, 0x63, 0x07, 0x3d, 0x13}};
constexpr GUID kGuidVp9Profile0 = {0x463707f8, 0xa1d0, 0x4585, {0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e}};
constexpr GUID kGuidVp9Profile2 = {0xa4c749ef, 0x6ecf, 0x48aa, {0x84, 0x48, 0x50, 0xa7, 0xa1, 0x16, 0x5f, 0xf7}};
constexpr GUID kGuidAv1Profile0 = {0xb8be4ccb, 0xcf53, 0x46ba, {0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a}};
constexpr GUID kGuidAv1Profile1 = {0x6936ff0f, 0x45b1, 0x4163, {0x9c, 0xc1, 0x64, 0x6e, 0xf6, 0x94, 0x61, 0x08}};
constexpr GUID kGuidAv1Profile2 = {0x0c5f2aa1, 0xe541, 0x4089, {0xbb, 0x7b, 0x98, 0x11, 0x0a, 0x19, 0xd7, 0xc8}};

bool is10BitFormat(int pixFmt)
{
    if (pixFmt == AV_PIX_FMT_NONE) {
        return false;
    }
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(pixFmt));
    return desc && desc->nb_components > 0 && desc->comp[0].depth > 8;
}

bool is420OrUnknownFormat(int pixFmt)
{
    if (pixFmt == AV_PIX_FMT_NONE) {
        return true;
    }
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(pixFmt));
    return desc && desc->log2_chroma_w == 1 && desc->log2_chroma_h == 1;
}

bool pickD3d11DecoderProfile(const AVCodecParameters *par, GUID *outProfile, DXGI_FORMAT *outFmt)
{
    if (!par || !outProfile || !outFmt) {
        return false;
    }
    const bool tenBit = is10BitFormat(par->format);
    switch (par->codec_id) {
    case AV_CODEC_ID_AV1: {
        if (par->profile == AV_PROFILE_AV1_HIGH) {
            *outProfile = kGuidAv1Profile1;
        } else if (par->profile == AV_PROFILE_AV1_PROFESSIONAL) {
            *outProfile = kGuidAv1Profile2;
        } else {
            *outProfile = kGuidAv1Profile0;
        }
        *outFmt = tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
        return true;
    }
    case AV_CODEC_ID_H264: {
        // Standard D3D11VA H.264 hardware decoders support 8-bit 4:2:0 only.
        if (tenBit || !is420OrUnknownFormat(par->format)) {
            return false;
        }
        *outProfile = kGuidH264NoFgt;
        *outFmt = DXGI_FORMAT_NV12;
        return true;
    }
    case AV_CODEC_ID_HEVC: {
        if (!is420OrUnknownFormat(par->format)) {
            return false;
        }
        const bool main10 = tenBit || (par->profile == AV_PROFILE_HEVC_MAIN_10);
        *outProfile = main10 ? kGuidHevcMain10 : kGuidHevcMain;
        *outFmt = main10 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
        return true;
    }
    case AV_CODEC_ID_VP9: {
        if (!is420OrUnknownFormat(par->format)) {
            return false;
        }
        const bool p2 = tenBit || (par->profile == AV_PROFILE_VP9_2);
        *outProfile = p2 ? kGuidVp9Profile2 : kGuidVp9Profile0;
        *outFmt = p2 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
        return true;
    }
    default:
        return false;
    }
}

bool adapterSupportsD3d11Decode(AVBufferRef *hwDeviceCtx, const GUID &profile, DXGI_FORMAT fmt, int width, int height)
{
    if (!hwDeviceCtx || !hwDeviceCtx->data) {
        return false;
    }
    auto *devCtx = reinterpret_cast<AVHWDeviceContext *>(hwDeviceCtx->data);
    auto *d3dCtx = static_cast<AVD3D11VADeviceContext *>(devCtx->hwctx);
    if (!d3dCtx || !d3dCtx->video_device) {
        return false;
    }
    ID3D11VideoDevice *vd = d3dCtx->video_device;
    const UINT profileCount = vd->GetVideoDecoderProfileCount();
    bool hasProfile = false;
    for (UINT i = 0; i < profileCount; ++i) {
        GUID g{};
        if (SUCCEEDED(vd->GetVideoDecoderProfile(i, &g)) && IsEqualGUID(g, profile)) {
            hasProfile = true;
            break;
        }
    }
    if (!hasProfile) {
        return false;
    }
    BOOL fmtSupported = FALSE;
    if (FAILED(vd->CheckVideoDecoderFormat(&profile, fmt, &fmtSupported)) || !fmtSupported) {
        return false;
    }
    if (width > 0 && height > 0) {
        D3D11_VIDEO_DECODER_DESC desc{};
        desc.Guid = profile;
        desc.SampleWidth = static_cast<UINT>(width);
        desc.SampleHeight = static_cast<UINT>(height);
        desc.OutputFormat = fmt;
        UINT cfgCount = 0;
        if (FAILED(vd->GetVideoDecoderConfigCount(&desc, &cfgCount)) || cfgCount == 0) {
            return false;
        }
    }
    return true;
}

struct D3d11HwLock {
    AVD3D11VADeviceContext *ctx = nullptr;
    explicit D3d11HwLock(AVD3D11VADeviceContext *c)
        : ctx(c)
    {
        if (ctx && ctx->lock) {
            ctx->lock(ctx->lock_ctx);
        }
    }
    ~D3d11HwLock()
    {
        if (ctx && ctx->unlock) {
            ctx->unlock(ctx->lock_ctx);
        }
    }
};

} // namespace

AVBufferRef *createD3d11HwDeviceForStream(const AVCodecParameters *par, QString *outAdapterName)
{
    GUID profile{};
    DXGI_FORMAT dxgiFmt = DXGI_FORMAT_NV12;
    if (!pickD3d11DecoderProfile(par, &profile, &dxgiFmt)) {
        return nullptr;
    }

    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) {
        return nullptr;
    }

    for (UINT idx = 0;; ++idx) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT hr = factory->EnumAdapters1(idx, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(hr) || !adapter) {
            continue;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) {
            continue;
        }
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
            continue;
        }

        AVBufferRef *hwDev = nullptr;
        const QByteArray idxStr = QByteArray::number(idx);
        if (av_hwdevice_ctx_create(&hwDev, AV_HWDEVICE_TYPE_D3D11VA, idxStr.constData(), nullptr, 0) < 0 || !hwDev) {
            continue;
        }
        if (adapterSupportsD3d11Decode(hwDev, profile, dxgiFmt, par->width, par->height)) {
            if (outAdapterName) {
                *outAdapterName = QString::fromWCharArray(desc.Description).trimmed();
            }
            return hwDev;
        }
        av_buffer_unref(&hwDev);
    }
    return nullptr;
}

enum AVPixelFormat selectD3d11PixFormat(AVCodecContext * /*ctx*/, const enum AVPixelFormat *pixFmts)
{
    for (const enum AVPixelFormat *p = pixFmts; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11) {
            return *p;
        }
    }
    return pixFmts[0];
}

D3d11VideoConverter::~D3d11VideoConverter()
{
    reset();
}

void D3d11VideoConverter::reset()
{
    m_inputViews.clear();
    m_cachedSrcTex = nullptr;
    m_stagingTex.Reset();
    m_outView.Reset();
    m_outTex.Reset();
    m_vp.Reset();
    m_vpEnum.Reset();
    m_deviceRef = nullptr;
    m_srcW = m_srcH = m_dstW = m_dstH = 0;
    m_lastColorSpace = m_lastColorRange = -1;
    m_lastCropW = m_lastCropH = 0;
}

QImage D3d11VideoConverter::convert(AVBufferRef *hwDeviceCtx, const AVFrame *hwFrame, const QSize &targetSize)
{
    if (m_permanentlyFailed || !hwDeviceCtx || !hwDeviceCtx->data || !hwFrame
        || hwFrame->format != AV_PIX_FMT_D3D11 || !hwFrame->data[0]
        || targetSize.width() <= 0 || targetSize.height() <= 0) {
        return {};
    }

    auto *devCtx = reinterpret_cast<AVHWDeviceContext *>(hwDeviceCtx->data);
    auto *d3d = static_cast<AVD3D11VADeviceContext *>(devCtx->hwctx);
    if (!d3d || !d3d->device || !d3d->device_context || !d3d->video_device || !d3d->video_context) {
        return {};
    }

    auto *srcTex = reinterpret_cast<ID3D11Texture2D *>(hwFrame->data[0]);
    const UINT slice = static_cast<UINT>(reinterpret_cast<intptr_t>(hwFrame->data[1]));
    D3D11_TEXTURE2D_DESC srcDesc{};
    srcTex->GetDesc(&srcDesc);
    const UINT wantDstW = static_cast<UINT>(targetSize.width());
    const UINT wantDstH = static_cast<UINT>(targetSize.height());

    D3d11HwLock guard(d3d);

    if (!m_vp || m_deviceRef != d3d->device || m_srcW != srcDesc.Width || m_srcH != srcDesc.Height
        || m_dstW != wantDstW || m_dstH != wantDstH) {
        reset();

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cdesc{};
        cdesc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cdesc.InputWidth = srcDesc.Width;
        cdesc.InputHeight = srcDesc.Height;
        cdesc.OutputWidth = wantDstW;
        cdesc.OutputHeight = wantDstH;
        cdesc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

        if (FAILED(d3d->video_device->CreateVideoProcessorEnumerator(&cdesc, &m_vpEnum)) || !m_vpEnum) {
            m_permanentlyFailed = true;
            return {};
        }
        if (FAILED(d3d->video_device->CreateVideoProcessor(m_vpEnum.Get(), 0, &m_vp)) || !m_vp) {
            reset();
            m_permanentlyFailed = true;
            return {};
        }

        D3D11_TEXTURE2D_DESC odesc{};
        odesc.Width = wantDstW;
        odesc.Height = wantDstH;
        odesc.MipLevels = 1;
        odesc.ArraySize = 1;
        odesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        odesc.SampleDesc.Count = 1;
        odesc.Usage = D3D11_USAGE_DEFAULT;
        odesc.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(d3d->device->CreateTexture2D(&odesc, nullptr, &m_outTex)) || !m_outTex) {
            reset();
            m_permanentlyFailed = true;
            return {};
        }

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
        ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ovd.Texture2D.MipSlice = 0;
        if (FAILED(d3d->video_device->CreateVideoProcessorOutputView(m_outTex.Get(), m_vpEnum.Get(), &ovd, &m_outView)) || !m_outView) {
            reset();
            m_permanentlyFailed = true;
            return {};
        }

        D3D11_TEXTURE2D_DESC sdesc = odesc;
        sdesc.Usage = D3D11_USAGE_STAGING;
        sdesc.BindFlags = 0;
        sdesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(d3d->device->CreateTexture2D(&sdesc, nullptr, &m_stagingTex)) || !m_stagingTex) {
            reset();
            m_permanentlyFailed = true;
            return {};
        }

        d3d->video_context->VideoProcessorSetStreamAutoProcessingMode(m_vp.Get(), 0, FALSE);

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE outCs{};
        outCs.Usage = 0;
        outCs.RGB_Range = 0; // Full 0..255 sRGB
        outCs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        d3d->video_context->VideoProcessorSetOutputColorSpace(m_vp.Get(), &outCs);

        m_deviceRef = d3d->device;
        m_srcW = srcDesc.Width;
        m_srcH = srcDesc.Height;
        m_dstW = wantDstW;
        m_dstH = wantDstH;
    }

    if (m_cachedSrcTex != srcTex) {
        m_inputViews.clear();
        m_cachedSrcTex = srcTex;
    }
    if (slice >= m_inputViews.size()) {
        m_inputViews.resize(static_cast<size_t>(slice) + 1);
    }
    if (!m_inputViews[slice]) {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
        ivd.FourCC = 0;
        ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        ivd.Texture2D.MipSlice = 0;
        ivd.Texture2D.ArraySlice = slice;
        if (FAILED(d3d->video_device->CreateVideoProcessorInputView(srcTex, m_vpEnum.Get(), &ivd, &m_inputViews[slice]))
            || !m_inputViews[slice]) {
            reset();
            m_permanentlyFailed = true;
            return {};
        }
    }

    const int cs = static_cast<int>(hwFrame->colorspace);
    const int cr = static_cast<int>(hwFrame->color_range);
    if (cs != m_lastColorSpace || cr != m_lastColorRange) {
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE inCs{};
        inCs.Usage = 0;
        inCs.RGB_Range = 0;
        inCs.YCbCr_Matrix = (hwFrame->colorspace == AVCOL_SPC_BT470BG
                             || hwFrame->colorspace == AVCOL_SPC_SMPTE170M
                             || hwFrame->colorspace == AVCOL_SPC_SMPTE240M)
                                ? 0 // BT.601
                                : 1; // BT.709
        inCs.YCbCr_xvYCC = 0;
        inCs.Nominal_Range = (hwFrame->color_range == AVCOL_RANGE_JPEG)
                                 ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255
                                 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        d3d->video_context->VideoProcessorSetStreamColorSpace(m_vp.Get(), 0, &inCs);
        m_lastColorSpace = cs;
        m_lastColorRange = cr;
    }

    if (hwFrame->width != m_lastCropW || hwFrame->height != m_lastCropH) {
        RECT srcR{0, 0, hwFrame->width, hwFrame->height};
        RECT dstR{0, 0, static_cast<LONG>(m_dstW), static_cast<LONG>(m_dstH)};
        d3d->video_context->VideoProcessorSetStreamSourceRect(m_vp.Get(), 0, TRUE, &srcR);
        d3d->video_context->VideoProcessorSetStreamDestRect(m_vp.Get(), 0, TRUE, &dstR);
        d3d->video_context->VideoProcessorSetOutputTargetRect(m_vp.Get(), TRUE, &dstR);
        m_lastCropW = hwFrame->width;
        m_lastCropH = hwFrame->height;
    }

    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable = TRUE;
    stream.pInputSurface = m_inputViews[slice].Get();
    if (FAILED(d3d->video_context->VideoProcessorBlt(m_vp.Get(), m_outView.Get(), 0, 1, &stream))) {
        reset();
        m_permanentlyFailed = true;
        return {};
    }

    d3d->device_context->CopyResource(m_stagingTex.Get(), m_outTex.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(d3d->device_context->Map(m_stagingTex.Get(), 0, D3D11_MAP_READ, 0, &mapped)) || !mapped.pData) {
        return {};
    }

    QImage img(static_cast<int>(m_dstW), static_cast<int>(m_dstH), QImage::Format_RGB32);
    if (!img.isNull()) {
        const size_t rowBytes = static_cast<size_t>(m_dstW) * 4;
        const auto *src = static_cast<const uchar *>(mapped.pData);
        for (UINT y = 0; y < m_dstH; ++y) {
            std::memcpy(img.scanLine(static_cast<int>(y)),
                        src + static_cast<size_t>(y) * mapped.RowPitch,
                        rowBytes);
        }
    }
    d3d->device_context->Unmap(m_stagingTex.Get(), 0);
    return img;
}

} // namespace obscam::media

#endif
