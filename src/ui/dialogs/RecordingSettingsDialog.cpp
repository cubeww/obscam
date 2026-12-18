#include "ui/dialogs/RecordingSettingsDialog.h"

#include "core/TextMacros.h"
#include "obs/AudioRouter.h"
#include "obs/ObsEngine.h"
#include "platform/WindowUtils.h"
#include "ui/dialogs/TextOverlayEditor.h"
#include "ui/dialogs/WebcamOverlayEditor.h"
#include "ui/widgets/HotkeyField.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <utility>

namespace obscam::ui {
namespace {

void drawChecker(QPainter &p, const QRect &r, int tile = 10)
{
    for (int y = r.top(); y <= r.bottom(); y += tile) {
        for (int x = r.left(); x <= r.right(); x += tile) {
            const bool alt = (((x / tile) + (y / tile)) & 1) != 0;
            p.fillRect(x, y, tile, tile, alt ? QColor(188, 188, 188) : Qt::white);
        }
    }
}

void styleColorBtn(QPushButton *btn, const QColor &c)
{
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: 1px solid #334155; border-radius: 1px; }"
        "QPushButton:disabled { opacity: 0.4; }").arg(c.name()));
}

QComboBox *makePercentCombo(int currentVal, QWidget *parent)
{
    auto *cb = new QComboBox(parent);
    cb->setFixedWidth(74);
    for (int v : {50, 75, 100, 125, 150, 175, 200, 250, 300}) {
        cb->addItem(QString::number(v), v);
    }
    int idx = cb->findData(currentVal);
    if (idx < 0) {
        cb->addItem(QString::number(currentVal), currentVal);
        idx = cb->count() - 1;
    }
    cb->setCurrentIndex(idx);
    return cb;
}

} // namespace

class MousePreviewWidget final : public QWidget {
public:
    explicit MousePreviewWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(164, 164);
    }
    RecordingSettings rec;

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        drawChecker(p, rect(), 10);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QPointF c = rect().center();

        if (rec.addHighlightEffect) {
            const double r = 24.0 * (qBound(50, rec.highlightSizePct, 300) / 100.0);
            QColor hc = rec.highlightColor;
            hc.setAlpha(qBound(10, qRound(rec.highlightOpacityPct * 255.0 / 100.0), 255));
            p.setPen(Qt::NoPen);
            p.setBrush(hc);
            p.drawEllipse(c, r, r);
        }
        if (rec.addClickEffects) {
            const double r = 20.0 * (qBound(50, rec.clickEffectSizePct, 300) / 100.0);
            QColor lc = rec.leftClickColor;
            lc.setAlpha(185);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(lc, 2.5));
            p.drawEllipse(c, r, r);
        }
        if (rec.showCursor) {
            const double sc = qBound(50, rec.cursorSizePct, 250) / 100.0;
            static const QPolygonF kArrow = {
                {0.0, 0.0}, {0.0, 17.5}, {4.2, 13.5}, {7.3, 20.2},
                {9.8, 19.0}, {6.8, 12.4}, {12.5, 12.4},
            };
            p.save();
            p.translate(c);
            p.scale(sc, sc);
            p.setPen(QPen(Qt::black, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::white);
            p.drawPolygon(kArrow);
            p.restore();
        }
        p.setPen(QColor(100, 116, 139));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
};

class TextListPreviewWidget final : public QWidget {
public:
    explicit TextListPreviewWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumHeight(210);
    }
    bool enabled = false;
    QVector<TextOverlayItem> items;
    QSize videoSize{1920, 1080};

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        drawChecker(p, rect(), 10);
        if (enabled && !items.isEmpty()) {
            TextMacros::paintAll(p, QRectF(rect().adjusted(2, 2, -2, -2)), items, 0, videoSize);
        }
        p.setPen(QColor(100, 116, 139));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
};

int RecordingSettingsDialog::s_lastTabIndex = 0;

