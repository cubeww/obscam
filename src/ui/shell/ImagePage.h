#pragma once

#include <QWidget>

class QCheckBox;
class QLineEdit;
class QRadioButton;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class HotkeyField;

class ImagePage final : public QWidget {
    Q_OBJECT

public:
    explicit ImagePage(AppState *state, QWidget *parent = nullptr);

signals:
    void openImageLogoSettingsRequested();

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    QCheckBox *m_hotkeyCheck = nullptr;
    HotkeyField *m_hotkeyField = nullptr;
    QCheckBox *m_repeatCheck = nullptr;
    QLineEdit *m_repeatEdit = nullptr;
    QCheckBox *m_cursorCheck = nullptr;
    QCheckBox *m_logoCheck = nullptr;
    QCheckBox *m_shutterCheck = nullptr;

    QRadioButton *m_bmpRadio = nullptr;
    QRadioButton *m_pngRadio = nullptr;
    QRadioButton *m_jpgNormRadio = nullptr;
    QRadioButton *m_jpgHighRadio = nullptr;
    QRadioButton *m_jpgCustomRadio = nullptr;
    QLineEdit *m_customQualityEdit = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
