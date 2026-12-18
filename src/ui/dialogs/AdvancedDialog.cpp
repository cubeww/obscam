#include "ui/dialogs/AdvancedDialog.h"

#include "core/I18n.h"
#include "core/OutputNaming.h"
#include "platform/DisplayInfo.h"
#include "platform/HotkeyManager.h"
#include "platform/WindowUtils.h"
#include "ui/dialogs/AutoCompleteDialog.h"
#include "ui/dialogs/BlockedProcessDialog.h"
#include "ui/dialogs/RecordingSettingsDialog.h"
#include "ui/dialogs/RecoveryDialog.h"
#include "ui/dialogs/TimerSettingsDialog.h"
#include "ui/dialogs/VideoFormatDialog.h"
#include "ui/widgets/HotkeyField.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

AdvancedDialog::AdvancedDialog(const Settings &current,
                               const QStringList &availableVideoEncoders,
                               const QStringList &gpuAdapters,
                               const QSize &currentBaseSize,
                               bool hasActiveTargetMode,
                               bool sessionActive,
                               bool currentlyElevated,
                               QWidget *centerOver,
                               const QHash<int, QString> &hotkeyFailures)
    : QDialog(nullptr)
    , m_draft(current)
    , m_initialUacPolicy(current.general.uacPolicy)
    , m_availableEncoders(availableVideoEncoders)
    , m_gpuAdapters(gpuAdapters)
    , m_baseSize(currentBaseSize.isValid() ? currentBaseSize : QSize(1920, 1080))
    , m_hasActiveTargetMode(hasActiveTargetMode)
    , m_sessionActive(sessionActive)
    , m_currentlyElevated(currentlyElevated)
    , m_hotkeyFailures(hotkeyFailures)
{
    setWindowTitle(tr("Advanced options"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildGeneralTab(), tr("General"));
    m_tabs->addTab(buildOutputTab(), tr("Output"));
    m_tabs->addTab(buildHookingTab(), tr("Hooking"));
    m_tabs->addTab(buildLanguageTab(), tr("Language"));
    m_tabs->addTab(buildHotkeysTab(), tr("Hotkeys"));
    m_tabs->addTab(buildOthersTab(), tr("Others"));
    root->addWidget(m_tabs, 1);

    auto *btns = new QHBoxLayout();
    auto *resetBtn = new QPushButton(tr("Reset"), this);
    resetBtn->setFixedSize(92, 27);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        const auto ans = QMessageBox::question(
            this, tr("Reset settings"),
            tr("Reset all Obscam settings to their default values?\n"
               "Click Cancel to discard this change."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ans == QMessageBox::Yes) {
            const bool hadPos = m_draft.ui.hasWindowPosition;
            const QPoint savedPos = m_draft.ui.windowPosition;
            const bool collapsed = m_draft.ui.collapsed;
            m_draft = Settings::createDefaults();
            m_draft.ui.hasWindowPosition = hadPos;
            m_draft.ui.windowPosition = savedPos;
            m_draft.ui.collapsed = collapsed;
            loadFromDraft();
        }
    });

    auto *okBtn = new QPushButton(tr("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(92, 27);
    auto *cancelBtn = new QPushButton(tr("Cancel"), this);
    cancelBtn->setFixedSize(92, 27);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    btns->addWidget(resetBtn);
    btns->addStretch();
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    loadFromDraft();
    setFixedSize(508, 540);

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

QWidget *AdvancedDialog::buildGeneralTab()
{
    auto *page = new QWidget(m_tabs);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(14, 16, 14, 14);
    l->setSpacing(14);

    auto *genBox = new QGroupBox(tr("General"), page);
    auto *gl = new QVBoxLayout(genBox);
    gl->setContentsMargins(16, 14, 16, 14);
    gl->setSpacing(9);

    m_alwaysOnTop = new QCheckBox(tr("Obscam window always on top"), genBox);
    connect(m_alwaysOnTop, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.alwaysOnTop = on;
    });
    gl->addWidget(m_alwaysOnTop);

    m_startMinimized = new QCheckBox(tr("Start Obscam minimized to tray"), genBox);
    connect(m_startMinimized, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.startMinimizedToTray = on;
    });
    gl->addWidget(m_startMinimized);

    m_showFpsInVideo = new QCheckBox(
        tr("Show FPS in captured video/image\n(Only in 'Game Recording Mode')"), genBox);
    connect(m_showFpsInVideo, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.showFpsInVideo = on;
    });
    gl->addWidget(m_showFpsInVideo);

    m_showTipBar = new QCheckBox(tr("Show tip/information bar"), genBox);
    connect(m_showTipBar, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.showTipBar = on;
    });
    gl->addWidget(m_showTipBar);

    m_suppressBalloons = new QCheckBox(tr("Turn off tray balloon notifications"), genBox);
    connect(m_suppressBalloons, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.suppressTrayBalloons = on;
    });
    gl->addWidget(m_suppressBalloons);
    l->addWidget(genBox);

    auto *autoBox = new QGroupBox(tr("Automatic"), page);
    auto *al = new QVBoxLayout(autoBox);
    al->setContentsMargins(16, 14, 16, 14);
    al->setSpacing(9);

    m_runOnStartup = new QCheckBox(tr("Run Obscam on Windows startup"), autoBox);
    connect(m_runOnStartup, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.runOnStartup = on;
    });
    al->addWidget(m_runOnStartup);

    m_recordOnStartup = new QCheckBox(tr("Start full-screen recording on Obscam startup"), autoBox);
    connect(m_recordOnStartup, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.recordOnStartup = on;
        m_startupDisplayCombo->setEnabled(on);
    });
    al->addWidget(m_recordOnStartup);

    auto *dispRow = new QHBoxLayout();
    dispRow->setContentsMargins(20, 0, 0, 4);
    m_startupDisplayCombo = new QComboBox(autoBox);
    m_startupDisplayCombo->setFixedWidth(180);
    const auto displays = platform::DisplayInfo::enumerate();
    if (displays.isEmpty()) {
        m_startupDisplayCombo->addItem(tr("Display 1"), 0);
    } else {
        for (int i = 0; i < displays.size(); ++i) {
            m_startupDisplayCombo->addItem(tr("Display %1").arg(i + 1), i);
        }
    }
    connect(m_startupDisplayCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!m_syncing && idx >= 0) m_draft.general.recordOnStartupDisplay = idx;
    });
    dispRow->addWidget(m_startupDisplayCombo);
    dispRow->addStretch();
    al->addLayout(dispRow);

    al->addSpacing(4);
    auto *timerBtn = new QPushButton(tr("Set timer for Auto Start Recording"), autoBox);
    timerBtn->setFixedHeight(28);
    connect(timerBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasActiveTargetMode) {
            QMessageBox::information(this, QStringLiteral("Obscam"),
                                     tr("Please select a recording mode first."));
            return;
        }
        if (m_sessionActive) {
            QMessageBox::information(this, QStringLiteral("Obscam"),
                                     tr("Stop the active recording before setting a start timer."));
            return;
        }
        TimerSettingsDialog dlg(m_draft.autoComplete, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.autoComplete = dlg.autoCompleteSettings();
            m_requestedTimer = dlg.timerSettings();
            m_timerRequested = true;
            accept();
        }
    });
    al->addWidget(timerBtn);
    l->addWidget(autoBox);

    l->addStretch();
    return page;
}

