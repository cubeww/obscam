#include "platform/InputHook.h"

#include "core/Log.h"
#include "platform/HotkeyManager.h"

#include <QByteArray>
#include <QMetaObject>
#include <QStringList>
#include <QtMath>
#include <chrono>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

namespace obscam::platform {
namespace {

constexpr const char *kLogCategory = "input-hook";

QByteArray buildClickWav(double freqHz, int durationMs)
{
    constexpr uint32_t kRate = 44100;
    const uint32_t samples = static_cast<uint32_t>(kRate * durationMs / 1000);
    const uint32_t dataBytes = samples * 2;
    QByteArray wav;
    wav.resize(44 + static_cast<int>(dataBytes));
    char *p = wav.data();

    auto writeU32 = [&](int off, uint32_t v) { std::memcpy(p + off, &v, 4); };
    auto writeU16 = [&](int off, uint16_t v) { std::memcpy(p + off, &v, 2); };

    std::memcpy(p + 0, "RIFF", 4);
    writeU32(4, 36 + dataBytes);
    std::memcpy(p + 8, "WAVEfmt ", 8);
    writeU32(16, 16);
    writeU16(20, 1); // PCM
    writeU16(22, 1); // mono
    writeU32(24, kRate);
    writeU32(28, kRate * 2);
    writeU16(32, 2);
    writeU16(34, 16);
    std::memcpy(p + 36, "data", 4);
    writeU32(40, dataBytes);

    auto *pcm = reinterpret_cast<int16_t *>(p + 44);
    for (uint32_t i = 0; i < samples; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kRate);
        const double env = std::exp(-t * 220.0);
        const double s = std::sin(2.0 * M_PI * freqHz * t) * env * 0.42;
        pcm[i] = static_cast<int16_t>(qBound(-32767, qRound(s * 32767.0), 32767));
    }
    return wav;
}

bool isPureModifierVk(quint32 vk)
{
#ifdef _WIN32
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT
           || vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL
           || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU
           || vk == VK_LWIN || vk == VK_RWIN;
#else
    Q_UNUSED(vk)
    return false;
#endif
}

int64_t monotonicNowNs()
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

} // namespace

std::atomic<InputHook *> InputHook::s_instance{nullptr};

InputHook::InputHook(QObject *parent)
    : QObject(parent)
{
    s_instance.store(this, std::memory_order_release);
}

InputHook::~InputHook()
{
    m_rawClickFn.store(nullptr, std::memory_order_release);
    setMouseEnabled(false);
    m_keystrokeEnabled = false;
    m_pttEnabled = false;
    m_emitKeystrokes.store(false, std::memory_order_relaxed);
    m_pttVk.store(0, std::memory_order_relaxed);
    updateKeyboardHook();
    InputHook *expected = this;
    s_instance.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

void InputHook::setMouseEnabled(bool enabled)
{
#ifdef _WIN32
    if (enabled && !m_mouseHook) {
        POINT pt{};
        if (GetCursorPos(&pt)) {
            m_mouseX.store(pt.x, std::memory_order_relaxed);
            m_mouseY.store(pt.y, std::memory_order_relaxed);
        }
        m_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, reinterpret_cast<HOOKPROC>(&InputHook::mouseProc),
                                        GetModuleHandleW(nullptr), 0);
        if (!m_mouseHook) {
            Log::warning(kLogCategory, QStringLiteral("SetWindowsHookExW(WH_MOUSE_LL) failed (err=%1)").arg(GetLastError()));
        }
    } else if (!enabled && m_mouseHook) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_mouseHook));
        m_mouseHook = nullptr;
    }
#else
    Q_UNUSED(enabled)
#endif
}

void InputHook::setRawClickCallback(RawClickFn fn)
{
    m_rawClickFn.store(fn, std::memory_order_release);
}

void InputHook::setKeyboardEnabled(bool enabled)
{
    m_keystrokeEnabled = enabled;
    m_emitKeystrokes.store(enabled, std::memory_order_release);
    updateKeyboardHook();
}

