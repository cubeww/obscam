#pragma once

#include <QWidget>

class QCheckBox;
class QLabel;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class HotkeyField;

class AudioPage final : public QWidget {
    Q_OBJECT

public:
    explicit AudioPage(AppState *state, QWidget *parent = nullptr);

signals:
    void openAudioRecordSettingsRequested();
    void openAudioFormatSettingsRequested();

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    QCheckBox *m_recCheck = nullptr;
    HotkeyField *m_recField = nullptr;
    QCheckBox *m_pauseCheck = nullptr;
    HotkeyField *m_pauseField = nullptr;
    QLabel *m_fileType = nullptr;
    QLabel *m_audioSummary = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