RecordingSettingsDialog::RecordingSettingsDialog(const Settings &current, bool audioOnly, int initialTab,
                                                 QWidget *centerOver, ObsEngine *obsEngine, const QSize &videoSize)
    : QDialog(nullptr)
    , m_draft(current)
    , m_obs(obsEngine)
    , m_videoSize(videoSize.width() >= 16 ? videoSize : QSize(1920, 1080))
    , m_audioOnly(audioOnly)
{
    setWindowTitle(QStringLiteral("Recording settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(536, 548);

    if (centerOver) {
        if (windowHandle() == nullptr) {
            winId();
        }
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(10);

    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildSoundTab(audioOnly), QStringLiteral("Sound"));
    if (!audioOnly) {
        m_tabs->addTab(buildWebcamTab(), QStringLiteral("Webcam"));
        m_tabs->addTab(buildMouseTab(), QStringLiteral("Mouse"));
        m_tabs->addTab(buildKeystrokeTab(), QStringLiteral("Keystroke"));
        m_tabs->addTab(buildLogoTab(), QStringLiteral("Logo"));
        m_tabs->addTab(buildTextTab(), QStringLiteral("Text"));
        m_tabs->addTab(buildOptionsTab(), QStringLiteral("Options"));

        const int targetTab = (initialTab >= 0 && initialTab < m_tabs->count())
                                  ? initialTab
                                  : qBound(0, s_lastTabIndex, m_tabs->count() - 1);
        m_tabs->setCurrentIndex(targetTab);
        connect(m_tabs, &QTabWidget::currentChanged, this, [](int idx) {
            s_lastTabIndex = idx;
        });
    }
    root->addWidget(m_tabs, 1);

    auto *buttons = new QHBoxLayout();
    buttons->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(88, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(88, 26);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(okBtn);
    buttons->addSpacing(6);
    buttons->addWidget(cancelBtn);
    root->addLayout(buttons);

    refreshSoundEnabledStates();
    if (!audioOnly) {
        refreshWebcamEnabledStates();
        refreshMouseEnabledStates();
        refreshTextList();
        refreshOptionsEnabledStates();
    }
}

QWidget *RecordingSettingsDialog::buildSoundTab(bool audioOnly)
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(14, 14, 14, 14);
    l->setSpacing(10);

    const QVector<AudioDeviceEntry> outputs = AudioRouter::enumerateOutputDevices();
    const QVector<AudioDeviceEntry> inputs = AudioRouter::enumerateInputDevices();

    if (audioOnly) {
        l->addWidget(new QLabel(QStringLiteral("Please select at least one sound device for audio recording."), page));
        l->addSpacing(4);
    } else {
        m_recordSoundCheck = new QCheckBox(QStringLiteral("Record sound"), page);
        m_recordSoundCheck->setChecked(m_draft.audio.recordSound);
        connect(m_recordSoundCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_draft.audio.recordSound = on;
            refreshSoundEnabledStates();
        });
        l->addWidget(m_recordSoundCheck);

        auto *sideRow = new QHBoxLayout();
        sideRow->setContentsMargins(18, 0, 0, 0);
        m_saveSidecarCheck = new QCheckBox(QStringLiteral("Save audio tracks while recording"), page);
        m_saveSidecarCheck->setChecked(m_draft.audio.saveSidecar);
        m_saveSidecarCheck->setToolTip(QStringLiteral("Writes parallel WAV or MP3 sidecar audio tracks alongside the recording."));
        connect(m_saveSidecarCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_draft.audio.saveSidecar = on;
            refreshSoundEnabledStates();
        });
        sideRow->addWidget(m_saveSidecarCheck);
        sideRow->addStretch();

        m_sidecarFormatCombo = new QComboBox(page);
        m_sidecarFormatCombo->addItems({QStringLiteral("WAV"), QStringLiteral("MP3")});
        m_sidecarFormatCombo->setCurrentText(m_draft.audio.sidecarFormat);
        m_sidecarFormatCombo->setFixedWidth(82);
        connect(m_sidecarFormatCombo, &QComboBox::currentTextChanged, this, [this](const QString &t) {
            m_draft.audio.sidecarFormat = t;
        });
        sideRow->addWidget(m_sidecarFormatCombo);
        l->addLayout(sideRow);
    }

    m_soundBody = new QWidget(page);
    auto *bl = new QVBoxLayout(m_soundBody);
    bl->setContentsMargins(0, 4, 0, 0);
    bl->setSpacing(14);

    // Primary Sound Device group
    auto *primBox = new QGroupBox(QStringLiteral("Primary Sound Device"), m_soundBody);
    auto *pl = new QVBoxLayout(primBox);
    pl->setContentsMargins(14, 14, 14, 14);
    pl->setSpacing(6);

    pl->addWidget(new QLabel(QStringLiteral("Speakers"), primBox));
    auto *spkRow = new QHBoxLayout();
    m_speakerCombo = new QComboBox(primBox);
    m_speakerCombo->addItem(QStringLiteral("-- Disable --"), QString());
    for (const auto &d : outputs) {
        m_speakerCombo->addItem(d.name, d.id);
    }
    const bool spkOn = audioOnly ? m_draft.audio.audioOnlySpeaker : m_draft.audio.speakerEnabled;
    if (spkOn) {
        const QString id = m_draft.audio.speakerDeviceId.isEmpty() ? QStringLiteral("default") : m_draft.audio.speakerDeviceId;
        const int idx = m_speakerCombo->findData(id);
        m_speakerCombo->setCurrentIndex(idx >= 0 ? idx : (m_speakerCombo->count() > 1 ? 1 : 0));
    } else {
        m_speakerCombo->setCurrentIndex(0);
    }
    connect(m_speakerCombo, &QComboBox::currentIndexChanged, this, [this, audioOnly](int idx) {
        const QString id = m_speakerCombo->itemData(idx).toString();
        if (audioOnly) {
            m_draft.audio.audioOnlySpeaker = !id.isEmpty();
        } else {
            m_draft.audio.speakerEnabled = !id.isEmpty();
        }
        if (!id.isEmpty()) {
            m_draft.audio.speakerDeviceId = id;
        }
        refreshSoundEnabledStates();
    });
    spkRow->addWidget(m_speakerCombo, 1);

    auto *spkSet = new QPushButton(QStringLiteral("Setting..."), primBox);
    spkSet->setFixedWidth(96);
    connect(spkSet, &QPushButton::clicked, this, [this]() {
        openDeviceVolumeDialog(QStringLiteral("Speakers settings"), &m_draft.audio.speakerVolume, &m_draft.audio.speakerMono);
    });
    m_speakerSetBtn = spkSet;
    spkRow->addWidget(spkSet);
    pl->addLayout(spkRow);

    pl->addSpacing(6);
    pl->addWidget(new QLabel(QStringLiteral("Microphone"), primBox));
    auto *micRow = new QHBoxLayout();
    m_micCombo = new QComboBox(primBox);
    m_micCombo->addItem(QStringLiteral("-- Disable --"), QString());
    for (const auto &d : inputs) {
        m_micCombo->addItem(d.name, d.id);
    }
    const bool micOn = audioOnly ? m_draft.audio.audioOnlyMic : m_draft.audio.micEnabled;
    if (micOn) {
        const QString id = m_draft.audio.micDeviceId.isEmpty() ? QStringLiteral("default") : m_draft.audio.micDeviceId;
        const int idx = m_micCombo->findData(id);
        m_micCombo->setCurrentIndex(idx >= 0 ? idx : (m_micCombo->count() > 1 ? 1 : 0));
    } else {
        m_micCombo->setCurrentIndex(0);
    }
    connect(m_micCombo, &QComboBox::currentIndexChanged, this, [this, audioOnly](int idx) {
        const QString id = m_micCombo->itemData(idx).toString();
        if (audioOnly) {
            m_draft.audio.audioOnlyMic = !id.isEmpty();
        } else {
            m_draft.audio.micEnabled = !id.isEmpty();
        }
        if (!id.isEmpty()) {
            m_draft.audio.micDeviceId = id;
        }
        refreshSoundEnabledStates();
    });
    micRow->addWidget(m_micCombo, 1);

    auto *micSet = new QPushButton(QStringLiteral("Setting..."), primBox);
    micSet->setFixedWidth(96);
    connect(micSet, &QPushButton::clicked, this, [this]() {
        openDeviceVolumeDialog(QStringLiteral("Microphone settings"), &m_draft.audio.micVolume, &m_draft.audio.micMono);
    });
    m_micSetBtn = micSet;
    micRow->addWidget(micSet);
    pl->addLayout(micRow);
    bl->addWidget(primBox);

    if (!audioOnly) {
        auto *secBox = new QGroupBox(QStringLiteral("Secondary Sound Device (Advanced)"), m_soundBody);
        auto *sl = new QVBoxLayout(secBox);
        sl->setContentsMargins(14, 14, 14, 14);
        sl->setSpacing(10);

        auto *secRow = new QHBoxLayout();
        m_secondaryCombo = new QComboBox(secBox);
        m_secondaryCombo->addItem(QStringLiteral("-- Disable (Recommended) --"), QString());
        for (const auto &d : inputs) {
            m_secondaryCombo->addItem(QStringLiteral("[In] ") + d.name, QStringLiteral("in:") + d.id);
        }
        for (const auto &d : outputs) {
            m_secondaryCombo->addItem(QStringLiteral("[Out] ") + d.name, QStringLiteral("out:") + d.id);
        }
        const int sidx = m_secondaryCombo->findData(m_draft.audio.secondaryDeviceId);
        m_secondaryCombo->setCurrentIndex(sidx >= 0 ? sidx : 0);
        connect(m_secondaryCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
            m_draft.audio.secondaryDeviceId = m_secondaryCombo->itemData(idx).toString();
            refreshSoundEnabledStates();
        });
        secRow->addWidget(m_secondaryCombo, 1);

        auto *secSet = new QPushButton(QStringLiteral("Setting..."), secBox);
        secSet->setFixedWidth(96);
        connect(secSet, &QPushButton::clicked, this, [this]() {
            openDeviceVolumeDialog(QStringLiteral("Secondary device settings"), &m_draft.audio.secondaryVolume, &m_draft.audio.secondaryMono);
        });
        m_secondarySetBtn = secSet;
        secRow->addWidget(secSet);
        sl->addLayout(secRow);

        m_mixCheck = new QCheckBox(QStringLiteral("Two Sound Mixing (Primary+Secondary into one audio track)"), secBox);
        m_mixCheck->setChecked(m_draft.audio.mixTwoSounds);
        connect(m_mixCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_draft.audio.mixTwoSounds = on;
        });
        sl->addWidget(m_mixCheck);

        m_pttCheck = new QCheckBox(QStringLiteral("Push-To-Talk or Push-To-Mute"), secBox);
        m_pttCheck->setChecked(m_draft.audio.pushToTalkEnabled);
        connect(m_pttCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_draft.audio.pushToTalkEnabled = on;
            refreshSoundEnabledStates();
        });
        sl->addWidget(m_pttCheck);

        auto *pttRow = new QHBoxLayout();
        pttRow->setContentsMargins(18, 0, 0, 0);
        pttRow->setSpacing(8);
        m_pttModeCombo = new QComboBox(secBox);
        m_pttModeCombo->addItem(QStringLiteral("[PTT] Only record while pushing"), false);
        m_pttModeCombo->addItem(QStringLiteral("[PTM] Mute while pushing"), true);
        m_pttModeCombo->setCurrentIndex(m_draft.audio.pushToMuteMode ? 1 : 0);
        connect(m_pttModeCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
            m_draft.audio.pushToMuteMode = m_pttModeCombo->itemData(idx).toBool();
        });
        pttRow->addWidget(m_pttModeCombo, 1);

        m_pttKeyField = new HotkeyField(secBox);
        m_pttKeyField->setFixedWidth(96);
        m_pttKeyField->setSequence(m_draft.audio.pushToTalkKey.isEmpty()
                                       ? QStringLiteral("Space")
                                       : m_draft.audio.pushToTalkKey);
        connect(m_pttKeyField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
            if (!seq.trimmed().isEmpty()) {
                m_draft.audio.pushToTalkKey = seq.trimmed();
            }
        });
        pttRow->addWidget(m_pttKeyField);
        sl->addLayout(pttRow);
        bl->addWidget(secBox);
    }

    bl->addStretch();
    l->addWidget(m_soundBody, 1);
    return page;
}

