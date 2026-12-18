#pragma once

#include <QLineEdit>
#include <QString>

class QAction;

namespace obscam::ui {

// Single-combination key shortcut input with Bandicam-style dark field look
// and an inline retry action when global hotkey registration fails.
class HotkeyField final : public QLineEdit {
    Q_OBJECT

public:
    explicit HotkeyField(QWidget *parent = nullptr);

    void setSequence(const QString &sequence);
    QString sequence() const { return m_committed; }

    void setErrorState(bool hasError, const QString &reason = {});
    bool hasError() const { return m_hasError; }

signals:
    void sequenceChanged(const QString &sequence);
    void retryRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void updateDisplayText();

    QString m_committed;
    bool m_hasError = false;
    QString m_errorReason;
    QAction *m_retryAction = nullptr;
};

} // namespace obscam::ui
