#include "platform/HotkeyManager.h"

#include "core/Log.h"

#include <QMetaObject>
#include <QStringList>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif
#endif

namespace obscam::platform {
namespace {

constexpr const char *kLogCategory = "hotkeys";

#ifdef _WIN32
// Longest Windows keyboard repeat delay (SPI_GETKEYBOARDDELAY = 1000 ms) plus margin.
// Any same-VK keydown arriving later than this without an intervening keyup means the
// keyup was dropped (e.g., while focus moved to an elevated window).
constexpr uint32_t kMaxAutoRepeatGapMs = 1200u;

bool isPureModifierVk(uint32_t vk)
{
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT
           || vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL
           || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU
           || vk == VK_LWIN || vk == VK_RWIN;
}
#endif

unsigned int keyNameToVk(const QString &raw)
{
    const QString k = raw.trimmed().toUpper();
    if (k.size() == 1) {
        const QChar ch = k.at(0);
        if ((ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
            || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))) {
            return static_cast<unsigned int>(ch.unicode());
        }
    }
    if (k.startsWith(QLatin1Char('F')) && k.size() <= 3) {
        bool ok = false;
        const int num = k.mid(1).toInt(&ok);
        if (ok && num >= 1 && num <= 24) {
            return VK_F1 + static_cast<unsigned int>(num - 1);
        }
    }
#ifdef _WIN32
    if (k == QLatin1String("SPACE")) return VK_SPACE;
    if (k == QLatin1String("TAB")) return VK_TAB;
    if (k == QLatin1String("RETURN") || k == QLatin1String("ENTER")) return VK_RETURN;
    if (k == QLatin1String("ESC") || k == QLatin1String("ESCAPE")) return VK_ESCAPE;
    if (k == QLatin1String("BACKSPACE")) return VK_BACK;
    if (k == QLatin1String("DELETE") || k == QLatin1String("DEL")) return VK_DELETE;
    if (k == QLatin1String("INSERT") || k == QLatin1String("INS")) return VK_INSERT;
    if (k == QLatin1String("HOME")) return VK_HOME;
    if (k == QLatin1String("END")) return VK_END;
    if (k == QLatin1String("PGUP") || k == QLatin1String("PAGEUP")) return VK_PRIOR;
    if (k == QLatin1String("PGDOWN") || k == QLatin1String("PAGEDOWN")) return VK_NEXT;
    if (k == QLatin1String("UP")) return VK_UP;
    if (k == QLatin1String("DOWN")) return VK_DOWN;
    if (k == QLatin1String("LEFT")) return VK_LEFT;
    if (k == QLatin1String("RIGHT")) return VK_RIGHT;
    if (k == QLatin1String("PRINT") || k == QLatin1String("PRINTSCREEN")) return VK_SNAPSHOT;
    if (k == QLatin1String("PAUSE")) return VK_PAUSE;
    if (k == QLatin1String("MINUS") || k == QLatin1String("-")) return VK_OEM_MINUS;
    if (k == QLatin1String("EQUAL") || k == QLatin1String("=")) return VK_OEM_PLUS;
    if (k == QLatin1String("[")) return VK_OEM_4;
    if (k == QLatin1String("]")) return VK_OEM_6;
    if (k == QLatin1String(";")) return VK_OEM_1;
    if (k == QLatin1String("'")) return VK_OEM_7;
    if (k == QLatin1String(",")) return VK_OEM_COMMA;
    if (k == QLatin1String(".")) return VK_OEM_PERIOD;
    if (k == QLatin1String("/")) return VK_OEM_2;
    if (k == QLatin1String("\\")) return VK_OEM_5;
    if (k == QLatin1String("`")) return VK_OEM_3;
#endif
    return 0;
}

} // namespace

std::atomic<HotkeyManager *> HotkeyManager::s_instance{nullptr};

HotkeyManager::HotkeyManager(QObject *parent)
    : QObject(parent)
{
    s_instance.store(this, std::memory_order_release);
}