QWidget *RecordingSettingsDialog::buildOptionsTab()
{
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget(scroll);
    auto *l = new QVBoxLayout(content);
    l->setContentsMargins(8, 12, 8, 12);
    l->setSpacing(12);

    // Options group
    auto *optBox = new QGroupBox(QStringLiteral("Options"), content);
    auto *ol = new QVBoxLayout(optBox);
    ol->setContentsMargins(10, 14, 10, 14);
    ol->setSpacing(8);

    ol->addWidget(new QLabel(QStringLiteral("Recording priority:"), optBox));
    m_priorityCombo = new QComboBox(optBox);
    m_priorityCombo->addItem(QStringLiteral("[Normal] General priority"), QStringLiteral("normal"));
    m_priorityCombo->addItem(QStringLiteral("[High] Higher than normal priority"), QStringLiteral("high"));
    m_priorityCombo->addItem(QStringLiteral("[Highest] Other tasks may slow down"), QStringLiteral("highest"));
    const int pidx = m_priorityCombo->findData(m_draft.recording.priority);
    m_priorityCombo->setCurrentIndex(pidx >= 0 ? pidx : 1);
    connect(m_priorityCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.priority = m_priorityCombo->itemData(idx).toString();
    });
    ol->addWidget(m_priorityCombo);
    auto *hint = new QLabel(QStringLiteral("Higher priority may reduce dropped frames."), optBox);
    hint->setContentsMargins(8, 0, 0, 4);
    ol->addWidget(hint);

    m_eventSoundsCheck = new QCheckBox(QStringLiteral("Play sound effects when the recording starts or stops"), optBox);
    m_eventSoundsCheck->setChecked(m_draft.recording.playEventSounds);
    connect(m_eventSoundsCheck, &QCheckBox::toggled, this, [this](bool on) { m_draft.recording.playEventSounds = on; });
    ol->addWidget(m_eventSoundsCheck);

    m_openPlayerCheck = new QCheckBox(QStringLiteral("Open video player after recording"), optBox);
    m_openPlayerCheck->setChecked(m_draft.recording.openPlayerAfterRecording);
    connect(m_openPlayerCheck, &QCheckBox::toggled, this, [this](bool on) { m_draft.recording.openPlayerAfterRecording = on; });
    ol->addWidget(m_openPlayerCheck);
    auto *pnote = new QLabel(QStringLiteral("(Does not work in Game recording mode.)"), optBox);
    pnote->setContentsMargins(18, 0, 0, 0);
    ol->addWidget(pnote);
    l->addWidget(optBox);

    // For Screen Recording Mode group
    auto *scrBox = new QGroupBox(QStringLiteral("For Screen Recording Mode"), content);
    auto *sl = new QVBoxLayout(scrBox);
    sl->setContentsMargins(10, 14, 10, 14);
    sl->setSpacing(8);

    m_enhancedCheck = new QCheckBox(QStringLiteral("Use enhanced capture method (faster, for Windows 8 and above)"), scrBox);
    m_enhancedCheck->setChecked(m_draft.recording.enhancedCapture);
    connect(m_enhancedCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.enhancedCapture = on;
        refreshOptionsEnabledStates();
    });
    sl->addWidget(m_enhancedCheck);

    m_methodCombo = new QComboBox(scrBox);
    m_methodCombo->addItem(QStringLiteral("Auto select method (default)"), QStringLiteral("auto"));
    m_methodCombo->addItem(QStringLiteral("Method 1: DXGI Desktop Duplication"), QStringLiteral("dxgi"));
    m_methodCombo->addItem(QStringLiteral("Method 2: Windows Graphics Capture (Win 10+)"), QStringLiteral("wgc"));
    const int midx = m_methodCombo->findData(m_draft.recording.captureMethod);
    m_methodCombo->setCurrentIndex(midx >= 0 ? midx : 0);
    connect(m_methodCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.captureMethod = m_methodCombo->itemData(idx).toString();
    });
    auto *mRow = new QHBoxLayout();
    mRow->setContentsMargins(18, 0, 12, 0);
    mRow->addWidget(m_methodCombo);
    sl->addLayout(mRow);

    m_excludeCheck = new QCheckBox(QStringLiteral("Exclude Obscam windows from recording"), scrBox);
    m_excludeCheck->setChecked(m_draft.recording.excludeFromCapture);
    connect(m_excludeCheck, &QCheckBox::toggled, this, [this](bool on) { m_draft.recording.excludeFromCapture = on; });
    auto *eRow = new QHBoxLayout();
    eRow->setContentsMargins(18, 0, 0, 6);
    eRow->addWidget(m_excludeCheck);
    sl->addLayout(eRow);

    m_hideMainCheck = new QCheckBox(QStringLiteral("Hide main window during recording"), scrBox);
    m_hideMainCheck->setChecked(m_draft.recording.hideMainWindowWhileRecording);
    connect(m_hideMainCheck, &QCheckBox::toggled, this, [this](bool on) { m_draft.recording.hideMainWindowWhileRecording = on; });
    sl->addWidget(m_hideMainCheck);

    auto *cdRow = new QHBoxLayout();
    m_countdownCheck = new QCheckBox(QStringLiteral("Show countdown timer before recording begins"), scrBox);
    m_countdownCheck->setChecked(m_draft.recording.showCountdown);
    connect(m_countdownCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.showCountdown = on;
        refreshOptionsEnabledStates();
    });
    cdRow->addWidget(m_countdownCheck);
    cdRow->addStretch();
    m_countdownCombo = new QComboBox(scrBox);
    m_countdownCombo->setFixedWidth(82);
    for (int i = 1; i <= 10; ++i) {
        m_countdownCombo->addItem(QStringLiteral("%1 sec").arg(i), i);
    }
    const int cidx = m_countdownCombo->findData(m_draft.recording.countdownSeconds);
    m_countdownCombo->setCurrentIndex(cidx >= 0 ? cidx : 2);
    connect(m_countdownCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.countdownSeconds = m_countdownCombo->itemData(idx).toInt();
    });
    cdRow->addWidget(m_countdownCombo);
    sl->addLayout(cdRow);

    auto *apRow = new QHBoxLayout();
    m_autoPauseCheck = new QCheckBox(QStringLiteral("Auto-Pause Recording (inactivity)"), scrBox);
    m_autoPauseCheck->setChecked(m_draft.recording.autoPauseEnabled);
    m_autoPauseCheck->setToolTip(QStringLiteral("Automatically pauses when there is no mouse or keyboard input, and resumes on activity."));
    connect(m_autoPauseCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.autoPauseEnabled = on;
        refreshOptionsEnabledStates();
    });
    apRow->addWidget(m_autoPauseCheck);
    apRow->addStretch();
    m_autoPauseCombo = new QComboBox(scrBox);
    m_autoPauseCombo->setFixedWidth(82);
    for (int s : {5, 7, 10, 12, 15, 20, 25, 30, 40, 50, 60}) {
        m_autoPauseCombo->addItem(QStringLiteral("%1 sec").arg(s), s);
    }
    const int aidx = m_autoPauseCombo->findData(m_draft.recording.autoPauseIdleSeconds);
    m_autoPauseCombo->setCurrentIndex(aidx >= 0 ? aidx : 2);
    connect(m_autoPauseCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.autoPauseIdleSeconds = m_autoPauseCombo->itemData(idx).toInt();
    });
    apRow->addWidget(m_autoPauseCombo);
    sl->addLayout(apRow);
    l->addWidget(scrBox);

    // For Game Recording Mode group
    auto *gameBox = new QGroupBox(QStringLiteral("For Game Recording Mode"), content);
    auto *gl = new QVBoxLayout(gameBox);
    gl->setContentsMargins(14, 14, 14, 14);
    m_skipUnchangedCheck = new QCheckBox(QStringLiteral("Skip recording while frame is not updated"), gameBox);
    m_skipUnchangedCheck->setChecked(m_draft.recording.skipUnchangedGameFrames);
    connect(m_skipUnchangedCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.skipUnchangedGameFrames = on;
    });
    gl->addWidget(m_skipUnchangedCheck);
    l->addWidget(gameBox);

    l->addStretch();
    scroll->setWidget(content);
    return scroll;
}

