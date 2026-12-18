#include "ui/dialogs/CodecOptionsDialog.h"

#include "platform/WindowUtils.h"

#include <QComboBox>
#include <QFrame>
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

CodecOptionsDialog::CodecOptionsDialog(const VideoCodecProfile &profile,
                                       const QStringList &gpuAdapters,
                                       QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(profile)
{
    const bool isNvencH264 = (m_draft.videoCodec == QLatin1String("obs_nvenc_h264_tex"));
    const bool isNvencHevc = (m_draft.videoCodec == QLatin1String("obs_nvenc_hevc_tex"));
    const bool isNvenc = isNvencH264 || isNvencHevc;
    const bool isXvid = (m_draft.videoCodec == QLatin1String("xvid"));
    const bool isCpu = !isNvenc && !isXvid;

    QString title = QStringLiteral("H.264 (CPU) Settings");
    if (isNvencH264) {
        title = QStringLiteral("H.264 (NVIDIA NVENC) Settings");
    } else if (isNvencHevc) {
        title = QStringLiteral("HEVC (NVIDIA NVENC) Settings");
    } else if (isXvid) {
        title = QStringLiteral("Xvid Settings");
    }

    setWindowTitle(title);
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    // Clean hardware-encoder header badge (no vendor trademark bitmap).
    if (isNvenc) {
        auto *banner = new QFrame(this);
        banner->setFixedHeight(56);
        banner->setStyleSheet(QStringLiteral(
            "QFrame { background-color: #141c24; border: 1px solid #2a3948; border-radius: 4px; }"
            "QLabel { border: none; background: transparent; }"));
        auto *bl = new QVBoxLayout(banner);
        bl->setContentsMargins(14, 8, 14, 8);
        bl->setSpacing(2);
        auto *h1 = new QLabel(isNvencHevc ? QStringLiteral("NVENC HEVC Hardware Encoder")
                                          : QStringLiteral("NVENC H.264 Hardware Encoder"),
                              banner);
        h1->setStyleSheet(QStringLiteral("color: #84cc16; font-size: 13px; font-weight: 700;"));
        auto *h2 = new QLabel(QStringLiteral("GPU-accelerated video encoding via libobs"), banner);
        h2->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px;"));
        bl->addWidget(h1);
        bl->addWidget(h2);
        root->addWidget(banner);
    }

    // Rate control
    auto *rcBox = new QGroupBox(QStringLiteral("Rate control"), this);
    auto *rcl = new QVBoxLayout(rcBox);
    rcl->setContentsMargins(14, 12, 14, 12);
    rcl->setSpacing(6);
    m_vbrRadio = new QRadioButton(QStringLiteral("VBR - quality-based (recommended)"), rcBox);
    m_cbrRadio = new QRadioButton(QStringLiteral("CBR - bitrate-based"), rcBox);
    m_cbrRadio->setChecked(m_draft.rateControl == RateControl::Cbr);
    m_vbrRadio->setChecked(m_draft.rateControl != RateControl::Cbr);
    rcl->addWidget(m_vbrRadio);
    rcl->addWidget(m_cbrRadio);
    root->addWidget(rcBox);

    if (isNvenc) {
        auto *gpuBox = new QGroupBox(QStringLiteral("GPU Usage"), this);
        auto *gl = new QVBoxLayout(gpuBox);
        gl->setContentsMargins(14, 12, 14, 12);
        gl->setSpacing(6);
        gl->addWidget(new QLabel(QStringLiteral("GPU device:"), gpuBox));
        m_gpuCombo = new QComboBox(gpuBox);
        m_gpuCombo->addItem(QStringLiteral("(Auto Select)"), -1);
        for (int i = 0; i < gpuAdapters.size(); ++i) {
            m_gpuCombo->addItem(QStringLiteral("GPU %1: %2").arg(i).arg(gpuAdapters[i]), i);
        }
        const int gidx = m_gpuCombo->findData(m_draft.gpuIndex);
        m_gpuCombo->setCurrentIndex(gidx >= 0 ? gidx : 0);
        gl->addWidget(m_gpuCombo);
        root->addWidget(gpuBox);
    } else {
        auto *optBox = new QGroupBox(QStringLiteral("Optimization"), this);
        auto *ol = new QVBoxLayout(optBox);
        ol->setContentsMargins(14, 12, 14, 12);
        ol->setSpacing(6);
        m_optFaster = new QRadioButton(QStringLiteral("Faster encoding speed"), optBox);
        ol->addWidget(m_optFaster);
        if (isCpu) {
            m_optBalanced = new QRadioButton(QStringLiteral("Balanced performance"), optBox);
            ol->addWidget(m_optBalanced);
        }
        m_optSmaller = new QRadioButton(QStringLiteral("Smaller file size"), optBox);
        ol->addWidget(m_optSmaller);

        if (m_draft.cpuPreset == QLatin1String("smaller")) {
            m_optSmaller->setChecked(true);
        } else if (isCpu && m_draft.cpuPreset == QLatin1String("balanced")) {
            m_optBalanced->setChecked(true);
        } else {
            m_optFaster->setChecked(true);
        }

        if (isXvid) {
            auto *note = new QLabel(QStringLiteral("Encoded with FFmpeg MPEG-4 (libxvid is not bundled)."), optBox);
            note->setWordWrap(true);
            note->setStyleSheet(QStringLiteral("color: #64748b; font-size: 11px;"));
            ol->addSpacing(2);
            ol->addWidget(note);
        }
        root->addWidget(optBox);
    }

    // Other options
    auto *otherBox = new QGroupBox(QStringLiteral("Other options"), this);
    auto *og = new QGridLayout(otherBox);
    og->setContentsMargins(14, 12, 14, 12);
    og->setHorizontalSpacing(14);
    og->setVerticalSpacing(8);
    og->setColumnStretch(0, 1);

    og->addWidget(new QLabel(QStringLiteral("Keyframe interval:"), otherBox), 0, 0);
    m_keyframeCombo = new QComboBox(otherBox);
    m_keyframeCombo->setMinimumWidth(116);
    for (int k : {1, 24, 30, 60, 120, 150, 300}) {
        m_keyframeCombo->addItem(QString::number(k), k);
    }
    const int kidx = m_keyframeCombo->findData(m_draft.keyframeInterval);
    m_keyframeCombo->setCurrentIndex(kidx >= 0 ? kidx : m_keyframeCombo->findData(150));
    og->addWidget(m_keyframeCombo, 0, 1);

    og->addWidget(new QLabel(QStringLiteral("Colorspace:"), otherBox), 1, 0);
    m_colorCombo = new QComboBox(otherBox);
    m_colorCombo->setMinimumWidth(116);
    m_colorCombo->addItems({QStringLiteral("Rec. 709"), QStringLiteral("Rec. 601")});
    const int csIdx = m_colorCombo->findText(m_draft.colorSpace);
    m_colorCombo->setCurrentIndex(csIdx >= 0 ? csIdx : 0);
    og->addWidget(m_colorCombo, 1, 1);

    if (isNvencH264) {
        og->addWidget(new QLabel(QStringLiteral("FourCC code:"), otherBox), 2, 0);
        m_fourccCombo = new QComboBox(otherBox);
        m_fourccCombo->setMinimumWidth(116);
        m_fourccCombo->addItems({QStringLiteral("H264"), QStringLiteral("X264")});
        m_fourccCombo->setToolTip(QStringLiteral("Stored for container preference; libobs muxers use the standard H.264 tag."));
        const int fIdx = m_fourccCombo->findText(m_draft.fourcc);
        m_fourccCombo->setCurrentIndex(fIdx >= 0 ? fIdx : 0);
        og->addWidget(m_fourccCombo, 2, 1);
    }
    root->addWidget(otherBox);

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(90, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(90, 26);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        m_draft.rateControl = m_cbrRadio->isChecked() ? RateControl::Cbr : RateControl::Vbr;
        if (m_gpuCombo) {
            m_draft.gpuIndex = m_gpuCombo->currentData().toInt();
        }
        if (m_optFaster) {
            if (m_optSmaller && m_optSmaller->isChecked()) {
                m_draft.cpuPreset = QStringLiteral("smaller");
            } else if (m_optBalanced && m_optBalanced->isChecked()) {
                m_draft.cpuPreset = QStringLiteral("balanced");
            } else {
                m_draft.cpuPreset = QStringLiteral("faster");
            }
        }
        m_draft.keyframeInterval = m_keyframeCombo->currentData().toInt();
        m_draft.colorSpace = m_colorCombo->currentText();
        if (m_fourccCombo) {
            m_draft.fourcc = m_fourccCombo->currentText();
        }
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    setFixedWidth(346);
    adjustSize();
    setFixedSize(width(), height());

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

} // namespace obscam::ui
