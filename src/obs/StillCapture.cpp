#include "obs/StillCapture.h"

#include "core/Log.h"

#include <QCoreApplication>
#include <QImage>
#include <QImageWriter>
#include <QMetaObject>
#include <QMutexLocker>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>
#include <QtMath>
#include <cstring>

#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <obs.h>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "still-capture";

} // namespace

StillCapture::StillCapture(QObject *parent)
    : QObject(parent)
{
}

StillCapture::~StillCapture()
{
    shutdown();
}

void StillCapture::initialize()
{
    if (!m_registered) {
        obs_add_main_rendered_callback(mainRenderedCallback, this);
        m_registered = true;
    }
}

void StillCapture::shutdown()
{
    if (m_registered) {
        if (obs_initialized()) {
            obs_remove_main_rendered_callback(mainRenderedCallback, this);
        }
        m_registered = false;
    }
    {
        QMutexLocker locker(&m_mutex);
        m_pending.clear();
    }
    QThreadPool::globalInstance()->waitForDone(5000);
}

QString StillCapture::extensionForFormat(ImageFormat format)
{
    switch (format) {
    case ImageFormat::Bmp:
        return QStringLiteral("bmp");
    case ImageFormat::Png:
        return QStringLiteral("png");
    default:
        return QStringLiteral("jpg");
    }
}

void compositeLogoOnto(QImage &canvas, const ImageLogoSettings &logo)
{
    if (logo.imagePath.isEmpty() || logo.opacityPct <= 0) {
        return;
    }
    QImage stamp(logo.imagePath);
    if (stamp.isNull()) {
        return;
    }
    const int pos = qBound(0, logo.positionIndex, 8);
    const int col = pos % 3; // 0=left, 1=center, 2=right
    const int row = pos / 3; // 0=top, 1=middle, 2=bottom
    const int mx = qRound(static_cast<double>(canvas.width()) * qBound(0, logo.marginXPct, 50) / 100.0);
    const int my = qRound(static_cast<double>(canvas.height()) * qBound(0, logo.marginYPct, 50) / 100.0);

    int x = mx;
    if (col == 1) {
        x = (canvas.width() - stamp.width()) / 2;
    } else if (col == 2) {
        x = canvas.width() - stamp.width() - mx;
    }

    int y = my;
    if (row == 1) {
        y = (canvas.height() - stamp.height()) / 2;
    } else if (row == 2) {
        y = canvas.height() - stamp.height() - my;
    }

    QPainter painter(&canvas);
    painter.setOpacity(static_cast<qreal>(qBound(0, logo.opacityPct, 100)) / 100.0);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(x, y, stamp);
}

void StillCapture::requestCapture(const QString &outputPath,
                                  ImageFormat format,
                                  int customJpgQuality,
                                  int skipFrames,
                                  bool applyLogo,
                                  const ImageLogoSettings &logo)
{
    QMutexLocker locker(&m_mutex);
    if (!m_registered) {
        return;
    }
    m_pending.push_back(PendingRequest{outputPath, format, customJpgQuality, qMax(0, skipFrames), false, applyLogo, logo});
}

void StillCapture::requestClipboardCapture(int skipFrames)
{
    QMutexLocker locker(&m_mutex);
    if (!m_registered) {
        return;
    }
    m_pending.push_back(PendingRequest{{}, ImageFormat::Png, 100, qMax(0, skipFrames), true});
}

void StillCapture::mainRenderedCallback(void *param)
{
    auto *self = static_cast<StillCapture *>(param);
    if (self) {
        self->onMainRendered();
    }
}

