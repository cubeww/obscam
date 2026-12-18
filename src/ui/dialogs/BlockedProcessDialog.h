#pragma once

#include <QDialog>
#include <QStringList>

class QPlainTextEdit;

namespace obscam::ui {

// Native light Blocked process list modal opened from Advanced -> Hooking (B201).
class BlockedProcessDialog final : public QDialog {
    Q_OBJECT

public:
    explicit BlockedProcessDialog(const QStringList &processes, QWidget *centerOver = nullptr);

    const QStringList &resultProcesses() const { return m_result; }

private:
    QStringList m_result;
    QPlainTextEdit *m_editor = nullptr;
};

} // namespace obscam::ui