QWidget *AdvancedDialog::buildOutputTab()
{
    auto *page = new QWidget(m_tabs);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(14, 16, 14, 14);
    l->setSpacing(14);

    auto *outBox = new QGroupBox(tr("Output"), page);
    auto *ol = new QVBoxLayout(outBox);
    ol->setContentsMargins(16, 14, 16, 14);
    ol->setSpacing(8);

    ol->addWidget(new QLabel(tr("Output folder"), outBox));
    auto *fRow = new QHBoxLayout();
    fRow->setSpacing(6);
    m_outputFolderEdit = new QLineEdit(outBox);
    m_outputFolderEdit->setReadOnly(true);
    auto *browseBtn = new QPushButton(QStringLiteral("..."), outBox);
    browseBtn->setFixedWidth(36);
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(
            this, tr("Select Output Folder"), m_draft.general.outputFolder);
        if (!dir.isEmpty()) {
            m_draft.general.outputFolder = QDir::toNativeSeparators(dir);
            m_outputFolderEdit->setText(m_draft.general.outputFolder);
        }
    });
    fRow->addWidget(m_outputFolderEdit, 1);
    fRow->addWidget(browseBtn);
    ol->addLayout(fRow);

    ol->addSpacing(4);
    m_writeCaching = new QCheckBox(tr("Enable write caching on the disk"), outBox);
    connect(m_writeCaching, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.enableWriteCaching = on;
    });
    ol->addWidget(m_writeCaching);

    m_createSubfolder = new QCheckBox(tr("Autocreate output subfolder with name:"), outBox);
    ol->addWidget(m_createSubfolder);

    auto *subIndent = new QVBoxLayout();
    subIndent->setContentsMargins(20, 2, 0, 0);
    subIndent->setSpacing(6);
    auto *subGroup = new QButtonGroup(outBox);
    m_subTargetRadio = new QRadioButton(tr("Same as recording target name"), outBox);
    m_subTypeRadio = new QRadioButton(tr("'Videos' / 'Images' / 'Audios'"), outBox);
    m_subDateRadio = new QRadioButton(tr("Date format (YYYY-MM-DD)"), outBox);
    subGroup->addButton(m_subTargetRadio);
    subGroup->addButton(m_subTypeRadio);
    subGroup->addButton(m_subDateRadio);
    subIndent->addWidget(m_subTargetRadio);
    subIndent->addWidget(m_subTypeRadio);
    subIndent->addWidget(m_subDateRadio);
    ol->addLayout(subIndent);

    connect(m_createSubfolder, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.general.createSubfolder = on;
        m_subTargetRadio->setEnabled(on);
        m_subTypeRadio->setEnabled(on);
        m_subDateRadio->setEnabled(on);
    });
    connect(m_subTargetRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (!m_syncing && on) m_draft.general.subfolderMode = QStringLiteral("target");
    });
    connect(m_subTypeRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (!m_syncing && on) m_draft.general.subfolderMode = QStringLiteral("type");
    });
    connect(m_subDateRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (!m_syncing && on) m_draft.general.subfolderMode = QStringLiteral("date");
    });
    l->addWidget(outBox);

    auto *nameBox = new QGroupBox(tr("File naming settings"), page);
    auto *nl = new QVBoxLayout(nameBox);
    nl->setContentsMargins(16, 14, 16, 16);
    nl->setSpacing(10);

    m_previewLabel = new QLabel(nameBox);
    m_previewLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    nl->addWidget(m_previewLabel);

    auto *comboRow = new QHBoxLayout();
    comboRow->setSpacing(6);
    m_prefixCombo = new QComboBox(nameBox);
    m_prefixCombo->addItem(tr("Target Name"), QStringLiteral("target"));
    m_prefixCombo->addItem(tr("Custom Prefix"), QStringLiteral("custom"));
    m_prefixCombo->addItem(tr("No Prefix"), QStringLiteral("none"));
    m_prefixCombo->setMinimumWidth(156);

    m_suffixCombo = new QComboBox(nameBox);
    m_suffixCombo->addItem(tr("Date/Time"), QStringLiteral("datetime"));
    m_suffixCombo->addItem(tr("Sequential Number"), QStringLiteral("sequence"));
    m_suffixCombo->setMinimumWidth(156);

    comboRow->addWidget(m_prefixCombo, 1);
    comboRow->addWidget(new QLabel(QStringLiteral("+"), nameBox));
    comboRow->addWidget(m_suffixCombo, 1);
    comboRow->addWidget(new QLabel(QStringLiteral(".xxx"), nameBox));
    nl->addLayout(comboRow);

    auto *cpRow = new QHBoxLayout();
    m_customPrefixEdit = new QLineEdit(nameBox);
    m_customPrefixEdit->setMaxLength(64);
    m_customPrefixEdit->setPlaceholderText(tr("My Video"));
    m_customPrefixEdit->setFixedWidth(182);
    cpRow->addWidget(m_customPrefixEdit);
    cpRow->addStretch();
    nl->addLayout(cpRow);

    connect(m_prefixCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0) return;
        m_draft.general.prefixMode = m_prefixCombo->itemData(idx).toString();
        m_customPrefixEdit->setVisible(m_draft.general.prefixMode == QLatin1String("custom"));
        updateNamingPreview();
    });
    connect(m_suffixCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0) return;
        m_draft.general.suffixMode = m_suffixCombo->itemData(idx).toString();
        updateNamingPreview();
    });
    connect(m_customPrefixEdit, &QLineEdit::textChanged, this, [this](const QString &txt) {
        if (m_syncing) return;
        m_draft.general.customPrefix = txt;
        updateNamingPreview();
    });

    l->addWidget(nameBox);
    l->addStretch();
    return page;
}

