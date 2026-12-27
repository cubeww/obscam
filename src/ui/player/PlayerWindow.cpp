#include "ui/player/PlayerWindow.h"

#include "media/MediaExporter.h"
#include "media/PlayerBackend.h"
#include "media/WaveformGenerator.h"
#include "platform/WindowUtils.h"
#include "ui/dialogs/ExportProgressDialog.h"
#include "ui/player/TransportBar.h"
#include "ui/player/TrimTimeline.h"
#include "ui/player/VideoViewport.h"
#include "ui/theme/IconProvider.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QMetaObject>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QRunnable>
#include <QShowEvent>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>
#include <functional>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kDefaultW = 800;
constexpr int kDefaultH = 540;
constexpr int kTitleBarH = 34;
constexpr int kResizeBorderPx = 6;
constexpr int kFilmstripTiles = 16;

#ifdef _WIN32
void ensureFramelessResizableStyle(QWidget *w, bool allowResize)
{
    if (!w) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) {
        return;
    }
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    LONG_PTR next = style;
    if (allowResize) {
        next |= (WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU);
    } else {
        next &= ~WS_THICKFRAME;
    }
    if (next != style) {
        SetWindowLongPtrW(hwnd, GWL_STYLE, next);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}
#endif

bool isSupportedMediaExtension(const QString &suffix)
{
    static const QStringList kExts = {
        QStringLiteral("mp4"),  QStringLiteral("mkv"),  QStringLiteral("avi"),
        QStringLiteral("mov"),  QStringLiteral("m4v"),  QStringLiteral("webm"),
        QStringLiteral("flv"),  QStringLiteral("ts"),   QStringLiteral("m2ts"),
        QStringLiteral("wmv"),  QStringLiteral("asf"),  QStringLiteral("mpg"),
        QStringLiteral("mpeg"), QStringLiteral("3gp"),  QStringLiteral("ogv"),
        QStringLiteral("mp3"),  QStringLiteral("wav"),  QStringLiteral("flac"),
        QStringLiteral("aac"),  QStringLiteral("ogg"),  QStringLiteral("opus"),
        QStringLiteral("m4a"),  QStringLiteral("wma"),
    };
    return kExts.contains(suffix.toLower());
}

QString extractDroppedMediaPath(const QMimeData *mime)
{
    if (!mime || !mime->hasUrls()) {
        return {};
    }
    for (const QUrl &url : mime->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString local = url.toLocalFile();
        const QFileInfo fi(local);
        if (fi.exists() && fi.isFile() && isSupportedMediaExtension(fi.suffix())) {
            return local;
        }
    }
    return {};
}

class LambdaRunnable final : public QRunnable {
public:
    explicit LambdaRunnable(std::function<void()> fn)
        : m_fn(std::move(fn))
    {
        setAutoDelete(true);
    }

    void run() override
    {
        if (m_fn) m_fn();
    }

private:
    std::function<void()> m_fn;
};

