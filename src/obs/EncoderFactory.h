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
    QString resolvedVideoCodec;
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
    static int qualityToAv1Qp(int quality);
    static int qualityToMpegQscale(int quality);
    static int alignOutputWidth(int width);
    static int alignOutputHeight(int height);
    static QSize alignVideoSize(const QSize &size, bool align = true);
    static bool codecRequiresEven(const QString &codecId);

    static bool isNativeObsCodec(const QString &codecId);
    static bool isNvencCodec(const QString &codecId);
    static bool isQsvCodec(const QString &codecId);
    static bool isAmfCodec(const QString &codecId);
    static bool isHardwareCodec(const QString &codecId);
    static bool isH264Codec(const QString &codecId);
    static bool isHevcCodec(const QString &codecId);
    static bool isAv1Codec(const QString &codecId);
    static bool supportsMp3InMp4(const QString &codecId);
    static bool supportsNativeObsSettings(VideoContainer container,
                                          const QString &videoCodec,
                                          const QString &audioCodec);
    static QString simpleQualityRateControlTag(const QString &codecId);
    static QString formatSimpleQualityItem(const QString &codecId, int quality);
    static void populateSimpleEncoderSettings(const QString &encId,
                                              const VideoCodecProfile &p,
                                              int keyintSec,
                                              obs_data_t *vSettings);
    static void applyObsSettingsObject(const QString &encId,
                                       const QJsonObject &obj,
                                       obs_data_t *vSettings);
    static QString summarizeObsEncoderSettings(const QString &encId, const QJsonObject &obj);

    static QString preferredH264Codec(const QStringList &available);
    static QString preferredHevcCodec(const QStringList &available);
    static QString preferredAv1Codec(const QStringList &available);
    static QString softwareFallbackForCodec(const QString &codecId);
    static QString defaultLabelForCodec(const QString &codecId);
    static QString displayLabelForCodec(const QString &codecId);

    static QSize resolveOutputSize(const VideoFormatSettings &vf, const QSize &baseSize, bool align = true);
    static bool parseFps(const QString &label, int *num, int *den);

    static bool createVideoSession(const Settings &settings,
                                   const QStringList &availableVideoEncoders,
                                   uint32_t activeMixerMask,
                                   const QString &outputPath,
                                   ActiveSessionObjects *out,
                                   QString *errorMessage = nullptr,
                                   const QString &videoCodecOverride = {});

    static bool createAudioOnlySession(const Settings &settings,
                                       uint32_t activeMixerMask,
                                       const QString &outputPath,
                                       ActiveSessionObjects *out,
                                       QString *errorMessage = nullptr);
};

} // namespace obscam