HotkeyManager::~HotkeyManager()
{
    unregisterAll(false);
    HotkeyManager *expected = this;
    s_instance.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

bool HotkeyManager::parseSequence(const QString &sequence, unsigned int *outMods, unsigned int *outVk)
{
#ifdef _WIN32
    const QString trimmed = sequence.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    const QStringList parts = trimmed.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return false;
    }
    unsigned int mods = MOD_NOREPEAT;
    unsigned int vk = 0;
    for (int i = 0; i < parts.size(); ++i) {
        const QString p = parts[i].trimmed().toUpper();
        if (p == QLatin1String("CTRL") || p == QLatin1String("CONTROL")) {
            mods |= MOD_CONTROL;
        } else if (p == QLatin1String("SHIFT")) {
            mods |= MOD_SHIFT;
        } else if (p == QLatin1String("ALT")) {
            mods |= MOD_ALT;
        } else if (p == QLatin1String("META") || p == QLatin1String("WIN")) {
            mods |= MOD_WIN;
        } else {
            vk = keyNameToVk(p);
        }
    }
    if (vk == 0) {
        return false;
    }
    *outMods = mods;
    *outVk = vk;
    return true;
#else
    Q_UNUSED(sequence)
    Q_UNUSED(outMods)
    Q_UNUSED(outVk)
    return false;
#endif
}

void HotkeyManager::registerBinding(HotkeyAction action, const HotkeyBinding &binding)
{
#ifdef _WIN32
    const int id = static_cast<int>(action);
    unsigned int mods = 0;
    unsigned int vk = 0;
    const QString trimmed = binding.sequence.trimmed();
    const bool parsed = parseSequence(trimmed, &mods, &vk);
    const bool want = binding.enabled && parsed;

    if (m_registered.contains(id)) {
        const RegisteredEntry &cur = m_registered[id];
        if (want && cur.mods == mods && cur.vk == vk) {
            return;
        }
        m_registered.remove(id);
    }

    if (!want) {
        if (binding.enabled && !trimmed.isEmpty() && !parsed) {
            const QString reason = QStringLiteral("Unsupported or invalid shortcut");
            m_failed.insert(id, RegisteredEntry{0, 0, trimmed, 0, reason});
        } else {
            m_failed.remove(id);
        }
        return;
    }

    m_failed.remove(id);

    // Avoid registering two actions to the exact same (mods, vk) pair.
    for (auto it = m_registered.cbegin(); it != m_registered.cend(); ++it) {
        if (it->mods == mods && it->vk == vk) {
            const QString reason = QStringLiteral("Duplicate of another Obscam hotkey");
            m_failed.insert(id, RegisteredEntry{mods, vk, trimmed, 0, reason});
            Log::warning(kLogCategory, QStringLiteral("Skipping duplicate hotkey '%1' for action %2").arg(trimmed).arg(id));
            return;
        }
    }

    m_registered.insert(id, RegisteredEntry{mods, vk, trimmed, 0, {}});
    Log::debug(kLogCategory, QStringLiteral("Registered global hotkey '%1' (action %2)").arg(trimmed).arg(id));
#else
    Q_UNUSED(action)
    Q_UNUSED(binding)
#endif
}

