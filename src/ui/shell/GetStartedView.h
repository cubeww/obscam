#pragma once

#include "core/AppTypes.h"

#include <QWidget>

namespace obscam {
class AppState;
}

namespace obscam::ui {

class GetStartedView final : public QWidget {
    Q_OBJECT

public:
    explicit GetStartedView(AppState *state, QWidget *parent = nullptr);

signals:
    void openPlayerRequested();
    void openAdvancedRequested();
    void openRecordSettingsRequested();
    void openFormatSettingsRequested();
    void openScheduleRequested();

private:
    AppState *m_state = nullptr;
};

} // namespace obscam::ui
