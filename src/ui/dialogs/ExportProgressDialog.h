#pragma once

#include "media/MediaExporter.h"

#include <QDialog>
#include <atomic>
#include <thread>

class QLabel;
class QProgressBar;
class QPushButton;

namespace obscam::ui {

// Dark frameless 450x208 export progress modal matching B153-B154 without
// commercial promotional links. Runs MediaExporter::exportClip off the UI thread.
class ExportProgressDialog final : public QDialog {
    Q_OBJECT

public:
    ExportProgressDialog(const media::ExportOptions &options, QWidget *centerOver = nullptr);
    ~ExportProgressDialog() override;

    const media::ExportResult &result() const { return m_result; }

protected:
    void showEvent(QShowEvent *event) override;
    void done(int r) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    void onProgress(int percent);
    void onFinished(const media::ExportResult &res);
    void joinWorker();

    media::ExportOptions m_options;
    media::ExportResult m_result;
    QWidget *m_centerOver = nullptr;
    std::atomic<bool> m_cancel{false};
    std::thread m_worker;
    bool m_started = false;
    bool m_finished = false;

    QLabel *m_fileLabel = nullptr;
    QLabel *m_pctLabel = nullptr;
    QProgressBar *m_bar = nullptr;
    QPushButton *m_cancelBtn = nullptr;
};

} // namespace obscam::ui
