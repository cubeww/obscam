#pragma once

#include "core/Settings.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>
#include <atomic>
#include <cstdint>

namespace obscam::platform {

enum class HotkeyAction : int {
    RecordStop = 1,
    Pause = 2,
    Cancel = 3,
    CaptureImage = 4,
    MuteSpeaker = 5,
    MuteMic = 6,
    ToggleRegionVisible = 7,
    SelectArea = 8,
    CopyClipboard = 9,
    FpsShowHide = 10,
    FpsPosition = 11,
    DrawingMode = 12,
    MaximizeWebcam = 13,
    ToggleWebcamPreview = 14,
    DrawWhiteboard = 15,
    DrawCursor = 16,
    DrawPen = 17,
    DrawHighlighter = 18,
    DrawLine = 19,
    DrawArrow = 20,
    DrawBox = 21,
    DrawEllipse = 22,
    DrawNumbering = 23,
    DrawTextTool = 24,
    DrawEraser = 25,
    DrawClearAll = 26,
};

// System-wide non-consuming hotkey manager backed by Win32 WH_KEYBOARD_LL.
// Installed strictly on demand while at least one binding is active and
// uninstalled during unregisterAll() (e.g., while editing a HotkeyField).
// Matches exact modifier masks and suppresses OS key auto-repeat without
// colliding with RegisterHotKey reservations such as F12.
class HotkeyManager final : public QObject {
    Q_OBJECT

public:
    explicit HotkeyManager(QObject *parent = nullptr);
    ~HotkeyManager() override;

    void syncFromSettings(const Settings &settings);
    void retryFailed();
    void setDrawingActive(bool active);
    void setWebcamPreviewActive(bool active);
    void unregisterAll(bool emitChange = true);

    bool isRegistered(HotkeyAction action) const;
    QString failureReason(HotkeyAction action) const;
    QHash<int, QString> failedBindings() const;

    static bool parseSequence(const QString &sequence, unsigned int *outMods, unsigned int *outVk);

signals:
    void triggered(obscam::platform::HotkeyAction action);
    void registrationChanged();

private:
    void registerBinding(HotkeyAction action, const HotkeyBinding &binding);
    void rebuildHookTable();
    void updateKeyboardHook();
    void resetKeyRepeatState();
    static intptr_t __stdcall keyboardProc(int nCode, uintptr_t wParam, intptr_t lParam);

    struct RegisteredEntry {
        unsigned int mods = 0;
        unsigned int vk = 0;
        QString sequence;
        unsigned int errorCode = 0;
        QString reason;
    };
    struct HookEntry {
        int id = 0;
        unsigned int modMask = 0;
        uint32_t vk = 0;
    };

    QHash<int, RegisteredEntry> m_registered;
    QHash<int, RegisteredEntry> m_failed;
    QVector<HookEntry> m_hookEntries;
    Settings m_lastSettings;
    bool m_hasSettings = false;
    bool m_drawingActive = false;
    bool m_webcamPreviewActive = false;
    void *m_keyboardHook = nullptr;
    uint64_t m_downBits[4]{};
    uint32_t m_lastDownTime[256]{};
    static std::atomic<HotkeyManager *> s_instance;
};

} // namespace obscam::platform