void StillCapture::onMainRendered()
{
    QVector<PendingRequest> ready;
    {
        QMutexLocker locker(&m_mutex);
        if (m_pending.isEmpty()) {
            return;
        }
        for (int i = m_pending.size() - 1; i >= 0; --i) {
            if (m_pending[i].skipFrames > 0) {
                --m_pending[i].skipFrames;
            } else {
                ready.push_back(m_pending.takeAt(i));
            }
        }
    }

    if (ready.isEmpty()) {
        return;
    }

    obs_video_info ovi{};
    if (!obs_get_video_info(&ovi) || ovi.base_width == 0 || ovi.base_height == 0) {
        for (const PendingRequest &req : ready) {
            QMetaObject::invokeMethod(this, [this, p = req.outputPath]() {
                emit failed(p, QCoreApplication::translate("Obscam", "OBS video context is not active."));
            }, Qt::QueuedConnection);
        }
        return;
    }

    const uint32_t w = ovi.base_width;
    const uint32_t h = ovi.base_height;

    gs_texrender_t *texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    gs_stagesurf_t *stage = gs_stagesurface_create(w, h, GS_RGBA);
    QImage image;

    if (texrender && stage) {
        gs_texrender_reset(texrender);
        if (gs_texrender_begin(texrender, w, h)) {
            vec4 clearColor{};
            vec4_set(&clearColor, 0.0f, 0.0f, 0.0f, 1.0f);
            gs_clear(GS_CLEAR_COLOR, &clearColor, 0.0f, 0);
            gs_ortho(0.0f, static_cast<float>(w), 0.0f, static_cast<float>(h), -100.0f, 100.0f);
            gs_blend_state_push();
            gs_reset_blend_state();
            obs_render_main_texture();
            gs_blend_state_pop();
            gs_texrender_end(texrender);
        }

        gs_stage_texture(stage, gs_texrender_get_texture(texrender));
        uint8_t *data = nullptr;
        uint32_t linesize = 0;
        if (gs_stagesurface_map(stage, &data, &linesize) && data) {
            image = QImage(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGBA8888);
            const size_t rowBytes = static_cast<size_t>(w) * 4;
            for (uint32_t y = 0; y < h; ++y) {
                std::memcpy(image.scanLine(static_cast<int>(y)), data + static_cast<size_t>(y) * linesize, rowBytes);
            }
            gs_stagesurface_unmap(stage);
        }
    }

    if (stage) {
        gs_stagesurface_destroy(stage);
    }
    if (texrender) {
        gs_texrender_destroy(texrender);
    }

    if (image.isNull()) {
        for (const PendingRequest &req : ready) {
            QMetaObject::invokeMethod(this, [this, p = req.outputPath]() {
                emit failed(p, QCoreApplication::translate("Obscam", "Failed to read back rendered frame from GPU."));
            }, Qt::QueuedConnection);
        }
        return;
    }

    const QPointer<StillCapture> guard(this);
    for (const PendingRequest &req : ready) {
        QImage copy = image;
        if (req.copyToClipboard) {
            if (guard) {
                QMetaObject::invokeMethod(guard.data(), [guard, copy]() {
                    if (guard) {
                        emit guard->clipboardCaptured(copy);
                    }
                }, Qt::QueuedConnection);
            }
            continue;
        }
        QThreadPool::globalInstance()->start([guard, req, copy]() mutable {
            if (req.applyLogo) {
                compositeLogoOnto(copy, req.logo);
            }
            QByteArray fmt = "JPEG";
            int quality = 95;
            switch (req.format) {
            case ImageFormat::Bmp:
                fmt = "BMP";
                quality = -1;
                break;
            case ImageFormat::Png:
                fmt = "PNG";
                quality = -1;
                break;
            case ImageFormat::JpgNormal:
                fmt = "JPEG";
                quality = 75;
                break;
            case ImageFormat::JpgHigh:
                fmt = "JPEG";
                quality = 95;
                break;
            case ImageFormat::JpgCustom:
                fmt = "JPEG";
                quality = qBound(20, req.customJpgQuality, 100);
                break;
            }

            QImageWriter writer(req.outputPath, fmt);
            if (quality >= 0) {
                writer.setQuality(quality);
            }
            const bool ok = writer.write(copy);
            const QString err = ok ? QString() : writer.errorString();
            if (guard) {
                QMetaObject::invokeMethod(guard.data(), [guard, ok, p = req.outputPath, err]() {
                    if (!guard) {
                        return;
                    }
                    if (ok) {
                        Log::info(kLogCategory, QStringLiteral("Saved still capture: %1").arg(p));
                        emit guard->captured(p);
                    } else {
                        Log::error(kLogCategory, QStringLiteral("Failed to save still capture %1: %2").arg(p, err));
                        emit guard->failed(p, err);
                    }
                }, Qt::QueuedConnection);
            }
        });
    }
}

} // namespace obscam
