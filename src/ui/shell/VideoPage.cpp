#include "ui/shell/VideoPage.h"

#include "core/AppState.h"
#include "platform/HotkeyManager.h"
#include "ui/widgets/HotkeyField.h"

#include <QCheckBox>
#include <QCursor>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace obscam::ui {

VideoPage::VideoPage(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 16);
    root->setSpacing(0);

    auto *recHeading = new QLabel(QStringLiteral("Record"), this);
    recHeading->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(recHeading);
    root->addSpacing(8);
    auto *div1 = new QFrame(this);
    div1->setObjectName(QStringLiteral("HorizontalDivider"));
    root->addWidget(div1);
    root->addSpacing(14);

    auto *recGrid = new QGridLayout();
    recGrid->setHorizontalSpacing(12);
    recGrid->setVerticalSpacing(7);
    recGrid->setColumnStretch(0, 1);

    m_recCheck = new QCheckBox(QStringLiteral("Record/Stop Hotkey"), this);
    m_recField = new HotkeyField(this);
    m_recField->setFixedWidth(171);
    connect(m_recCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.recording.recordStopHotkey.enabled = on; });
    });
    connect(m_recField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing)
            m_state->updateSettings([seq](Settings &s) { s.recording.recordStopHotkey.sequence = seq; });
    });
    connect(m_recField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    recGrid->addWidget(m_recCheck, 0, 0);
    recGrid->addWidget(m_recField, 0, 1);

    m_pauseCheck = new QCheckBox(QStringLiteral("Pause Hotkey"), this);
    m_pauseField = new HotkeyField(this);
    m_pauseField->setFixedWidth(171);
    connect(m_pauseCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.recording.pauseHotkey.enabled = on; });
    });
    connect(m_pauseField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing)
            m_state->updateSettings([seq](Settings &s) { s.recording.pauseHotkey.sequence = seq; });
    });
    connect(m_pauseField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    recGrid->addWidget(m_pauseCheck, 1, 0);
    recGrid->addWidget(m_pauseField, 1, 1);

    m_cursorCheck = new QCheckBox(QStringLiteral("Show mouse cursor"), this);
    connect(m_cursorCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.recording.showCursor = on; });
    });
    recGrid->addWidget(m_cursorCheck, 2, 0);

    m_clickCheck = new QCheckBox(QStringLiteral("Add mouse click effects"), this);
    connect(m_clickCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.recording.addClickEffects = on; });
    });
    recGrid->addWidget(m_clickCheck, 3, 0);

    m_webcamCheck = new QCheckBox(QStringLiteral("Add webcam overlay"), this);
    connect(m_webcamCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.recording.addWebcamOverlay = on; });
    });
    auto *recSettingsBtn = new QPushButton(QStringLiteral("Settings"), this);
    recSettingsBtn->setObjectName(QStringLiteral("ActionBtn"));
    recSettingsBtn->setFixedSize(171, 28);
    recSettingsBtn->setCursor(Qt::PointingHandCursor);
    connect(recSettingsBtn, &QPushButton::clicked, this, &VideoPage::openRecordSettingsRequested);
    recGrid->addWidget(m_webcamCheck, 4, 0);
    recGrid->addWidget(recSettingsBtn, 4, 1);

    root->addLayout(recGrid);
    root->addSpacing(34);

    m_formatHeading = new QLabel(QStringLiteral("Format - MP4"), this);
    m_formatHeading->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(m_formatHeading);
    root->addSpacing(8);
    auto *div2 = new QFrame(this);
    div2->setObjectName(QStringLiteral("HorizontalDivider"));
    root->addWidget(div2);
    root->addSpacing(12);

    auto *fmtGrid = new QGridLayout();
    fmtGrid->setHorizontalSpacing(12);
    fmtGrid->setVerticalSpacing(4);
    fmtGrid->setColumnMinimumWidth(0, 108);
    fmtGrid->setColumnStretch(1, 1);

    fmtGrid->addWidget(new QLabel(QStringLiteral("Video"), this), 0, 0, Qt::AlignTop);
    m_videoSummary = new QLabel(this);
    m_videoSummary->setObjectName(QStringLiteral("SummaryBox"));
    m_videoSummary->setFixedHeight(52);
    fmtGrid->addWidget(m_videoSummary, 0, 1);

    fmtGrid->addWidget(new QLabel(QStringLiteral("Audio"), this), 1, 0, Qt::AlignTop);
    m_audioSummary = new QLabel(this);
    m_audioSummary->setObjectName(QStringLiteral("SummaryBox"));
    m_audioSummary->setFixedHeight(52);
    fmtGrid->addWidget(m_audioSummary, 1, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(4);
    m_presetsBtn = new QPushButton(QStringLiteral("Presets  ▾"), this);
    m_presetsBtn->setObjectName(QStringLiteral("ActionBtn"));
    m_presetsBtn->setFixedSize(164, 28);
    m_presetsBtn->setCursor(Qt::PointingHandCursor);
    connect(m_presetsBtn, &QPushButton::clicked, this, &VideoPage::openPresetsRequested);

    auto *fmtSettingsBtn = new QPushButton(QStringLiteral("Settings"), this);
    fmtSettingsBtn->setObjectName(QStringLiteral("ActionBtn"));
    fmtSettingsBtn->setFixedSize(171, 28);
    fmtSettingsBtn->setCursor(Qt::PointingHandCursor);
    connect(fmtSettingsBtn, &QPushButton::clicked, this, &VideoPage::openFormatSettingsRequested);

    btnRow->addWidget(m_presetsBtn, 1);
    btnRow->addWidget(fmtSettingsBtn, 1);
    fmtGrid->addLayout(btnRow, 2, 1);

    root->addLayout(fmtGrid);
    root->addStretch();

    connect(m_state, &AppState::settingsChanged, this, &VideoPage::refreshFromState);
    connect(m_state, &AppState::hotkeyStatusChanged, this, &VideoPage::refreshFromState);
    refreshFromState();
}

