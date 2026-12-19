#include "ui/shell/ModeDetailView.h"

#include "core/AppState.h"
#include "platform/HotkeyManager.h"
#include "platform/DisplayInfo.h"
#include "platform/WindowTracker.h"
#include "ui/dialogs/CustomSizeDialog.h"
#include "ui/theme/IconProvider.h"
#include "ui/widgets/HotkeyField.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>
#include <utility>

namespace obscam::ui {
namespace {

QLabel *makeHeading(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("ModeHeading"));
    return l;
}

QLabel *makeBody(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("ModeBody"));
    l->setWordWrap(true);
    return l;
}

class PopupNotifyCombo final : public QComboBox {
public:
    explicit PopupNotifyCombo(QWidget *parent = nullptr)
        : QComboBox(parent)
    {
    }
    std::function<void()> onBeforePopup;

    void showPopup() override
    {
        if (onBeforePopup) {
            onBeforePopup();
        }
        QComboBox::showPopup();
    }
};

} // namespace

ModeDetailView::ModeDetailView(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 6, 20, 16);
    root->setSpacing(0);

    // 8-button mode strip (y 61 relative to body, 70x40 tiles, 6px spacing)
    auto *strip = new QHBoxLayout();
    strip->setSpacing(7);

    auto *backBtn = new QToolButton(this);
    backBtn->setObjectName(QStringLiteral("StripBtn"));
    backBtn->setFixedSize(69, 40);
    backBtn->setIcon(makeTintedIcon(QStringLiteral("back-arrow"), {16, 16}, QColor(0xcb, 0xd5, 0xe1)));
    backBtn->setIconSize({16, 16});
    backBtn->setToolTip(tr("Back to Get Started"));
    backBtn->setCursor(Qt::PointingHandCursor);
    connect(backBtn, &QToolButton::clicked, this, [this]() {
        m_state->setModeIfIdle(CaptureMode::None);
    });
    strip->addWidget(backBtn);

    struct StripEntry {
        CaptureMode mode;
        const char *icon;
        QString tip;
    };
    const StripEntry entries[] = {
        {CaptureMode::Rectangle, "mode-rectangle", tr("Screen Recording Mode - Rectangle on a screen")},
        {CaptureMode::Fullscreen, "mode-fullscreen", tr("Screen Recording Mode - Fullscreen")},
        {CaptureMode::SpecificWindow, "mode-window", tr("Screen Recording Mode - Specific window")},
        {CaptureMode::AroundMouse, "mode-mouse", tr("Screen Recording Mode - Around mouse")},
        {CaptureMode::Device, "mode-device", tr("Device Recording Mode")},
        {CaptureMode::Game, "mode-game", tr("Game Recording Mode")},
        {CaptureMode::AudioOnly, "mode-audio", tr("Audio-only Recording Mode")},
    };
    for (const auto &e : entries) {
        auto *btn = new QToolButton(this);
        btn->setObjectName(QStringLiteral("StripBtn"));
        btn->setFixedSize(70, 40);
        btn->setIconSize({22, 22});
        btn->setToolTip(e.tip);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setProperty("iconName", QString::fromLatin1(e.icon));
        const CaptureMode m = e.mode;
        connect(btn, &QToolButton::clicked, this, [this, m]() {
            m_state->setModeIfIdle(m);
        });
        strip->addWidget(btn);
        m_stripButtons.insert(m, btn);
    }
    strip->addStretch();
    root->addLayout(strip);

    root->addSpacing(20);

    // Dual-column detail area (divider near x=458)
    auto *cols = new QHBoxLayout();
    cols->setContentsMargins(16, 0, 0, 0);
    cols->setSpacing(0);

    m_leftStack = new QStackedWidget(this);
    m_leftStack->setFixedWidth(406);
    m_leftStack->addWidget(buildRectanglePage());      // 0
    m_leftStack->addWidget(buildFullscreenPage());     // 1
    m_leftStack->addWidget(buildSpecificWindowPage()); // 2
    m_leftStack->addWidget(buildAroundMousePage());    // 3
    m_leftStack->addWidget(buildDevicePage());         // 4
    m_leftStack->addWidget(buildGamePage());           // 5
    m_leftStack->addWidget(buildAudioOnlyPage());      // 6
    cols->addWidget(m_leftStack);

    cols->addSpacing(15);
    auto *vdiv = new QFrame(this);
    vdiv->setObjectName(QStringLiteral("VerticalDivider"));
    cols->addWidget(vdiv);
    cols->addSpacing(20);

    // Right column (width 150)
    auto *rightCol = new QVBoxLayout();
    rightCol->setContentsMargins(0, 2, 0, 0);
    rightCol->setSpacing(0);

    m_recHotkeyCheck = new QCheckBox(tr("Record/Stop"), this);
    connect(m_recHotkeyCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.recording.recordStopHotkey.enabled = on; });
        }
    });
    rightCol->addWidget(m_recHotkeyCheck);
    rightCol->addSpacing(6);

    m_recHotkeyField = new HotkeyField(this);
    m_recHotkeyField->setFixedWidth(150);
    connect(m_recHotkeyField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing) {
            m_state->updateSettings([seq](Settings &s) { s.recording.recordStopHotkey.sequence = seq; });
        }
    });
    connect(m_recHotkeyField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    rightCol->addWidget(m_recHotkeyField);

    m_imgHotkeyGroup = new QWidget(this);
    auto *igl = new QVBoxLayout(m_imgHotkeyGroup);
    igl->setContentsMargins(0, 14, 0, 0);
    igl->setSpacing(6);

    m_imgHotkeyCheck = new QCheckBox(tr("Image capture"), m_imgHotkeyGroup);
    connect(m_imgHotkeyCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.image.captureHotkey.enabled = on; });
        }
    });
    igl->addWidget(m_imgHotkeyCheck);

    m_imgHotkeyField = new HotkeyField(m_imgHotkeyGroup);
    m_imgHotkeyField->setFixedWidth(150);
    connect(m_imgHotkeyField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing) {
            m_state->updateSettings([seq](Settings &s) { s.image.captureHotkey.sequence = seq; });
        }
    });
    connect(m_imgHotkeyField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    igl->addWidget(m_imgHotkeyField);
    rightCol->addWidget(m_imgHotkeyGroup);

    m_hotkeyWarnRow = new QWidget(this);
    m_hotkeyWarnRow->setFixedWidth(150);
    auto *wl = new QVBoxLayout(m_hotkeyWarnRow);
    wl->setContentsMargins(0, 6, 0, 0);
    wl->setSpacing(2);
    m_hotkeyWarnLabel = new QLabel(m_hotkeyWarnRow);
    m_hotkeyWarnLabel->setWordWrap(true);
    m_hotkeyWarnLabel->setStyleSheet(QStringLiteral("color:#fca5a5; font-size:10.5px; background:transparent;"));
    wl->addWidget(m_hotkeyWarnLabel);
    auto *retryBtn = new QPushButton(tr("Retry hotkeys"), m_hotkeyWarnRow);
    retryBtn->setCursor(Qt::PointingHandCursor);
    retryBtn->setFlat(true);
    retryBtn->setStyleSheet(QStringLiteral(
        "QPushButton { color:#60a5fa; font-size:10.5px; text-align:left; padding:0; border:none; background:transparent; }"
        "QPushButton:hover { color:#93c5fd; text-decoration:underline; }"));
    connect(retryBtn, &QPushButton::clicked, m_state, &AppState::requestRetryHotkeys);
    wl->addWidget(retryBtn, 0, Qt::AlignLeft);
    m_hotkeyWarnRow->setVisible(false);
    rightCol->addWidget(m_hotkeyWarnRow);

    rightCol->addSpacing(18);
    auto *recSettingsBtn = new QPushButton(tr("Record Settings"), this);
    recSettingsBtn->setObjectName(QStringLiteral("ActionBtn"));
    recSettingsBtn->setFixedSize(150, 29);
    recSettingsBtn->setCursor(Qt::PointingHandCursor);
    connect(recSettingsBtn, &QPushButton::clicked, this, &ModeDetailView::openRecordSettingsRequested);
    rightCol->addWidget(recSettingsBtn);

    rightCol->addSpacing(8);
    auto *formatBtn = new QPushButton(tr("Format"), this);
    formatBtn->setObjectName(QStringLiteral("ActionBtn"));
    formatBtn->setFixedSize(150, 29);
    formatBtn->setCursor(Qt::PointingHandCursor);
    connect(formatBtn, &QPushButton::clicked, this, &ModeDetailView::openFormatSettingsRequested);
    rightCol->addWidget(formatBtn);

    rightCol->addStretch();

    m_startRecBtn = new QPushButton(QStringLiteral("  ") + tr("Start recording"), this);
    m_startRecBtn->setObjectName(QStringLiteral("StartRecBtn"));
    m_startRecBtn->setFixedSize(150, 38);
    m_startRecBtn->setIconSize({18, 18});
    m_startRecBtn->setCursor(Qt::PointingHandCursor);
    connect(m_startRecBtn, &QPushButton::clicked, this, &ModeDetailView::startStopRequested);
    rightCol->addWidget(m_startRecBtn);

    cols->addLayout(rightCol);
    cols->addStretch();
    root->addLayout(cols, 1);

    connect(m_state, &AppState::modeChanged, this, &ModeDetailView::refreshFromState);
    connect(m_state, &AppState::targetChanged, this, &ModeDetailView::refreshFromState);
    connect(m_state, &AppState::readinessChanged, this, &ModeDetailView::refreshFromState);
    connect(m_state, &AppState::phaseChanged, this, &ModeDetailView::refreshFromState);
    connect(m_state, &AppState::settingsChanged, this, &ModeDetailView::refreshFromState);
    connect(m_state, &AppState::hotkeyStatusChanged, this, &ModeDetailView::refreshFromState);
    refreshFromState();
}

