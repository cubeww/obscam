#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;

namespace obscam::ui {

// Native light Windows Video Format settings dialog (B107-B126, B175-B197).
// Supports MP4 and AVI with independent per-container profiles, dynamic
// codec-dependent rows, FPS/codec sub-dialogs, and atomic Cancel/Esc rollback.
// External VFW codecs are intentionally omitted.
class VideoFormatDialog final : public QDialog {
    Q_OBJECT

public:
    VideoFormatDialog(const VideoFormatSettings &current,
                      const QStringList &availableVideoEncoders,
                      const QSize &currentBaseSize,
                      const QStringList &gpuAdapters = {},
                      QWidget *centerOver = nullptr);

    const VideoFormatSettings &resultFormat() const { return m_draft; }

private:
    void repopulateForContainer();
    void repopulateAudioCodecs();
    void repopulateAudioBitrates();
    void repopulateAudioFrequencies();
    void repopulateQualityItems();
    void refreshDynamicRows();
    bool validateAndCommitCustomSize();

    VideoFormatSettings m_draft;
    QStringList m_availableEncoders;
    QStringList m_gpuAdapters;
    QSize m_baseSize;

    QRadioButton *m_mp4Radio = nullptr;
    QRadioButton *m_mkvRadio = nullptr;
    QRadioButton *m_aviRadio = nullptr;
    QComboBox *m_sizeCombo = nullptr;
    QLineEdit *m_widthEdit = nullptr;
    QLineEdit *m_heightEdit = nullptr;
    QComboBox *m_fpsCombo = nullptr;
    QPushButton *m_fpsDots = nullptr;
    QComboBox *m_codecCombo = nullptr;
    QPushButton *m_codecDots = nullptr;
    QLabel *m_rateLabel = nullptr;
    QComboBox *m_qualityCombo = nullptr;
    QComboBox *m_videoBitrateCombo = nullptr;
    QLabel *m_videoBitrateUnit = nullptr;
    QLabel *m_obsSummaryLabel = nullptr;
    QLabel *m_profileLabel = nullptr;
    QComboBox *m_profileCombo = nullptr;

    QComboBox *m_audioCodecCombo = nullptr;
    QLabel *m_audioBitrateLabel = nullptr;
    QComboBox *m_audioBitrateCombo = nullptr;
    QLabel *m_audioBitrateUnit = nullptr;
    QCheckBox *m_pcmOriginalCheck = nullptr;
    QLabel *m_pcmOriginalNote = nullptr;
    QLabel *m_audioChannelsLabel = nullptr;
    QComboBox *m_audioChannelsCombo = nullptr;
    QLabel *m_audioFreqLabel = nullptr;
    QComboBox *m_audioFreqCombo = nullptr;
    QLabel *m_audioFreqUnit = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