QWidget *AdvancedDialog::buildHookingTab()
{
    auto *page = new QWidget(m_tabs);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(14, 16, 14, 14);
    l->setSpacing(14);

    auto *box = new QGroupBox(tr("Hooking target"), page);
    auto *bl = new QVBoxLayout(box);
    bl->setContentsMargins(16, 14, 16, 16);
    bl->setSpacing(10);

    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(40);
    grid->setVerticalSpacing(8);

    auto bindHk = [&](QCheckBox *&cb, const QString &text, bool HookingSettings::*field, int r, int c) {
        cb = new QCheckBox(text, box);
        connect(cb, &QCheckBox::toggled, this, [this, field](bool on) {
            if (!m_syncing) m_draft.hooking.*field = on;
        });
        grid->addWidget(cb, r, c);
    };

    bindHk(m_hkOpenGl, QStringLiteral("OpenGL"), &HookingSettings::openGl, 0, 0);
    bindHk(m_hkDirectDraw, QStringLiteral("DirectDraw"), &HookingSettings::directDraw, 0, 1);
    bindHk(m_hkDx7, QStringLiteral("DirectX 7"), &HookingSettings::directX7, 1, 0);
    bindHk(m_hkDx8, QStringLiteral("DirectX 8"), &HookingSettings::directX8, 1, 1);
    bindHk(m_hkDx9, QStringLiteral("DirectX 9"), &HookingSettings::directX9, 2, 0);
    bindHk(m_hkDx10, QStringLiteral("DirectX 10"), &HookingSettings::directX10, 2, 1);
    bindHk(m_hkDx11, QStringLiteral("DirectX 11"), &HookingSettings::directX11, 3, 0);
    bindHk(m_hkDx12, QStringLiteral("DirectX 12"), &HookingSettings::directX12, 3, 1);
    bindHk(m_hkVulkan, QStringLiteral("Vulkan"), &HookingSettings::vulkan, 4, 0);
    bindHk(m_hkUwp, tr("Windows Apps (UWP)"), &HookingSettings::uwp, 5, 0);
    bl->addLayout(grid);

    bl->addSpacing(8);
    m_hkDisableBrowsers = new QCheckBox(tr("Disable DX10/11 hooking on legacy browsers/Firefox"), box);
    connect(m_hkDisableBrowsers, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.hooking.disableDxOnBrowsers = on;
    });
    bl->addWidget(m_hkDisableBrowsers);

    m_hkBlockOverlay = new QCheckBox(tr("Block DirectX video overlay"), box);
    connect(m_hkBlockOverlay, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) m_draft.hooking.blockDirectXVideoOverlay = on;
    });
    bl->addWidget(m_hkBlockOverlay);

    bl->addSpacing(10);
    auto *blockedBtn = new QPushButton(tr("Blocked process list"), box);
    blockedBtn->setFixedHeight(28);
    connect(blockedBtn, &QPushButton::clicked, this, [this]() {
        BlockedProcessDialog dlg(m_draft.hooking.blockedProcesses, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.hooking.blockedProcesses = dlg.resultProcesses();
        }
    });
    bl->addWidget(blockedBtn);

    auto *note = new QLabel(
        tr("Obscam uses the official signed OBS game-capture hook. "
           "These preferences are stored for Game Recording mode."),
        box);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #64748b; font-size: 11px;"));
    bl->addSpacing(4);
    bl->addWidget(note);

    l->addWidget(box);
    l->addStretch();
    return page;
}