void InputHook::setPttKey(bool enabled, const QString &sequence)
{
    quint32 vk = 0;
#ifdef _WIN32
    if (enabled) {
        const QString up = sequence.trimmed().toUpper();
        if (up == QLatin1String("CTRL") || up == QLatin1String("CONTROL")) vk = VK_CONTROL;
        else if (up == QLatin1String("SHIFT")) vk = VK_SHIFT;
        else if (up == QLatin1String("ALT")) vk = VK_MENU;
        else if (up == QLatin1String("CAPSLOCK") || up == QLatin1String("CAPS LOCK")) vk = VK_CAPITAL;
        else {
            unsigned int mods = 0;
            unsigned int parsed = 0;
            if (HotkeyManager::parseSequence(sequence, &mods, &parsed)) {
                vk = static_cast<quint32>(parsed);
            }
        }
    }
#else
    Q_UNUSED(sequence)
#endif
    const bool active = enabled && (vk != 0);
    m_pttEnabled = active;
    m_pttVk.store(active ? vk : 0u, std::memory_order_release);
    if (!active) {
        const bool was = m_pttPressed.exchange(false, std::memory_order_acq_rel);
        if (was) {
            emit pttStateChanged(false);
        }
    }
#ifdef _WIN32
    else {
        const bool held = (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0;
        const bool was = m_pttPressed.exchange(held, std::memory_order_acq_rel);
        if (was != held) {
            emit pttStateChanged(held);
        }
    }
#endif
    updateKeyboardHook();
}

void InputHook::updateKeyboardHook()
{
#ifdef _WIN32
    const bool want = m_keystrokeEnabled || m_pttEnabled;
    if (want && !m_keyboardHook) {
        m_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, reinterpret_cast<HOOKPROC>(&InputHook::keyboardProc),
                                           GetModuleHandleW(nullptr), 0);
        if (!m_keyboardHook) {
            Log::warning(kLogCategory, QStringLiteral("SetWindowsHookExW(WH_KEYBOARD_LL) failed (err=%1)").arg(GetLastError()));
        }
    } else if (!want && m_keyboardHook) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_keyboardHook));
        m_keyboardHook = nullptr;
    }
#endif
}

bool InputHook::matchesPttVk(quint32 vk, quint32 targetVk)
{
    if (targetVk == 0) return false;
    if (vk == targetVk) return true;
#ifdef _WIN32
    if (targetVk == VK_CONTROL && (vk == VK_LCONTROL || vk == VK_RCONTROL)) return true;
    if (targetVk == VK_SHIFT && (vk == VK_LSHIFT || vk == VK_RSHIFT)) return true;
    if (targetVk == VK_MENU && (vk == VK_LMENU || vk == VK_RMENU)) return true;
#endif
    return false;
}

QPoint InputHook::latestMousePos() const
{
#ifdef _WIN32
    if (m_mouseHook) {
        POINT pt{};
        if (GetCursorPos(&pt)) {
            return {pt.x, pt.y};
        }
    }
#endif
    return {m_mouseX.load(std::memory_order_relaxed), m_mouseY.load(std::memory_order_relaxed)};
}

void InputHook::playClickCue(bool rightButton)
{
#ifdef _WIN32
    static const QByteArray leftWav = buildClickWav(1480.0, 26);
    static const QByteArray rightWav = buildClickWav(980.0, 28);
    const QByteArray &wav = rightButton ? rightWav : leftWav;
    PlaySoundW(reinterpret_cast<LPCWSTR>(wav.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#else
    Q_UNUSED(rightButton)
#endif
}

intptr_t __stdcall InputHook::mouseProc(int nCode, uintptr_t wParam, intptr_t lParam)
{
#ifdef _WIN32
    if (nCode == HC_ACTION && lParam != 0) {
        if (InputHook *self = s_instance.load(std::memory_order_acquire)) {
            const auto *ms = reinterpret_cast<const MSLLHOOKSTRUCT *>(lParam);
            self->m_mouseX.store(ms->pt.x, std::memory_order_relaxed);
            self->m_mouseY.store(ms->pt.y, std::memory_order_relaxed);
            int btn = -1;
            if (wParam == WM_LBUTTONDOWN) btn = 0;
            else if (wParam == WM_RBUTTONDOWN) btn = 1;
            else if (wParam == WM_MBUTTONDOWN) btn = 2;
            if (btn >= 0) {
                if (RawClickFn fn = self->m_rawClickFn.load(std::memory_order_acquire)) {
                    fn(btn, ms->pt.x, ms->pt.y, monotonicNowNs());
                }
                const QPoint pt(ms->pt.x, ms->pt.y);
                QMetaObject::invokeMethod(self, [self, btn, pt]() {
                    emit self->mousePressed(btn, pt);
                }, Qt::QueuedConnection);
            }
        }
    }
    return static_cast<intptr_t>(CallNextHookEx(nullptr, nCode, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam)));
#else
    Q_UNUSED(nCode)
    Q_UNUSED(wParam)
    Q_UNUSED(lParam)
    return 0;
#endif
}

intptr_t __stdcall InputHook::keyboardProc(int nCode, uintptr_t wParam, intptr_t lParam)
{
#ifdef _WIN32
    if (nCode == HC_ACTION && lParam != 0) {
        const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        if (isDown || isUp) {
            if (InputHook *self = s_instance.load(std::memory_order_acquire)) {
                const auto *ks = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
                const quint32 vk = ks->vkCode;
                const quint32 pttVk = self->m_pttVk.load(std::memory_order_acquire);
                if (pttVk != 0 && matchesPttVk(vk, pttVk)) {
                    const bool prev = self->m_pttPressed.exchange(isDown, std::memory_order_acq_rel);
                    if (prev != isDown) {
                        QMetaObject::invokeMethod(self, [self, isDown]() {
                            emit self->pttStateChanged(isDown);
                        }, Qt::QueuedConnection);
                    }
                }
                if (isDown && self->m_emitKeystrokes.load(std::memory_order_acquire) && !isPureModifierVk(vk)) {
                    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                    const bool win = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0)
                                     || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);
                    const quint32 scan = ks->scanCode;
                    QMetaObject::invokeMethod(self, [self, vk, scan, ctrl, shift, alt, win]() {
                        const QString lbl = formatKeyLabel(vk, scan, ctrl, shift, alt, win);
                        if (!lbl.isEmpty()) {
                            emit self->keyPressed(lbl, vk);
                        }
                    }, Qt::QueuedConnection);
                }
            }
        }
    }
    return static_cast<intptr_t>(CallNextHookEx(nullptr, nCode, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam)));