QWidget *RecordingSettingsDialog::buildWebcamTab()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(10);

    m_addWebcamCheck = new QCheckBox(QStringLiteral("Add webcam overlay to video"), page);
    m_addWebcamCheck->setChecked(m_draft.recording.addWebcamOverlay);
    connect(m_addWebcamCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.addWebcamOverlay = on;
        refreshWebcamEnabledStates();
    });
    l->addWidget(m_addWebcamCheck);

    m_saveWebcamMp4Check = new QCheckBox(QStringLiteral("Save webcam recording as MP4"), page);
    m_saveWebcamMp4Check->setChecked(m_draft.recording.saveWebcamSeparateMp4);
    connect(m_saveWebcamMp4Check, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.saveWebcamSeparateMp4 = on;
    });
    l->addWidget(m_saveWebcamMp4Check);

    l->addSpacing(8);
    auto *setBox = new QGroupBox(QStringLiteral("Settings"), page);
    auto *sl = new QVBoxLayout(setBox);
    sl->setContentsMargins(16, 16, 16, 16);
    sl->setSpacing(10);

    auto *ovBtn = new QPushButton(QStringLiteral("Overlay settings"), setBox);
    ovBtn->setObjectName(QStringLiteral("OpenWebcamEditorBtn"));
    ovBtn->setFixedSize(210, 28);
    connect(ovBtn, &QPushButton::clicked, this, [this]() {
        WebcamOverlayEditor dlg(m_draft.recording.webcam, m_obs, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.recording.webcam = dlg.resultSettings();
        }
    });
    sl->addWidget(ovBtn, 0, Qt::AlignLeft);

    auto *desc = new QLabel(QStringLiteral("You can change the webcam device and overlay settings such as the webcam background and shape."), setBox);
    desc->setWordWrap(true);
    sl->addWidget(desc);
    l->addWidget(setBox);

    l->addSpacing(8);
    auto *prevBox = new QGroupBox(QStringLiteral("Webcam preview"), page);
    auto *pl = new QVBoxLayout(prevBox);
    pl->setContentsMargins(16, 16, 16, 16);
    pl->setSpacing(10);

    m_webcamPreviewCheck = new QCheckBox(QStringLiteral("Preview webcam on screen"), prevBox);
    m_webcamPreviewCheck->setChecked(m_draft.recording.webcamPreviewOnScreen);
    connect(m_webcamPreviewCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.webcamPreviewOnScreen = on;
        refreshWebcamEnabledStates();
    });
    pl->addWidget(m_webcamPreviewCheck);

    auto *hkRow = new QHBoxLayout();
    hkRow->setContentsMargins(20, 0, 0, 0);
    m_webcamPreviewKeyCheck = new QCheckBox(QStringLiteral("Enable preview toggle hotkey"), prevBox);
    m_webcamPreviewKeyCheck->setChecked(m_draft.recording.webcamPreviewHotkey.enabled);
    connect(m_webcamPreviewKeyCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.webcamPreviewHotkey.enabled = on;
        refreshWebcamEnabledStates();
    });
    hkRow->addWidget(m_webcamPreviewKeyCheck);
    hkRow->addStretch();

    m_webcamPreviewKeyField = new HotkeyField(prevBox);
    m_webcamPreviewKeyField->setFixedWidth(96);
    m_webcamPreviewKeyField->setSequence(m_draft.recording.webcamPreviewHotkey.sequence);
    connect(m_webcamPreviewKeyField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        m_draft.recording.webcamPreviewHotkey.sequence = seq;
    });
    hkRow->addWidget(m_webcamPreviewKeyField);
    pl->addLayout(hkRow);
    l->addWidget(prevBox);

    l->addStretch();
    return page;
}