class DarkAlertDialog final : public QDialog {
public:
    DarkAlertDialog(const QString &title, const QString &message, QWidget *owner)
        : QDialog(nullptr)
    {
        setObjectName(QStringLiteral("PlayerDarkAlert"));
        setWindowTitle(title);
        setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
        setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
        setWindowModality(Qt::ApplicationModal);
        setAttribute(Qt::WA_StyledBackground, true);
        setFixedWidth(392);
        setMinimumHeight(162);

        if (owner && platform::isWindowAlwaysOnTop(owner)) {
            setWindowFlag(Qt::WindowStaysOnTopHint, true);
        }

        setStyleSheet(QStringLiteral(
            "QDialog#PlayerDarkAlert {"
            "  background-color: #1f2b3c;"
            "  border: 1px solid #3c4f69;"
            "  font-family: \"Segoe UI\", sans-serif;"
            "}"
            "QLabel#AlertTitle { color: #f8fafc; font-size: 16px; font-weight: 700; background: transparent; }"
            "QLabel#AlertBody { color: #cbd5e1; font-size: 13px; background: transparent; }"
            "QToolButton#AlertClose { background: transparent; border: none; }"
            "QToolButton#AlertClose:hover { background-color: rgba(255,255,255,0.10); border-radius: 3px; }"
            "QPushButton#AlertOk {"
            "  background-color: #2d92fe;"
            "  color: #ffffff;"
            "  border: none;"
            "  border-radius: 4px;"
            "  font-size: 13px;"
            "  font-weight: 600;"
            "}"
            "QPushButton#AlertOk:hover { background-color: #45a0ff; }"));

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(20, 18, 16, 18);
        root->setSpacing(0);

        auto *hdr = new QHBoxLayout();
        auto *titleLbl = new QLabel(title, this);
        titleLbl->setObjectName(QStringLiteral("AlertTitle"));
        hdr->addWidget(titleLbl);
        hdr->addStretch();

        auto *closeBtn = new QToolButton(this);
        closeBtn->setObjectName(QStringLiteral("AlertClose"));
        closeBtn->setFixedSize(24, 24);
        closeBtn->setIcon(makeTintedIcon(QStringLiteral("win-close"), {12, 12}, QColor(0xcb, 0xd5, 0xe1)));
        closeBtn->setIconSize({12, 12});
        closeBtn->setCursor(Qt::PointingHandCursor);
        closeBtn->setAccessibleName(QCoreApplication::translate("Obscam", "Close"));
        connect(closeBtn, &QToolButton::clicked, this, &QDialog::reject);
        hdr->addWidget(closeBtn);
        root->addLayout(hdr);
        root->addSpacing(18);

        auto *body = new QLabel(message, this);
        body->setObjectName(QStringLiteral("AlertBody"));
        body->setWordWrap(true);
        body->setTextFormat(Qt::PlainText);
        root->addWidget(body);
        root->addSpacing(16);
        root->addStretch();

        auto *btns = new QHBoxLayout();
        btns->addStretch();
        auto *okBtn = new QPushButton(QCoreApplication::translate("Obscam", "OK"), this);
        okBtn->setObjectName(QStringLiteral("AlertOk"));
        okBtn->setFixedSize(96, 32);
        okBtn->setDefault(true);
        okBtn->setCursor(Qt::PointingHandCursor);
        connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
        btns->addWidget(okBtn);
        root->addLayout(btns);

        adjustSize();
        winId();
        if (owner && owner->windowHandle() && windowHandle()) {
            windowHandle()->setTransientParent(owner->windowHandle());
            const QPoint center = owner->frameGeometry().center();
            move(center.x() - width() / 2, center.y() - height() / 2);
        }
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QDialog::showEvent(event);
        platform::applyWindows11RoundedCorners(this, true);
    }
};

} // namespace

