#include "platform/PresentFpsMonitor.h"

#include "core/Log.h"

#include <QtGlobal>
#include <algorithm>
#include <cstddef>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#endif

namespace obscam::platform {
namespace {

constexpr const char *kLogCategory = "present-fps";
constexpr size_t kMaxSamplesPerSlot = 4096;

#ifdef _WIN32
constexpr wchar_t kSessionName[] = L"ObscamPresentFpsMonitor";

// Microsoft-Windows-DXGI {ca11c036-0102-4a2d-a6ad-f03cfed5d3c9}
constexpr GUID kDxgiProvider = {0xca11c036, 0x0102, 0x4a2d, {0xa6, 0xad, 0xf0, 0x3c, 0xfe, 0xd5, 0xd3, 0xc9}};
// Microsoft-Windows-D3D9 {783aca0a-790e-4d7f-8451-aa850511c6b9}
constexpr GUID kD3d9Provider = {0x783aca0a, 0x790e, 0x4d7f, {0x84, 0x51, 0xaa, 0x85, 0x05, 0x11, 0xc6, 0xb9}};
// Microsoft-Windows-DxgKrnl {802ec45a-1e99-4b83-9920-87c98277ba9d}
constexpr GUID kDxgKrnlProvider = {0x802ec45a, 0x1e99, 0x4b83, {0x99, 0x20, 0x87, 0xc9, 0x82, 0x77, 0xba, 0x9d}};

constexpr ULONGLONG kDxgiEventsKeyword = 0x2ull;
constexpr ULONGLONG kD3d9EventsKeyword = 0x2ull;
constexpr ULONGLONG kDxgKrnlPresentKeyword = 0x8000000ull;

constexpr USHORT kDxgiPresentStart = 42;
constexpr USHORT kDxgiPresentMpoStart = 55;
constexpr uint32_t kDxgiPresentTestFlag = 0x1u;
constexpr USHORT kD3d9PresentStart = 1;
constexpr USHORT kDxgKrnlPresentInfo = 184;
constexpr USHORT kDxgKrnlPresentHistoryStart = 171;
constexpr USHORT kDxgKrnlPresentHistoryDetailedStart = 215;

struct TracePropsBuffer {
    EVENT_TRACE_PROPERTIES props{};
    wchar_t loggerName[64]{};
};

void initTraceProps(TracePropsBuffer &buf)
{
    std::memset(&buf, 0, sizeof(buf));
    buf.props.Wnode.BufferSize = sizeof(TracePropsBuffer);
    buf.props.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    buf.props.Wnode.ClientContext = 1; // QPC timestamps
    buf.props.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    buf.props.BufferSize = 64;
    buf.props.MinimumBuffers = 4;
    buf.props.MaximumBuffers = 16;
    buf.props.FlushTimer = 1;
    buf.props.LoggerNameOffset = static_cast<ULONG>(offsetof(TracePropsBuffer, loggerName));
    std::memcpy(buf.loggerName, kSessionName, sizeof(kSessionName));
}

bool guidEquals(const GUID &a, const GUID &b)
{
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

template <size_t N>
ULONG enableFilteredProvider(TRACEHANDLE session, const GUID &provider, ULONGLONG keyword,
                             const USHORT (&eventIds)[N])
{
    alignas(8) unsigned char filterBuf[sizeof(EVENT_FILTER_EVENT_ID) + (N > 1 ? (N - 1) * sizeof(USHORT) : 0)]{};
    auto *filter = reinterpret_cast<EVENT_FILTER_EVENT_ID *>(filterBuf);
    filter->FilterIn = TRUE;
    filter->Count = static_cast<USHORT>(N);
    for (size_t i = 0; i < N; ++i) {
        filter->Events[i] = eventIds[i];
    }

    EVENT_FILTER_DESCRIPTOR desc{};
    desc.Ptr = reinterpret_cast<ULONGLONG>(filterBuf);
    desc.Size = static_cast<ULONG>(sizeof(filterBuf));
    desc.Type = EVENT_FILTER_TYPE_EVENT_ID;

    ENABLE_TRACE_PARAMETERS params{};
    params.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
    params.EnableFilterDesc = &desc;
    params.FilterDescCount = 1;

    ULONG rc = EnableTraceEx2(session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                              TRACE_LEVEL_VERBOSE, keyword, 0, 0, &params);
    if (rc == ERROR_INVALID_PARAMETER || rc == ERROR_NOT_SUPPORTED) {
        rc = EnableTraceEx2(session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                            TRACE_LEVEL_VERBOSE, keyword, 0, 0, nullptr);
    }
    return rc;
}

int64_t queryQpcNow()
{
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

uint64_t readPointerField(const uint8_t *data, size_t len, size_t ptrSize)
{
    if (!data || len < ptrSize) {
        return 0;
    }
    if (ptrSize == 8) {
        uint64_t v = 0;
        std::memcpy(&v, data, 8);
        return v;
    }
    uint32_t v = 0;
    std::memcpy(&v, data, 4);
    return v;
}
#endif

} // namespace

PresentFpsMonitor::~PresentFpsMonitor()
{
    stop();
}

bool PresentFpsMonitor::start(QString *errorOut)
{
#ifdef _WIN32
    if (m_running.load(std::memory_order_acquire)) {
        return true;
    }

    LARGE_INTEGER freq{};
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("QueryPerformanceFrequency unavailable");
        }
        return false;
    }
    m_qpcFreq = freq.QuadPart;
    m_lastFlushQpc = 0;