QWidget *ModeDetailView::buildRectanglePage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Screen Recording - Rectangle on a screen"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record a partial area in the rectangle window."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("1. Select a size and area to be captured.\n2. Click the 'REC' button or press the record hotkey."), page));
    l->addSpacing(38);

    auto *ctrlGrid = new QGridLayout();
    ctrlGrid->setHorizontalSpacing(10);
    ctrlGrid->setVerticalSpacing(12);
    ctrlGrid->setColumnMinimumWidth(0, 232);
    ctrlGrid->setColumnStretch(2, 1);

    auto *pickBtn = new QPushButton(tr("Select a recording area"), page);
    pickBtn->setObjectName(QStringLiteral("ActionBtn"));
    pickBtn->setFixedSize(232, 30);
    pickBtn->setCursor(Qt::PointingHandCursor);
    connect(pickBtn, &QPushButton::clicked, this, &ModeDetailView::selectAreaRequested);
    ctrlGrid->addWidget(pickBtn, 0, 0);

    m_rectSizeCombo = new QComboBox(page);
    m_rectSizeCombo->setObjectName(QStringLiteral("DarkCombo"));
    m_rectSizeCombo->setFixedSize(142, 30);
    connect(m_rectSizeCombo, &QComboBox::activated, this, [this](int idx) {
        const QString kind = m_rectSizeCombo->itemData(idx, Qt::UserRole + 1).toString();
        if (kind == QLatin1String("select")) {
            emit selectAreaRequested();
            refreshRectSizeCombo();
            return;
        }
        if (kind == QLatin1String("custom")) {
            CustomSizeDialog dlg(m_state->target().regionRect.size(), tr("Custom size"), window());
            if (dlg.exec() == QDialog::Accepted) {
                CaptureTarget t = m_state->target();
                t.regionRect.setSize(dlg.resultSize());
                t.regionVisible = true;
                m_state->updateSettings([r = t.regionRect](Settings &s) { s.ui.lastRegionRect = r; });
                m_state->recordRecentRegion(t.regionRect);
                m_state->setTarget(t);
            } else {
                refreshRectSizeCombo();
            }
            return;
        }
        if (kind == QLatin1String("recent")) {
            const QRect r = m_rectSizeCombo->itemData(idx).toRect();
            if (r.isValid()) {
                CaptureTarget t = m_state->target();
                t.regionRect = r;
                t.regionVisible = true;
                m_state->updateSettings([r](Settings &s) { s.ui.lastRegionRect = r; });
                m_state->setTarget(t);
            }
            return;
        }
        const QSize sz = m_rectSizeCombo->itemData(idx).toSize();
        if (sz.isValid() && !sz.isEmpty()) {
            CaptureTarget t = m_state->target();
            t.regionRect.setSize(sz);
            t.regionVisible = true;
            m_state->updateSettings([r = t.regionRect](Settings &s) { s.ui.lastRegionRect = r; });
            m_state->recordRecentRegion(t.regionRect);
            m_state->setTarget(t);
        }
    });
    ctrlGrid->addWidget(m_rectSizeCombo, 0, 1);

    m_rectCountdownCheck = new QCheckBox(tr("Show countdown timer"), page);
    connect(m_rectCountdownCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.recording.showCountdown = on; });
        }
    });
    ctrlGrid->addWidget(m_rectCountdownCheck, 1, 0, Qt::AlignVCenter | Qt::AlignLeft);

    m_rectCountdownCombo = new QComboBox(page);
    m_rectCountdownCombo->setObjectName(QStringLiteral("DarkCombo"));
    m_rectCountdownCombo->setFixedSize(142, 28);
    for (int sec = 1; sec <= 10; ++sec) {
        m_rectCountdownCombo->addItem(tr("%1 sec").arg(sec), sec);
    }
    connect(m_rectCountdownCombo, &QComboBox::activated, this, [this](int idx) {
        const int sec = m_rectCountdownCombo->itemData(idx).toInt();
        m_state->updateSettings([sec](Settings &s) { s.recording.countdownSeconds = sec; });
    });
    ctrlGrid->addWidget(m_rectCountdownCombo, 1, 1);
    l->addLayout(ctrlGrid);

    l->addSpacing(10);
    m_rectRestoreFrameBtn = new QPushButton(tr("Show rectangle frame"), page);
    m_rectRestoreFrameBtn->setObjectName(QStringLiteral("ActionBtn"));
    m_rectRestoreFrameBtn->setFixedHeight(26);
    m_rectRestoreFrameBtn->setStyleSheet(QStringLiteral("padding: 0 12px;"));
    m_rectRestoreFrameBtn->setCursor(Qt::PointingHandCursor);
    m_rectRestoreFrameBtn->setVisible(false);
    connect(m_rectRestoreFrameBtn, &QPushButton::clicked, this, [this]() {
        if (!m_state->target().regionVisible) {
            emit showRegionFrameRequested();
        } else {
            emit showRegionToolbarRequested();
        }
    });
    l->addWidget(m_rectRestoreFrameBtn, 0, Qt::AlignLeft);
    l->addStretch();
    return page;
}