QWidget *AdvancedDialog::buildLanguageTab()
{
    auto *page = new QWidget(m_tabs);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(14, 16, 14, 14);
    l->setSpacing(14);

    auto *langBox = new QGroupBox(tr("Language"), page);
    auto *ll = new QVBoxLayout(langBox);
    ll->setContentsMargins(16, 14, 16, 14);
    ll->setSpacing(8);
    m_languageCombo = new QComboBox(langBox);
    const QString sysResolved = i18n::resolveLanguage(QStringLiteral("auto"));
    m_languageCombo->addItem(tr("System default (%1)").arg(i18n::nativeNameForCode(sysResolved)),
                             QStringLiteral("auto"));
    const auto langs = i18n::availableLanguages();
    for (const auto &opt : langs) {
        m_languageCombo->addItem(opt.nativeName, opt.code);
    }
    connect(m_languageCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!m_syncing && idx >= 0) {
            m_draft.general.language = m_languageCombo->itemData(idx).toString();
            updateLanguageNote();
        }
    });
    ll->addWidget(m_languageCombo);

    m_languageRestartNote = new QLabel(langBox);
    m_languageRestartNote->setWordWrap(true);
    m_languageRestartNote->setStyleSheet(QStringLiteral("color: #2563eb; font-size: 11px;"));
    m_languageRestartNote->setVisible(false);
    ll->addWidget(m_languageRestartNote);
    l->addWidget(langBox);

    auto *credBox = new QGroupBox(tr("Translations"), page);
    auto *cl = new QVBoxLayout(credBox);
    cl->setContentsMargins(16, 14, 16, 14);
    auto *info = new QPlainTextEdit(credBox);
    info->setReadOnly(true);
    QStringList lines;
    for (const auto &opt : langs) {
        const QString suffix = opt.builtIn ? tr("Built-in default") : tr("Translation catalog");
        lines << QStringLiteral("%1 (%2) — %3").arg(opt.nativeName, opt.code, suffix);
    }
    lines << QString();
    lines << tr("Changes take effect after restarting Obscam.");
    lines << tr("Additional Qt translation catalogs (obscam_<lang>.qm) can be placed in data/translations/.");
    info->setPlainText(lines.join(QLatin1Char('\n')));
    cl->addWidget(info);
    l->addWidget(credBox, 1);
    return page;
}