QWidget *RecordingSettingsDialog::buildMouseTab()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(16, 14, 16, 14);
    l->setSpacing(12);

    auto *fxBox = new QGroupBox(QStringLiteral("Mouse effects"), page);
    auto *fl = new QHBoxLayout(fxBox);
    fl->setContentsMargins(14, 14, 14, 14);
    fl->setSpacing(14);

    auto *leftGrid = new QGridLayout();
    leftGrid->setHorizontalSpacing(8);
    leftGrid->setVerticalSpacing(8);
    leftGrid->setColumnMinimumWidth(0, 128);

    m_showCursorCheck = new QCheckBox(QStringLiteral("Show mouse cursor"), fxBox);
    m_showCursorCheck->setChecked(m_draft.recording.showCursor);
    connect(m_showCursorCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.showCursor = on;
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(m_showCursorCheck, 0, 0, 1, 3);

    auto *curSzLbl = new QLabel(QStringLiteral("Size"), fxBox);
    curSzLbl->setContentsMargins(18, 0, 0, 0);
    m_cursorSizeCombo = makePercentCombo(m_draft.recording.cursorSizePct, fxBox);
    connect(m_cursorSizeCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.cursorSizePct = m_cursorSizeCombo->itemData(idx).toInt();
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(curSzLbl, 1, 0);
    leftGrid->addWidget(m_cursorSizeCombo, 1, 1);
    leftGrid->addWidget(new QLabel(QStringLiteral("%"), fxBox), 1, 2);

    leftGrid->setRowMinimumHeight(2, 6);

    m_clickFxCheck = new QCheckBox(QStringLiteral("Add mouse click effect"), fxBox);
    m_clickFxCheck->setChecked(m_draft.recording.addClickEffects);
    connect(m_clickFxCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.addClickEffects = on;
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(m_clickFxCheck, 3, 0, 1, 3);

    auto *clkSzLbl = new QLabel(QStringLiteral("Size"), fxBox);
    clkSzLbl->setContentsMargins(18, 0, 0, 0);
    m_clickSizeCombo = makePercentCombo(m_draft.recording.clickEffectSizePct, fxBox);
    connect(m_clickSizeCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.clickEffectSizePct = m_clickSizeCombo->itemData(idx).toInt();
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(clkSzLbl, 4, 0);
    leftGrid->addWidget(m_clickSizeCombo, 4, 1);
    leftGrid->addWidget(new QLabel(QStringLiteral("%"), fxBox), 4, 2);

    auto *lcLbl = new QLabel(QStringLiteral("Left click color"), fxBox);
    lcLbl->setContentsMargins(18, 0, 0, 0);
    m_leftClickColorBtn = new QPushButton(fxBox);
    m_leftClickColorBtn->setFixedSize(74, 22);
    connect(m_leftClickColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.recording.leftClickColor, this, QStringLiteral("Left click color"));
        if (c.isValid()) {
            m_draft.recording.leftClickColor = c;
            refreshMouseEnabledStates();
        }
    });
    leftGrid->addWidget(lcLbl, 5, 0);
    leftGrid->addWidget(m_leftClickColorBtn, 5, 1);

    auto *rcLbl = new QLabel(QStringLiteral("Right click color"), fxBox);
    rcLbl->setContentsMargins(18, 0, 0, 0);
    m_rightClickColorBtn = new QPushButton(fxBox);
    m_rightClickColorBtn->setFixedSize(74, 22);
    connect(m_rightClickColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.recording.rightClickColor, this, QStringLiteral("Right click color"));
        if (c.isValid()) {
            m_draft.recording.rightClickColor = c;
            refreshMouseEnabledStates();
        }
    });
    leftGrid->addWidget(rcLbl, 6, 0);
    leftGrid->addWidget(m_rightClickColorBtn, 6, 1);

    leftGrid->setRowMinimumHeight(7, 6);

    m_highlightCheck = new QCheckBox(QStringLiteral("Add mouse highlight effect"), fxBox);
    m_highlightCheck->setChecked(m_draft.recording.addHighlightEffect);
    connect(m_highlightCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.addHighlightEffect = on;
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(m_highlightCheck, 8, 0, 1, 3);

    auto *hlSzLbl = new QLabel(QStringLiteral("Size"), fxBox);
    hlSzLbl->setContentsMargins(18, 0, 0, 0);
    m_highlightSizeCombo = makePercentCombo(m_draft.recording.highlightSizePct, fxBox);
    connect(m_highlightSizeCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.highlightSizePct = m_highlightSizeCombo->itemData(idx).toInt();
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(hlSzLbl, 9, 0);
    leftGrid->addWidget(m_highlightSizeCombo, 9, 1);
    leftGrid->addWidget(new QLabel(QStringLiteral("%"), fxBox), 9, 2);

    auto *hlColLbl = new QLabel(QStringLiteral("Highlight color"), fxBox);
    hlColLbl->setContentsMargins(18, 0, 0, 0);
    m_highlightColorBtn = new QPushButton(fxBox);
    m_highlightColorBtn->setFixedSize(74, 22);
    connect(m_highlightColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.recording.highlightColor, this, QStringLiteral("Highlight color"));
        if (c.isValid()) {
            m_draft.recording.highlightColor = c;
            refreshMouseEnabledStates();
        }
    });
    leftGrid->addWidget(hlColLbl, 10, 0);
    leftGrid->addWidget(m_highlightColorBtn, 10, 1);

    auto *opLbl = new QLabel(QStringLiteral("Opacity"), fxBox);
    opLbl->setContentsMargins(18, 0, 0, 0);
    m_highlightOpacitySpin = new QSpinBox(fxBox);
    m_highlightOpacitySpin->setRange(5, 100);
    m_highlightOpacitySpin->setValue(qBound(5, m_draft.recording.highlightOpacityPct, 100));
    m_highlightOpacitySpin->setFixedWidth(92);
    connect(m_highlightOpacitySpin, &QSpinBox::valueChanged, this, [this](int v) {
        m_draft.recording.highlightOpacityPct = v;
        if (m_highlightOpacitySlider && m_highlightOpacitySlider->value() != v) {
            const QSignalBlocker b(m_highlightOpacitySlider);
            m_highlightOpacitySlider->setValue(v);
        }
        refreshMouseEnabledStates();
    });
    leftGrid->addWidget(opLbl, 11, 0);
    leftGrid->addWidget(m_highlightOpacitySpin, 11, 1);
    leftGrid->addWidget(new QLabel(QStringLiteral("%"), fxBox), 11, 2);
    leftGrid->setRowStretch(12, 1);
    fl->addLayout(leftGrid);

    auto *rightCol = new QVBoxLayout();
    rightCol->setSpacing(6);
    rightCol->addWidget(new QLabel(QStringLiteral("Preview"), fxBox));
    m_mousePreview = new MousePreviewWidget(fxBox);
    rightCol->addWidget(m_mousePreview);
    rightCol->addStretch();
    m_highlightOpacitySlider = new QSlider(Qt::Horizontal, fxBox);
    m_highlightOpacitySlider->setRange(5, 100);
    m_highlightOpacitySlider->setValue(qBound(5, m_draft.recording.highlightOpacityPct, 100));
    connect(m_highlightOpacitySlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.recording.highlightOpacityPct = v;
        if (m_highlightOpacitySpin && m_highlightOpacitySpin->value() != v) {
            const QSignalBlocker b(m_highlightOpacitySpin);
            m_highlightOpacitySpin->setValue(v);
        }
        refreshMouseEnabledStates();
    });
    rightCol->addWidget(m_highlightOpacitySlider);
    fl->addLayout(rightCol);
    l->addWidget(fxBox);

    auto *sndBox = new QGroupBox(QStringLiteral("Play mouse click sounds while recording"), page);
    auto *sl = new QHBoxLayout(sndBox);
    sl->setContentsMargins(16, 14, 16, 14);
    auto *lSnd = new QCheckBox(QStringLiteral("Left click"), sndBox);
    lSnd->setChecked(m_draft.recording.leftClickSound);
    connect(lSnd, &QCheckBox::toggled, this, [this](bool on) { m_draft.recording.leftClickSound = on; });
    auto *rSnd = new QCheckBox(QStringLiteral("Right click"), sndBox);
    rSnd->setChecked(m_draft.recording.rightClickSound);
    connect(rSnd, &QCheckBox::toggled, this, [this](bool on) { m_draft.recording.rightClickSound = on; });
    sl->addWidget(lSnd);
    sl->addSpacing(80);
    sl->addWidget(rSnd);
    sl->addStretch();
    l->addWidget(sndBox);

    l->addStretch();
    return page;
}