void HotkeyManager::syncFromSettings(const Settings &settings)
{
    const QHash<int, QString> prevFailed = failedBindings();
    QHash<int, QString> prevReg;
    for (auto it = m_registered.cbegin(); it != m_registered.cend(); ++it) {
        prevReg.insert(it.key(), it->sequence);
    }

    m_lastSettings = settings;
    m_hasSettings = true;
    const bool drawingActive = m_drawingActive;
    const bool webcamPreviewActive = m_webcamPreviewActive;

    registerBinding(HotkeyAction::RecordStop, settings.recording.recordStopHotkey);
    registerBinding(HotkeyAction::Pause, settings.recording.pauseHotkey);
    registerBinding(HotkeyAction::Cancel, settings.recording.cancelHotkey);
    registerBinding(HotkeyAction::CaptureImage, settings.image.captureHotkey);
    registerBinding(HotkeyAction::MuteSpeaker, settings.recording.muteSpeakerHotkey);
    registerBinding(HotkeyAction::MuteMic, settings.recording.muteMicHotkey);
    registerBinding(HotkeyAction::ToggleRegionVisible, settings.recording.toggleRegionHotkey);
    registerBinding(HotkeyAction::SelectArea, settings.recording.selectAreaHotkey);
    registerBinding(HotkeyAction::CopyClipboard, HotkeyBinding{true, QStringLiteral("Ctrl+Alt+C")});
    registerBinding(HotkeyAction::FpsShowHide, settings.fps.showHideHotkey);
    registerBinding(HotkeyAction::FpsPosition, settings.fps.positionHotkey);
    registerBinding(HotkeyAction::DrawingMode, settings.recording.drawingModeHotkey);

    const HotkeyBinding off{false, {}};
    registerBinding(HotkeyAction::MaximizeWebcam,
                    webcamPreviewActive ? settings.recording.maximizeWebcamHotkey : off);
    registerBinding(HotkeyAction::ToggleWebcamPreview,
                    (webcamPreviewActive && settings.recording.webcamPreviewOnScreen)
                        ? settings.recording.webcamPreviewHotkey
                        : off);

    const auto &dh = settings.drawingHotkeys;
    registerBinding(HotkeyAction::DrawWhiteboard, drawingActive ? dh.whiteboard : off);
    registerBinding(HotkeyAction::DrawCursor, drawingActive ? dh.cursor : off);
    registerBinding(HotkeyAction::DrawPen, drawingActive ? dh.pen : off);
    registerBinding(HotkeyAction::DrawHighlighter, drawingActive ? dh.highlighter : off);
    registerBinding(HotkeyAction::DrawLine, drawingActive ? dh.line : off);
    registerBinding(HotkeyAction::DrawArrow, drawingActive ? dh.arrow : off);
    registerBinding(HotkeyAction::DrawBox, drawingActive ? dh.box : off);
    registerBinding(HotkeyAction::DrawEllipse, drawingActive ? dh.ellipse : off);
    registerBinding(HotkeyAction::DrawNumbering, drawingActive ? dh.numbering : off);
    registerBinding(HotkeyAction::DrawTextTool, drawingActive ? dh.text : off);
    registerBinding(HotkeyAction::DrawEraser, drawingActive ? dh.eraser : off);
    registerBinding(HotkeyAction::DrawClearAll, drawingActive ? dh.clearAll : off);

    rebuildHookTable();
    updateKeyboardHook();

    QHash<int, QString> curReg;
    for (auto it = m_registered.cbegin(); it != m_registered.cend(); ++it) {
        curReg.insert(it.key(), it->sequence);
    }
    if (failedBindings() != prevFailed || curReg != prevReg) {
        emit registrationChanged();
    }
}

void HotkeyManager::retryFailed()
{
    m_failed.clear();
    if (m_hasSettings) {
        syncFromSettings(m_lastSettings);
    } else {
        emit registrationChanged();
    }
}

bool HotkeyManager::isRegistered(HotkeyAction action) const
{
    return m_registered.contains(static_cast<int>(action));
}

QString HotkeyManager::failureReason(HotkeyAction action) const
{
    const auto it = m_failed.constFind(static_cast<int>(action));
    return (it != m_failed.cend()) ? it->reason : QString();
}

QHash<int, QString> HotkeyManager::failedBindings() const
{
    QHash<int, QString> out;
    for (auto it = m_failed.cbegin(); it != m_failed.cend(); ++it) {
        out.insert(it.key(), it->reason);
    }
    return out;
}

void HotkeyManager::setDrawingActive(bool active)
{
    if (m_drawingActive == active) {
        return;
    }
    m_drawingActive = active;
    if (m_hasSettings) {
        syncFromSettings(m_lastSettings);
    }
}

void HotkeyManager::setWebcamPreviewActive(bool active)
{
    if (m_webcamPreviewActive == active) {
        return;
    }
    m_webcamPreviewActive = active;
    if (m_hasSettings) {
        syncFromSettings(m_lastSettings);
    }
}

void HotkeyManager::unregisterAll(bool emitChange)
{
    const bool hadAny = !m_registered.isEmpty() || !m_failed.isEmpty();
    m_registered.clear();
    m_failed.clear();
    m_hookEntries.clear();
    updateKeyboardHook();
    resetKeyRepeatState();
    if (emitChange && hadAny) {
        emit registrationChanged();
    }
}

