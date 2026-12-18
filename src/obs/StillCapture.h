#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QVector>
#include <cstdint>

namespace obscam {

// Captures the rendered OBS main canvas via gs_texrender + gs_stagesurface on
// the OBS graphics thread and encodes the resulting frame on QThreadPool.
class StillCapture final : public QObject {
    Q_OBJECT

public:
    explicit StillCapture(QObject *parent = nullptr);
    ~StillCapture() override;

    void initialize();
    void shutdown();

    void requestCapture(const QString &outputPath,
                        ImageFormat format,
                        int customJpgQuality,
                        int skipFrames = 1,
                        bool applyLogo = false,
                        const ImageLogoSettings &logo = {});
    void requestClipboardCapture(int skipFrames = 0);

    static QString extensionForFormat(ImageFormat format);

signals:
    void captured(const QString &outputPath);
    void clipboardCaptured(const QImage &image);
    void failed(const QString &outputPath, const QString &error);

private:
    struct PendingRequest {
        QString outputPath;
        ImageFormat format = ImageFormat::JpgHigh;
        int customJpgQuality = 100;
        int skipFrames = 0;
        bool copyToClipboard = false;
        bool applyLogo = false;
        ImageLogoSettings logo;
    };

    static void mainRenderedCallback(void *param);
    void onMainRendered();

    QMutex m_mutex;
    QVector<PendingRequest> m_pending;
    bool m_registered = false;
};

} // namespace obscam