QWidget *RecordingSettingsDialog::buildKeystrokeTab()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(8);

    auto *enableCheck = new QCheckBox(QStringLiteral("Add keystroke to video"), page);
    enableCheck->setChecked(m_draft.recording.addKeystrokeOverlay);
    l->addWidget(enableCheck);

    auto *note = new QLabel(QStringLiteral("Keystroke overlay is only available in Screen Recording Mode"), page);
    note->setContentsMargins(20, 0, 0, 8);
    l->addWidget(note);

    auto *box = new QGroupBox(QStringLiteral("Settings"), page);
    auto *g = new QGridLayout(box);
    g->setContentsMargins(20, 18, 20, 20);
    g->setHorizontalSpacing(12);
    g->setVerticalSpacing(14);
    g->setColumnMinimumWidth(0, 74);
    g->setColumnStretch(1, 1);

    auto *szLbl = new QLabel(QStringLiteral("Font size:"), box);
    szLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto *szCombo = new QComboBox(box);
    szCombo->setFixedWidth(130);
    szCombo->addItems({QStringLiteral("Small"), QStringLiteral("Medium"), QStringLiteral("Large")});
    szCombo->setCurrentIndex(qBound(0, m_draft.recording.keystroke.sizeIndex, 2));
    connect(szCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.recording.keystroke.sizeIndex = qBound(0, idx, 2);
    });
    g->addWidget(szLbl, 0, 0);
    g->addWidget(szCombo, 0, 1, Qt::AlignLeft);

    auto *posLbl = new QLabel(QStringLiteral("Position:"), box);
    posLbl->setAlignment(Qt::AlignRight | Qt::AlignTop);
    posLbl->setContentsMargins(0, 4, 0, 0);
    g->addWidget(posLbl, 1, 0);

    auto *pg = new QGridLayout();
    pg->setHorizontalSpacing(12);
    pg->setVerticalSpacing(12);
    auto *grp = new QButtonGroup(box);
    const int curPos = qBound(0, m_draft.recording.keystroke.positionIndex, 8);
    for (int i = 0; i < 9; ++i) {
        auto *r = new QRadioButton(box);
        r->setChecked(i == curPos);
        grp->addButton(r, i);
        pg->addWidget(r, i / 3, i % 3);
    }
    connect(grp, &QButtonGroup::idClicked, this, [this](int id) {
        m_draft.recording.keystroke.positionIndex = qBound(0, id, 8);
    });
    auto *posWrap = new QHBoxLayout();
    posWrap->addLayout(pg);
    posWrap->addStretch();
    g->addLayout(posWrap, 1, 1);

    box->setEnabled(enableCheck->isChecked());
    connect(enableCheck, &QCheckBox::toggled, this, [this, box](bool on) {
        m_draft.recording.addKeystrokeOverlay = on;
        box->setEnabled(on);
    });

    l->addWidget(box);
    l->addStretch();
    return page;
}

QWidget *RecordingSettingsDialog::buildLogoTab()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(12);

    m_addLogoCheck = new QCheckBox(QStringLiteral("Add logo overlay to video"), page);
    m_addLogoCheck->setChecked(m_draft.recording.addLogoOverlay);
    l->addWidget(m_addLogoCheck);

    m_logoBox = new QGroupBox(QStringLiteral("Settings"), page);
    auto *g = new QGridLayout(m_logoBox);
    g->setContentsMargins(16, 16, 16, 18);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(12);
    g->setColumnMinimumWidth(0, 68);
    g->setColumnStretch(1, 1);

    auto rightLbl = [&](const QString &t) {
        auto *lbl = new QLabel(t, m_logoBox);
        lbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return lbl;
    };

    g->addWidget(rightLbl(QStringLiteral("Image:")), 0, 0);
    auto *pathRow = new QHBoxLayout();
    pathRow->setSpacing(6);
    m_logoPathEdit = new QLineEdit(m_draft.recording.logo.imagePath, m_logoBox);
    m_logoPathEdit->setReadOnly(true);
    m_logoPathEdit->setPlaceholderText(QStringLiteral("Select a PNG, JPG, or BMP image..."));
    auto *browseBtn = new QPushButton(QStringLiteral("..."), m_logoBox);
    browseBtn->setFixedWidth(36);
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const QString start = m_logoPathEdit->text().isEmpty()
                                  ? QDir::homePath()
                                  : QFileInfo(m_logoPathEdit->text()).absolutePath();
        const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Select Logo Image"), start,
                                                          QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp)"));
        if (!file.isEmpty()) {
            const QString native = QDir::toNativeSeparators(file);
            m_logoPathEdit->setText(native);
            m_draft.recording.logo.imagePath = native;
        }
    });
    pathRow->addWidget(m_logoPathEdit, 1);
    pathRow->addWidget(browseBtn);
    g->addLayout(pathRow, 0, 1);

    g->addWidget(rightLbl(QStringLiteral("Opacity:")), 1, 0);
    auto *opRow = new QHBoxLayout();
    opRow->setSpacing(6);
    auto *opSpin = new QSpinBox(m_logoBox);
    opSpin->setRange(0, 100);
    opSpin->setValue(qBound(0, m_draft.recording.logo.opacityPct, 100));
    opSpin->setFixedWidth(92);
    connect(opSpin, &QSpinBox::valueChanged, this, [this](int v) { m_draft.recording.logo.opacityPct = v; });
    opRow->addWidget(opSpin);
    opRow->addWidget(new QLabel(QStringLiteral("%"), m_logoBox));
    opRow->addStretch();
    g->addLayout(opRow, 1, 1);

    auto *posLbl = rightLbl(QStringLiteral("Position:"));
    posLbl->setAlignment(Qt::AlignRight | Qt::AlignTop);
    posLbl->setContentsMargins(0, 4, 0, 0);
    g->addWidget(posLbl, 2, 0);

    auto *posAndMargins = new QHBoxLayout();
    posAndMargins->setSpacing(18);
    auto *pg = new QGridLayout();
    pg->setHorizontalSpacing(10);
    pg->setVerticalSpacing(10);
    auto *grp = new QButtonGroup(m_logoBox);
    const int curPos = qBound(0, m_draft.recording.logo.positionIndex, 8);
    for (int i = 0; i < 9; ++i) {
        auto *r = new QRadioButton(m_logoBox);
        r->setChecked(i == curPos);
        grp->addButton(r, i);
        pg->addWidget(r, i / 3, i % 3);
    }
    connect(grp, &QButtonGroup::idClicked, this, [this](int id) {
        m_draft.recording.logo.positionIndex = qBound(0, id, 8);
    });
    posAndMargins->addLayout(pg);

    auto *mg = new QGridLayout();
    mg->setHorizontalSpacing(8);
    mg->setVerticalSpacing(10);
    mg->addWidget(rightLbl(QStringLiteral("Left/R Margins:")), 0, 0);
    auto *mxSpin = new QSpinBox(m_logoBox);
    mxSpin->setRange(0, 50);
    mxSpin->setValue(qBound(0, m_draft.recording.logo.marginXPct, 50));
    mxSpin->setFixedWidth(92);
    connect(mxSpin, &QSpinBox::valueChanged, this, [this](int v) { m_draft.recording.logo.marginXPct = v; });
    mg->addWidget(mxSpin, 0, 1);
    mg->addWidget(new QLabel(QStringLiteral("%"), m_logoBox), 0, 2);

    mg->addWidget(rightLbl(QStringLiteral("Top/B Margins:")), 1, 0);
    auto *mySpin = new QSpinBox(m_logoBox);
    mySpin->setRange(0, 50);
    mySpin->setValue(qBound(0, m_draft.recording.logo.marginYPct, 50));
    mySpin->setFixedWidth(92);
    connect(mySpin, &QSpinBox::valueChanged, this, [this](int v) { m_draft.recording.logo.marginYPct = v; });
    mg->addWidget(mySpin, 1, 1);
    mg->addWidget(new QLabel(QStringLiteral("%"), m_logoBox), 1, 2);
    posAndMargins->addLayout(mg);
    posAndMargins->addStretch();
    g->addLayout(posAndMargins, 2, 1);

    m_logoBox->setEnabled(m_addLogoCheck->isChecked());
    connect(m_addLogoCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.recording.addLogoOverlay = on;
        m_logoBox->setEnabled(on);
    });

    l->addWidget(m_logoBox);
    l->addStretch();
    return page;
}

