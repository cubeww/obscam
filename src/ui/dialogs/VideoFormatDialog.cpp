#include "ui/dialogs/VideoFormatDialog.h"

#include "obs/EncoderFactory.h"
#include "platform/WindowUtils.h"
#include "ui/dialogs/CodecOptionsDialog.h"
#include "ui/dialogs/FpsModeDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

VideoFormatDialog::VideoFormatDialog(const VideoFormatSettings &current,
                                     const QStringList &availableVideoEncoders,
                                     const QSize &currentBaseSize,
                                     const QStringList &gpuAdapters,
                                     QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(current)
    , m_availableEncoders(availableVideoEncoders)
    , m_gpuAdapters(gpuAdapters)
    , m_baseSize(currentBaseSize.isValid() ? currentBaseSize : QSize(1920, 1080))
{
    setWindowTitle(tr("Format settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    // File Type
    auto *ftBox = new QGroupBox(tr("File Type"), this);
    auto *ftl = new QHBoxLayout(ftBox);
    ftl->setContentsMargins(16, 12, 16, 12);
    m_aviRadio = new QRadioButton(QStringLiteral("AVI"), ftBox);
    m_mp4Radio = new QRadioButton(QStringLiteral("MP4"), ftBox);
    m_aviRadio->setChecked(m_draft.container == VideoContainer::Avi);
    m_mp4Radio->setChecked(m_draft.container == VideoContainer::Mp4);
    connect(m_aviRadio, &QRadioButton::toggled, this, [this](bool on) {
        if (m_syncing || !on) return;
        m_draft.container = VideoContainer::Avi;
        repopulateForContainer();
    });
    connect(m_mp4Radio, &QRadioButton::toggled, this, [this](bool on) {
        if (m_syncing || !on) return;
        m_draft.container = VideoContainer::Mp4;
        repopulateForContainer();
    });
    ftl->addStretch();
    ftl->addWidget(m_aviRadio);
    ftl->addSpacing(60);
    ftl->addWidget(m_mp4Radio);
    ftl->addStretch();
    root->addWidget(ftBox);

    // Video group
    auto *vBox = new QGroupBox(tr("Video"), this);
    auto *vg = new QGridLayout(vBox);
    vg->setContentsMargins(14, 14, 14, 14);
    vg->setHorizontalSpacing(8);
    vg->setVerticalSpacing(8);
    vg->setColumnMinimumWidth(0, 74);
    vg->setColumnStretch(1, 1);
    vg->setColumnMinimumWidth(2, 38);

    auto rightLbl = [](const QString &t, QWidget *parent) {
        auto *l = new QLabel(t, parent);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return l;
    };

    vg->addWidget(rightLbl(tr("Size"), vBox), 0, 0);
    m_sizeCombo = new QComboBox(vBox);
    m_sizeCombo->addItem(tr("Full Size"), QStringLiteral("Full Size"));
    m_sizeCombo->addItem(tr("Half Size"), QStringLiteral("Half Size"));
    m_sizeCombo->addItem(tr("Fit Width"), QStringLiteral("Fit Width"));
    m_sizeCombo->addItem(tr("Fit Height"), QStringLiteral("Fit Height"));
    for (const QString &res : {
             QStringLiteral("320x240"), QStringLiteral("400x300"), QStringLiteral("480x360"),
             QStringLiteral("576x432"), QStringLiteral("640x360"), QStringLiteral("640x480"),
             QStringLiteral("800x480"), QStringLiteral("800x600"), QStringLiteral("848x480"),
             QStringLiteral("960x540"), QStringLiteral("1024x768"), QStringLiteral("1280x720"),
             QStringLiteral("1280x800"), QStringLiteral("1920x1080"), QStringLiteral("1920x1200"),
         }) {
        m_sizeCombo->addItem(res, res);
    }
    m_sizeCombo->addItem(tr("Custom"), QStringLiteral("Custom"));
    const int sidx = m_sizeCombo->findData(m_draft.sizeMode);
    m_sizeCombo->setCurrentIndex(sidx >= 0 ? sidx : 0);
    connect(m_sizeCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0) return;
        const QString mode = m_sizeCombo->itemData(idx).toString();
        const QSize resolved = EncoderFactory::resolveOutputSize(m_draft, m_baseSize, true);
        m_draft.sizeMode = mode;
        if (mode == QLatin1String("Custom") && (m_draft.customWidth < 16 || m_draft.customHeight < 16)) {
            m_draft.customWidth = resolved.width();
            m_draft.customHeight = resolved.height();
        }
        refreshDynamicRows();
    });
    vg->addWidget(m_sizeCombo, 0, 1);

    auto *dimRow = new QHBoxLayout();
    dimRow->setSpacing(6);
    m_widthEdit = new QLineEdit(vBox);
    m_widthEdit->setAlignment(Qt::AlignCenter);
    m_heightEdit = new QLineEdit(vBox);
    m_heightEdit->setAlignment(Qt::AlignCenter);
    dimRow->addWidget(m_widthEdit, 1);
    dimRow->addWidget(new QLabel(QStringLiteral("X"), vBox));
    dimRow->addWidget(m_heightEdit, 1);
    vg->addLayout(dimRow, 1, 1);

    vg->addWidget(rightLbl(tr("FPS"), vBox), 2, 0);
    m_fpsCombo = new QComboBox(vBox);
    m_fpsCombo->setEditable(true);
    m_fpsCombo->addItems({
        QStringLiteral("1"), QStringLiteral("5"), QStringLiteral("10"), QStringLiteral("15"),
        QStringLiteral("23.976"), QStringLiteral("24"), QStringLiteral("25"),
        QStringLiteral("29.970"), QStringLiteral("30"), QStringLiteral("50"),
        QStringLiteral("59.940"), QStringLiteral("60"), QStringLiteral("120"),
        QStringLiteral("144"), QStringLiteral("240"), QStringLiteral("480"),
    });
    m_fpsCombo->setCurrentText(m_draft.fpsLabel.isEmpty() ? QStringLiteral("30") : m_draft.fpsLabel);
    connect(m_fpsCombo, &QComboBox::currentTextChanged, this, [this](const QString &txt) {
        if (m_syncing) return;
        int n = 30, d = 1;
        if (EncoderFactory::parseFps(txt.trimmed(), &n, &d)) {
            m_draft.fpsLabel = txt.trimmed();
            m_draft.fpsNum = qBound(1, n, 480000);
            m_draft.fpsDen = qMax(1, d);
        }
    });
    vg->addWidget(m_fpsCombo, 2, 1);

    m_fpsDots = new QPushButton(QStringLiteral("..."), vBox);
    m_fpsDots->setFixedWidth(36);
    m_fpsDots->setToolTip(tr("FPS Settings"));
    connect(m_fpsDots, &QPushButton::clicked, this, [this]() {
        FpsModeDialog dlg(m_draft.preferCfr, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.preferCfr = dlg.preferCfr();
        }
    });
    vg->addWidget(m_fpsDots, 2, 2);

    vg->addWidget(rightLbl(tr("Codec"), vBox), 3, 0);
    m_codecCombo = new QComboBox(vBox);
    connect(m_codecCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0) return;
        const QString id = m_codecCombo->itemData(idx).toString();
        VideoCodecProfile &p = m_draft.activeProfile();
        p.videoCodec = id;
        p.videoCodecLabel = EncoderFactory::defaultLabelForCodec(id);
        if (id.contains(QStringLiteral("nvenc"))) {
            if (p.profile.isEmpty()) {
                p.profile = QStringLiteral("Auto");
            }
            if (id == QLatin1String("obs_nvenc_hevc_tex") && p.profile == QLatin1String("High")) {
                p.profile = QStringLiteral("Auto");
            }
        } else {
            p.profile.clear();
        }
        if (id == QLatin1String("mjpeg") || id == QLatin1String("mpeg4")) {
            p.rateControl = RateControl::Vbr;
        }
        refreshDynamicRows();
    });
    vg->addWidget(m_codecCombo, 3, 1);

    m_codecDots = new QPushButton(QStringLiteral("..."), vBox);
    m_codecDots->setFixedWidth(36);
    m_codecDots->setToolTip(tr("Codec settings"));
    connect(m_codecDots, &QPushButton::clicked, this, [this]() {
        CodecOptionsDialog dlg(m_draft.activeProfile(), m_gpuAdapters, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.activeProfile() = dlg.resultProfile();
            refreshDynamicRows();
        }
    });
    vg->addWidget(m_codecDots, 3, 2);

    m_rateLabel = rightLbl(tr("Quality"), vBox);
    vg->addWidget(m_rateLabel, 4, 0);

    m_qualityCombo = new QComboBox(vBox);
    for (int q = 10; q <= 100; q += 10) {
        m_qualityCombo->addItem(QString::number(q), q);
    }
    connect(m_qualityCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!m_syncing && idx >= 0) {
            m_draft.activeProfile().quality = m_qualityCombo->itemData(idx).toInt();
        }
    });
    vg->addWidget(m_qualityCombo, 4, 1);

    m_videoBitrateCombo = new QComboBox(vBox);
    m_videoBitrateCombo->setEditable(true);
    for (int br : {1000, 2000, 3000, 4000, 6000, 8000, 10000, 12000, 15000, 20000, 30000, 50000}) {
        m_videoBitrateCombo->addItem(QString::number(br), br);
    }
    connect(m_videoBitrateCombo, &QComboBox::currentTextChanged, this, [this](const QString &txt) {
        if (m_syncing) return;
        bool ok = false;
        const int v = txt.trimmed().toInt(&ok);
        if (ok && v > 0) {
            m_draft.activeProfile().bitrateKbps = qBound(500, v, 200000);
        }
    });
    vg->addWidget(m_videoBitrateCombo, 4, 1);

    m_videoBitrateUnit = new QLabel(QStringLiteral("kbps"), vBox);
    vg->addWidget(m_videoBitrateUnit, 4, 2);

    m_profileLabel = rightLbl(tr("Profile"), vBox);
    vg->addWidget(m_profileLabel, 5, 0);
    m_profileCombo = new QComboBox(vBox);
    connect(m_profileCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0) return;
        const QString prof = m_profileCombo->itemData(idx).toString();
        if (!prof.isEmpty()) {
            m_draft.activeProfile().profile = prof;
        }
    });
    vg->addWidget(m_profileCombo, 5, 1);
    vg->setRowStretch(6, 1);
    root->addWidget(vBox);

    // Audio group
    auto *aBox = new QGroupBox(tr("Audio"), this);
    auto *ag = new QGridLayout(aBox);
    ag->setContentsMargins(14, 14, 14, 14);
    ag->setHorizontalSpacing(8);
    ag->setVerticalSpacing(8);
    ag->setColumnMinimumWidth(0, 74);
    ag->setColumnStretch(1, 1);
    ag->setColumnMinimumWidth(2, 38);

    ag->addWidget(rightLbl(tr("Codec"), aBox), 0, 0);
    m_audioCodecCombo = new QComboBox(aBox);
    connect(m_audioCodecCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncing || idx < 0) return;
        const QString codec = m_audioCodecCombo->itemData(idx).toString();
        if (codec.isEmpty()) return;
        m_draft.activeProfile().audioCodec = codec;
        repopulateAudioBitrates();
        refreshDynamicRows();
    });
    ag->addWidget(m_audioCodecCombo, 0, 1);

    m_audioBitrateLabel = rightLbl(tr("Bitrate"), aBox);
    ag->addWidget(m_audioBitrateLabel, 1, 0);
    m_audioBitrateCombo = new QComboBox(aBox);
    connect(m_audioBitrateCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!m_syncing && idx >= 0) {
            m_draft.activeProfile().audioBitrateKbps = m_audioBitrateCombo->itemData(idx).toInt();
        }
    });
    ag->addWidget(m_audioBitrateCombo, 1, 1);
    m_audioBitrateUnit = new QLabel(QStringLiteral("kbps"), aBox);
    ag->addWidget(m_audioBitrateUnit, 1, 2);

    m_pcmOriginalCheck = new QCheckBox(tr("Save as original format"), aBox);
    connect(m_pcmOriginalCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing) return;
        m_draft.activeProfile().pcmPreserveOriginal = on;
        refreshDynamicRows();
    });
    ag->addWidget(m_pcmOriginalCheck, 1, 1, 1, 2);

    m_pcmOriginalNote = new QLabel(
        tr("Saves uncompressed PCM using the active audio mix rate "
           "(48 kHz stereo in libobs; multi-channel devices are downmixed)."),
        aBox);
    m_pcmOriginalNote->setWordWrap(true);
    m_pcmOriginalNote->setFrameShape(QFrame::StyledPanel);
    m_pcmOriginalNote->setContentsMargins(6, 6, 6, 6);
    m_pcmOriginalNote->setStyleSheet(QStringLiteral("color: #374151; background-color: #f3f4f6;"));
    ag->addWidget(m_pcmOriginalNote, 2, 1, 2, 2);

    m_audioChannelsLabel = rightLbl(tr("Channels"), aBox);
    ag->addWidget(m_audioChannelsLabel, 2, 0);
    m_audioChannelsCombo = new QComboBox(aBox);
    m_audioChannelsCombo->addItem(tr("Stereo"), 2);
    m_audioChannelsCombo->addItem(tr("Mono"), 1);
    connect(m_audioChannelsCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!m_syncing && idx >= 0) {
            m_draft.activeProfile().audioChannels = m_audioChannelsCombo->itemData(idx).toInt();
        }
    });
    ag->addWidget(m_audioChannelsCombo, 2, 1);

    m_audioFreqLabel = rightLbl(tr("Frequency"), aBox);
    ag->addWidget(m_audioFreqLabel, 3, 0);
    m_audioFreqCombo = new QComboBox(aBox);
    for (int hz : {22050, 24000, 32000, 44100, 48000}) {
        m_audioFreqCombo->addItem(QString::number(hz), hz);
    }
    connect(m_audioFreqCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!m_syncing && idx >= 0) {
            m_draft.activeProfile().audioSampleRate = m_audioFreqCombo->itemData(idx).toInt();
        }
    });
    ag->addWidget(m_audioFreqCombo, 3, 1);
    m_audioFreqUnit = new QLabel(QStringLiteral("Hz"), aBox);
    ag->addWidget(m_audioFreqUnit, 3, 2);
    ag->setRowStretch(4, 1);
    root->addWidget(aBox);

    root->addStretch();

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(tr("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(92, 26);
    auto *cancelBtn = new QPushButton(tr("Cancel"), this);
    cancelBtn->setFixedSize(92, 26);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        if (validateAndCommitCustomSize()) {
            accept();
        }
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    // Measure peak height while all rows exist so switching codecs never jumps the dialog.
    repopulateForContainer();
    const int minBoxV = 232;
    const int minBoxA = 166;
    vBox->setMinimumHeight(minBoxV);
    aBox->setMinimumHeight(minBoxA);
    setFixedWidth(416);
    adjustSize();
    setFixedSize(width(), qMax(548, height()));

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

void VideoFormatDialog::repopulateForContainer()
{
    m_syncing = true;
    VideoCodecProfile &p = m_draft.activeProfile();
    const bool isAvi = (m_draft.container == VideoContainer::Avi);

    m_codecCombo->clear();
    if (!isAvi && m_availableEncoders.contains(QStringLiteral("obs_nvenc_hevc_tex"))) {
        m_codecCombo->addItem(tr("HEVC (NVIDIA NVENC)"), QStringLiteral("obs_nvenc_hevc_tex"));
    }
    if (m_availableEncoders.contains(QStringLiteral("obs_nvenc_h264_tex"))) {
        m_codecCombo->addItem(tr("H264 (NVIDIA NVENC)"), QStringLiteral("obs_nvenc_h264_tex"));
    }
    m_codecCombo->addItem(tr("H264 (CPU)"), QStringLiteral("obs_x264"));
    if (isAvi) {
        m_codecCombo->addItem(QStringLiteral("Xvid"), QStringLiteral("xvid"));
        m_codecCombo->addItem(tr("Motion JPEG"), QStringLiteral("mjpeg"));
        m_codecCombo->addItem(QStringLiteral("YV12"), QStringLiteral("rawvideo_yv12"));
        m_codecCombo->addItem(QStringLiteral("RGB24"), QStringLiteral("rawvideo_rgb24"));
    } else {
        m_codecCombo->addItem(QStringLiteral("MPEG-4"), QStringLiteral("mpeg4"));
    }

    int cidx = m_codecCombo->findData(p.videoCodec);
    if (cidx < 0) {
        cidx = 0;
        p.videoCodec = m_codecCombo->itemData(0).toString();
        p.videoCodecLabel = EncoderFactory::defaultLabelForCodec(p.videoCodec);
    }
    m_codecCombo->setCurrentIndex(cidx);

    m_audioCodecCombo->clear();
    if (isAvi) {
        m_audioCodecCombo->addItem(QStringLiteral("MP2"), QStringLiteral("MP2"));
        m_audioCodecCombo->addItem(QStringLiteral("MP3"), QStringLiteral("MP3"));
        m_audioCodecCombo->addItem(QStringLiteral("PCM"), QStringLiteral("PCM"));
    } else {
        m_audioCodecCombo->addItem(QStringLiteral("AAC"), QStringLiteral("AAC"));
        m_audioCodecCombo->addItem(QStringLiteral("MP3"), QStringLiteral("MP3"));
    }
    int aidx = m_audioCodecCombo->findData(p.audioCodec);
    if (aidx < 0) {
        aidx = isAvi ? m_audioCodecCombo->findData(QStringLiteral("MP3")) : 0;
        p.audioCodec = m_audioCodecCombo->itemData(qMax(0, aidx)).toString();
    }
    m_audioCodecCombo->setCurrentIndex(qMax(0, aidx));

    m_audioChannelsCombo->setCurrentIndex(p.audioChannels == 1 ? 1 : 0);
    const int hzIdx = m_audioFreqCombo->findData(p.audioSampleRate);
    m_audioFreqCombo->setCurrentIndex(hzIdx >= 0 ? hzIdx : m_audioFreqCombo->findData(48000));
    m_pcmOriginalCheck->setChecked(p.pcmPreserveOriginal);

    m_syncing = false;
    repopulateAudioBitrates();
    refreshDynamicRows();
}

void VideoFormatDialog::repopulateAudioBitrates()
{
    m_syncing = true;
    VideoCodecProfile &p = m_draft.activeProfile();
    m_audioBitrateCombo->clear();

    QList<int> rates;
    int fallback = 192;
    if (p.audioCodec == QLatin1String("AAC")) {
        rates = {48, 64, 80, 96, 112, 128, 160, 192, 256, 320, 384, 448};
        fallback = 256;
    } else if (p.audioCodec == QLatin1String("MP2")) {
        rates = {64, 96, 128, 160, 192, 224, 256, 320, 384};
        fallback = 192;
    } else {
        rates = {64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
        fallback = 192;
    }
    for (int br : rates) {
        m_audioBitrateCombo->addItem(QString::number(br), br);
    }
    int bidx = m_audioBitrateCombo->findData(p.audioBitrateKbps);
    if (bidx < 0) {
        bidx = m_audioBitrateCombo->findData(fallback);
        if (p.audioCodec != QLatin1String("PCM")) {
            p.audioBitrateKbps = fallback;
        }
    }
    m_audioBitrateCombo->setCurrentIndex(qMax(0, bidx));
    m_syncing = false;
}

void VideoFormatDialog::refreshDynamicRows()
{
    m_syncing = true;
    const QString sz = m_draft.sizeMode;
    const bool isCustom = (sz == QLatin1String("Custom"));
    const bool isFitW = (sz == QLatin1String("Fit Width"));
    const bool isFitH = (sz == QLatin1String("Fit Height"));

    m_widthEdit->setEnabled(isCustom || isFitW);
    m_heightEdit->setEnabled(isCustom || isFitH);

    if (sz == QLatin1String("Full Size")) {
        m_widthEdit->setText(QStringLiteral("100%"));
        m_heightEdit->setText(QStringLiteral("100%"));
    } else if (sz == QLatin1String("Half Size")) {
        m_widthEdit->setText(QStringLiteral("50%"));
        m_heightEdit->setText(QStringLiteral("50%"));
    } else if (isCustom) {
        m_widthEdit->setText(QString::number(qMax(16, m_draft.customWidth)));
        m_heightEdit->setText(QString::number(qMax(16, m_draft.customHeight)));
    } else if (isFitW) {
        m_widthEdit->setText(QString::number(qMax(16, m_draft.customWidth)));
        m_heightEdit->setText(QStringLiteral("0"));
    } else if (isFitH) {
        m_widthEdit->setText(QStringLiteral("0"));
        m_heightEdit->setText(QString::number(qMax(16, m_draft.customHeight)));
    } else {
        const QSize res = EncoderFactory::resolveOutputSize(m_draft, m_baseSize, true);
        m_widthEdit->setText(QString::number(res.width()));
        m_heightEdit->setText(QString::number(res.height()));
    }

    const VideoCodecProfile &p = m_draft.activeProfile();
    const bool isNvencH264 = (p.videoCodec == QLatin1String("obs_nvenc_h264_tex"));
    const bool isNvencHevc = (p.videoCodec == QLatin1String("obs_nvenc_hevc_tex"));
    const bool isNvenc = isNvencH264 || isNvencHevc;
    const bool isMpeg4 = (p.videoCodec == QLatin1String("mpeg4"));
    const bool isMjpeg = (p.videoCodec == QLatin1String("mjpeg"));
    const bool isRaw = (p.videoCodec == QLatin1String("rawvideo_yv12")
                        || p.videoCodec == QLatin1String("rawvideo_rgb24"));
    const bool hasOptions = isNvenc || p.videoCodec == QLatin1String("obs_x264")
                            || p.videoCodec == QLatin1String("xvid");

    // Codec ellipsis matches B175-B189: visible+enabled for NVENC/x264/Xvid,
    // visible+dim for MPEG-4, hidden for MJPEG/YV12/RGB24.
    m_codecDots->setVisible(hasOptions || isMpeg4);
    m_codecDots->setEnabled(hasOptions);

    const bool showRate = !isRaw;
    const bool showCbr = showRate && !isMjpeg && !isMpeg4 && (p.rateControl == RateControl::Cbr);
    m_rateLabel->setVisible(showRate);
    m_rateLabel->setText(showCbr ? tr("Bitrate") : tr("Quality"));
    m_qualityCombo->setVisible(showRate && !showCbr);
    m_videoBitrateCombo->setVisible(showCbr);
    m_videoBitrateUnit->setVisible(showCbr);

    const int qidx = m_qualityCombo->findData(p.quality);
    m_qualityCombo->setCurrentIndex(qidx >= 0 ? qidx : m_qualityCombo->findData(80));
    m_videoBitrateCombo->setCurrentText(QString::number(qBound(500, p.bitrateKbps, 200000)));

    m_profileLabel->setVisible(isNvenc);
    m_profileCombo->setVisible(isNvenc);
    if (isNvenc) {
        m_profileCombo->clear();
        m_profileCombo->addItem(tr("Auto"), QStringLiteral("Auto"));
        m_profileCombo->addItem(tr("Main"), QStringLiteral("Main"));
        if (isNvencH264) {
            m_profileCombo->addItem(tr("High"), QStringLiteral("High"));
        }
        const int pidx = m_profileCombo->findData(p.profile.isEmpty() ? QStringLiteral("Auto") : p.profile);
        m_profileCombo->setCurrentIndex(pidx >= 0 ? pidx : 0);
    }

    const bool isPcm = (p.audioCodec == QLatin1String("PCM"));
    const bool hidePcmParams = isPcm && p.pcmPreserveOriginal;
    m_audioBitrateLabel->setVisible(!isPcm);
    m_audioBitrateCombo->setVisible(!isPcm);
    m_audioBitrateUnit->setVisible(!isPcm);
    m_pcmOriginalCheck->setVisible(isPcm);
    m_pcmOriginalNote->setVisible(hidePcmParams);
    m_audioChannelsLabel->setVisible(!hidePcmParams);
    m_audioChannelsCombo->setVisible(!hidePcmParams);
    m_audioFreqLabel->setVisible(!hidePcmParams);
    m_audioFreqCombo->setVisible(!hidePcmParams);
    m_audioFreqUnit->setVisible(!hidePcmParams);

    m_syncing = false;
}

bool VideoFormatDialog::validateAndCommitCustomSize()
{
    int fn = 30, fd = 1;
    const QString fpsTxt = m_fpsCombo->currentText().trimmed();
    if (!EncoderFactory::parseFps(fpsTxt, &fn, &fd) || fn <= 0 || fd <= 0 || (static_cast<double>(fn) / fd) > 480.0) {
        QMessageBox::warning(this, tr("Invalid FPS"),
                             tr("Please enter a valid frame rate between 1 and 480."));
        return false;
    }
    m_draft.fpsLabel = fpsTxt;
    m_draft.fpsNum = fn;
    m_draft.fpsDen = fd;

    if (m_draft.sizeMode == QLatin1String("Custom")) {
        bool okW = false, okH = false;
        const int w = m_widthEdit->text().trimmed().toInt(&okW);
        const int h = m_heightEdit->text().trimmed().toInt(&okH);
        if (!okW || !okH || w < 16 || h < 16 || w > 16384 || h > 16384) {
            QMessageBox::warning(this, tr("Invalid size"),
                                 tr("Please enter a valid width and height between 16 and 16384."));
            return false;
        }
        m_draft.customWidth = w;
        m_draft.customHeight = h;
    } else if (m_draft.sizeMode == QLatin1String("Fit Width")) {
        bool okW = false;
        const int w = m_widthEdit->text().trimmed().toInt(&okW);
        if (!okW || w < 16 || w > 16384) {
            QMessageBox::warning(this, tr("Invalid width"),
                                 tr("Please enter a valid width between 16 and 16384."));
            return false;
        }
        m_draft.customWidth = w;
    } else if (m_draft.sizeMode == QLatin1String("Fit Height")) {
        bool okH = false;
        const int h = m_heightEdit->text().trimmed().toInt(&okH);
        if (!okH || h < 16 || h > 16384) {
            QMessageBox::warning(this, tr("Invalid height"),
                                 tr("Please enter a valid height between 16 and 16384."));
            return false;
        }
        m_draft.customHeight = h;
    }

    const VideoCodecProfile &p = m_draft.activeProfile();
    if (p.rateControl == RateControl::Cbr && m_videoBitrateCombo->isVisible()) {
        bool okBr = false;
        const int br = m_videoBitrateCombo->currentText().trimmed().toInt(&okBr);
        if (!okBr || br < 500 || br > 200000) {
            QMessageBox::warning(this, tr("Invalid bitrate"),
                                 tr("Please enter a video bitrate between 500 and 200000 kbps."));
            return false;
        }
        m_draft.activeProfile().bitrateKbps = br;
    }
    return true;
}

} // namespace obscam::ui
