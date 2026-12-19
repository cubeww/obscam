#include "ui/dialogs/CodecOptionsDialog.h"

#include "obs/EncoderFactory.h"
#include "platform/WindowUtils.h"
#include "ui/widgets/ObsPropertiesWidget.h"

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

CodecOptionsDialog::CodecOptionsDialog(const VideoCodecProfile &profile,
                                       const QStringList &gpuAdapters,
                                       double fps,
                                       bool allowObsNative,
                                       QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(profile)
    , m_fps(fps > 0.0 ? fps : 30.0)
    , m_isNativeObs(EncoderFactory::isNativeObsCodec(profile.videoCodec))
    , m_allowObsNative(allowObsNative && m_isNativeObs)
{
    const bool isNvenc = EncoderFactory::isNvencCodec(m_draft.videoCodec);
    const bool isQsv = EncoderFactory::isQsvCodec(m_draft.videoCodec);
    const bool isAmf = EncoderFactory::isAmfCodec(m_draft.videoCodec);
    const bool isHw = isNvenc || isQsv || isAmf;
    const bool isNvencH264 = isNvenc && EncoderFactory::isH264Codec(m_draft.videoCodec);
    const bool isX264 = (m_draft.videoCodec == QLatin1String("obs_x264"));
    const bool isXvid = (m_draft.videoCodec == QLatin1String("xvid"));
    const bool hasBalanced = !isXvid;

    const QString title = tr("%1 Settings").arg(EncoderFactory::displayLabelForCodec(m_draft.videoCodec));

    setWindowTitle(title);
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    // Clean hardware-encoder header badge (no vendor trademark bitmap).
    if (isHw) {
        auto *banner = new QFrame(this);
        banner->setFixedHeight(54);
        banner->setStyleSheet(QStringLiteral(
            "QFrame { background-color: #141c24; border: 1px solid #2a3948; border-radius: 4px; }"
            "QLabel { border: none; background: transparent; }"));
        auto *bl = new QVBoxLayout(banner);
        bl->setContentsMargins(14, 7, 14, 7);
        bl->setSpacing(2);
        const QString accent = isNvenc ? QStringLiteral("#84cc16")
                                       : (isQsv ? QStringLiteral("#38bdf8") : QStringLiteral("#f87171"));
        auto *h1 = new QLabel(tr("%1 Hardware Encoder").arg(EncoderFactory::displayLabelForCodec(m_draft.videoCodec)),
                              banner);
        h1->setStyleSheet(QStringLiteral("color: %1; font-size: 13px; font-weight: 700;").arg(accent));
        auto *h2 = new QLabel(tr("GPU-accelerated video encoding via libobs"), banner);
        h2->setStyleSheet(QStringLiteral("color: #cbd5e1; font-size: 11px;"));
        bl->addWidget(h1);
        bl->addWidget(h2);
        root->addWidget(banner);
    }

    // Dual-layer parameter mode toggle for native OBS encoders.
    const bool startInObs = m_allowObsNative && m_draft.isObsModeEnabled(m_draft.videoCodec);
    if (m_isNativeObs) {
        auto *modeBox = new QGroupBox(tr("Parameter mode"), this);
        auto *ml = new QHBoxLayout(modeBox);
        ml->setContentsMargins(14, 9, 14, 9);
        ml->setSpacing(20);
        m_simpleModeRadio = new QRadioButton(tr("Simple"), modeBox);
        m_obsModeRadio = new QRadioButton(tr("Advanced (OBS)"), modeBox);
        m_simpleModeRadio->setToolTip(tr("Streamlined quality/bitrate presets"));
        if (m_allowObsNative) {
            m_obsModeRadio->setToolTip(tr("Expose all native libobs encoder parameters (rate control, preset, tune, B-frames, custom options)"));
        } else {
            m_obsModeRadio->setEnabled(false);
            m_obsModeRadio->setToolTip(tr("Advanced (OBS) parameters are available for MKV and MP4 (AAC/Opus) recordings."));
        }
        m_obsModeRadio->setChecked(startInObs);
        m_simpleModeRadio->setChecked(!startInObs);
        ml->addWidget(m_simpleModeRadio);
        ml->addWidget(m_obsModeRadio);
        ml->addStretch();
        root->addWidget(modeBox);
    }

    m_stack = new QStackedWidget(this);

    // ---- Page 0: Simple (Bandicam-style) ----
    m_simplePage = new QWidget(m_stack);
    auto *simpleLay = new QVBoxLayout(m_simplePage);
    simpleLay->setContentsMargins(0, 0, 0, 0);
    simpleLay->setSpacing(10);

    auto *rcBox = new QGroupBox(tr("Rate control"), m_simplePage);
    auto *rcl = new QVBoxLayout(rcBox);
    rcl->setContentsMargins(14, 12, 14, 12);
    rcl->setSpacing(6);
    QString qualityRcLabel;
    QString cbrRcLabel;
    if (isX264) {
        qualityRcLabel = tr("CRF - constant quality (recommended)");
        cbrRcLabel = tr("CBR - constant bitrate");
    } else if (m_isNativeObs) {
        qualityRcLabel = tr("CQP - constant quality (recommended)");
        cbrRcLabel = tr("CBR - constant bitrate");
    } else {
        qualityRcLabel = tr("VBR - quality-based (recommended)");
        cbrRcLabel = tr("CBR - bitrate-based");
    }
    m_vbrRadio = new QRadioButton(qualityRcLabel, rcBox);
    m_cbrRadio = new QRadioButton(cbrRcLabel, rcBox);
    m_cbrRadio->setChecked(m_draft.rateControl == RateControl::Cbr);
    m_vbrRadio->setChecked(m_draft.rateControl != RateControl::Cbr);
    rcl->addWidget(m_vbrRadio);
    rcl->addWidget(m_cbrRadio);
    simpleLay->addWidget(rcBox);

    if (isNvenc) {
        auto *gpuBox = new QGroupBox(tr("GPU Usage"), m_simplePage);
        auto *gl = new QVBoxLayout(gpuBox);
        gl->setContentsMargins(14, 12, 14, 12);
        gl->setSpacing(6);
        gl->addWidget(new QLabel(tr("GPU device:"), gpuBox));
        m_gpuCombo = new QComboBox(gpuBox);
        m_gpuCombo->addItem(tr("(Auto Select)"), -1);
        for (int i = 0; i < gpuAdapters.size(); ++i) {
            m_gpuCombo->addItem(tr("GPU %1: %2").arg(i).arg(gpuAdapters[i]), i);
        }
        const int gidx = m_gpuCombo->findData(m_draft.gpuIndex);
        m_gpuCombo->setCurrentIndex(gidx >= 0 ? gidx : 0);
        gl->addWidget(m_gpuCombo);
        simpleLay->addWidget(gpuBox);
    } else {
        auto *optBox = new QGroupBox(tr("Optimization"), m_simplePage);
        auto *ol = new QVBoxLayout(optBox);
        ol->setContentsMargins(14, 12, 14, 12);
        ol->setSpacing(6);
        m_optFaster = new QRadioButton(tr("Faster encoding speed"), optBox);
        ol->addWidget(m_optFaster);
        if (hasBalanced) {
            m_optBalanced = new QRadioButton(tr("Balanced performance"), optBox);
            ol->addWidget(m_optBalanced);
        }
        m_optSmaller = new QRadioButton(tr("Smaller file size"), optBox);
        ol->addWidget(m_optSmaller);

        if (m_draft.cpuPreset == QLatin1String("smaller")) {
            m_optSmaller->setChecked(true);
        } else if (hasBalanced && m_draft.cpuPreset == QLatin1String("balanced")) {
            m_optBalanced->setChecked(true);
        } else if (hasBalanced && (isQsv || isAmf) && m_draft.cpuPreset.isEmpty()) {
            m_optBalanced->setChecked(true);
        } else {
            m_optFaster->setChecked(true);
        }

        if (isXvid) {
            auto *note = new QLabel(tr("Encoded with FFmpeg MPEG-4 (libxvid is not bundled)."), optBox);
            note->setWordWrap(true);
            note->setStyleSheet(QStringLiteral("color: #64748b; font-size: 11px;"));
            ol->addSpacing(2);
            ol->addWidget(note);
        }
        simpleLay->addWidget(optBox);
    }

    auto *otherBox = new QGroupBox(tr("Other options"), m_simplePage);
    auto *og = new QGridLayout(otherBox);
    og->setContentsMargins(14, 12, 14, 12);
    og->setHorizontalSpacing(14);
    og->setVerticalSpacing(8);
    og->setColumnStretch(0, 1);

    og->addWidget(new QLabel(tr("Keyframe interval:"), otherBox), 0, 0);
    m_keyframeCombo = new QComboBox(otherBox);
    m_keyframeCombo->setMinimumWidth(116);
    for (int k : {1, 24, 30, 60, 120, 150, 300}) {
        m_keyframeCombo->addItem(QString::number(k), k);
    }
    const int kidx = m_keyframeCombo->findData(m_draft.keyframeInterval);
    m_keyframeCombo->setCurrentIndex(kidx >= 0 ? kidx : m_keyframeCombo->findData(60));
    og->addWidget(m_keyframeCombo, 0, 1);

    og->addWidget(new QLabel(tr("Colorspace:"), otherBox), 1, 0);
    m_colorCombo = new QComboBox(otherBox);
    m_colorCombo->setMinimumWidth(116);
    m_colorCombo->addItem(tr("Rec. 709"), QStringLiteral("Rec. 709"));
    m_colorCombo->addItem(tr("Rec. 601"), QStringLiteral("Rec. 601"));
    const int csIdx = m_colorCombo->findData(m_draft.colorSpace);
    m_colorCombo->setCurrentIndex(csIdx >= 0 ? csIdx : 0);
    og->addWidget(m_colorCombo, 1, 1);

    if (isNvencH264) {
        og->addWidget(new QLabel(tr("FourCC code:"), otherBox), 2, 0);
        m_fourccCombo = new QComboBox(otherBox);
        m_fourccCombo->setMinimumWidth(116);
        m_fourccCombo->addItem(QStringLiteral("H264"), QStringLiteral("H264"));
        m_fourccCombo->addItem(QStringLiteral("X264"), QStringLiteral("X264"));
        m_fourccCombo->setToolTip(tr("Stored for container preference; libobs muxers use the standard H.264 tag."));
        const int fIdx = m_fourccCombo->findData(m_draft.fourcc);
        m_fourccCombo->setCurrentIndex(fIdx >= 0 ? fIdx : 0);
        og->addWidget(m_fourccCombo, 2, 1);
    }
    simpleLay->addWidget(otherBox);
    m_stack->addWidget(m_simplePage);

    // ---- Page 1: Advanced (OBS native properties) ----
    if (m_allowObsNative) {
        m_obsPage = new QWidget(m_stack);
        auto *obsLay = new QVBoxLayout(m_obsPage);
        obsLay->setContentsMargins(0, 0, 0, 0);
        obsLay->setSpacing(10);

        auto *obsBox = new QGroupBox(tr("OBS encoder parameters"), m_obsPage);
        m_obsHostLayout = new QVBoxLayout(obsBox);
        m_obsHostLayout->setContentsMargins(6, 10, 6, 8);
        m_obsHostLayout->setSpacing(0);
        obsLay->addWidget(obsBox, 1);

        auto *colorRow = new QHBoxLayout();
        colorRow->setContentsMargins(4, 0, 4, 0);
        colorRow->setSpacing(10);
        colorRow->addWidget(new QLabel(tr("Colorspace:"), m_obsPage));
        m_advColorCombo = new QComboBox(m_obsPage);
        m_advColorCombo->setMinimumWidth(120);
        m_advColorCombo->addItem(tr("Rec. 709"), QStringLiteral("Rec. 709"));
        m_advColorCombo->addItem(tr("Rec. 601"), QStringLiteral("Rec. 601"));
        m_advColorCombo->setCurrentIndex(m_colorCombo->currentIndex());
        colorRow->addWidget(m_advColorCombo);
        colorRow->addStretch();
        obsLay->addLayout(colorRow);

        connect(m_colorCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
            if (m_syncingColor || !m_advColorCombo || idx < 0) return;
            m_syncingColor = true;
            m_advColorCombo->setCurrentIndex(idx);
            m_syncingColor = false;
        });
        connect(m_advColorCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
            if (m_syncingColor || !m_colorCombo || idx < 0) return;
            m_syncingColor = true;
            m_colorCombo->setCurrentIndex(idx);
            m_syncingColor = false;
        });

        m_stack->addWidget(m_obsPage);
    }

    root->addWidget(m_stack, 1);

    auto *btns = new QHBoxLayout();
    if (m_allowObsNative) {
        m_resetObsBtn = new QPushButton(tr("Reset to defaults"), this);
        m_resetObsBtn->setFixedHeight(26);
        m_resetObsBtn->setVisible(startInObs);
        connect(m_resetObsBtn, &QPushButton::clicked, this, [this]() {
            if (m_obsWidget) {
                m_obsWidget->resetToDefaults();
            }
        });
        btns->addWidget(m_resetObsBtn);
    }
    btns->addStretch();
    auto *okBtn = new QPushButton(tr("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(90, 26);
    auto *cancelBtn = new QPushButton(tr("Cancel"), this);
    cancelBtn->setFixedSize(90, 26);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        const bool useObs = m_allowObsNative && m_obsModeRadio && m_obsModeRadio->isChecked()
                            && m_obsWidget && m_obsWidget->isValid();
        if (useObs) {
            m_draft.setObsModeEnabled(m_draft.videoCodec, true);
            m_draft.setObsSettingsFor(m_draft.videoCodec, m_obsWidget->exportOverrides());
            if (m_advColorCombo) {
                m_draft.colorSpace = m_advColorCombo->currentData().toString();
            }
        } else {
            if (m_isNativeObs) {
                m_draft.setObsModeEnabled(m_draft.videoCodec, false);
            }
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
            m_draft.colorSpace = m_colorCombo->currentData().toString();
            if (m_fourccCombo) {
                m_draft.fourcc = m_fourccCombo->currentData().toString();
            }
        }
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    if (m_allowObsNative && m_obsModeRadio) {
        connect(m_obsModeRadio, &QRadioButton::toggled, this, [this](bool on) {
            if (on) {
                ensureObsPageBuilt();
            }
            applyModeLayout(on, false);
        });
    }

    if (startInObs) {
        ensureObsPageBuilt();
    }
    applyModeLayout(startInObs, true);

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        QPoint pos(centerOver->frameGeometry().center().x() - width() / 2,
                   centerOver->frameGeometry().center().y() - height() / 2);
        if (const QScreen *scr = centerOver->screen() ? centerOver->screen() : QGuiApplication::primaryScreen()) {
            const QRect avail = scr->availableGeometry();
            pos.setX(qBound(avail.left(), pos.x(), qMax(avail.left(), avail.right() - width())));
            pos.setY(qBound(avail.top(), pos.y(), qMax(avail.top(), avail.bottom() - height())));
        }
        move(pos);
    }
}

