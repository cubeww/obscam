#pragma once

#include <QDialog>
#include <QString>

class QComboBox;
class QLabel;
class QLineEdit;
class QTimer;

namespace obscam::ui {

// Native light 301x190 modal for editing Auto Complete max recording time (B198).
class MaxTimeDialog final : public QDialog {
    Q_OBJECT

public:
    explicit MaxTimeDialog(int totalSeconds, QWidget *parent = nullptr);

    int totalSeconds() const { return m_totalSeconds; }

private:
    QLineEdit *m_hourEdit = nullptr;
    QLineEdit *m_minEdit = nullptr;
    QLineEdit *m_secEdit = nullptr;
    int m_totalSeconds = 3600;
};

// Native light 263x179 modal for editing Auto Complete max file size (B199-B200).
class MaxFileSizeDialog final : public QDialog {
    Q_OBJECT

public:
    MaxFileSizeDialog(int value, const QString &unit, QWidget *parent = nullptr);

    int value() const { return m_value; }
    QString unit() const { return m_unit; }

private:
    QLineEdit *m_valueEdit = nullptr;
    QComboBox *m_unitCombo = nullptr;
    int m_value = 100;
    QString m_unit = QStringLiteral("MB");
};

// Native light 15-second confirmation countdown before executing Shutdown or
// Hibernate (modeled on SHUTDOWN in the dialog inventory).
class ShutdownCountdownDialog final : public QDialog {
    Q_OBJECT

public:
    ShutdownCountdownDialog(bool hibernate, int seconds = 15, QWidget *parent = nullptr);

private:
    void updateLabel();

    bool m_hibernate = false;
    int m_remaining = 15;
    QLabel *m_label = nullptr;
    QTimer *m_timer = nullptr;
};

} // namespace obscam::ui
