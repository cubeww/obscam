#include "ui/dialogs/ExportProgressDialog.h"

#include "platform/WindowUtils.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMetaObject>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QWindow>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::ui {

ExportProgressDialog::ExportProgressDialog(const media::ExportOptions &options, QWidget *centerOver)
    : QDialog(nullptr)
    , m_options(options)
    , m_centerOver(centerOver)
{
    setObjectName(QStringLiteral("ExportProgressDialog"));
    setWindowTitle(QStringLiteral("Exporting"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setWindowModality(Qt::ApplicationModal);
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedSize(450, 208);

    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    setStyleSheet(QStringLiteral(
        "QDialog#ExportProgressDialog {"
        "  background-color: #1c2738;"
        "  border: 1px solid #3c4f69;"
        "  font-family: \"Segoe UI\", sans-serif;"
        "}"
        "QLabel#ExportHeading { color: #f8fafc; font-size: 19px; font-weight: 700; }"
        "QLabel#ExportFile { color: #cbd5e1; font-size: 13px; }"
        "QLabel#ExportPct { color: #7cc0ff; font-size: 12.5px; }"
        "QProgressBar#ExportBar {"
        "  background-color: #0e1520;"
        "  border: none;"
        "  border-radius: 4px;"
        "  height: 8px;"
        "}"
        "QProgressBar#ExportBar::chunk {"
        "  background-color: #82bfff;"
        "  border-radius: 4px;"
        "}"
        "QPushButton#ExportCancelBtn {"
        "  background-color: #46566c;"
        "  color: #f1f5f9;"
        "  border: 1px solid #5f728d;"
        "  border-radius: 4px;"
        "  font-size: 13px;"
        "  font-weight: 600;"
        "}"
        "QPushButton#ExportCancelBtn:hover:enabled { background-color: #556882; }"
        "QPushButton#ExportCancelBtn:disabled { color: #8c9db5; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 22, 24, 22);
    root->setSpacing(0);

    auto *heading = new QLabel(QStringLiteral("Exporting..."), this);
    heading->setObjectName(QStringLiteral("ExportHeading"));
    root->addWidget(heading);
    root->addSpacing(16);

    m_fileLabel = new QLabel(QFileInfo(m_options.outputPath).fileName(), this);
    m_fileLabel->setObjectName(QStringLiteral("ExportFile"));
    m_fileLabel->setTextFormat(Qt::PlainText);
    root->addWidget(m_fileLabel);
    root->addSpacing(16);

    m_pctLabel = new QLabel(QStringLiteral("0% complete"), this);
    m_pctLabel->setObjectName(QStringLiteral("ExportPct"));
    root->addWidget(m_pctLabel);
    root->addSpacing(8);

    m_bar = new QProgressBar(this);
    m_bar->setObjectName(QStringLiteral("ExportBar"));
    m_bar->setRange(0, 100);
    m_bar->setValue(0);
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(8);
    root->addWidget(m_bar);
    root->addStretch();

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    m_cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    m_cancelBtn->setObjectName(QStringLiteral("ExportCancelBtn"));
    m_cancelBtn->setFixedSize(104, 34);
    m_cancelBtn->setCursor(Qt::PointingHandCursor);
    connect(m_cancelBtn, &QPushButton::clicked, this, [this]() {
        m_cancel.store(true, std::memory_order_relaxed);
        m_cancelBtn->setEnabled(false);
        m_pctLabel->setText(QStringLiteral("Cancelling..."));
    });
    btnRow->addWidget(m_cancelBtn);
    btnRow->addStretch();
    root->addLayout(btnRow);

    winId();
    if (centerOver && centerOver->windowHandle() && windowHandle()) {
        windowHandle()->setTransientParent(centerOver->windowHandle());
        const QPoint center = centerOver->frameGeometry().center();
        move(center.x() - width() / 2, center.y() - height() / 2);
    }
}

ExportProgressDialog::~ExportProgressDialog()
{
    m_cancel.store(true, std::memory_order_relaxed);
    joinWorker();
}

void ExportProgressDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    platform::applyWindows11RoundedCorners(this, true);
    if (!m_started) {
        m_started = true;
        const media::ExportOptions opts = m_options;
        m_worker = std::thread([this, opts]() {
            const media::ExportResult res = media::MediaExporter::exportClip(
                opts, &m_cancel, [this](int pct) {
                    QMetaObject::invokeMethod(
                        this, [this, pct]() { onProgress(pct); }, Qt::QueuedConnection);
                });
            QMetaObject::invokeMethod(
                this, [this, res]() { onFinished(res); }, Qt::QueuedConnection);
        });
    }
}

void ExportProgressDialog::onProgress(int percent)
{
    if (m_finished) return;
    const int p = qBound(0, percent, 100);
    m_bar->setValue(p);
    m_pctLabel->setText(QStringLiteral("%1% complete").arg(p));
}

void ExportProgressDialog::onFinished(const media::ExportResult &res)
{
    m_finished = true;
    m_result = res;
    joinWorker();
    if (res.success) {
        m_bar->setValue(100);
        m_pctLabel->setText(QStringLiteral("100% complete"));
        QDialog::done(QDialog::Accepted);
    } else {
        QDialog::done(QDialog::Rejected);
    }
}

void ExportProgressDialog::done(int r)
{
    if (!m_finished) {
        m_cancel.store(true, std::memory_order_relaxed);
        if (m_cancelBtn) {
            m_cancelBtn->setEnabled(false);
        }
        return;
    }
    joinWorker();
    QDialog::done(r);
}

void ExportProgressDialog::joinWorker()
{
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

bool ExportProgressDialog::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST && (!m_cancelBtn || !m_cancelBtn->underMouse())) {
            *result = HTCAPTION;
            return true;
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
