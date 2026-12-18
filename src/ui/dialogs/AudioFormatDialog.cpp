#include "ui/dialogs/AudioFormatDialog.h"

#include "platform/WindowUtils.h"

#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

AudioFormatDialog::AudioFormatDialog(const AudioFormatSettings &current, QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(current)
{
    setWindowTitle(QStringLiteral("Format settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(392, 290);

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    auto *ftBox = new QGroupBox(QStringLiteral("File Type"), this);
    auto *ftl = new QHBoxLayout(ftBox);
    ftl->setContentsMargins(16, 12, 16, 12);
    m_mp3Radio = new QRadioButton(QStringLiteral("MP3"), ftBox);
    m_wavRadio = new QRadioButton(QStringLiteral("WAV"), ftBox);
    m_mp3Radio->setChecked(m_draft.container == AudioContainer::Mp3);
    m_wavRadio->setChecked(m_draft.container == AudioContainer::Wav);
    connect(m_mp3Radio, &QRadioButton::toggled, this, [this](bool on) {
        if (on) {
            m_draft.container = AudioContainer::Mp3;
            refreshRows();
        }
    });
    connect(m_wavRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (on) {
            m_draft.container = AudioContainer::Wav;
            refreshRows();
        }
    });
    ftl->addStretch();
    ftl->addWidget(m_mp3Radio);
    ftl->addSpacing(60);
    ftl->addWidget(m_wavRadio);
    ftl->addStretch();
    root->addWidget(ftBox);

    auto *aBox = new QGroupBox(QStringLiteral("Audio"), this);
    auto *ag = new QGridLayout(aBox);
    ag->setContentsMargins(14, 14, 14, 14);
    ag->setHorizontalSpacing(8);
    ag->setVerticalSpacing(8);
    ag->setColumnMinimumWidth(0, 74);
    ag->setColumnStretch(1, 1);

    auto lbl = [&](const QString &t) {
        auto *l = new QLabel(t, aBox);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return l;
    };

    ag->addWidget(lbl(QStringLiteral("Channels")), 0, 0);
    m_channelsCombo = new QComboBox(aBox);
    m_channelsCombo->addItem(QStringLiteral("Stereo"), 2);
    m_channelsCombo->addItem(QStringLiteral("Mono"), 1);
    m_channelsCombo->setCurrentIndex(m_draft.channels == 1 ? 1 : 0);
    connect(m_channelsCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.channels = m_channelsCombo->itemData(idx).toInt();
    });
    ag->addWidget(m_channelsCombo, 0, 1);

    ag->addWidget(lbl(QStringLiteral("Frequency")), 1, 0);
    m_freqCombo = new QComboBox(aBox);
    for (int hz : {22050, 24000, 32000, 44100, 48000}) {
        m_freqCombo->addItem(QString::number(hz), hz);
    }
    const int fidx = m_freqCombo->findData(m_draft.sampleRate);
    m_freqCombo->setCurrentIndex(fidx >= 0 ? fidx : 4);
    connect(m_freqCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.sampleRate = m_freqCombo->itemData(idx).toInt();
    });
    ag->addWidget(m_freqCombo, 1, 1);
    ag->addWidget(new QLabel(QStringLiteral("Hz"), aBox), 1, 2);

    m_bitrateLabel = lbl(QStringLiteral("Bitrate"));
    ag->addWidget(m_bitrateLabel, 2, 0);
    m_bitrateCombo = new QComboBox(aBox);
    for (int br : {64, 96, 128, 160, 192, 256, 320}) {
        m_bitrateCombo->addItem(QString::number(br), br);
    }
    const int bidx = m_bitrateCombo->findData(m_draft.bitrateKbps);
    m_bitrateCombo->setCurrentIndex(bidx >= 0 ? bidx : m_bitrateCombo->findData(192));
    connect(m_bitrateCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_draft.bitrateKbps = m_bitrateCombo->itemData(idx).toInt();
    });
    ag->addWidget(m_bitrateCombo, 2, 1);
    m_bitrateUnit = new QLabel(QStringLiteral("kbps"), aBox);
    ag->addWidget(m_bitrateUnit, 2, 2);
    root->addWidget(aBox);

    root->addStretch();

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(92, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(92, 26);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    refreshRows();
}

void AudioFormatDialog::refreshRows()
{
    const bool isMp3 = (m_draft.container == AudioContainer::Mp3);
    m_bitrateLabel->setVisible(isMp3);
    m_bitrateCombo->setVisible(isMp3);
    m_bitrateUnit->setVisible(isMp3);
}

} // namespace obscam::ui