QWidget *AdvancedDialog::buildHotkeysTab()
{
    auto *page = new QWidget(m_tabs);
    page->setStyleSheet(QStringLiteral(
        "QLineEdit#HotkeyField[conflict=\"true\"] {"
        "  border: 1px solid #dc2626;"
        "  background-color: #fef2f2;"
        "  color: #991b1b;"
        "}"));
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(4, 6, 4, 6);
    outer->setSpacing(6);

    m_hotkeyBanner = new QFrame(page);
    m_hotkeyBanner->setStyleSheet(QStringLiteral(
        "QFrame { background-color: #fef2f2; border: 1px solid #fecaca; border-radius: 3px; }"));
    auto *bl = new QHBoxLayout(m_hotkeyBanner);
    bl->setContentsMargins(10, 6, 10, 6);
    bl->setSpacing(8);
    m_hotkeyBannerLabel = new QLabel(m_hotkeyBanner);
    m_hotkeyBannerLabel->setWordWrap(true);
    m_hotkeyBannerLabel->setStyleSheet(QStringLiteral("color: #991b1b; border: none; background: transparent;"));
    bl->addWidget(m_hotkeyBannerLabel, 1);
    auto *retryAllBtn = new QPushButton(tr("Retry"), m_hotkeyBanner);
    retryAllBtn->setFixedHeight(24);
    connect(retryAllBtn, &QPushButton::clicked, this, &AdvancedDialog::retryHotkeysRequested);
    bl->addWidget(retryAllBtn);
    m_hotkeyBanner->setVisible(false);
    outer->addWidget(m_hotkeyBanner);

    auto *scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);

    auto *content = new QWidget(scroll);
    content->setAutoFillBackground(false);
    auto *cl = new QVBoxLayout(content);
    cl->setContentsMargins(10, 10, 10, 10);
    cl->setSpacing(12);

    const Settings defs = Settings::createDefaults();

    auto makeGroup = [&](const QString &title) {
        auto *gb = new QGroupBox(title, content);
        auto *g = new QGridLayout(gb);
        g->setContentsMargins(14, 12, 12, 12);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(6);
        g->setColumnStretch(0, 1);
        cl->addWidget(gb);
        return std::pair<QGroupBox *, QGridLayout *>{gb, g};
    };

    auto addRow = [&](QGroupBox *gb, QGridLayout *g, int rowIdx,
                      const QString &label, HotkeyBinding *target, const HotkeyBinding &defVal,
                      int actionId = 0) {
        auto *cb = new QCheckBox(label, gb);
        auto *field = new HotkeyField(gb);
        field->setFixedSize(164, 26);
        connect(field, &HotkeyField::retryRequested, this, &AdvancedDialog::retryHotkeysRequested);
        auto *reset = new QPushButton(tr("R"), gb);
        reset->setFixedSize(26, 26);
        reset->setToolTip(tr("Reset to default (%1)").arg(defVal.sequence));

        g->addWidget(cb, rowIdx, 0);
        g->addWidget(field, rowIdx, 1);
        g->addWidget(reset, rowIdx, 2);

        const int idx = m_hotkeyRows.size();
        m_hotkeyRows.push_back(HotkeyRow{cb, field, reset, target, defVal, actionId});

        connect(cb, &QCheckBox::toggled, this, [this, idx](bool on) {
            if (m_syncing) return;
            HotkeyRow &hr = m_hotkeyRows[idx];
            hr.target->enabled = on;
            hr.field->setEnabled(on);
            hr.resetBtn->setEnabled(on);
            refreshHotkeyErrors();
        });
        connect(field, &HotkeyField::sequenceChanged, this, [this, idx](const QString &seq) {
            if (m_syncing) return;
            m_hotkeyRows[idx].target->sequence = seq;
        });
        connect(reset, &QPushButton::clicked, this, [this, idx]() {
            HotkeyRow &hr = m_hotkeyRows[idx];
            hr.target->sequence = hr.defaultBinding.sequence;
            hr.field->setSequence(hr.defaultBinding.sequence);
        });
    };

    using HA = platform::HotkeyAction;
    // General
    {
        auto [gb, g] = makeGroup(tr("General"));
        addRow(gb, g, 0, tr("Start/Stop Recording"), &m_draft.recording.recordStopHotkey, defs.recording.recordStopHotkey, static_cast<int>(HA::RecordStop));
        addRow(gb, g, 1, tr("Pause Recording"), &m_draft.recording.pauseHotkey, defs.recording.pauseHotkey, static_cast<int>(HA::Pause));
        addRow(gb, g, 2, tr("Cancel Recording"), &m_draft.recording.cancelHotkey, defs.recording.cancelHotkey, static_cast<int>(HA::Cancel));
        addRow(gb, g, 3, tr("Capture Image"), &m_draft.image.captureHotkey, defs.image.captureHotkey, static_cast<int>(HA::CaptureImage));
        addRow(gb, g, 4, tr("Mute Speakers"), &m_draft.recording.muteSpeakerHotkey, defs.recording.muteSpeakerHotkey, static_cast<int>(HA::MuteSpeaker));
        addRow(gb, g, 5, tr("Mute Microphone"), &m_draft.recording.muteMicHotkey, defs.recording.muteMicHotkey, static_cast<int>(HA::MuteMic));
    }

    // Screen Recording mode
    {
        auto [gb, g] = makeGroup(tr("Screen Recording mode"));
        addRow(gb, g, 0, tr("Show/Hide Rectangle"), &m_draft.recording.toggleRegionHotkey, defs.recording.toggleRegionHotkey, static_cast<int>(HA::ToggleRegionVisible));
        addRow(gb, g, 1, tr("Drawing mode"), &m_draft.recording.drawingModeHotkey, defs.recording.drawingModeHotkey, static_cast<int>(HA::DrawingMode));
        addRow(gb, g, 2, tr("Select target area"), &m_draft.recording.selectAreaHotkey, defs.recording.selectAreaHotkey, static_cast<int>(HA::SelectArea));
        addRow(gb, g, 3, tr("Maximize webcam preview"), &m_draft.recording.maximizeWebcamHotkey, defs.recording.maximizeWebcamHotkey, static_cast<int>(HA::MaximizeWebcam));
    }

    // Game Recording mode
    {
        auto [gb, g] = makeGroup(tr("Game Recording mode"));
        addRow(gb, g, 0, tr("FPS - Show/Hide"), &m_draft.fps.showHideHotkey, defs.fps.showHideHotkey, static_cast<int>(HA::FpsShowHide));
        addRow(gb, g, 1, tr("FPS - Position"), &m_draft.fps.positionHotkey, defs.fps.positionHotkey, static_cast<int>(HA::FpsPosition));
        addRow(gb, g, 2, tr("FPS - Limit"), &m_draft.fps.limitHotkey, defs.fps.limitHotkey, 0);
    }

    // Drawing mode
    {
        auto [gb, g] = makeGroup(tr("Drawing mode"));
        addRow(gb, g, 0, tr("Whiteboard"), &m_draft.drawingHotkeys.whiteboard, defs.drawingHotkeys.whiteboard, static_cast<int>(HA::DrawWhiteboard));
        addRow(gb, g, 1, tr("Cursor (No drawing)"), &m_draft.drawingHotkeys.cursor, defs.drawingHotkeys.cursor, static_cast<int>(HA::DrawCursor));
        addRow(gb, g, 2, tr("Pen"), &m_draft.drawingHotkeys.pen, defs.drawingHotkeys.pen, static_cast<int>(HA::DrawPen));
        addRow(gb, g, 3, tr("Highlighter"), &m_draft.drawingHotkeys.highlighter, defs.drawingHotkeys.highlighter, static_cast<int>(HA::DrawHighlighter));
        addRow(gb, g, 4, tr("Line"), &m_draft.drawingHotkeys.line, defs.drawingHotkeys.line, static_cast<int>(HA::DrawLine));
        addRow(gb, g, 5, tr("Arrow"), &m_draft.drawingHotkeys.arrow, defs.drawingHotkeys.arrow, static_cast<int>(HA::DrawArrow));
        addRow(gb, g, 6, tr("Box"), &m_draft.drawingHotkeys.box, defs.drawingHotkeys.box, static_cast<int>(HA::DrawBox));
        addRow(gb, g, 7, tr("Ellipse"), &m_draft.drawingHotkeys.ellipse, defs.drawingHotkeys.ellipse, static_cast<int>(HA::DrawEllipse));
        addRow(gb, g, 8, tr("Numbering"), &m_draft.drawingHotkeys.numbering, defs.drawingHotkeys.numbering, static_cast<int>(HA::DrawNumbering));
        addRow(gb, g, 9, tr("Text"), &m_draft.drawingHotkeys.text, defs.drawingHotkeys.text, static_cast<int>(HA::DrawTextTool));
        addRow(gb, g, 10, tr("Eraser"), &m_draft.drawingHotkeys.eraser, defs.drawingHotkeys.eraser, static_cast<int>(HA::DrawEraser));
        addRow(gb, g, 11, tr("Clear all"), &m_draft.drawingHotkeys.clearAll, defs.drawingHotkeys.clearAll, static_cast<int>(HA::DrawClearAll));
    }

    cl->addStretch();
    scroll->setWidget(content);
    outer->addWidget(scroll);
    return page;
}