    // Clean up any orphaned session left behind by an earlier abrupt exit.
    TracePropsBuffer stopBuf{};
    initTraceProps(stopBuf);
    ControlTraceW(0, kSessionName, &stopBuf.props, EVENT_TRACE_CONTROL_STOP);

    TracePropsBuffer startBuf{};
    initTraceProps(startBuf);
    TRACEHANDLE session = 0;
    const ULONG startRc = StartTraceW(&session, kSessionName, &startBuf.props);
    if (startRc != ERROR_SUCCESS) {
        const QString msg = QStringLiteral("StartTraceW failed (err=%1)").arg(startRc);
        if (errorOut) {
            *errorOut = msg;
        }
        Log::info(kLogCategory, QStringLiteral("ETW present FPS trace unavailable (%1); falling back to OBS canvas FPS.")
                                    .arg(msg));
        return false;
    }

    const USHORT dxgiIds[] = {kDxgiPresentStart, kDxgiPresentMpoStart};
    const USHORT d3d9Ids[] = {kD3d9PresentStart};
    const USHORT dxgIds[] = {kDxgKrnlPresentInfo, kDxgKrnlPresentHistoryStart, kDxgKrnlPresentHistoryDetailedStart};
    const ULONG rcDxgi = enableFilteredProvider(session, kDxgiProvider, kDxgiEventsKeyword, dxgiIds);
    const ULONG rcD3d9 = enableFilteredProvider(session, kD3d9Provider, kD3d9EventsKeyword, d3d9Ids);
    const ULONG rcDxg = enableFilteredProvider(session, kDxgKrnlProvider, kDxgKrnlPresentKeyword, dxgIds);
    if (rcDxgi != ERROR_SUCCESS && rcD3d9 != ERROR_SUCCESS && rcDxg != ERROR_SUCCESS) {
        TracePropsBuffer cleanup{};
        initTraceProps(cleanup);
        ControlTraceW(session, nullptr, &cleanup.props, EVENT_TRACE_CONTROL_STOP);
        const QString msg = QStringLiteral("EnableTraceEx2 failed (dxgi=%1, d3d9=%2, dxg=%3)")
                                .arg(rcDxgi).arg(rcD3d9).arg(rcDxg);
        if (errorOut) {
            *errorOut = msg;
        }
        Log::info(kLogCategory, QStringLiteral("ETW present FPS providers unavailable (%1); falling back to OBS canvas FPS.")
                                    .arg(msg));
        return false;
    }

