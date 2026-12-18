#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QHash>
#include <QSize>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QTabWidget;

namespace obscam::ui {

class HotkeyField;

// Native light 6-tab Advanced options dialog (B037-B048):
// General, Output, Hooking, Language, Hotkeys, Others.
// Edits a transactional Settings draft committed atomically on OK (and rolled
// back in full on Cancel/Esc, including nested sub-dialogs and Reset).
class AdvancedDialog final : public QDialog {
    Q_OBJECT

public:
    AdvancedDialog(const Settings &current,
                   const QStringList &availableVideoEncoders,
                   const QStringList &gpuAdapters,
                   const QSize &currentBaseSize,
                   bool hasActiveTargetMode,
                   bool sessionActive,
                   bool currentlyElevated,
                   QWidget *centerOver = nullptr,
                   const QHash<int, QString> &hotkeyFailures = {});

    void setHotkeyFailures(const QHash<int, QString> &failures);

    const Settings &resultSettings() const { return m_draft; }
    bool restartRequested() const { return m_restartRequested; }
    bool restartElevated() const { return m_restartElevated; }
    bool timerRequested() const { return m_timerRequested; }
    const TimerSettings &requestedTimer() const { return m_requestedTimer; }

signals:
    void retryHotkeysRequested();

private:
    struct HotkeyRow {
        QCheckBox *check = nullptr;
        HotkeyField *field = nullptr;
        QPushButton *resetBtn = nullptr;
        HotkeyBinding *target = nullptr;
        HotkeyBinding defaultBinding;
        int actionId = 0;
    };

    QWidget *buildGeneralTab();
    QWidget *buildOutputTab();
    QWidget *buildHookingTab();
    QWidget *buildLanguageTab();
    QWidget *buildHotkeysTab();
    QWidget *buildOthersTab();

    void loadFromDraft();
    void refreshHotkeyErrors();
    void updateNamingPreview();
    void updateLanguageNote();
    void updateRestartButton();

    Settings m_draft;
    UacPolicy m_initialUacPolicy = UacPolicy::AdminForGameOnly;
    QStringList m_availableEncoders;
    QStringList m_gpuAdapters;
    QSize m_baseSize;
    bool m_hasActiveTargetMode = false;
    bool m_sessionActive = false;
    bool m_currentlyElevated = false;
    bool m_restartRequested = false;
    bool m_restartElevated = false;
    bool m_timerRequested = false;
    TimerSettings m_requestedTimer;
    bool m_syncing = false;

    QTabWidget *m_tabs = nullptr;

    // General
    QCheckBox *m_alwaysOnTop = nullptr;
    QCheckBox *m_startMinimized = nullptr;
    QCheckBox *m_showFpsInVideo = nullptr;
    QCheckBox *m_showTipBar = nullptr;
    QCheckBox *m_suppressBalloons = nullptr;
    QCheckBox *m_runOnStartup = nullptr;
    QCheckBox *m_recordOnStartup = nullptr;
    QComboBox *m_startupDisplayCombo = nullptr;

    // Output
    QLineEdit *m_outputFolderEdit = nullptr;
    QCheckBox *m_writeCaching = nullptr;
    QCheckBox *m_createSubfolder = nullptr;
    QRadioButton *m_subTargetRadio = nullptr;
    QRadioButton *m_subTypeRadio = nullptr;
    QRadioButton *m_subDateRadio = nullptr;
    QLabel *m_previewLabel = nullptr;
    QComboBox *m_prefixCombo = nullptr;
    QComboBox *m_suffixCombo = nullptr;
    QLineEdit *m_customPrefixEdit = nullptr;

    // Hooking
    QCheckBox *m_hkOpenGl = nullptr;
    QCheckBox *m_hkDirectDraw = nullptr;
    QCheckBox *m_hkDx7 = nullptr;
    QCheckBox *m_hkDx8 = nullptr;
    QCheckBox *m_hkDx9 = nullptr;
    QCheckBox *m_hkDx10 = nullptr;
    QCheckBox *m_hkDx11 = nullptr;
    QCheckBox *m_hkDx12 = nullptr;
    QCheckBox *m_hkVulkan = nullptr;
    QCheckBox *m_hkUwp = nullptr;
    QCheckBox *m_hkDisableBrowsers = nullptr;
    QCheckBox *m_hkBlockOverlay = nullptr;

    // Language
    QComboBox *m_languageCombo = nullptr;
    QLabel *m_languageRestartNote = nullptr;

    // Hotkeys
    QWidget *m_hotkeyBanner = nullptr;
    QLabel *m_hotkeyBannerLabel = nullptr;
    QHash<int, QString> m_hotkeyFailures;
    QVector<HotkeyRow> m_hotkeyRows;

    // Others
    QRadioButton *m_uacStandard = nullptr;
    QRadioButton *m_uacAlways = nullptr;
    QRadioButton *m_uacGameOnly = nullptr;
    QPushButton *m_restartBtn = nullptr;
};

} // namespace obscam::ui