#else
    Q_UNUSED(nCode)
    Q_UNUSED(wParam)
    Q_UNUSED(lParam)
    return 0;
#endif
}

QString InputHook::formatKeyLabel(quint32 vk, quint32 scanCode, bool ctrl, bool shift, bool alt, bool win)
{
#ifdef _WIN32
    QString key;
    if (vk >= 'A' && vk <= 'Z') {
        key = QString(QChar::fromLatin1(static_cast<char>(vk)));
    } else if (vk >= '0' && vk <= '9') {
        key = QString(QChar::fromLatin1(static_cast<char>(vk)));
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        key = QStringLiteral("F%1").arg(vk - VK_F1 + 1);
    } else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        key = QStringLiteral("Num %1").arg(vk - VK_NUMPAD0);
    } else {
        switch (vk) {
        case VK_SPACE: key = QStringLiteral("Space"); break;
        case VK_RETURN: key = QStringLiteral("Enter"); break;
        case VK_TAB: key = QStringLiteral("Tab"); break;
        case VK_BACK: key = QStringLiteral("Backspace"); break;
        case VK_ESCAPE: key = QStringLiteral("Esc"); break;
        case VK_DELETE: key = QStringLiteral("Del"); break;
        case VK_INSERT: key = QStringLiteral("Ins"); break;
        case VK_HOME: key = QStringLiteral("Home"); break;
        case VK_END: key = QStringLiteral("End"); break;
        case VK_PRIOR: key = QStringLiteral("PgUp"); break;
        case VK_NEXT: key = QStringLiteral("PgDn"); break;
        case VK_UP: key = QStringLiteral("Up"); break;
        case VK_DOWN: key = QStringLiteral("Down"); break;
        case VK_LEFT: key = QStringLiteral("Left"); break;
        case VK_RIGHT: key = QStringLiteral("Right"); break;
        case VK_CAPITAL: key = QStringLiteral("CapsLock"); break;
        case VK_SNAPSHOT: key = QStringLiteral("PrtSc"); break;
        default: {
            wchar_t buf[64]{};
            const LONG lp = static_cast<LONG>(scanCode << 16);
            const int len = GetKeyNameTextW(lp, buf, static_cast<int>(std::size(buf)));
            if (len > 0) {
                key = QString::fromWCharArray(buf, len).trimmed();
            }
            break;
        }
        }
    }
    if (key.isEmpty()) {
        return {};
    }
    QStringList parts;
    if (ctrl) parts << QStringLiteral("Ctrl");
    if (alt) parts << QStringLiteral("Alt");
    if (shift) parts << QStringLiteral("Shift");
    if (win) parts << QStringLiteral("Win");
    parts << key;
    return parts.join(QStringLiteral(" + "));
#else
    Q_UNUSED(vk)
    Q_UNUSED(scanCode)
    Q_UNUSED(ctrl)
    Q_UNUSED(shift)
    Q_UNUSED(alt)
    Q_UNUSED(win)
    return {};
#endif
}

} // namespace obscam::platform
