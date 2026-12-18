#pragma once

#include <QWidget>

class QCheckBox;
class QLineEdit;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class HotkeyField;

class FpsPage final : public QWidget {
    Q_OBJECT

public:
    explicit FpsPage(AppState *state, QWidget *parent = nullptr);

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    QCheckBox *m_showHideCheck = nullptr;
    HotkeyField *m_showHideField = nullptr;
    QCheckBox *m_posCheck = nullptr;
    HotkeyField *m_posField = nullptr;
    QCheckBox *m_showOverlayCheck = nullptr;
    QWidget *m_anchorGrid = nullptr;

    QCheckBox *m_limitHotkeyCheck = nullptr;
    HotkeyField *m_limitHotkeyField = nullptr;
    QCheckBox *m_limitCheck = nullptr;
    QLineEdit *m_limitEdit = nullptr;
    QCheckBox *m_limitOnlyCap = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
