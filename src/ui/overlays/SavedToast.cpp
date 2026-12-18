#include "ui/overlays/SavedToast.h"

#include "platform/WindowUtils.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

namespace obscam::ui {

SavedToast::SavedToast(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("SavedToast"));
    setWindowTitle(QStringLiteral("Obscam Notification"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedSize(456, 62);
    setCursor(Qt::PointingHandCursor);
    setStyleSheet(QStringLiteral(R"(
        QWidget#SavedToast {
            background-color: #182538;
            border: 1px solid #3b5375;
        }
        QLabel { background: transparent; font-family: "Segoe UI", sans-serif; }
    )"));

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(16, 10, 16, 10);
    l->setSpacing(2);
    l->setAlignment(Qt::AlignCenter);

    m_titleLabel = new QLabel(QStringLiteral("Recording file saved."), this);
    m_titleLabel->setStyleSheet(QStringLiteral("color:#f8fafc; font-size:13px; font-weight:700;"));
    m_titleLabel->setAlignment(Qt::AlignCenter);
    l->addWidget(m_titleLabel);

    m_pathLabel = new QLabel(this);
    m_pathLabel->setStyleSheet(QStringLiteral("color:#cbd5e1; font-size:11.5px;"));
    m_pathLabel->setAlignment(Qt::AlignCenter);
    l->addWidget(m_pathLabel);

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(3500);
    connect(m_hideTimer, &QTimer::timeout, this, &QWidget::hide);
}

void SavedToast::showSaved(const QString &filePath)
{
    m_filePath = filePath;
    const QString elided = m_pathLabel->fontMetrics().elidedText(filePath, Qt::ElideMiddle, width() - 32);
    m_pathLabel->setText(elided);
    setToolTip(QStringLiteral("Click to open containing folder: %1").arg(filePath));

    if (QScreen *scr = QGuiApplication::primaryScreen()) {
        const QRect avail = scr->availableGeometry();
        move(avail.center().x() - width() / 2, avail.top() + 36);
    }
    show();
    platform::applyWindows11RoundedCorners(this, true);
    raise();
    m_hideTimer->start();
}

void SavedToast::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !m_filePath.isEmpty()) {
        platform::openFolderInExplorer(QFileInfo(m_filePath).absolutePath());
        hide();
    }
    QWidget::mouseReleaseEvent(event);
}

} // namespace obscam::ui