VideoCodecProfile CodecOptionsDialog::buildSimpleSeed() const
{
    VideoCodecProfile seed = m_draft;
    seed.rateControl = (m_cbrRadio && m_cbrRadio->isChecked()) ? RateControl::Cbr : RateControl::Vbr;
    if (m_gpuCombo) {
        seed.gpuIndex = m_gpuCombo->currentData().toInt();
    }
    if (m_optFaster) {
        if (m_optSmaller && m_optSmaller->isChecked()) {
            seed.cpuPreset = QStringLiteral("smaller");
        } else if (m_optBalanced && m_optBalanced->isChecked()) {
            seed.cpuPreset = QStringLiteral("balanced");
        } else {
            seed.cpuPreset = QStringLiteral("faster");
        }
    }
    if (m_keyframeCombo) {
        seed.keyframeInterval = m_keyframeCombo->currentData().toInt();
    }
    return seed;
}

void CodecOptionsDialog::ensureObsPageBuilt()
{
    if (!m_allowObsNative || m_obsWidget || !m_obsHostLayout) {
        return;
    }
    const bool hasSaved = m_draft.hasObsSettingsFor(m_draft.videoCodec);
    const QJsonObject saved = hasSaved ? m_draft.obsSettingsFor(m_draft.videoCodec) : QJsonObject{};
    m_obsWidget = new ObsPropertiesWidget(m_draft.videoCodec,
                                          saved,
                                          !hasSaved,
                                          buildSimpleSeed(),
                                          m_fps,
                                          m_obsPage);
    m_obsHostLayout->addWidget(m_obsWidget, 1);
}