    wchar_t logNameBuf[64]{};
    std::memcpy(logNameBuf, kSessionName, sizeof(kSessionName));
    EVENT_TRACE_LOGFILEW logfile{};
    logfile.LoggerName = logNameBuf;
    logfile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    logfile.EventRecordCallback = reinterpret_cast<PEVENT_RECORD_CALLBACK>(&PresentFpsMonitor::eventRecordCallback);
    logfile.Context = this;

    const TRACEHANDLE trace = OpenTraceW(&logfile);
    if (trace == INVALID_PROCESSTRACE_HANDLE) {
        const DWORD err = GetLastError();
        TracePropsBuffer cleanup{};
        initTraceProps(cleanup);
        ControlTraceW(session, nullptr, &cleanup.props, EVENT_TRACE_CONTROL_STOP);
        const QString msg = QStringLiteral("OpenTraceW failed (err=%1)").arg(err);
        if (errorOut) {
            *errorOut = msg;
        }
        Log::info(kLogCategory, QStringLiteral("ETW present FPS open failed (%1); falling back to OBS canvas FPS.")
                                    .arg(msg));
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        clearSamplesLocked();
    }
    m_sessionHandle = static_cast<uint64_t>(session);
    m_traceHandle = static_cast<uint64_t>(trace);
    m_stopping.store(false, std::memory_order_release);
    m_running.store(true, std::memory_order_release);

    m_thread = std::thread([trace]() {
        TRACEHANDLE h = trace;
        ProcessTrace(&h, 1, nullptr, nullptr);
    });

    Log::info(kLogCategory, QStringLiteral("Started ETW present FPS trace (dxgi=%1, d3d9=%2, dxgkrnl=%3)")
                                .arg(rcDxgi).arg(rcD3d9).arg(rcDxg));
    return true;
#else
    Q_UNUSED(errorOut)
    return false;
#endif
}

void PresentFpsMonitor::stop()
{
#ifdef _WIN32
    if (!m_running.exchange(false, std::memory_order_acq_rel) && !m_thread.joinable()) {
        return;
    }
    m_stopping.store(true, std::memory_order_release);
    m_targetPid.store(0, std::memory_order_release);

    const TRACEHANDLE trace = static_cast<TRACEHANDLE>(m_traceHandle);
    const TRACEHANDLE session = static_cast<TRACEHANDLE>(m_sessionHandle);
    m_traceHandle = 0;
    m_sessionHandle = 0;

    if (session != 0) {
        TracePropsBuffer stopBuf{};
        initTraceProps(stopBuf);
        ControlTraceW(session, nullptr, &stopBuf.props, EVENT_TRACE_CONTROL_STOP);
    }
    if (trace != 0 && trace != INVALID_PROCESSTRACE_HANDLE) {
        CloseTrace(trace);
    }
    if (m_thread.joinable()) {
        m_thread.join();
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        clearSamplesLocked();
    }
    Log::debug(kLogCategory, QStringLiteral("Stopped ETW present FPS trace"));
#endif
}

void PresentFpsMonitor::setTargetPid(uint32_t pid)
{
    if (m_targetPid.exchange(pid, std::memory_order_acq_rel) != pid) {
        std::lock_guard<std::mutex> lock(m_mutex);
        clearSamplesLocked();
    }
}

void PresentFpsMonitor::clearSamplesLocked()
{
    for (auto &slot : m_slots) {
        slot.samples.clear();
        slot.lastSeenQpc = 0;
    }
    m_everSeen = false;
}

void PresentFpsMonitor::flushSession()
{
#ifdef _WIN32
    if (m_sessionHandle == 0 || m_qpcFreq <= 0) {
        return;
    }
    const int64_t now = queryQpcNow();
    if (m_lastFlushQpc != 0 && (now - m_lastFlushQpc) < (m_qpcFreq / 5)) {
        return;
    }
    m_lastFlushQpc = now;
    TracePropsBuffer flushBuf{};
    initTraceProps(flushBuf);
    ControlTraceW(static_cast<TRACEHANDLE>(m_sessionHandle), nullptr, &flushBuf.props, EVENT_TRACE_CONTROL_FLUSH);
#endif
}

void PresentFpsMonitor::recordSample(uint32_t pid, int slotIdx, int64_t qpc, uint64_t swapchain)
{
    if (slotIdx < 0 || slotIdx >= kSlotCount || m_stopping.load(std::memory_order_relaxed)) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_targetPid.load(std::memory_order_relaxed) != pid) {
        return;
    }
    auto &slot = m_slots[slotIdx];
    slot.samples.push_back(Sample{qpc, swapchain});
    if (qpc > slot.lastSeenQpc) {
        slot.lastSeenQpc = qpc;
    }
    m_everSeen = true;