void HotkeyManager::rebuildHookTable()
{
    m_hookEntries.clear();
#ifdef _WIN32
    m_hookEntries.reserve(m_registered.size());
    constexpr unsigned int kModBits = MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN;
    for (auto it = m_registered.cbegin(); it != m_registered.cend(); ++it) {
        if (it->vk < 256u) {
            m_hookEntries.push_back(HookEntry{it.key(), it->mods & kModBits, static_cast<uint32_t>(it->vk)});
        }
    }
#endif
}

void HotkeyManager::updateKeyboardHook()
{
#ifdef _WIN32
    const bool want = !m_hookEntries.isEmpty();
    if (want && !m_keyboardHook) {
        resetKeyRepeatState();
        m_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL,
                                           reinterpret_cast<HOOKPROC>(&HotkeyManager::keyboardProc),
                                           GetModuleHandleW(nullptr), 0);
        if (!m_keyboardHook) {
            const DWORD err = GetLastError();
            const QString reason = QStringLiteral("Global keyboard hook failed (error %1)").arg(err);
            Log::warning(kLogCategory, QStringLiteral("SetWindowsHookExW(WH_KEYBOARD_LL) failed (err=%1)").arg(err));
            for (auto it = m_registered.begin(); it != m_registered.end(); ++it) {
                RegisteredEntry failed = it.value();
                failed.errorCode = static_cast<unsigned int>(err);
                failed.reason = reason;
                m_failed.insert(it.key(), failed);
            }
            m_registered.clear();
            m_hookEntries.clear();
        } else {
            Log::debug(kLogCategory, QStringLiteral("Installed WH_KEYBOARD_LL hook (%1 active hotkeys)").arg(m_hookEntries.size()));
        }
    } else if (!want && m_keyboardHook) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_keyboardHook));
        m_keyboardHook = nullptr;
        resetKeyRepeatState();
        Log::debug(kLogCategory, QStringLiteral("Uninstalled WH_KEYBOARD_LL hook"));
    }
#endif
}

void HotkeyManager::resetKeyRepeatState()
{
    std::memset(m_downBits, 0, sizeof(m_downBits));
    std::memset(m_lastDownTime, 0, sizeof(m_lastDownTime));
}

intptr_t __stdcall HotkeyManager::keyboardProc(int nCode, uintptr_t wParam, intptr_t lParam)
{
#ifdef _WIN32
    if (nCode == HC_ACTION && lParam != 0) {
        const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        if (isDown || isUp) {
            if (HotkeyManager *self = s_instance.load(std::memory_order_acquire)) {
                const auto *ks = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
                const uint32_t vk = static_cast<uint32_t>(ks->vkCode);
                if (vk < 256u) {
                    const uint32_t word = vk >> 6;
                    const uint64_t bit = 1ull << (vk & 63u);
                    if (isUp) {
                        self->m_downBits[word] &= ~bit;
                    } else if (!isPureModifierVk(vk)) {
                        const uint32_t now = static_cast<uint32_t>(ks->time);
                        const bool wasDown = (self->m_downBits[word] & bit) != 0;
                        const bool isRepeat = wasDown
                                              && (static_cast<uint32_t>(now - self->m_lastDownTime[vk]) <= kMaxAutoRepeatGapMs);
                        self->m_downBits[word] |= bit;
                        self->m_lastDownTime[vk] = now;

                        if (!isRepeat && !self->m_hookEntries.isEmpty()) {
                            unsigned int modMask = 0;
                            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) modMask |= MOD_CONTROL;
                            if (GetAsyncKeyState(VK_SHIFT) & 0x8000) modMask |= MOD_SHIFT;
                            if ((GetAsyncKeyState(VK_MENU) & 0x8000) || (ks->flags & LLKHF_ALTDOWN)) modMask |= MOD_ALT;
                            if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) modMask |= MOD_WIN;

                            for (const HookEntry &e : self->m_hookEntries) {
                                if (e.vk == vk && e.modMask == modMask) {
                                    const int id = e.id;
                                    const auto action = static_cast<HotkeyAction>(id);
                                    QMetaObject::invokeMethod(self, [self, id, action]() {
                                        if (self->m_registered.contains(id)) {
                                            emit self->triggered(action);
                                        }
                                    }, Qt::QueuedConnection);
                                    break;
                                }
                            }
                        }
                    }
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

} // namespace obscam::platform
