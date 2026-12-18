#pragma once

#include <QWidget>

class QCheckBox;
class QLabel;
class QPushButton;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class HotkeyField;

class VideoPage final : public QWidget {
    Q_OBJECT

public:
    explicit VideoPage(AppState *state, QWidget *parent = nullptr);
    QPoint presetsAnchorGlobal() const;

signals:
    void openRecordSettingsRequested();
    void openFormatSettingsRequested();
    void openPresetsRequested();

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    QCheckBox *m_recCheck = nullptr;
    HotkeyField *m_recField = nullptr;
    QCheckBox *m_pauseCheck = nullptr;
    HotkeyField *m_pauseField = nullptr;
    QCheckBox *m_cursorCheck = nullptr;
    QCheckBox *m_clickCheck = nullptr;
    QCheckBox *m_webcamCheck = nullptr;

    QLabel *m_formatHeading = nullptr;
    QLabel *m_videoSummary = nullptr;
    QLabel *m_audioSummary = nullptr;
    QPushButton *m_presetsBtn = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
