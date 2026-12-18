#pragma once

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class GeneralPage final : public QWidget {
    Q_OBJECT

public:
    explicit GeneralPage(AppState *state, QWidget *parent = nullptr);
    void setScheduleSummary(const QString &text);

signals:
    void openAdvancedRequested();
    void openScheduleRequested();
    void openAutoCompleteRequested();

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    QLineEdit *m_folderEdit = nullptr;
    QCheckBox *m_alwaysOnTop = nullptr;
    QCheckBox *m_startMinimized = nullptr;
    QCheckBox *m_runOnStartup = nullptr;
    QLabel *m_scheduleSummary = nullptr;
    QLabel *m_autoCompleteSummary = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