QWidget *RecordingSettingsDialog::buildTextTab()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(16, 14, 16, 14);
    l->setSpacing(10);

    m_addTextCheck = new QCheckBox(QStringLiteral("Add text overlay to video"), page);
    m_addTextCheck->setChecked(m_draft.recording.addTextOverlay);
    connect(m_addTextCheck, &QCheckBox::clicked, this, [this](bool checked) {
        if (checked && m_draft.recording.textOverlays.isEmpty()) {
            // Matching B091/B095: checking with an empty list opens the editor immediately;
            // cancelling leaves the list empty and clears the checkbox.
            TextOverlayItem item;
            TextOverlayEditor dlg(item, m_videoSize, true, this);
            if (dlg.exec() == QDialog::Accepted) {
                m_draft.recording.textOverlays.push_back(dlg.resultItem());
                m_draft.recording.addTextOverlay = true;
            } else {
                const QSignalBlocker b(m_addTextCheck);
                m_addTextCheck->setChecked(false);
                m_draft.recording.addTextOverlay = false;
            }
        } else {
            m_draft.recording.addTextOverlay = checked;
        }
        refreshTextList();
    });
    l->addWidget(m_addTextCheck);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(10);

    m_textList = new QListWidget(page);
    m_textList->setObjectName(QStringLiteral("TextOverlayList"));
    m_textList->setFixedHeight(140);
    connect(m_textList, &QListWidget::currentRowChanged, this, [this](int) {
        if (!m_syncingText) {
            const bool en = m_draft.recording.addTextOverlay;
            const int row = m_textList->currentRow();
            const int cnt = m_draft.recording.textOverlays.size();
            m_textEditBtn->setEnabled(en && row >= 0);
            m_textDelBtn->setEnabled(en && row >= 0);
            m_textUpBtn->setEnabled(en && row > 0);
            m_textDownBtn->setEnabled(en && row >= 0 && row + 1 < cnt);
        }
    });
    connect(m_textList, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_syncingText || !item) return;
        const int row = m_textList->row(item);
        if (row >= 0 && row < m_draft.recording.textOverlays.size()) {
            m_draft.recording.textOverlays[row].enabled = (item->checkState() == Qt::Checked);
            m_textPreview->items = m_draft.recording.textOverlays;
            m_textPreview->update();
        }
    });
    connect(m_textList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        if (m_textEditBtn->isEnabled()) m_textEditBtn->click();
    });
    topRow->addWidget(m_textList, 1);

    auto *btnCol = new QVBoxLayout();
    btnCol->setSpacing(6);
    m_textAddBtn = new QPushButton(QStringLiteral("Add"), page);
    m_textAddBtn->setFixedSize(102, 24);
    connect(m_textAddBtn, &QPushButton::clicked, this, [this]() {
        TextOverlayItem item;
        TextOverlayEditor dlg(item, m_videoSize, true, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.recording.textOverlays.push_back(dlg.resultItem());
            refreshTextList();
            m_textList->setCurrentRow(m_draft.recording.textOverlays.size() - 1);
        }
    });
    m_textEditBtn = new QPushButton(QStringLiteral("Edit"), page);
    m_textEditBtn->setFixedSize(102, 24);
    connect(m_textEditBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_textList->currentRow();
        if (row < 0 || row >= m_draft.recording.textOverlays.size()) return;
        TextOverlayEditor dlg(m_draft.recording.textOverlays[row], m_videoSize, false, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.recording.textOverlays[row] = dlg.resultItem();
            refreshTextList();
            m_textList->setCurrentRow(row);
        }
    });
    m_textDelBtn = new QPushButton(QStringLiteral("Delete"), page);
    m_textDelBtn->setFixedSize(102, 24);
    connect(m_textDelBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_textList->currentRow();
        if (row < 0 || row >= m_draft.recording.textOverlays.size()) return;
        m_draft.recording.textOverlays.removeAt(row);
        refreshTextList();
        if (!m_draft.recording.textOverlays.isEmpty()) {
            m_textList->setCurrentRow(qMin(row, m_draft.recording.textOverlays.size() - 1));
        }
    });

    auto *ordRow = new QHBoxLayout();
    ordRow->setSpacing(4);
    m_textUpBtn = new QPushButton(QStringLiteral("Up"), page);
    m_textUpBtn->setFixedSize(49, 24);
    connect(m_textUpBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_textList->currentRow();
        if (row <= 0 || row >= m_draft.recording.textOverlays.size()) return;
        std::swap(m_draft.recording.textOverlays[row - 1], m_draft.recording.textOverlays[row]);
        refreshTextList();
        m_textList->setCurrentRow(row - 1);
    });
    m_textDownBtn = new QPushButton(QStringLiteral("Down"), page);
    m_textDownBtn->setFixedSize(49, 24);
    connect(m_textDownBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_textList->currentRow();
        if (row < 0 || row + 1 >= m_draft.recording.textOverlays.size()) return;
        std::swap(m_draft.recording.textOverlays[row], m_draft.recording.textOverlays[row + 1]);
        refreshTextList();
        m_textList->setCurrentRow(row + 1);
    });
    ordRow->addWidget(m_textUpBtn);
    ordRow->addWidget(m_textDownBtn);

    btnCol->addWidget(m_textAddBtn);
    btnCol->addWidget(m_textEditBtn);
    btnCol->addWidget(m_textDelBtn);
    btnCol->addLayout(ordRow);
    btnCol->addStretch();
    topRow->addLayout(btnCol);
    l->addLayout(topRow);

    m_textPreview = new TextListPreviewWidget(page);
    m_textPreview->videoSize = m_videoSize;
    l->addWidget(m_textPreview, 1);
    return page;
}