QWidget *AdvancedDialog::buildOthersTab()
{
    auto *page = new QWidget(m_tabs);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(14, 16, 14, 14);
    l->setSpacing(14);

    auto *otherBox = new QGroupBox(tr("Other Settings"), page);
    auto *ol = new QVBoxLayout(otherBox);
    ol->setContentsMargins(16, 14, 16, 14);
    ol->setSpacing(8);

    auto *recBtn = new QPushButton(tr("Video Recording Settings"), otherBox);
    recBtn->setFixedHeight(29);
    connect(recBtn, &QPushButton::clicked, this, [this]() {
        RecordingSettingsDialog dlg(m_draft, false, -1, this);
        if (dlg.exec() == QDialog::Accepted) {
            const Settings updated = dlg.resultSettings();
            m_draft.audio = updated.audio;
            m_draft.recording = updated.recording;
            loadFromDraft();
        }
    });
    ol->addWidget(recBtn);

    auto *fmtBtn = new QPushButton(tr("Video Format Settings"), otherBox);
    fmtBtn->setFixedHeight(29);
    fmtBtn->setEnabled(!m_sessionActive);
    connect(fmtBtn, &QPushButton::clicked, this, [this]() {
        VideoFormatDialog dlg(m_draft.videoFormat, m_availableEncoders, m_baseSize, m_gpuAdapters, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.videoFormat = dlg.resultFormat();
            updateNamingPreview();
        }
    });
    ol->addWidget(fmtBtn);

    auto *acBtn = new QPushButton(tr("Auto Complete Recording"), otherBox);
    acBtn->setFixedHeight(29);
    connect(acBtn, &QPushButton::clicked, this, [this]() {
        AutoCompleteDialog dlg(m_draft.autoComplete, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.autoComplete = dlg.resultSettings();
        }
    });
    ol->addWidget(acBtn);

    auto *fixBtn = new QPushButton(tr("Repair Video File (OBSFIX)..."), otherBox);
    fixBtn->setFixedHeight(29);
    connect(fixBtn, &QPushButton::clicked, this, [this]() {
        RecoveryDialog dlg(m_draft.general.outputFolder, this);
        dlg.exec();
    });
    ol->addWidget(fixBtn);
    l->addWidget(otherBox);

    auto *uacBox = new QGroupBox(tr("Run as administrator (UAC)"), page);
    auto *ul = new QVBoxLayout(uacBox);
    ul->setContentsMargins(16, 14, 16, 14);
    ul->setSpacing(8);

    auto *ug = new QButtonGroup(uacBox);
    m_uacStandard = new QRadioButton(tr("Run Obscam as standard user (non-admin)"), uacBox);
    m_uacAlways = new QRadioButton(tr("Run Obscam as administrator"), uacBox);
    m_uacGameOnly = new QRadioButton(tr("Run as administrator only on 'Game Recording' mode"), uacBox);
    ug->addButton(m_uacStandard);
    ug->addButton(m_uacAlways);
    ug->addButton(m_uacGameOnly);

    auto bindUac = [&](QRadioButton *r, UacPolicy pol) {
        connect(r, &QRadioButton::toggled, this, [this, pol](bool on) {
            if (!m_syncing && on) {
                m_draft.general.uacPolicy = pol;
                updateRestartButton();
            }
        });
        ul->addWidget(r);
    };
    bindUac(m_uacStandard, UacPolicy::Standard);
    bindUac(m_uacAlways, UacPolicy::AlwaysAdmin);
    bindUac(m_uacGameOnly, UacPolicy::AdminForGameOnly);

    ul->addSpacing(6);
    auto *rRow = new QHBoxLayout();
    m_restartBtn = new QPushButton(tr("Restart now"), uacBox);
    m_restartBtn->setFixedSize(160, 27);
    connect(m_restartBtn, &QPushButton::clicked, this, [this]() {
        m_restartRequested = true;
        m_restartElevated = (m_draft.general.uacPolicy == UacPolicy::AlwaysAdmin);
        accept();
    });
    rRow->addWidget(m_restartBtn);
    rRow->addStretch();
    ul->addLayout(rRow);
    l->addWidget(uacBox);

    l->addStretch();
    return page;
}