PlayerWindow::PlayerWindow(const QString &defaultFolder, QWidget *parent)
    : QWidget(parent)
    , m_defaultFolder(defaultFolder)
    , m_auxCancel(std::make_shared<std::atomic<bool>>(false))
{
    m_auxPool.setMaxThreadCount(1);

    setObjectName(QStringLiteral("PlayerWindow"));
    setWindowTitle(tr("Obscam Player"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinimizeButtonHint
                   | Qt::WindowMaximizeButtonHint | Qt::WindowSystemMenuHint);
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(560, 380);
    resize(kDefaultW, kDefaultH);

    setStyleSheet(QStringLiteral(
        "QWidget#PlayerWindow {"
        "  background-color: #03070e;"
        "  font-family: \"Segoe UI\", sans-serif;"
        "}"
        "QWidget#PlayerTitleBar {"
        "  background-color: #253244;"
        "  border-bottom: 1px solid #1a2433;"
        "}"
        "QWidget#PlayerTitleBar QLabel { background: transparent; }"
        "QPushButton#PlayerTitleOpenBtn {"
        "  background: transparent;"
        "  border: none;"
        "  color: #cbd5e1;"
        "  font-size: 12px;"
        "  padding: 2px 6px;"
        "}"
        "QPushButton#PlayerTitleOpenBtn:hover { color: #ffffff; }"
        "QToolButton#PlayerWinBtn, QToolButton#PlayerWinCloseBtn {"
        "  background: transparent;"
        "  border: none;"
        "}"
        "QToolButton#PlayerWinBtn:hover { background-color: rgba(255,255,255,0.10); }"
        "QToolButton#PlayerWinCloseBtn:hover { background-color: #e11d48; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Frameless dark title bar (no sidebar toggle or upload button per scope).
    m_titleBar = new QWidget(this);
    m_titleBar->setObjectName(QStringLiteral("PlayerTitleBar"));
    m_titleBar->setFixedHeight(kTitleBarH);
    auto *tb = new QHBoxLayout(m_titleBar);
    tb->setContentsMargins(12, 0, 0, 0);
    tb->setSpacing(0);

    tb->addWidget(makeObscamWordmark(m_titleBar));
    tb->addSpacing(10);

    auto *sep = new QFrame(m_titleBar);
    sep->setFixedSize(1, 14);
    sep->setStyleSheet(QStringLiteral("background-color:#44566f;"));
    tb->addWidget(sep);
    tb->addSpacing(6);

    m_openBtn = new QPushButton(tr("Open media"), m_titleBar);
    m_openBtn->setObjectName(QStringLiteral("PlayerTitleOpenBtn"));
    m_openBtn->setCursor(Qt::PointingHandCursor);
    m_openBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_openBtn, &QPushButton::clicked, this, &PlayerWindow::chooseAndOpenFile);
    tb->addWidget(m_openBtn);

    m_titleLabel = new QLabel(tr("Obscam Player"), m_titleBar);
    m_titleLabel->setObjectName(QStringLiteral("PlayerTitleLabel"));
    m_titleLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel->setTextFormat(Qt::PlainText);
    m_titleLabel->setStyleSheet(QStringLiteral("color:#e2e8f0; font-size:12.5px; font-weight:600;"));
    m_titleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    tb->addWidget(m_titleLabel, 1);

    m_folderBtn = new QToolButton(m_titleBar);
    m_folderBtn->setObjectName(QStringLiteral("PlayerWinBtn"));
    m_folderBtn->setFixedSize(36, kTitleBarH);
    m_folderBtn->setIcon(makeTintedIcon(QStringLiteral("folder"), {14, 14}, QColor(0xcb, 0xd5, 0xe1)));
    m_folderBtn->setIconSize({14, 14});
    m_folderBtn->setToolTip(tr("Open output folder"));
    m_folderBtn->setAccessibleName(tr("Open output folder"));
    m_folderBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_folderBtn, &QToolButton::clicked, this, [this]() {
        if (!m_currentPath.isEmpty() && QFileInfo::exists(m_currentPath)) {
            platform::revealFileInExplorer(m_currentPath);
        } else if (!m_defaultFolder.isEmpty()) {
            platform::openFolderInExplorer(m_defaultFolder);
        }
    });
    tb->addWidget(m_folderBtn);

    m_minBtn = new QToolButton(m_titleBar);
    m_minBtn->setObjectName(QStringLiteral("PlayerWinBtn"));
    m_minBtn->setFixedSize(38, kTitleBarH);
    m_minBtn->setIcon(makeTintedIcon(QStringLiteral("win-min"), {11, 11}, QColor(0xcb, 0xd5, 0xe1)));
    m_minBtn->setIconSize({11, 11});
    m_minBtn->setAccessibleName(tr("Minimize"));
    m_minBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_minBtn, &QToolButton::clicked, this, &QWidget::showMinimized);
    tb->addWidget(m_minBtn);

    m_maxBtn = new QToolButton(m_titleBar);
    m_maxBtn->setObjectName(QStringLiteral("PlayerWinBtn"));
    m_maxBtn->setFixedSize(38, kTitleBarH);
    m_maxBtn->setIconSize({11, 11});
    m_maxBtn->setAccessibleName(tr("Maximize"));
    m_maxBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_maxBtn, &QToolButton::clicked, this, [this]() {
        if (isMaximized()) {
            showNormal();
        } else {
            showMaximized();
        }
    });
    tb->addWidget(m_maxBtn);

    m_closeBtn = new QToolButton(m_titleBar);
    m_closeBtn->setObjectName(QStringLiteral("PlayerWinCloseBtn"));
    m_closeBtn->setFixedSize(40, kTitleBarH);
    m_closeBtn->setIcon(makeTintedIcon(QStringLiteral("win-close"), {11, 11}, QColor(0xcb, 0xd5, 0xe1)));
    m_closeBtn->setIconSize({11, 11});
    m_closeBtn->setAccessibleName(tr("Close"));
    m_closeBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_closeBtn, &QToolButton::clicked, this, &QWidget::close);
    tb->addWidget(m_closeBtn);

    root->addWidget(m_titleBar);

    m_viewport = new VideoViewport(this);
    connect(m_viewport, &VideoViewport::openMediaRequested, this, &PlayerWindow::chooseAndOpenFile);
    connect(m_viewport, &VideoViewport::toggleFullscreenRequested, this, &PlayerWindow::toggleFullscreen);
    root->addWidget(m_viewport, 1);

    m_transport = new TransportBar(this);
    m_transport->setHardwareAvailable(media::MediaExporter::isHardwareEncoderAvailable());
    root->addWidget(m_transport);

    m_backend = new media::PlayerBackend(this);
    m_backend->setViewportSize(m_viewport->physicalViewportSize());
    connect(m_viewport, &VideoViewport::viewportSizeChanged, m_backend, &media::PlayerBackend::setViewportSize);
    connect(m_viewport, &VideoViewport::togglePlayRequested, m_backend, &media::PlayerBackend::togglePlayPause);
    connect(m_transport, &TransportBar::playPauseRequested, m_backend, &media::PlayerBackend::togglePlayPause);
    connect(m_transport, &TransportBar::stopRequested, m_backend, &media::PlayerBackend::stop);
    connect(m_transport, &TransportBar::seekRequested, m_backend, &media::PlayerBackend::seek);
    connect(m_transport, &TransportBar::volumeChangedByUser, m_backend, &media::PlayerBackend::setVolume);
    connect(m_transport, &TransportBar::muteToggled, m_backend, &media::PlayerBackend::toggleMute);
    connect(m_transport, &TransportBar::playbackRateSelected, m_backend, &media::PlayerBackend::setPlaybackRate);
    connect(m_transport, &TransportBar::fullscreenToggled, this, &PlayerWindow::toggleFullscreen);
    connect(m_transport, &TransportBar::editRequested, this, &PlayerWindow::enterEditMode);
    connect(m_transport, &TransportBar::cancelEditRequested, this, &PlayerWindow::cancelEditMode);
    connect(m_transport, &TransportBar::exportRequested, this, &PlayerWindow::startExport);
    connect(m_transport, &TransportBar::trimChanged, this, [this](double inSec, double outSec) {
        if (m_transport->isEditMode()) {
            m_backend->setTrimRange(true, inSec, outSec);
        }
    });

    connect(m_backend, &media::PlayerBackend::stateChanged, this, [this](media::PlaybackState st) {
        m_transport->setPlaying(st == media::PlaybackState::Playing);
    });
    connect(m_backend, &media::PlayerBackend::volumeChanged, m_transport, &TransportBar::setVolume);
    connect(m_backend, &media::PlayerBackend::playbackRateChanged, m_transport, &TransportBar::setPlaybackRate);
    connect(m_backend, &media::PlayerBackend::frameReady, this, [this](const QImage &frame, double) {
        m_viewport->setFrame(frame);
    });
    connect(m_backend, &media::PlayerBackend::positionChanged, this, [this](double posSec) {
        m_transport->setPosition(posSec);
        const double dur = m_backend->durationSec();
        if (dur > 0.0 && !m_hasVideo) {
            m_viewport->setProgressFraction(posSec / dur);
        }
    });
    connect(m_backend, &media::PlayerBackend::mediaOpened, this, [this](const media::MediaDescriptor &desc) {
        m_hasVideo = desc.hasVideo;
        m_filmstripLoaded = false;
        m_transport->trimTimeline()->clearVisuals();
        m_transport->setLoaded(true, desc.hasVideo, desc.durationSec, desc.frameDurationSec);
        m_viewport->setMode(desc.hasVideo ? VideoViewport::Mode::Video : VideoViewport::Mode::Audio);
        updateTitleText();
        if (!desc.hasVideo && desc.hasAudio) {
            startWaveformLoad(desc.filePath);
        }
        if (m_pendingEditMode) {
            m_pendingEditMode = false;
            enterEditMode();
        }
    });
    connect(m_backend, &media::PlayerBackend::openFailed, this, [this](const QString &path, const QString &message) {
        m_pendingEditMode = false;
        m_hasVideo = false;
        m_filmstripLoaded = false;
        m_currentPath = path;
        m_transport->setEditMode(false);
        m_transport->trimTimeline()->clearVisuals();
        m_transport->setLoaded(false, false, 0.0, 1.0 / 30.0);
        m_viewport->setMode(VideoViewport::Mode::Blank);
        updateTitleText();
        showDarkError(QStringLiteral("Obscam"),
                      message.isEmpty() ? tr("The input file cannot be opened.") : message);
    });

    refreshWindowControls();
}