QPoint VideoPage::presetsAnchorGlobal() const
{
    return m_presetsBtn ? m_presetsBtn->mapToGlobal(QPoint(0, 0)) : QCursor::pos();
}

void VideoPage::refreshFromState()
{
    m_syncing = true;
    const Settings &s = m_state->settings();
    const QString recErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::RecordStop));
    m_recCheck->setChecked(s.recording.recordStopHotkey.enabled);
    m_recField->setSequence(s.recording.recordStopHotkey.sequence);
    m_recField->setEnabled(s.recording.recordStopHotkey.enabled);
    m_recField->setErrorState(s.recording.recordStopHotkey.enabled && !recErr.isEmpty(), recErr);

    const QString pauseErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::Pause));
    m_pauseCheck->setChecked(s.recording.pauseHotkey.enabled);
    m_pauseField->setSequence(s.recording.pauseHotkey.sequence);
    m_pauseField->setEnabled(s.recording.pauseHotkey.enabled);
    m_pauseField->setErrorState(s.recording.pauseHotkey.enabled && !pauseErr.isEmpty(), pauseErr);

    m_cursorCheck->setChecked(s.recording.showCursor);
    m_clickCheck->setChecked(s.recording.addClickEffects);
    m_webcamCheck->setChecked(s.recording.addWebcamOverlay);

    m_formatHeading->setText(QStringLiteral("Format - %1").arg(s.videoFormat.containerLabel()));
    m_videoSummary->setText(s.videoFormat.videoSummaryLine1() + QLatin1Char('\n') + s.videoFormat.videoSummaryLine2());
    m_audioSummary->setText(s.videoFormat.audioSummaryLine1() + QLatin1Char('\n') + s.videoFormat.audioSummaryLine2());
    m_syncing = false;
}

} // namespace obscam::ui
