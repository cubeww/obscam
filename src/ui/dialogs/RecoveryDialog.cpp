#include "ui/dialogs/RecoveryDialog.h"

#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMetaMethod>
#include <QMetaObject>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kDialogW = 520;
constexpr int kDialogH = 345;
constexpr int kHeaderH = 34;

} // namespace

RecoveryDialog::RecoveryDialog(const QString &initialFolder, QWidget *centerOver)
    : QDialog(nullptr)
    , m_lastFolder(initialFolder)
{
    setObjectName(QStringLiteral("RecoveryDialog"));
    setWindowTitle(QStringLiteral("OBSFIX - Video Recovery"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setWindowModality(Qt::ApplicationModal);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(kDialogW, kDialogH);

    setStyleSheet(QStringLiteral(
        "QDialog#RecoveryDialog { background-color: #1e2836; border: 1px solid #38495e; color: #e2e8f0; }"
        "QWidget#FixHeader { background-color: #263344; border-bottom: 1px solid #334356; }"
        "QLabel { color: #cbd5e1; font-family: \"Segoe UI\"; font-size: 12px; background: transparent; }"
        "QLabel#SectionLbl { color: #f8fafc; font-size: 13px; font-weight: 700; }"
        "QFrame#FixRule { background-color: #465568; border: none; max-height: 1px; min-height: 1px; }"
        "QLabel#StatusBox { background-color: #0d131b; color: #f8fafc; border: 1px solid #2b3848; font-size: 15px; font-weight: 700; padding: 6px 12px; }"
        "QLabel#DetailLbl { color: #94a3b8; font-size: 11px; }"
        "QProgressBar { background-color: #0d131b; border: 1px solid #2b3848; height: 6px; text-align: center; }"
        "QProgressBar::chunk { background-color: #2d92fe; }"
        "QPushButton#OpenBtn { background-color: #5b697c; color: #ffffff; border: 1px solid #6e7d91; font-size: 13px; font-weight: 700; }"
        "QPushButton#OpenBtn:hover:enabled { background-color: #69798e; }"
        "QPushButton#OpenBtn:disabled { background-color: #364354; color: #7a899e; border-color: #3e4d60; }"
        "QPushButton#PrimaryBtn { background-color: #2d5f9e; color: #ffffff; border: 1px solid #3f78bf; font-size: 12.5px; font-weight: 600; }"
        "QPushButton#PrimaryBtn:hover:enabled { background-color: #3770b8; }"
        "QPushButton#PrimaryBtn:disabled { background-color: #2c415e; color: #6c7f99; border-color: #344c6c; }"
        "QPushButton#CloseActionBtn { background-color: #536275; color: #ffffff; border: 1px solid #67778c; font-size: 12.5px; font-weight: 600; }"
        "QPushButton#CloseActionBtn:hover { background-color: #617288; }"
        "QToolButton#CloseBtn { background: transparent; border: none; }"
        "QToolButton#CloseBtn:hover { background-color: #c42b1c; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);

    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("FixHeader"));
    header->setFixedHeight(kHeaderH);
    auto *hl = new QHBoxLayout(header);
    hl->setContentsMargins(12, 0, 2, 0);
    auto *brand = new QLabel(QStringLiteral("<span style='color:#ffffff;font-weight:800;font-size:13px;'>OBS</span>"
                                            "<span style='color:#e53935;font-weight:800;font-size:13px;'>FIX</span>"), header);
    hl->addWidget(brand);
    hl->addStretch();
    auto *xBtn = new QToolButton(header);
    xBtn->setObjectName(QStringLiteral("CloseBtn"));
    xBtn->setFixedSize(36, kHeaderH - 1);
    xBtn->setIcon(makeTintedIcon(QStringLiteral("win-close"), {12, 12}, QColor(0xcb, 0xd5, 0xe1)));
    xBtn->setCursor(Qt::PointingHandCursor);
    connect(xBtn, &QToolButton::clicked, this, &QDialog::reject);
    hl->addWidget(xBtn);
    root->addWidget(header);

    auto *body = new QVBoxLayout();
    body->setContentsMargins(24, 18, 24, 18);
    body->setSpacing(8);

    auto *inLbl = new QLabel(QStringLiteral("Input File"), this);
    inLbl->setObjectName(QStringLiteral("SectionLbl"));
    body->addWidget(inLbl);
    auto *rule1 = new QFrame(this);
    rule1->setObjectName(QStringLiteral("FixRule"));
    body->addWidget(rule1);

    m_inputHint = new QLabel(QStringLiteral("Open a corrupt mp4, avi, mkv, or mov file."), this);
    m_inputHint->setWordWrap(false);
    body->addSpacing(4);
    body->addWidget(m_inputHint);

    m_openBtn = new QPushButton(QStringLiteral("Open"), this);
    m_openBtn->setObjectName(QStringLiteral("OpenBtn"));
    m_openBtn->setFixedHeight(32);
    m_openBtn->setCursor(Qt::PointingHandCursor);
    connect(m_openBtn, &QPushButton::clicked, this, &RecoveryDialog::onOpenClicked);
    body->addWidget(m_openBtn);

    body->addSpacing(12);
    auto *outLbl = new QLabel(QStringLiteral("Output File"), this);
    outLbl->setObjectName(QStringLiteral("SectionLbl"));
    body->addWidget(outLbl);

    m_statusBox = new QLabel(QStringLiteral("Ready"), this);
    m_statusBox->setObjectName(QStringLiteral("StatusBox"));
    m_statusBox->setAlignment(Qt::AlignCenter);
    m_statusBox->setFixedHeight(40);
    body->addWidget(m_statusBox);

    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_progress->setTextVisible(false);
    m_progress->setVisible(false);
    body->addWidget(m_progress);

    m_detailLabel = new QLabel(QString(), this);
    m_detailLabel->setObjectName(QStringLiteral("DetailLbl"));
    m_detailLabel->setWordWrap(true);
    m_detailLabel->setMinimumHeight(34);
    m_detailLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    body->addWidget(m_detailLabel, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(10);
    m_playBtn = new QPushButton(QStringLiteral("Play"), this);
    m_playBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_playBtn->setFixedSize(136, 36);
    m_playBtn->setEnabled(false);
    m_playBtn->setCursor(Qt::PointingHandCursor);
    connect(m_playBtn, &QPushButton::clicked, this, [this]() {
        if (!m_outputPath.isEmpty()) {
            if (isSignalConnected(QMetaMethod::fromSignal(&RecoveryDialog::playRequested))) {
                emit playRequested(m_outputPath);
            } else {
                QDesktopServices::openUrl(QUrl::fromLocalFile(m_outputPath));
            }
        }
    });
    btnRow->addWidget(m_playBtn);

    m_folderBtn = new QPushButton(QStringLiteral("Open Folder"), this);
    m_folderBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_folderBtn->setFixedSize(136, 36);
    m_folderBtn->setEnabled(false);
    m_folderBtn->setCursor(Qt::PointingHandCursor);
    connect(m_folderBtn, &QPushButton::clicked, this, [this]() {
        if (!m_outputPath.isEmpty()) {
            platform::revealFileInExplorer(m_outputPath);
        }
    });
    btnRow->addWidget(m_folderBtn);
    btnRow->addStretch();

    m_closeBtn = new QPushButton(QStringLiteral("Close"), this);
    m_closeBtn->setObjectName(QStringLiteral("CloseActionBtn"));
    m_closeBtn->setFixedSize(102, 36);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_closeBtn, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            m_cancel.store(true, std::memory_order_release);
            m_closeBtn->setEnabled(false);
            m_statusBox->setText(QStringLiteral("Cancelling..."));
        } else {
            reject();
        }
    });
    btnRow->addWidget(m_closeBtn);
    body->addLayout(btnRow);

    root->addLayout(body, 1);

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

RecoveryDialog::~RecoveryDialog()
{
    joinWorker();
}

void RecoveryDialog::joinWorker()
{
    m_cancel.store(true, std::memory_order_release);
    if (m_worker.joinable()) {
        m_worker.join();
    }
    m_busy = false;
}

void RecoveryDialog::setBusy(bool busy)
{
    m_busy = busy;
    m_openBtn->setEnabled(!busy);
    m_progress->setVisible(busy);
    m_closeBtn->setEnabled(true);
    m_closeBtn->setText(busy ? QStringLiteral("Cancel") : QStringLiteral("Close"));
    if (busy) {
        m_playBtn->setEnabled(false);
        m_folderBtn->setEnabled(false);
        m_outputPath.clear();
        m_progress->setValue(0);
    }
}

void RecoveryDialog::onOpenClicked()
{
    if (m_busy) return;
    const QString startDir = m_lastFolder.isEmpty() ? QDir::homePath() : m_lastFolder;
    const QString file = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Select Media File to Recover"),
        startDir,
        QStringLiteral("Media Files (*.mp4 *.avi *.mkv *.mov *.m4v);;All Files (*.*)"));
    if (!file.isEmpty()) {
        m_lastFolder = QFileInfo(file).absolutePath();
        startRecoveryForFile(file);
    }
}

void RecoveryDialog::startRecoveryForFile(const QString &filePath)
{
    if (m_busy || filePath.isEmpty()) return;
    joinWorker();

    const QFileInfo fi(filePath);
    m_inputHint->setText(fi.fileName());
    m_inputHint->setToolTip(QDir::toNativeSeparators(filePath));
    m_statusBox->setStyleSheet(QString());
    m_statusBox->setText(QStringLiteral("Inspecting..."));
    m_detailLabel->clear();
    m_cancel.store(false, std::memory_order_release);
    setBusy(true);

    m_worker = std::thread([this, filePath]() {
        const media::RecoveryResult res = media::RecoveryService::inspectAndRecover(
            filePath,
            &m_cancel,
            [this](int pct, const QString &stage) {
                QMetaObject::invokeMethod(this, [this, pct, stage]() {
                    onWorkerProgress(pct, stage);
                }, Qt::QueuedConnection);
            });
        QMetaObject::invokeMethod(this, [this, res]() {
            onWorkerFinished(res);
        }, Qt::QueuedConnection);
    });
}

void RecoveryDialog::onWorkerProgress(int percent, const QString &stage)
{
    if (!m_busy) return;
    m_progress->setValue(percent);
    m_statusBox->setText(stage);
}

void RecoveryDialog::onWorkerFinished(const media::RecoveryResult &result)
{
    if (m_worker.joinable()) {
        m_worker.join();
    }
    setBusy(false);

    switch (result.status) {
    case media::RecoveryStatus::Intact:
        m_statusBox->setStyleSheet(QStringLiteral("QLabel#StatusBox { color: #60a5fa; }"));
        m_statusBox->setText(result.headline);
        m_detailLabel->setText(result.detail);
        break;
    case media::RecoveryStatus::Recovered:
        m_outputPath = result.outputPath;
        m_statusBox->setStyleSheet(QStringLiteral("QLabel#StatusBox { color: #4ade80; font-size: 13px; }"));
        m_statusBox->setText(result.headline);
        m_statusBox->setToolTip(m_outputPath);
        m_detailLabel->setText(result.detail);
        m_playBtn->setEnabled(true);
        m_folderBtn->setEnabled(true);
        break;
    case media::RecoveryStatus::CorruptUnrecoverable:
    case media::RecoveryStatus::OpenFailed:
        m_statusBox->setStyleSheet(QStringLiteral("QLabel#StatusBox { color: #f87171; font-size: 13px; }"));
        m_statusBox->setText(result.headline);
        m_detailLabel->setText(result.detail);
        break;
    case media::RecoveryStatus::Cancelled:
        m_statusBox->setStyleSheet(QString());
        m_statusBox->setText(QStringLiteral("Ready"));
        m_detailLabel->setText(QStringLiteral("Recovery cancelled."));
        break;
    }
}

void RecoveryDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    platform::applyWindows11RoundedCorners(this, true);
}

void RecoveryDialog::done(int r)
{
    joinWorker();
    QDialog::done(r);
}

bool RecoveryDialog::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST) {
            RECT wr{};
            if (GetWindowRect(msg->hwnd, &wr)) {
                const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
                const int lx = qRound((GET_X_LPARAM(msg->lParam) - wr.left) / dpr);
                const int ly = qRound((GET_Y_LPARAM(msg->lParam) - wr.top) / dpr);
                if (ly >= 0 && ly < kHeaderH && lx < width() - 40) {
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
    return QDialog::nativeEvent(eventType, message, result);
}

} // namespace obscam::ui