PlayerWindow::~PlayerWindow()
{
    cancelAuxWork();
    m_auxPool.waitForDone(2000);
    if (m_backend) {
        m_backend->shutdown();
    }
}

void PlayerWindow::openFile(const QString &filePath, bool enterEditModeAfterOpen)
{
    if (filePath.isEmpty()) {
        return;
    }
    cancelAuxWork();
    m_currentPath = QDir::toNativeSeparators(QFileInfo(filePath).absoluteFilePath());
    m_pendingEditMode = enterEditModeAfterOpen;
    m_filmstripLoaded = false;
    m_hasVideo = false;
    if (m_transport->isEditMode()) {
        m_transport->setEditMode(false);
    }
    m_transport->trimTimeline()->clearVisuals();
    m_viewport->clearFrame();
    m_viewport->setMode(VideoViewport::Mode::Blank);
    updateTitleText();
    m_backend->openFile(m_currentPath, !enterEditModeAfterOpen);
    setFocus();
}

void PlayerWindow::chooseAndOpenFile()
{
    const QString startDir = !m_currentPath.isEmpty()
                                 ? QFileInfo(m_currentPath).absolutePath()
                                 : m_defaultFolder;
    const QString filter =
        tr("Media Files") + QStringLiteral(" (*.avi *.mp4 *.m4v *.mov *.mkv *.mp3 *.wav);;")
        + tr("Video Files") + QStringLiteral(" (*.avi *.mp4 *.m4v *.mov *.mkv);;")
        + tr("Audio Files") + QStringLiteral(" (*.mp3 *.wav);;")
        + tr("All Files") + QStringLiteral(" (*.*)");
    const QString chosen = QFileDialog::getOpenFileName(this, tr("Open Media"), startDir, filter);
    if (!chosen.isEmpty()) {
        openFile(chosen, false);
    }
}