QWidget *ModeDetailView::buildFullscreenPage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Screen Recording - Fullscreen"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record the whole screen of your display."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("1. Choose a monitor to be captured.\n2. Click the 'REC' button or press the record hotkey."), page));
    l->addSpacing(38);

    auto *row = new QHBoxLayout();
    row->setSpacing(10);
    row->addWidget(makeBody(tr("Recording target:"), page));
    m_displayCombo = new QComboBox(page);
    m_displayCombo->setObjectName(QStringLiteral("DarkCombo"));
    m_displayCombo->setFixedSize(228, 30);
    connect(m_displayCombo, &QComboBox::activated, this, [this](int idx) {
        CaptureTarget t = m_state->target();
        t.displayId = m_displayCombo->itemData(idx).toString();
        const QString cleanLabel = m_displayCombo->itemData(idx, Qt::UserRole + 1).toString();
        t.displayName = cleanLabel.isEmpty() ? m_displayCombo->itemText(idx) : cleanLabel;
        m_state->setTarget(t);
    });
    row->addWidget(m_displayCombo);
    row->addStretch();
    l->addLayout(row);

    l->addSpacing(14);
    m_fsBarCheck = new QCheckBox(tr("Always show the control bar in fullscreen mode"), page);
    connect(m_fsBarCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) {
                s.recording.alwaysShowFullscreenControlBar = on;
                if (on) {
                    s.recording.alwaysHideFullscreenControlBar = false;
                }
            });
        }
    });
    l->addWidget(m_fsBarCheck);
    l->addStretch();
    return page;
}

