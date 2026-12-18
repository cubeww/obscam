#pragma once

#include <QDialog>
#include <QRect>

class QPushButton;
class QTimer;
class QTreeWidget;

namespace obscam {
class ScheduleManager;
}

namespace obscam::ui {

// Native light 797x457 Scheduled Recording List dialog (B057, B064).
class ScheduleListDialog final : public QDialog {
    Q_OBJECT

public:
    ScheduleListDialog(ScheduleManager *manager, const QRect &defaultRegionRect, QWidget *parent = nullptr);

private:
    void refreshList();
    void refreshButtons();
    QString selectedId() const;
    void onAdd();
    void onEdit();
    void onDelete();
    void onCopy();

    ScheduleManager *m_manager = nullptr;
    QRect m_defaultRegionRect;
    QTreeWidget *m_tree = nullptr;
    QPushButton *m_addBtn = nullptr;
    QPushButton *m_editBtn = nullptr;
    QPushButton *m_deleteBtn = nullptr;
    QPushButton *m_copyBtn = nullptr;
    QTimer *m_refreshTimer = nullptr;
};

} // namespace obscam::ui