void PlayerWindow::enterEditMode()
{
    if (!m_backend->isLoaded() || m_backend->durationSec() <= 0.05) {
        return;
    }
    m_backend->pause();
    m_transport->trimTimeline()->resetRange();
    m_transport->setEditMode(true);
    m_backend->setTrimRange(true, 0.0, m_backend->durationSec());
    m_backend->seek(0.0);
    if (m_hasVideo && !m_filmstripLoaded && !m_currentPath.isEmpty()) {
        startFilmstripLoad(m_currentPath);
    }
    setFocus();
}

void PlayerWindow::cancelEditMode()
{
    if (!m_transport->isEditMode()) {
        return;
    }
    m_backend->setTrimRange(false, 0.0, 0.0);
    m_transport->trimTimeline()->resetRange();
    m_transport->setEditMode(false);
    setFocus();
}

void PlayerWindow::startExport()
{
    if (!m_backend->isLoaded() || m_currentPath.isEmpty()) {
        return;
    }
    m_backend->pause();
    const TrimTimeline *tl = m_transport->trimTimeline();
    media::ExportOptions opts;
    opts.inputPath = m_currentPath;
    opts.outputPath = media::MediaExporter::deriveOutputPath(m_currentPath);
    opts.startSec = tl->inSec();
    opts.endSec = tl->outSec();
    opts.mode = m_transport->isLosslessExport() ? media::ExportMode::Lossless : media::ExportMode::Reencode;
    opts.useHardwareEncoder = m_hasVideo && !m_transport->isLosslessExport() && m_transport->isHardwareEnabled();

    ExportProgressDialog dlg(opts, this);
    const int rc = dlg.exec();
    const media::ExportResult res = dlg.result();
    if (rc == QDialog::Accepted && res.success) {
        if (res.partial && !res.warning.isEmpty()) {
            showDarkError(tr("Partial Export"), res.warning);
        }
        emit exportCompleted(res.outputPath);
    } else if (!res.cancelled && !res.error.isEmpty()) {
        showDarkError(tr("Export Failed"), res.error);
    }
    setFocus();
}

