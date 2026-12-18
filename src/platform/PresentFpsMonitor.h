#pragma once

#include <QString>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace obscam::platform {

// Measures a target game process's real Present frame rate via real-time
// Windows ETW providers (DXGI, D3D9, and DxgKrnl Present/PresentHistory) — the
// same public kernel telemetry used by PresentMon, requiring no DLL injection
// and leaving official signed graphics-hook binaries untouched.
//
// Requires administrator privileges or membership in the Windows
// "Performance Log Users" group. When unavailable, start() returns false so
// callers can fall back cleanly to OBS's canvas FPS.
class PresentFpsMonitor final {
public:
    PresentFpsMonitor() = default;
    ~PresentFpsMonitor();

    PresentFpsMonitor(const PresentFpsMonitor &) = delete;
    PresentFpsMonitor &operator=(const PresentFpsMonitor &) = delete;

    bool start(QString *errorOut = nullptr);
    void stop();
    bool isRunning() const { return m_running.load(std::memory_order_acquire); }

    void setTargetPid(uint32_t pid);

    // Computes the current real FPS over a 1.0 s sliding window.
    // Returns false if ETW is inactive or no Present has been observed yet for
    // the current PID (allowing the caller to keep a fallback display until
    // the first frames arrive).
    bool sampleFps(double *outFps);

private:
    static constexpr int kSlotCount = 5;
    enum Slot {
        SlotDxgi = 0,
        SlotD3d9 = 1,
        SlotDxgKrnlPresent = 2,
        SlotDxgKrnlHistory = 3,
        SlotDxgKrnlHistoryDetailed = 4,
    };

    struct Sample {
        int64_t qpc = 0;
        uint64_t swapchain = 0;
    };

    struct ProviderSlot {
        std::vector<Sample> samples;
        int64_t lastSeenQpc = 0;
    };

    void recordSample(uint32_t pid, int slot, int64_t qpc, uint64_t swapchain);
    void flushSession();
    void clearSamplesLocked();

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopping{false};
    std::atomic<uint32_t> m_targetPid{0};

    uint64_t m_sessionHandle = 0;
    uint64_t m_traceHandle = 0;
    int64_t m_qpcFreq = 0;
    int64_t m_lastFlushQpc = 0;
    std::thread m_thread;

    std::mutex m_mutex;
    ProviderSlot m_slots[kSlotCount];
    bool m_everSeen = false;

#ifdef _WIN32
    static void __stdcall eventRecordCallback(void *eventRecord);
#endif
};

} // namespace obscam::platform
