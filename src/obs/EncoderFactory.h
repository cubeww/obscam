#pragma once

#include "core/Settings.h"

#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>
#include <cstdint>

#include <obs.h>

namespace obscam {

struct ActiveSessionObjects {
    obs_output_t *output = nullptr;
    obs_encoder_t *videoEncoder = nullptr;
    QVector<obs_encoder_t *> audioEncoders;
    bool supportsPause = false;
    bool usesRawFfmpeg = false;
    bool usesCustomAudioOutput = false;

    void releaseAll();
};

class EncoderFactory {
public:
    static constexpr int kOutputWidthAlign = 4;
    static constexpr int kOutputHeightAlign = 2;

    static int qualityToQp(int quality);
    static int qualityToMpegQscale(int quality);
    static int alignOutputWidth(int width);
    static int alignOutputHeight(int height);
    static QSize alignVideoSize(const QSize &size, bool align = true);
    static bool codecRequiresEven(const QString &codecId);
    static QString defaultLabelForCodec(const QString &codecId);
    static QSize resolveOutputSize(const VideoFormatSettings &vf, const QSize &baseSize, bool align = true);
    static bool parseFps(const QString &label, int *num, int *den);

    static bool createVideoSession(const Settings &settings,
                                   const QStringList &availableVideoEncoders,
                                   uint32_t activeMixerMask,
                                   const QString &outputPath,
                                   ActiveSessionObjects *out,
                                   QString *errorMessage = nullptr);

    static bool createAudioOnlySession(const Settings &settings,
                                       uint32_t activeMixerMask,
                                       const QString &outputPath,
                                       ActiveSessionObjects *out,
                                       QString *errorMessage = nullptr);
};

} // namespace obscam
