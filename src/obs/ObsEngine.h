#pragma once

#include "obs/AudioRouter.h"
#include "obs/SceneGraph.h"

#include <QSize>
#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>

namespace obscam {

struct ObsRuntimeSummary {
    QString version;
    QStringList loadedModules;
    QStringList missingModules;
    QStringList failedModules;
    QStringList inputTypes;
    QStringList filterTypes;
    QStringList outputTypes;
    QStringList videoEncoders;
    QStringList audioEncoders;
    QStringList gpuAdapters;
};

enum class OutputPixelFormat {
    Nv12,
    I420,
    Bgra,
};

struct ObsInitOptions {
    QString moduleConfigDir;
    QString baseDir; // Directory containing bin/64bit, data, obs-plugins
    QString locale = QStringLiteral("en-US");
    uint32_t baseWidth = 1920;
    uint32_t baseHeight = 1080;
    uint32_t fpsNum = 30;
    uint32_t fpsDen = 1;
    uint32_t sampleRate = 48000;
};

class ObsEngine {
public:
    ObsEngine() = default;
    ~ObsEngine();

    ObsEngine(const ObsEngine &) = delete;
    ObsEngine &operator=(const ObsEngine &) = delete;

    bool initialize(const ObsInitOptions &options, QString *errorMessage = nullptr);
    void shutdown();

    bool reconfigureVideo(const QSize &baseSize, const QSize &outputSize,
                          uint32_t fpsNum, uint32_t fpsDen, bool useRec601,
                          QString *errorMessage = nullptr,
                          OutputPixelFormat pixelFormat = OutputPixelFormat::Nv12);
    bool reconfigureAudio(uint32_t sampleRate, int channels, QString *errorMessage = nullptr);

    bool isInitialized() const { return m_initialized; }
    QSize baseSize() const { return QSize(static_cast<int>(m_curBaseW), static_cast<int>(m_curBaseH)); }
    QSize outputSize() const { return QSize(static_cast<int>(m_curOutW), static_cast<int>(m_curOutH)); }
    uint64_t renderedFrameCount() const { return m_renderedFrames.load(std::memory_order_acquire); }
    const ObsRuntimeSummary &summary() const { return m_summary; }

    SceneGraph &sceneGraph() { return m_sceneGraph; }
    AudioRouter &audioRouter() { return m_audioRouter; }

private:
    bool resetVideoInternal(uint32_t baseW, uint32_t baseH, uint32_t outW, uint32_t outH,
                            uint32_t fpsNum, uint32_t fpsDen, bool useRec601,
                            OutputPixelFormat pixelFormat, QString *errorMessage);
    bool resetAudioInternal(uint32_t sampleRate, int channels, QString *errorMessage);
    static void onMainRendered(void *param);
    void loadCuratedModules(const QString &baseDir);
    void collectRegisteredTypes();

    bool m_initialized = false;
    bool m_renderCallbackRegistered = false;
    std::atomic<uint64_t> m_renderedFrames{0};
    ObsRuntimeSummary m_summary;
    SceneGraph m_sceneGraph;
    AudioRouter m_audioRouter;

    uint32_t m_curBaseW = 0;
    uint32_t m_curBaseH = 0;
    uint32_t m_curOutW = 0;
    uint32_t m_curOutH = 0;
    uint32_t m_curFpsNum = 0;
    uint32_t m_curFpsDen = 0;
    bool m_curRec601 = false;
    OutputPixelFormat m_curPixelFormat = OutputPixelFormat::Nv12;
    uint32_t m_curSampleRate = 0;
    int m_curChannels = 0;
};

} // namespace obscam
