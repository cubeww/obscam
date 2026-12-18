#pragma once

#include "media/RecoveryService.h"

#include <QDialog>
#include <QString>
#include <atomic>
#include <thread>

class QLabel;
class QProgressBar;
class QPushButton;

namespace obscam::ui {

// Dark frameless 520x345 video recovery utility (OBSFIX, modeled on B273-B278)
// backed by RecoveryService. Never overwrites the input file.
class RecoveryDialog final : public QDialog {
    Q_OBJECT

public:
    explicit RecoveryDialog(const QString &initialFolder = {}, QWidget *centerOver = nullptr);
    ~RecoveryDialog() override;

    void startRecoveryForFile(const QString &filePath);

signals:
    void playRequested(const QString &filePath);

protected:
    void showEvent(QShowEvent *event) override;
    void done(int r) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    void onOpenClicked();
    void onWorkerProgress(int percent, const QString &stage);
    void onWorkerFinished(const media::RecoveryResult &result);
    void joinWorker();
    void setBusy(bool busy);

    QString m_lastFolder;
    QString m_outputPath;
    std::atomic<bool> m_cancel{false};
    std::thread m_worker;
    bool m_busy = false;

    QLabel *m_inputHint = nullptr;
    QPushButton *m_openBtn = nullptr;
    QLabel *m_statusBox = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_detailLabel = nullptr;
    QPushButton *m_playBtn = nullptr;
    QPushButton *m_folderBtn = nullptr;
    QPushButton *m_closeBtn = nullptr;
};

} // namespace obscam::ui