QWidget *ModeDetailView::buildSpecificWindowPage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Screen Recording - Specific window"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record a selected window even if it is covered by another window."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("1. Choose a window to be captured.\n2. Click the 'REC' button or press the record hotkey."), page));
    l->addSpacing(38);

    auto *row = new QHBoxLayout();
    row->setSpacing(10);
    row->addWidget(makeBody(tr("Recording target:"), page));
    auto *winCombo = new PopupNotifyCombo(page);
    winCombo->setObjectName(QStringLiteral("DarkCombo"));
    winCombo->setFixedSize(268, 30);
    winCombo->addItem(tr("Please click on the recording target window..."), QVariant::fromValue<quintptr>(0));
    winCombo->onBeforePopup = [this]() { refreshWindowComboPopup(); };
    connect(winCombo, &QComboBox::activated, this, [this, winCombo](int idx) {
        const QString kind = winCombo->itemData(idx, Qt::UserRole + 1).toString();
        if (kind == QLatin1String("window")) {
            const quintptr hwnd = winCombo->itemData(idx).value<quintptr>();
            if (hwnd != 0) {
                emit windowSelectedByHandle(hwnd);
                return;
            }
        }
        emit pickWindowRequested();
    });
    m_windowCombo = winCombo;
    row->addWidget(m_windowCombo);
    row->addStretch();
    l->addLayout(row);

    l->addSpacing(14);
    m_windowProcAudioCheck = new QCheckBox(tr("Capture audio exclusively from a specific window process"), page);
    connect(m_windowProcAudioCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.recording.captureWindowProcessAudioOnly = on; });
        }
    });
    l->addWidget(m_windowProcAudioCheck);
    l->addStretch();
    return page;
}

