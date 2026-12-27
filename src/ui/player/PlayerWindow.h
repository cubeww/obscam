#pragma once

#include <QByteArray>
#include <QRect>
#include <QString>
#include <QThreadPool>
#include <QWidget>
#include <atomic>
#include <cstdint>
#include <memory>

class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QLabel;
class QPushButton;
class QToolButton;

namespace obscam::media {
class PlayerBackend;
struct MediaDescriptor;
}

namespace obscam::ui {

class TransportBar;
class VideoViewport;

// Independent, resizable, dark frameless media player and trim editor window
// (default 800x540, min 560x380; AI transcript sidebar, upload, and watermark
// gates removed per project scope).
class PlayerWindow final : public QWidget {
    Q_OBJECT

public:
    explicit PlayerWindow(const QString &defaultFolder = {}, QWidget *parent = nullptr);
    ~PlayerWindow() override;

    void setDefaultFolder(const QString &folder) { m_defaultFolder = folder; }
    void openFile(const QString &filePath, bool enterEditMode = false);

signals:
    void exportCompleted(const QString &outputPath);

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void chooseAndOpenFile();
    void enterEditMode();
    void cancelEditMode();
    void startExport();
    void toggleFullscreen();
    void refreshWindowControls();
    void updateTitleText();
    void startWaveformLoad(const QString &filePath);
    void startFilmstripLoad(const QString &filePath);
    void cancelAuxWork();
    void showDarkError(const QString &title, const QString &message);

    QString m_defaultFolder;
    QString m_currentPath;
    bool m_pendingEditMode = false;
    bool m_filmstripLoaded = false;
    bool m_hasVideo = false;
    bool m_wasMaximizedBeforeFs = false;
    QRect m_normalGeomBeforeFs;

    QWidget *m_titleBar = nullptr;
    QPushButton *m_openBtn = nullptr;
    QLabel *m_titleLabel = nullptr;
    QToolButton *m_folderBtn = nullptr;
    QToolButton *m_minBtn = nullptr;
    QToolButton *m_maxBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;

    VideoViewport *m_viewport = nullptr;
    TransportBar *m_transport = nullptr;
    media::PlayerBackend *m_backend = nullptr;

    QThreadPool m_auxPool;
    std::shared_ptr<std::atomic<bool>> m_auxCancel;
    quint64 m_auxGen = 0;
};

} // namespace obscam::ui