void AdvancedDialog::loadFromDraft()
{
    m_syncing = true;

    const GeneralSettings &g = m_draft.general;
    m_alwaysOnTop->setChecked(g.alwaysOnTop);
    m_startMinimized->setChecked(g.startMinimizedToTray);
    m_showFpsInVideo->setChecked(g.showFpsInVideo);
    m_showTipBar->setChecked(g.showTipBar);
    m_suppressBalloons->setChecked(g.suppressTrayBalloons);
    m_runOnStartup->setChecked(g.runOnStartup);
    m_recordOnStartup->setChecked(g.recordOnStartup);
    m_startupDisplayCombo->setEnabled(g.recordOnStartup);
    m_startupDisplayCombo->setCurrentIndex(qBound(0, g.recordOnStartupDisplay, qMax(0, m_startupDisplayCombo->count() - 1)));

    m_outputFolderEdit->setText(g.outputFolder);
    m_writeCaching->setChecked(g.enableWriteCaching);
    m_createSubfolder->setChecked(g.createSubfolder);
    m_subTargetRadio->setEnabled(g.createSubfolder);
    m_subTypeRadio->setEnabled(g.createSubfolder);
    m_subDateRadio->setEnabled(g.createSubfolder);
    if (g.subfolderMode == QLatin1String("type")) {
        m_subTypeRadio->setChecked(true);
    } else if (g.subfolderMode == QLatin1String("date")) {
        m_subDateRadio->setChecked(true);
    } else {
        m_subTargetRadio->setChecked(true);
    }

    const int pIdx = m_prefixCombo->findData(g.prefixMode);
    m_prefixCombo->setCurrentIndex(pIdx >= 0 ? pIdx : 0);
    const int sIdx = m_suffixCombo->findData(g.suffixMode);
    m_suffixCombo->setCurrentIndex(sIdx >= 0 ? sIdx : 0);
    m_customPrefixEdit->setText(g.customPrefix);
    m_customPrefixEdit->setVisible(g.prefixMode == QLatin1String("custom"));

    const HookingSettings &h = m_draft.hooking;
    m_hkOpenGl->setChecked(h.openGl);
    m_hkDirectDraw->setChecked(h.directDraw);
    m_hkDx7->setChecked(h.directX7);
    m_hkDx8->setChecked(h.directX8);
    m_hkDx9->setChecked(h.directX9);
    m_hkDx10->setChecked(h.directX10);
    m_hkDx11->setChecked(h.directX11);
    m_hkDx12->setChecked(h.directX12);
    m_hkVulkan->setChecked(h.vulkan);
    m_hkUwp->setChecked(h.uwp);
    m_hkDisableBrowsers->setChecked(h.disableDxOnBrowsers);
    m_hkBlockOverlay->setChecked(h.blockDirectXVideoOverlay);

    const QString langPref = g.language.trimmed().isEmpty() ? QStringLiteral("auto") : g.language.trimmed();
    const int lIdx = m_languageCombo->findData(langPref);
    m_languageCombo->setCurrentIndex(lIdx >= 0 ? lIdx : 0);
    updateLanguageNote();

    for (const HotkeyRow &hr : m_hotkeyRows) {
        hr.check->setChecked(hr.target->enabled);
        hr.field->setSequence(hr.target->sequence);
        hr.field->setEnabled(hr.target->enabled);
        hr.resetBtn->setEnabled(hr.target->enabled);
    }

    m_uacStandard->setChecked(g.uacPolicy == UacPolicy::Standard);
    m_uacAlways->setChecked(g.uacPolicy == UacPolicy::AlwaysAdmin);
    m_uacGameOnly->setChecked(g.uacPolicy == UacPolicy::AdminForGameOnly);

    m_syncing = false;
    refreshHotkeyErrors();
    updateNamingPreview();
    updateRestartButton();
}