QWidget *ModeDetailView::buildAroundMousePage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Screen Recording - Around mouse"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record around the mouse cursor being moved by the user over the desktop screen."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("1. Choose a certain size to be captured.\n2. Click the 'REC' button or press the record hotkey."), page));
    l->addSpacing(38);

    auto *row = new QHBoxLayout();
    row->setSpacing(10);
    row->addWidget(makeBody(tr("Recording target:"), page));
    m_aroundSizeCombo = new QComboBox(page);
    m_aroundSizeCombo->setObjectName(QStringLiteral("DarkCombo"));
    m_aroundSizeCombo->setFixedSize(196, 30);

    // Preserves the exact observed preset list including 480x268 (B010).
    const QList<QSize> presets = {
        {320, 240}, {480, 268}, {480, 360}, {640, 360}, {640, 480},
        {848, 480}, {1024, 768}, {1280, 720}, {1920, 1080},
    };
    for (const QSize &sz : presets) {
        m_aroundSizeCombo->addItem(QStringLiteral("%1x%2").arg(sz.width()).arg(sz.height()), sz);
    }
    m_aroundSizeCombo->addItem(tr("Fullscreen"), QSize(-1, -1));
    m_aroundSizeCombo->addItem(tr("Custom size..."), QSize());
    connect(m_aroundSizeCombo, &QComboBox::activated, this, [this](int idx) {
        QSize sz = m_aroundSizeCombo->itemData(idx).toSize();
        if (sz.isEmpty()) {
            CustomSizeDialog dlg(m_state->settings().ui.aroundMouseSize, tr("Custom size"), window());
            if (dlg.exec() == QDialog::Accepted) {
                sz = dlg.resultSize();
            } else {
                refreshFromState();
                return;
            }
        }
        if (sz.width() < 0) {
            sz = platform::DisplayInfo::primaryDisplay().physicalRect.size();
        }
        CaptureTarget t = m_state->target();
        t.regionRect.setSize(sz);
        m_state->updateSettings([sz](Settings &s) { s.ui.aroundMouseSize = sz; });
        m_state->setTarget(t);
    });
    row->addWidget(m_aroundSizeCombo);
    row->addStretch();
    l->addLayout(row);

    l->addSpacing(14);
    m_aroundCursorCheck = new QCheckBox(tr("Show mouse cursor"), page);
    connect(m_aroundCursorCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.recording.showCursor = on; });
        }
    });
    l->addWidget(m_aroundCursorCheck);
    l->addStretch();
    return page;
}

QWidget *ModeDetailView::buildDevicePage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Device Recording Mode"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record external video devices such as a webcam, capture card, console, or smartphone."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("1. Select a webcam or capture device.\n2. Click the 'REC' button or press the record hotkey."), page));
    l->addStretch();
    return page;
}

QWidget *ModeDetailView::buildGamePage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Game Recording Mode"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record DirectX, OpenGL, or Vulkan gameplay while showing FPS."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("1. Start a game and focus its window.\n2. Click the 'REC' button or press the record hotkey."), page));
    l->addSpacing(44);

    auto *row = new QHBoxLayout();
    row->setSpacing(8);
    row->addWidget(makeBody(tr("Recording target:"), page));
    m_gameTargetLabel = makeBody(tr("Waiting for a game"), page);
    m_gameTargetLabel->setWordWrap(false);
    row->addWidget(m_gameTargetLabel);
    row->addStretch();
    l->addLayout(row);

    l->addSpacing(14);
    m_gameFpsCheck = new QCheckBox(tr("Show FPS Overlay"), page);
    connect(m_gameFpsCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.fps.showOverlay = on; });
        }
    });
    l->addWidget(m_gameFpsCheck);
    l->addStretch();
    return page;
}

QWidget *ModeDetailView::buildAudioOnlyPage()
{
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(0);

    l->addWidget(makeHeading(tr("Audio-only Recording Mode"), page));
    l->addSpacing(14);
    l->addWidget(makeBody(tr("This mode allows you to record only the audio, such as the speaker and microphone."), page));
    l->addSpacing(20);
    l->addWidget(makeBody(tr("Click the 'REC' button or press the record hotkey."), page));
    l->addSpacing(28);

    auto *row = new QHBoxLayout();
    row->setSpacing(8);
    row->addWidget(makeBody(tr("Recording source:"), page));
    m_audioSourceLabel = makeBody(tr("Computer sound"), page);
    m_audioSourceLabel->setWordWrap(false);
    row->addWidget(m_audioSourceLabel);
    row->addStretch();
    l->addLayout(row);

    l->addSpacing(12);
    m_audioSpeakerCheck = new QCheckBox(tr("Record computer sound"), page);
    connect(m_audioSpeakerCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) {
            return;
        }
        m_state->updateSettings([on](Settings &s) { s.audio.audioOnlySpeaker = on; });
        if (!on && !m_state->settings().audio.audioOnlyMic) {
            m_state->showTransientStatus(tr("Enable at least one audio device to record."));
        }
    });
    l->addWidget(m_audioSpeakerCheck);

    l->addSpacing(10);
    m_audioMicCheck = new QCheckBox(tr("Record microphone"), page);
    connect(m_audioMicCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) {
            return;
        }
        m_state->updateSettings([on](Settings &s) { s.audio.audioOnlyMic = on; });
        if (!on && !m_state->settings().audio.audioOnlySpeaker) {
            m_state->showTransientStatus(tr("Enable at least one audio device to record."));
        }
    });
    l->addWidget(m_audioMicCheck);
    l->addStretch();
    return page;
}