void CodecOptionsDialog::applyModeLayout(bool obsMode, bool initial)
{
    const int targetIdx = (obsMode && m_obsPage) ? 1 : 0;
    m_stack->setCurrentIndex(targetIdx);
    if (m_simplePage) {
        m_simplePage->setSizePolicy(targetIdx == 0 ? QSizePolicy::Preferred : QSizePolicy::Ignored,
                                    targetIdx == 0 ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    }
    if (m_obsPage) {
        m_obsPage->setSizePolicy(targetIdx == 1 ? QSizePolicy::Expanding : QSizePolicy::Ignored,
                                 targetIdx == 1 ? QSizePolicy::Expanding : QSizePolicy::Ignored);
    }
    if (m_resetObsBtn) {
        m_resetObsBtn->setVisible(targetIdx == 1);
    }

    if (targetIdx == 1) {
        setMinimumSize(520, 520);
        setMaximumSize(820, 860);
        resize(564, 628);
    } else {
        setMinimumSize(0, 0);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        setFixedWidth(356);
        if (layout()) {
            layout()->activate();
        }
        adjustSize();
        setFixedSize(width(), height());
    }

    if (!initial && isVisible()) {
        if (const QScreen *scr = screen() ? screen() : QGuiApplication::primaryScreen()) {
            const QRect avail = scr->availableGeometry();
            const int nx = qBound(avail.left(), x(), qMax(avail.left(), avail.right() - width()));
            const int ny = qBound(avail.top(), y(), qMax(avail.top(), avail.bottom() - height()));
            if (nx != x() || ny != y()) {
                move(nx, ny);
            }
        }
    }
}

} // namespace obscam::ui
