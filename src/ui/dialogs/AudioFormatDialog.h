#pragma once

#include "core/Settings.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QRadioButton;

namespace obscam::ui {

// Native light Windows Audio Format settings dialog (392x300, B031-B032).
class AudioFormatDialog final : public QDialog {
    Q_OBJECT

public:
    explicit AudioFormatDialog(const AudioFormatSettings &current, QWidget *centerOver = nullptr);

    const AudioFormatSettings &resultFormat() const { return m_draft; }

private:
    void refreshRows();

    AudioFormatSettings m_draft;
    QRadioButton *m_mp3Radio = nullptr;
    QRadioButton *m_wavRadio = nullptr;
    QComboBox *m_channelsCombo = nullptr;
    QComboBox *m_freqCombo = nullptr;
    QLabel *m_bitrateLabel = nullptr;
    QComboBox *m_bitrateCombo = nullptr;
    QLabel *m_bitrateUnit = nullptr;
};

} // namespace obscam::ui
