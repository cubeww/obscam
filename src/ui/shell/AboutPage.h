#pragma once

#include "obs/ObsEngine.h"

#include <QWidget>

namespace obscam::ui {

class AboutPage final : public QWidget {
    Q_OBJECT

public:
    explicit AboutPage(const ObsRuntimeSummary &obsSummary, QWidget *parent = nullptr);
};

} // namespace obscam::ui