void RecordingSettingsDialog::refreshWebcamEnabledStates()
{
    const bool prevOn = m_webcamPreviewCheck && m_webcamPreviewCheck->isChecked();
    if (m_webcamPreviewKeyCheck) m_webcamPreviewKeyCheck->setEnabled(prevOn);
    if (m_webcamPreviewKeyField && m_webcamPreviewKeyCheck) {
        m_webcamPreviewKeyField->setEnabled(prevOn && m_webcamPreviewKeyCheck->isChecked());
    }
}

void RecordingSettingsDialog::refreshMouseEnabledStates()
{
    const bool cur = m_showCursorCheck && m_showCursorCheck->isChecked();
    const bool clk = m_clickFxCheck && m_clickFxCheck->isChecked();
    const bool hl = m_highlightCheck && m_highlightCheck->isChecked();

    if (m_cursorSizeCombo) m_cursorSizeCombo->setEnabled(cur);
    if (m_clickSizeCombo) m_clickSizeCombo->setEnabled(clk);
    if (m_leftClickColorBtn) {
        m_leftClickColorBtn->setEnabled(clk);
        styleColorBtn(m_leftClickColorBtn, m_draft.recording.leftClickColor);
    }
    if (m_rightClickColorBtn) {
        m_rightClickColorBtn->setEnabled(clk);
        styleColorBtn(m_rightClickColorBtn, m_draft.recording.rightClickColor);
    }
    if (m_highlightSizeCombo) m_highlightSizeCombo->setEnabled(hl);
    if (m_highlightColorBtn) {
        m_highlightColorBtn->setEnabled(hl);
        styleColorBtn(m_highlightColorBtn, m_draft.recording.highlightColor);
    }
    if (m_highlightOpacitySpin) m_highlightOpacitySpin->setEnabled(hl);
    if (m_highlightOpacitySlider) m_highlightOpacitySlider->setEnabled(hl);
    if (m_mousePreview) {
        m_mousePreview->rec = m_draft.recording;
        m_mousePreview->update();
    }
}

void RecordingSettingsDialog::refreshTextList()
{
    if (!m_textList) return;
    m_syncingText = true;
    const int prevRow = m_textList->currentRow();
    m_textList->clear();
    for (const auto &it : m_draft.recording.textOverlays) {
        QString label = it.text;
        label.replace(QLatin1Char('\n'), QLatin1Char(' '));
        if (label.trimmed().isEmpty()) label = QStringLiteral("(Empty)");
        auto *rowItem = new QListWidgetItem(label, m_textList);
        rowItem->setFlags(rowItem->flags() | Qt::ItemIsUserCheckable);
        rowItem->setCheckState(it.enabled ? Qt::Checked : Qt::Unchecked);
    }
    if (prevRow >= 0 && prevRow < m_textList->count()) {
        m_textList->setCurrentRow(prevRow);
    } else if (m_textList->count() > 0) {
        m_textList->setCurrentRow(0);
    }
    m_syncingText = false;

    const bool en = m_draft.recording.addTextOverlay;
    const int row = m_textList->currentRow();
    const int cnt = m_draft.recording.textOverlays.size();
    m_textList->setEnabled(en);
    m_textAddBtn->setEnabled(en);
    m_textEditBtn->setEnabled(en && row >= 0);
    m_textDelBtn->setEnabled(en && row >= 0);
    m_textUpBtn->setEnabled(en && row > 0);
    m_textDownBtn->setEnabled(en && row >= 0 && row + 1 < cnt);
    if (m_textPreview) {
        m_textPreview->enabled = en;
        m_textPreview->items = m_draft.recording.textOverlays;
        m_textPreview->videoSize = m_videoSize;
        m_textPreview->update();
    }
}

void RecordingSettingsDialog::openDeviceVolumeDialog(const QString &title, int *volumePct, bool *mono)
{
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setFixedSize(300, 140);

    int draftVol = *volumePct;
    bool draftMono = *mono;

    auto *l = new QVBoxLayout(&dlg);
    auto *valLabel = new QLabel(QStringLiteral("Volume: %1%").arg(draftVol), &dlg);
    auto *slider = new QSlider(Qt::Horizontal, &dlg);
    slider->setRange(0, 200);
    slider->setValue(draftVol);
    connect(slider, &QSlider::valueChanged, &dlg, [&](int v) {
        draftVol = v;
        valLabel->setText(QStringLiteral("Volume: %1%").arg(v));
    });
    auto *monoCheck = new QCheckBox(QStringLiteral("Downmix to Mono"), &dlg);
    monoCheck->setChecked(draftMono);
    connect(monoCheck, &QCheckBox::toggled, &dlg, [&](bool on) { draftMono = on; });

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    l->addWidget(valLabel);
    l->addWidget(slider);
    l->addWidget(monoCheck);
    l->addWidget(bb);

    if (dlg.exec() == QDialog::Accepted) {
        *volumePct = draftVol;
        *mono = draftMono;
    }
}

void RecordingSettingsDialog::refreshSoundEnabledStates()
{
    const bool master = m_audioOnly || (m_recordSoundCheck && m_recordSoundCheck->isChecked());
    if (m_saveSidecarCheck) {
        m_saveSidecarCheck->setEnabled(master);
    }
    if (m_sidecarFormatCombo && m_saveSidecarCheck) {
        m_sidecarFormatCombo->setEnabled(master && m_saveSidecarCheck->isChecked());
    }
    if (m_soundBody) {
        m_soundBody->setEnabled(master);
    }
    if (m_speakerSetBtn && m_speakerCombo) {
        m_speakerSetBtn->setEnabled(master && !m_speakerCombo->currentData().toString().isEmpty());
    }
    if (m_micSetBtn && m_micCombo) {
        m_micSetBtn->setEnabled(master && !m_micCombo->currentData().toString().isEmpty());
    }
    if (m_secondaryCombo) {
        const bool hasSec = master && !m_secondaryCombo->currentData().toString().isEmpty();
        if (m_secondarySetBtn) m_secondarySetBtn->setEnabled(hasSec);
        if (m_mixCheck) {
            const bool hasMulti = hasSec || (master && m_draft.audio.speakerEnabled && m_draft.audio.micEnabled);
            m_mixCheck->setEnabled(hasMulti);
        }
        const bool canPtt = hasSec || (master && m_draft.audio.micEnabled);
        if (m_pttCheck) {
            m_pttCheck->setEnabled(canPtt);
        }
        const bool pttOn = canPtt && m_pttCheck && m_pttCheck->isChecked();
        if (m_pttModeCombo) m_pttModeCombo->setEnabled(pttOn);
        if (m_pttKeyField) m_pttKeyField->setEnabled(pttOn);
    }
}

void RecordingSettingsDialog::refreshOptionsEnabledStates()
{
    const bool enh = m_enhancedCheck && m_enhancedCheck->isChecked();
    if (m_methodCombo) m_methodCombo->setEnabled(enh);
    if (m_excludeCheck) m_excludeCheck->setEnabled(enh);
    if (m_countdownCombo && m_countdownCheck) m_countdownCombo->setEnabled(m_countdownCheck->isChecked());
    if (m_autoPauseCombo && m_autoPauseCheck) m_autoPauseCombo->setEnabled(m_autoPauseCheck->isChecked());
}

} // namespace obscam::ui