void ModeDetailView::refreshDisplayCombo()
{
    const QSignalBlocker blocker(m_displayCombo);
    m_displayCombo->clear();
    const QVector<platform::DisplayDescriptor> displays = platform::DisplayInfo::enumerate();
    if (displays.size() > 1) {
        const QRect vb = platform::DisplayInfo::virtualPhysicalBounds();
        m_displayCombo->addItem(
            QStringLiteral("%1 - %2x%3").arg(tr("All displays")).arg(vb.width()).arg(vb.height()),
            QStringLiteral("all"));
        m_displayCombo->setItemData(m_displayCombo->count() - 1, tr("All displays"), Qt::UserRole + 1);
    }
    for (const auto &d : displays) {
        const QString text = QStringLiteral("%1 - %2x%3")
                                 .arg(d.label)
                                 .arg(d.physicalRect.width())
                                 .arg(d.physicalRect.height());
        m_displayCombo->addItem(text, d.deviceName);
        m_displayCombo->setItemData(m_displayCombo->count() - 1, d.label, Qt::UserRole + 1);
    }
    if (m_displayCombo->count() == 0) {
        m_displayCombo->addItem(tr("Display 1"), QStringLiteral("0"));
        m_displayCombo->setItemData(0, tr("Display 1"), Qt::UserRole + 1);
    }
    const QString curId = m_state->target().displayId;
    int idx = -1;
    for (int i = 0; i < m_displayCombo->count(); ++i) {
        if (m_displayCombo->itemData(i).toString().compare(curId, Qt::CaseInsensitive) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        // Default to Display 1 (index 1 when "All displays" is at index 0), not "All displays".
        idx = (displays.size() > 1 && m_displayCombo->count() > 1) ? 1 : 0;
    }
    m_displayCombo->setCurrentIndex(idx);
}

void ModeDetailView::refreshRectSizeCombo()
{
    const QSignalBlocker blocker(m_rectSizeCombo);
    m_rectSizeCombo->clear();

    m_rectSizeCombo->addItem(tr("Select a recording area"));
    m_rectSizeCombo->setItemData(m_rectSizeCombo->count() - 1, QStringLiteral("select"), Qt::UserRole + 1);
    m_rectSizeCombo->insertSeparator(m_rectSizeCombo->count());

    const QList<QSize> sizes = {{1024, 768}, {1280, 720}, {1920, 1080}, {608, 1080}, {720, 1280}};
    const QSize curSize = m_state->target().regionRect.size();
    int matchIdx = -1;
    for (const QSize &sz : sizes) {
        m_rectSizeCombo->addItem(QStringLiteral("%1x%2").arg(sz.width()).arg(sz.height()), sz);
        if (sz == curSize && matchIdx < 0) {
            matchIdx = m_rectSizeCombo->count() - 1;
        }
    }

    const int customIdx = m_rectSizeCombo->count();
    if (matchIdx < 0) {
        m_rectSizeCombo->addItem(QStringLiteral("%1x%2").arg(curSize.width()).arg(curSize.height()));
    } else {
        m_rectSizeCombo->addItem(tr("Custom size..."));
    }
    m_rectSizeCombo->setItemData(customIdx, QStringLiteral("custom"), Qt::UserRole + 1);

    const QStringList &recents = m_state->settings().ui.recentRegionSizes;
    if (!recents.isEmpty()) {
        m_rectSizeCombo->insertSeparator(m_rectSizeCombo->count());
        for (const QString &entry : recents) {
            QRect r;
            if (AppState::parseRecentRegion(entry, &r)) {
                m_rectSizeCombo->addItem(entry, r);
                m_rectSizeCombo->setItemData(m_rectSizeCombo->count() - 1, QStringLiteral("recent"), Qt::UserRole + 1);
            }
        }
    }

    m_rectSizeCombo->setCurrentIndex(matchIdx >= 0 ? matchIdx : customIdx);
}

void ModeDetailView::refreshWindowComboPopup()
{
    const QSignalBlocker blocker(m_windowCombo);
    const CaptureTarget &t = m_state->target();
    m_windowCombo->clear();

    m_windowCombo->addItem(tr("Select window on screen..."));
    m_windowCombo->setItemData(0, QStringLiteral("picker"), Qt::UserRole + 1);
    m_windowCombo->insertSeparator(1);

    const auto windows = platform::WindowTracker::enumerateTopLevelWindows(platform::WindowTracker::currentProcessId());
    int selectedIdx = 0;
    for (const auto &w : windows) {
        QString label = w.title;
        if (!w.exeName.isEmpty()) {
            label += QStringLiteral(" (%1)").arg(w.exeName);
        }
        m_windowCombo->addItem(label, QVariant::fromValue<quintptr>(w.hwnd));
        m_windowCombo->setItemData(m_windowCombo->count() - 1, QStringLiteral("window"), Qt::UserRole + 1);
        if (w.hwnd == t.windowHandle) {
            selectedIdx = m_windowCombo->count() - 1;
        }
    }
    m_windowCombo->setCurrentIndex(selectedIdx);
}

void ModeDetailView::refreshFromState()
{
    m_syncing = true;
    const CaptureMode mode = m_state->mode();
    const Settings &s = m_state->settings();
    const CaptureTarget &t = m_state->target();
    const RecorderPhase phase = m_state->phase();

    for (auto it = m_stripButtons.cbegin(); it != m_stripButtons.cend(); ++it) {
        const bool active = (it.key() == mode);
        QToolButton *btn = it.value();
        if (btn->property("active").toBool() != active) {
            btn->setProperty("active", active);
            btn->style()->unpolish(btn);
            btn->style()->polish(btn);
        }
        btn->setIcon(makeTintedIcon(btn->property("iconName").toString(), {22, 22},
                                    active ? Qt::white : QColor(0xcb, 0xd5, 0xe1)));
    }

    switch (mode) {
    case CaptureMode::Rectangle:
        m_leftStack->setCurrentIndex(0);
        break;
    case CaptureMode::Fullscreen:
        m_leftStack->setCurrentIndex(1);
        refreshDisplayCombo();
        break;
    case CaptureMode::SpecificWindow:
        m_leftStack->setCurrentIndex(2);
        break;
    case CaptureMode::AroundMouse:
        m_leftStack->setCurrentIndex(3);
        break;
    case CaptureMode::Device:
        m_leftStack->setCurrentIndex(4);
        break;
    case CaptureMode::Game:
        m_leftStack->setCurrentIndex(5);
        break;
    case CaptureMode::AudioOnly:
        m_leftStack->setCurrentIndex(6);
        break;
    case CaptureMode::None:
        break;
    }

    // Rectangle
    {
        if (!m_rectSizeCombo->view()->isVisible()) {
            refreshRectSizeCombo();
        }
        m_rectSizeCombo->setEnabled(!m_state->isSessionActive());
        m_rectCountdownCheck->setChecked(s.recording.showCountdown);
        m_rectCountdownCombo->setEnabled(s.recording.showCountdown);
        const int cidx = m_rectCountdownCombo->findData(s.recording.countdownSeconds);
        m_rectCountdownCombo->setCurrentIndex(cidx >= 0 ? cidx : 2);
        if (!t.regionVisible) {
            m_rectRestoreFrameBtn->setText(tr("Show frame (Ctrl+Alt+H)"));
            m_rectRestoreFrameBtn->setVisible(true);
        } else {
            m_rectRestoreFrameBtn->setVisible(false);
        }
    }

    // Fullscreen
    m_fsBarCheck->setChecked(s.recording.alwaysShowFullscreenControlBar);

    // Specific window
    {
        const QSignalBlocker b(m_windowCombo);
        if (!m_windowCombo->view()->isVisible()) {
            const QString label = (t.windowState == TargetWindowState::Selected || t.windowState == TargetWindowState::Minimized)
                                      ? t.windowTitle
                                      : tr("Please click on the recording target window...");
            m_windowCombo->clear();
            m_windowCombo->addItem(label, QVariant::fromValue<quintptr>(t.windowHandle));
            m_windowCombo->setCurrentIndex(0);
        }
        m_windowCombo->setEnabled(!m_state->isSessionActive());
        m_windowProcAudioCheck->setChecked(s.recording.captureWindowProcessAudioOnly);
        m_windowProcAudioCheck->setEnabled(!m_state->isSessionActive());
    }

    // Around mouse
    {
        const QSignalBlocker b(m_aroundSizeCombo);
        const int lastIdx = m_aroundSizeCombo->count() - 1;
        const int idx = m_aroundSizeCombo->findData(s.ui.aroundMouseSize);
        if (idx >= 0) {
            m_aroundSizeCombo->setItemText(lastIdx, tr("Custom size..."));
            m_aroundSizeCombo->setCurrentIndex(idx);
        } else {
            m_aroundSizeCombo->setItemText(lastIdx, QStringLiteral("%1x%2")
                                                        .arg(s.ui.aroundMouseSize.width())
                                                        .arg(s.ui.aroundMouseSize.height()));
            m_aroundSizeCombo->setCurrentIndex(lastIdx);
        }
        m_aroundSizeCombo->setEnabled(!m_state->isSessionActive());
        m_aroundCursorCheck->setChecked(s.recording.showCursor);
    }

    // Game
    m_gameTargetLabel->setText(t.gameProcess.isEmpty() ? tr("Waiting for a game") : t.gameProcess);
    m_gameFpsCheck->setChecked(s.fps.showOverlay);

    // Audio-only
    {
        QStringList parts;
        if (s.audio.audioOnlySpeaker)
            parts << tr("Computer sound");
        if (s.audio.audioOnlyMic)
            parts << tr("Microphone");
        m_audioSourceLabel->setText(parts.isEmpty() ? tr("No audio source") : parts.join(tr(", ")));
        m_audioSpeakerCheck->setChecked(s.audio.audioOnlySpeaker);
        m_audioMicCheck->setChecked(s.audio.audioOnlyMic);
    }

    // Right column
    const QString recErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::RecordStop));
    m_recHotkeyCheck->setChecked(s.recording.recordStopHotkey.enabled);
    m_recHotkeyField->setSequence(s.recording.recordStopHotkey.sequence);
    m_recHotkeyField->setEnabled(s.recording.recordStopHotkey.enabled);
    const bool recFailed = s.recording.recordStopHotkey.enabled && !recErr.isEmpty();
    m_recHotkeyField->setErrorState(recFailed, recErr);

    const bool showImg = (mode != CaptureMode::AudioOnly);
    const QString imgErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::CaptureImage));
    m_imgHotkeyGroup->setVisible(showImg);
    m_imgHotkeyCheck->setChecked(s.image.captureHotkey.enabled);
    m_imgHotkeyField->setSequence(s.image.captureHotkey.sequence);
    m_imgHotkeyField->setEnabled(s.image.captureHotkey.enabled);
    const bool imgFailed = showImg && s.image.captureHotkey.enabled && !imgErr.isEmpty();
    m_imgHotkeyField->setErrorState(imgFailed, imgErr);

    if (recFailed || imgFailed) {
        m_hotkeyWarnLabel->setText(recFailed ? recErr : imgErr);
        m_hotkeyWarnRow->setVisible(true);
    } else {
        m_hotkeyWarnRow->setVisible(false);
    }

    QString btnState;
    if (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Stopping) {
        btnState = QStringLiteral("recording");
        m_startRecBtn->setText(QStringLiteral("  ") + tr("Stop recording"));
        m_startRecBtn->setIcon(makeTintedIcon(QStringLiteral("stop-square"), {16, 16}, Qt::white));
        m_startRecBtn->setEnabled(phase != RecorderPhase::Stopping);
        m_startRecBtn->setToolTip(tr("Stop recording"));
    } else if (m_state->targetReady()) {
        btnState = QStringLiteral("ready");
        m_startRecBtn->setText(QStringLiteral("  ") + tr("Start recording"));
        m_startRecBtn->setIcon(makeTintedIcon(QStringLiteral("rec-dot"), {18, 18}, Qt::white));
        m_startRecBtn->setEnabled(true);
        m_startRecBtn->setToolTip(tr("Start recording"));
    } else {
        btnState = QStringLiteral("waiting");
        m_startRecBtn->setText(QStringLiteral("  ") + tr("Start recording"));
        m_startRecBtn->setIcon(makeTintedIcon(QStringLiteral("rec-dot"), {18, 18}, QColor(0x64, 0x74, 0x8b)));
        m_startRecBtn->setEnabled(false);
        m_startRecBtn->setToolTip(m_state->notReadyReason());
    }
    if (m_startRecBtn->property("state").toString() != btnState) {
        m_startRecBtn->setProperty("state", btnState);
        m_startRecBtn->style()->unpolish(m_startRecBtn);
        m_startRecBtn->style()->polish(m_startRecBtn);
    }

    m_syncing = false;
}

} // namespace obscam::ui