void PlayerWindow::toggleFullscreen()
{
    if (isFullScreen()) {
        m_titleBar->setVisible(true);
        m_transport->setVisible(true);
        m_transport->setFullscreen(false);
        if (m_wasMaximizedBeforeFs) {
            showMaximized();
        } else {
            showNormal();
            if (m_normalGeomBeforeFs.isValid()) {
                setGeometry(m_normalGeomBeforeFs);
            }
        }
#ifdef _WIN32
        ensureFramelessResizableStyle(this, true);
#endif
        platform::applyWindows11RoundedCorners(this, !isMaximized());
    } else {
        m_wasMaximizedBeforeFs = isMaximized();
        if (!m_wasMaximizedBeforeFs) {
            m_normalGeomBeforeFs = geometry();
        }
        m_titleBar->setVisible(false);
        m_transport->setVisible(false);
        m_transport->setFullscreen(true);
#ifdef _WIN32
        ensureFramelessResizableStyle(this, false);
#endif
        showFullScreen();
    }
    refreshWindowControls();
    setFocus();
}

void PlayerWindow::refreshWindowControls()
{
    const bool max = isMaximized();
    m_maxBtn->setIcon(makeTintedIcon(max ? QStringLiteral("win-restore") : QStringLiteral("win-max"),
                                     {11, 11}, QColor(0xcb, 0xd5, 0xe1), devicePixelRatioF()));
    m_maxBtn->setAccessibleName(max ? tr("Restore") : tr("Maximize"));
    m_maxBtn->setToolTip(max ? tr("Restore") : tr("Maximize"));
}

void PlayerWindow::updateTitleText()
{
    if (m_currentPath.isEmpty()) {
        setWindowTitle(tr("Obscam Player"));
        m_titleLabel->setText(tr("Obscam Player"));
    } else {
        const QString name = QFileInfo(m_currentPath).fileName();
        setWindowTitle(name);
        m_titleLabel->setText(name);
    }
}

void PlayerWindow::cancelAuxWork()
{
    ++m_auxGen;
    if (m_auxCancel) {
        m_auxCancel->store(true, std::memory_order_relaxed);
    }
    m_auxCancel = std::make_shared<std::atomic<bool>>(false);
    m_auxPool.clear();
}

void PlayerWindow::startWaveformLoad(const QString &filePath)
{
    const quint64 gen = m_auxGen;
    const auto cancel = m_auxCancel;
    const QPointer<PlayerWindow> self(this);
    m_auxPool.start(new LambdaRunnable([self, gen, cancel, filePath]() {
        const QVector<float> peaks = media::WaveformGenerator::extractPeaks(filePath, 512, cancel.get());
        if (cancel->load(std::memory_order_relaxed) || !self) {
            return;
        }
        if (PlayerWindow *obj = self.data()) {
            QMetaObject::invokeMethod(
                obj,
                [self, gen, peaks]() {
                    if (self && self->m_auxGen == gen) {
                        self->m_viewport->setWaveform(peaks);
                        self->m_transport->trimTimeline()->setWaveform(peaks);
                    }
                },
                Qt::QueuedConnection);
        }
    }));
}

void PlayerWindow::startFilmstripLoad(const QString &filePath)
{
    m_filmstripLoaded = true;
    m_transport->trimTimeline()->setFilmstripCount(kFilmstripTiles);
    const quint64 gen = m_auxGen;
    const auto cancel = m_auxCancel;
    const QPointer<PlayerWindow> self(this);
    m_auxPool.start(new LambdaRunnable([self, gen, cancel, filePath]() {
        media::WaveformGenerator::extractFilmstrip(
            filePath, kFilmstripTiles, QSize(96, 54), cancel.get(),
            [self, gen, cancel](int index, const QImage &tile) {
                if (cancel->load(std::memory_order_relaxed) || !self) {
                    return;
                }
                if (PlayerWindow *obj = self.data()) {
                    QMetaObject::invokeMethod(
                        obj,
                        [self, gen, index, tile]() {
                            if (self && self->m_auxGen == gen) {
                                self->m_transport->trimTimeline()->setFilmstripTile(index, tile);
                            }
                        },
                        Qt::QueuedConnection);
                }
            });
    }));
}

void PlayerWindow::showDarkError(const QString &title, const QString &message)
{
    DarkAlertDialog dlg(title, message, this);
    dlg.exec();
}

void PlayerWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        if (isFullScreen()) {
            toggleFullscreen();
            event->accept();
            return;
        }
        if (m_transport->isEditMode()) {
            cancelEditMode();
            event->accept();
            return;
        }
    }
    if (event->key() == Qt::Key_Space && event->modifiers() == Qt::NoModifier && !event->isAutoRepeat()) {
        if (m_backend->isLoaded()) {
            m_backend->togglePlayPause();
        }
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Left && event->modifiers() == Qt::NoModifier) {
        m_backend->stepBySeconds(-10.0);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Right && event->modifiers() == Qt::NoModifier) {
        m_backend->stepBySeconds(10.0);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_F && event->modifiers() == Qt::NoModifier && !event->isAutoRepeat()) {
        if (m_backend->isLoaded()) {
            toggleFullscreen();
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

void PlayerWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
#ifdef _WIN32
    ensureFramelessResizableStyle(this, !isFullScreen());
#endif
    if (!isFullScreen() && !isMaximized()) {
        platform::applyWindows11RoundedCorners(this, true);
    }
    refreshWindowControls();
}

void PlayerWindow::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        refreshWindowControls();
        if (!isFullScreen() && !isMaximized()) {
            platform::applyWindows11RoundedCorners(this, true);
        }
    }
}

void PlayerWindow::closeEvent(QCloseEvent *event)
{
    cancelAuxWork();
    if (m_backend) {
        m_backend->shutdown();
    }
    QWidget::closeEvent(event);
}

void PlayerWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!extractDroppedMediaPath(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        if (m_viewport) {
            m_viewport->setDropHighlight(true);
        }
        return;
    }
    event->ignore();
}

void PlayerWindow::dragMoveEvent(QDragMoveEvent *event)
{
    if (!extractDroppedMediaPath(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void PlayerWindow::dragLeaveEvent(QDragLeaveEvent *event)
{
    if (m_viewport) {
        m_viewport->setDropHighlight(false);
    }
    QWidget::dragLeaveEvent(event);
}

void PlayerWindow::dropEvent(QDropEvent *event)
{
    if (m_viewport) {
        m_viewport->setDropHighlight(false);
    }
    const QString path = extractDroppedMediaPath(event->mimeData());
    if (path.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    openFile(path, false);
    raise();
    activateWindow();
}

bool PlayerWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCCALCSIZE && msg->wParam == TRUE) {
            auto *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
            if (IsZoomed(msg->hwnd) && !isFullScreen()) {
                HMONITOR mon = MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (mon && GetMonitorInfoW(mon, &mi)) {
                    params->rgrc[0] = mi.rcWork;
                }
            }
            *result = 0;
            return true;
        }
        if (msg->message == WM_NCHITTEST && !isFullScreen()) {
            RECT wr{};
            if (GetWindowRect(msg->hwnd, &wr)) {
                const int gx = GET_X_LPARAM(msg->lParam);
                const int gy = GET_Y_LPARAM(msg->lParam);
                const int lx = gx - wr.left;
                const int ly = gy - wr.top;
                const int w = wr.right - wr.left;
                const int h = wr.bottom - wr.top;
                const qreal dpr = devicePixelRatioF();

                if (!isMaximized()) {
                    const int b = qMax(4, qRound(kResizeBorderPx * dpr));
                    const bool left = lx < b;
                    const bool right = lx >= w - b;
                    const bool top = ly < b;
                    const bool bottom = ly >= h - b;
                    if (top && left) { *result = HTTOPLEFT; return true; }
                    if (top && right) { *result = HTTOPRIGHT; return true; }
                    if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
                    if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
                    if (left) { *result = HTLEFT; return true; }
                    if (right) { *result = HTRIGHT; return true; }
                    if (top) { *result = HTTOP; return true; }
                    if (bottom) { *result = HTBOTTOM; return true; }
                }

                const int titleH = qRound(kTitleBarH * dpr);
                if (ly >= 0 && ly < titleH && m_titleBar && m_titleBar->isVisible()) {
                    const QPoint localLog(qRound(lx / dpr), qRound(ly / dpr));
                    for (QWidget *btn : {static_cast<QWidget *>(m_openBtn),
                                         static_cast<QWidget *>(m_folderBtn),
                                         static_cast<QWidget *>(m_minBtn),
                                         static_cast<QWidget *>(m_maxBtn),
                                         static_cast<QWidget *>(m_closeBtn)}) {
                        if (btn && btn->isVisible()) {
                            const QRect br(btn->mapTo(this, QPoint(0, 0)), btn->size());
                            if (br.contains(localLog)) {
                                return QWidget::nativeEvent(eventType, message, result);
                            }
                        }
                    }
                    *result = HTCAPTION;
                    return true;
                }
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

} // namespace obscam::ui
