#pragma once

#include <QWidget>

class QLabel;
class QTimer;

namespace obscam::ui {

// Brief notification banner displayed after a recording finishes saving (B163).
class SavedToast final : public QWidget {
    Q_OBJECT

public:
    explicit SavedToast(QWidget *parent = nullptr);

    void showSaved(const QString &filePath);

protected:
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QLabel *m_titleLabel = nullptr;
    QLabel *m_pathLabel = nullptr;
    QTimer *m_hideTimer = nullptr;
    QString m_filePath;
};

} // namespace obscam::ui
