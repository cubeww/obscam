#include "ui/shell/AudioPage.h"

#include "core/AppState.h"
#include "platform/HotkeyManager.h"
#include "ui/widgets/HotkeyField.h"

#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace obscam::ui {

AudioPage::AudioPage(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 16);
    root->setSpacing(0);

    auto *h1 = new QLabel(QStringLiteral("Audio-only Record"), this);
    h1->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(h1);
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

    auto *recBtn = new QPushButton(QStringLiteral("Settings"), this);
    recBtn->setObjectName(QStringLiteral("ActionBtn"));
    recBtn->setFixedSize(171, 28);
    recBtn->setCursor(Qt::PointingHandCursor);
    connect(recBtn, &QPushButton::clicked, this, &AudioPage::openAudioRecordSettingsRequested);
    recGrid->addWidget(recBtn, 2, 1);
    root->addLayout(recGrid);

    root->addSpacing(56);
    auto *h2 = new QLabel(QStringLiteral("Format"), this);
    h2->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(h2);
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

    fmtGrid->addWidget(new QLabel(QStringLiteral("File Type"), this), 0, 0);
    m_fileType = new QLabel(this);
    m_fileType->setObjectName(QStringLiteral("SummaryBox"));
    m_fileType->setFixedHeight(28);
    fmtGrid->addWidget(m_fileType, 0, 1);

    fmtGrid->addWidget(new QLabel(QStringLiteral("Audio"), this), 1, 0, Qt::AlignTop);
    m_audioSummary = new QLabel(this);
    m_audioSummary->setObjectName(QStringLiteral("SummaryBox"));
    m_audioSummary->setFixedHeight(52);
    fmtGrid->addWidget(m_audioSummary, 1, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *fmtBtn = new QPushButton(QStringLiteral("Settings"), this);
    fmtBtn->setObjectName(QStringLiteral("ActionBtn"));
    fmtBtn->setFixedSize(171, 28);
    fmtBtn->setCursor(Qt::PointingHandCursor);
    connect(fmtBtn, &QPushButton::clicked, this, &AudioPage::openAudioFormatSettingsRequested);
    btnRow->addWidget(fmtBtn);
    fmtGrid->addLayout(btnRow, 2, 1);

    root->addLayout(fmtGrid);
    root->addStretch();

    connect(m_state, &AppState::settingsChanged, this, &AudioPage::refreshFromState);
    connect(m_state, &AppState::hotkeyStatusChanged, this, &AudioPage::refreshFromState);
    refreshFromState();
}

void AudioPage::refreshFromState()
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

    m_fileType->setText(s.audioFormat.containerLabel());
    m_audioSummary->setText(s.audioFormat.summaryLine1() + QLatin1Char('\n') + s.audioFormat.summaryLine2());
    m_syncing = false;
}

} // namespace obscam::ui