void AdvancedDialog::setHotkeyFailures(const QHash<int, QString> &failures)
{
    m_hotkeyFailures = failures;
    refreshHotkeyErrors();
}

void AdvancedDialog::refreshHotkeyErrors()
{
    int count = 0;
    for (const HotkeyRow &hr : m_hotkeyRows) {
        if (!hr.field || !hr.target) continue;
        const QString err = (hr.actionId != 0) ? m_hotkeyFailures.value(hr.actionId) : QString();
        const bool bad = hr.target->enabled && !err.isEmpty();
        hr.field->setErrorState(bad, err);
        if (bad) ++count;
    }
    if (m_hotkeyBanner && m_hotkeyBannerLabel) {
        if (count > 0) {
            m_hotkeyBannerLabel->setText(
                tr("%1 global hotkey(s) could not be registered (highlighted below). Choose another shortcut or click Retry.")
                    .arg(count));
            m_hotkeyBanner->setVisible(true);
        } else {
            m_hotkeyBanner->setVisible(false);
        }
    }
}

void AdvancedDialog::updateNamingPreview()
{
    const QString ext = (m_draft.videoFormat.container == VideoContainer::Avi)
                            ? QStringLiteral("avi")
                            : QStringLiteral("mp4");
    const QString sample = OutputNaming::previewFileName(m_draft.general, ext, QStringLiteral("Minecraft"));
    m_previewLabel->setText(tr("Ex) %1").arg(sample));
}

void AdvancedDialog::updateLanguageNote()
{
    if (!m_languageRestartNote) {
        return;
    }
    const QString resolved = i18n::resolveLanguage(m_draft.general.language);
    const bool changed = (resolved != i18n::activeLanguage());
    if (changed) {
        m_languageRestartNote->setText(
            m_sessionActive
                ? tr("Stop recording and restart Obscam to switch to %1.").arg(i18n::nativeNameForCode(resolved))
                : tr("Obscam will offer to restart to switch to %1 after you click OK.").arg(i18n::nativeNameForCode(resolved)));
    }
    m_languageRestartNote->setVisible(changed);
}

void AdvancedDialog::updateRestartButton()
{
    const bool policyChanged = (m_draft.general.uacPolicy != m_initialUacPolicy);
    const bool elevationMismatch = (m_draft.general.uacPolicy == UacPolicy::AlwaysAdmin && !m_currentlyElevated)
                                   || (m_draft.general.uacPolicy == UacPolicy::Standard && m_currentlyElevated);
    m_restartBtn->setEnabled(!m_sessionActive && (policyChanged || elevationMismatch));
}

} // namespace obscam::ui
