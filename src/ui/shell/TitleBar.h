#pragma once

#include <QWidget>

class QLabel;

namespace obscam::ui {

// Uppermost 34px title strip (y 0..34) with OBSCAM brand, optional ADMIN badge,
// and utility/window action buttons (commercial registration controls omitted).
class TitleBar final : public QWidget {
    Q_OBJECT

public:
    explicit TitleBar(bool isAdmin, QWidget *parent = nullptr);

    bool isInteractivePoint(const QPoint &localPos) const;

signals:
    void openOutputFolderRequested();
    void scheduleRequested();
    void minimizeToTrayRequested();
    void minimizeRequested();
    void closeRequested();

private:
    QWidget *m_rightGroup = nullptr;
    QLabel *m_adminBadge = nullptr;
};

} // namespace obscam::ui