    const int64_t cutoff = qpc - m_qpcFreq * 2;
    if (slot.samples.size() > kMaxSamplesPerSlot) {
        const auto drop = static_cast<std::ptrdiff_t>(slot.samples.size() - kMaxSamplesPerSlot);
        slot.samples.erase(slot.samples.begin(), slot.samples.begin() + drop);
    } else if (slot.samples.size() > 64 && slot.samples.front().qpc < cutoff) {
        auto it = std::find_if(slot.samples.begin(), slot.samples.end(),
                               [cutoff](const Sample &s) { return s.qpc >= cutoff; });
        slot.samples.erase(slot.samples.begin(), it);
    }
}

bool PresentFpsMonitor::sampleFps(double *outFps)
{
#ifdef _WIN32
    if (!outFps || !m_running.load(std::memory_order_acquire)
        || m_targetPid.load(std::memory_order_relaxed) == 0 || m_qpcFreq <= 0) {
        return false;
    }

    flushSession();
    const int64_t now = queryQpcNow();
    const double freq = static_cast<double>(m_qpcFreq);

    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_everSeen) {
        return false;
    }

    int chosen = -1;
    for (int i = 0; i < kSlotCount; ++i) {
        if (m_slots[i].lastSeenQpc > 0 && (now - m_slots[i].lastSeenQpc) <= m_qpcFreq * 2) {
            chosen = i;
            break;
        }
    }
    if (chosen < 0) {
        *outFps = 0.0;
        return true;
    }

    auto &samples = m_slots[chosen].samples;
    const int64_t winCutoff = now - m_qpcFreq;
    if (!samples.empty() && samples.front().qpc < winCutoff) {
        auto it = std::find_if(samples.begin(), samples.end(),
                               [winCutoff](const Sample &s) { return s.qpc >= winCutoff; });
        samples.erase(samples.begin(), it);
    }
    if (samples.empty()) {
        *outFps = 0.0;
        return true;
    }

    // If a process drives multiple swapchains (e.g. auxiliary tool window),
    // track the most active swapchain so we do not double-count.
    uint64_t primarySc = samples.front().swapchain;
    bool multiSc = false;
    for (const auto &s : samples) {
        if (s.swapchain != primarySc) {
            multiSc = true;
            break;
        }
    }
    if (multiSc) {
        struct ScCount {
            uint64_t sc = 0;
            size_t count = 0;
        };
        std::vector<ScCount> counts;
        for (const auto &s : samples) {
            auto it = std::find_if(counts.begin(), counts.end(),
                                   [&](const ScCount &c) { return c.sc == s.swapchain; });
            if (it != counts.end()) {
                ++it->count;
            } else {
                counts.push_back(ScCount{s.swapchain, 1});
            }
        }
        size_t best = 0;
        for (const auto &c : counts) {
            if (c.count > best) {
                best = c.count;
                primarySc = c.sc;
            }
        }
    }

    size_t count = 0;
    int64_t oldest = 0;
    int64_t newest = 0;
    for (const auto &s : samples) {
        if (s.swapchain != primarySc) {
            continue;
        }
        if (count == 0) {
            oldest = s.qpc;
            newest = s.qpc;
        } else {
            oldest = qMin(oldest, s.qpc);
            newest = qMax(newest, s.qpc);
        }
        ++count;
    }

    if (count == 0) {
        *outFps = 0.0;
        return true;
    }
    const double staleSec = static_cast<double>(qMax<int64_t>(0, now - newest)) / freq;
    if (staleSec > 1.0) {
        *outFps = 0.0;
        return true;
    }
    if (count == 1) {
        *outFps = (staleSec > 0.5) ? 0.0 : 1.0;
        return true;
    }

    const double spanSec = static_cast<double>(qMax<int64_t>(0, newest - oldest)) / freq;
    double fps = 0.0;
    if (staleSec > 0.25) {
        const double totalSec = static_cast<double>(qMax<int64_t>(1, now - oldest)) / freq;
        fps = static_cast<double>(count) / totalSec;
    } else if (spanSec >= 0.05) {
        fps = static_cast<double>(count - 1) / spanSec;
    } else {
        return false;
    }

    *outFps = qBound(0.0, fps, 9999.0);
    return true;
