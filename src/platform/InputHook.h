#pragma once

#include <QObject>
#include <QPoint>
#include <QString>
#include <atomic>
#include <cstdint>

namespace obscam::platform {

// Lightweight non-blocking Win32 WH_MOUSE_LL / WH_KEYBOARD_LL hook installed
// strictly on demand for mouse click/highlight effects, keystroke badges, and
// click audio cues. Cursor moves are sampled via atomics (no queue flood).
class InputHook final : public QObject {
    Q_OBJECT

public:
    explicit InputHook(QObject *parent = nullptr);
    ~InputHook() override;

    using RawClickFn = void (*)(int button, int physX, int physY, int64_t timeNs);

    void setMouseEnabled(bool enabled);
    void setRawClickCallback(RawClickFn fn);
    void setKeyboardEnabled(bool enabled);
    void setPttKey(bool enabled, const QString &sequence);
    bool isMouseEnabled() const { return m_mouseHook != nullptr; }
    bool isKeyboardEnabled() const { return m_keyboardHook != nullptr; }
    bool isPttPressed() const { return m_pttPressed.load(std::memory_order_relaxed); }

    QPoint latestMousePos() const;
    static void playClickCue(bool rightButton);

signals:
    // button: 0 = left, 1 = right, 2 = middle
    void mousePressed(int button, const QPoint &physicalPos);
    void keyPressed(const QString &label, quint32 vk);
    void pttStateChanged(bool pressed);

private:
    void updateKeyboardHook();
    static bool matchesPttVk(quint32 vk, quint32 targetVk);
    static intptr_t __stdcall mouseProc(int nCode, uintptr_t wParam, intptr_t lParam);
    static intptr_t __stdcall keyboardProc(int nCode, uintptr_t wParam, intptr_t lParam);
    static QString formatKeyLabel(quint32 vk, quint32 scanCode, bool ctrl, bool shift, bool alt, bool win);

    void *m_mouseHook = nullptr;
    void *m_keyboardHook = nullptr;
    bool m_keystrokeEnabled = false;
    bool m_pttEnabled = false;
    std::atomic<quint32> m_pttVk{0};
    std::atomic<bool> m_pttPressed{false};
    std::atomic<bool> m_emitKeystrokes{false};
    std::atomic<RawClickFn> m_rawClickFn{nullptr};
    std::atomic<int> m_mouseX{0};
    std::atomic<int> m_mouseY{0};
    static std::atomic<InputHook *> s_instance;
};

} // namespace obscam::platform
