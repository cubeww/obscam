#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/buffer.h>
#include <libavutil/frame.h>
}

namespace obscam::media {

#ifdef _WIN32

// Probes physical DXGI adapters (skipping software renderers) and returns an
// AV_HWDEVICE_TYPE_D3D11VA device context on the first adapter whose
// ID3D11VideoDevice supports the stream's codec profile, pixel format, and
// dimensions. Returns nullptr if no hardware adapter supports the stream.
AVBufferRef *createD3d11HwDeviceForStream(const AVCodecParameters *par, QString *outAdapterName = nullptr);

// AVCodecContext::get_format callback that selects AV_PIX_FMT_D3D11 when offered.
enum AVPixelFormat selectD3d11PixFormat(AVCodecContext *ctx, const enum AVPixelFormat *pixFmts);

// GPU NV12/P010 -> BGRA color-space converter + aspect-fit scaler using
// ID3D11VideoProcessor on the exact ID3D11Device owned by FFmpeg D3D11VA.
// Outputs QImage::Format_RGB32 (Windows native BGRA layout).
class D3d11VideoConverter final {
public:
    ~D3d11VideoConverter();

    // Must be called BEFORE freeing the owning AVCodecContext / AVBufferRef hwDeviceCtx.
    void reset();
    void resetFailureFlag() { m_permanentlyFailed = false; }
    bool permanentlyFailed() const { return m_permanentlyFailed; }

    QImage convert(AVBufferRef *hwDeviceCtx, const AVFrame *hwFrame, const QSize &targetSize);

private:
    ID3D11Device *m_deviceRef = nullptr; // non-owning; cleared in reset() before hwDeviceCtx dies
    UINT m_srcW = 0;
    UINT m_srcH = 0;
    UINT m_dstW = 0;
    UINT m_dstH = 0;
    int m_lastColorSpace = -1;
    int m_lastColorRange = -1;
    int m_lastCropW = 0;
    int m_lastCropH = 0;

    Microsoft::WRL::ComPtr<ID3D11VideoProcessorEnumerator> m_vpEnum;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessor> m_vp;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_outTex;
    Microsoft::WRL::ComPtr<ID3D11VideoProcessorOutputView> m_outView;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_stagingTex;

    ID3D11Texture2D *m_cachedSrcTex = nullptr;
    std::vector<Microsoft::WRL::ComPtr<ID3D11VideoProcessorInputView>> m_inputViews;
    bool m_permanentlyFailed = false;
};

#endif

} // namespace obscam::media