#else
    Q_UNUSED(outFps)
    return false;
#endif
}

#ifdef _WIN32
void __stdcall PresentFpsMonitor::eventRecordCallback(void *rawRecord)
{
    const auto *rec = static_cast<const EVENT_RECORD *>(rawRecord);
    if (!rec || !rec->UserContext) {
        return;
    }
    auto *self = static_cast<PresentFpsMonitor *>(rec->UserContext);
    const uint32_t target = self->m_targetPid.load(std::memory_order_relaxed);
    if (target == 0 || rec->EventHeader.ProcessId != target) {
        return;
    }

    const GUID &prov = rec->EventHeader.ProviderId;
    const USHORT id = rec->EventHeader.EventDescriptor.Id;
    const int64_t qpc = rec->EventHeader.TimeStamp.QuadPart;
    const auto *data = static_cast<const uint8_t *>(rec->UserData);
    const size_t len = rec->UserDataLength;
    const size_t ptrSize = (rec->EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) ? 4u : 8u;

    if (guidEquals(prov, kDxgiProvider)) {
        if (id == kDxgiPresentStart || id == kDxgiPresentMpoStart) {
            if (id == kDxgiPresentStart && data && len >= ptrSize + 4u) {
                uint32_t flags = 0;
                std::memcpy(&flags, data + ptrSize, 4);
                if ((flags & kDxgiPresentTestFlag) != 0u) {
                    return;
                }
            }
            const uint64_t sc = readPointerField(data, len, ptrSize);
            self->recordSample(target, SlotDxgi, qpc, sc);
        }
    } else if (guidEquals(prov, kD3d9Provider)) {
        if (id == kD3d9PresentStart) {
            const uint64_t sc = readPointerField(data, len, ptrSize);
            self->recordSample(target, SlotD3d9, qpc, sc);
        }
    } else if (guidEquals(prov, kDxgKrnlProvider)) {
        if (id == kDxgKrnlPresentInfo) {
            self->recordSample(target, SlotDxgKrnlPresent, qpc, 0);
        } else if (id == kDxgKrnlPresentHistoryStart) {
            self->recordSample(target, SlotDxgKrnlHistory, qpc, 0);
        } else if (id == kDxgKrnlPresentHistoryDetailedStart) {
            self->recordSample(target, SlotDxgKrnlHistoryDetailed, qpc, 0);
        }
    }
}
#endif

} // namespace obscam::platform
