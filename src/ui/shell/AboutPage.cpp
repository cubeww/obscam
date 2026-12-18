#include "ui/shell/AboutPage.h"

#include "core/Log.h"
#include "ui/theme/IconProvider.h"

#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSvgRenderer>
#include <QVBoxLayout>
#include <QtGlobal>

namespace obscam::ui {
namespace {

class AboutBanner final : public QWidget {
public:
    explicit AboutBanner(QWidget *parent = nullptr)
        : QWidget(parent)
        , m_logo(QStringLiteral(":/icons/obscam.svg"), this)
        , m_wordmark(makeObscamWordmark(this, 20))
    {
        setFixedHeight(124);
        m_wordmark->move(142, 35);
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.fillRect(rect(), QColor(0x21, 0x30, 0x45));

        // Original translucent geometric accent tiles on the left side.
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(59, 130, 246, 55));
        p.drawRect(0, 14, 52, 58);
        p.setBrush(QColor(34, 197, 94, 48));
        p.drawRect(36, 48, 48, 48);
        p.setBrush(QColor(14, 165, 233, 42));
        p.drawRect(18, 78, 56, 46);
        p.setBrush(QColor(99, 102, 241, 45));
        p.drawRect(60, 12, 34, 34);

        m_logo.render(&p, QRectF(96, 26, 38, 38));

        // Version pill
        const QRect pill(m_wordmark->x() + m_wordmark->width() + 10, m_wordmark->y(), 48, 20);
        p.setBrush(Qt::white);
        p.drawRoundedRect(pill, 3, 3);
        p.setFont(QFont(QStringLiteral("Segoe UI"), 9, QFont::Bold));
        p.setPen(QColor(0x18, 0x22, 0x2e));
        p.drawText(pill, Qt::AlignCenter, QCoreApplication::applicationVersion());

        p.setFont(QFont(QStringLiteral("Segoe UI"), 10));
        p.setPen(QColor(0xcb, 0xd5, 0xe1));
        p.drawText(QRect(142, 66, 290, 20), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Open-Source Screen & Audio Recorder"));
        p.setPen(QColor(0x94, 0xa3, 0xb8));
        p.drawText(QRect(142, 86, 290, 20), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Copyright (C) 2026 Obscam Contributors"));
    }

private:
    QSvgRenderer m_logo;
    QWidget *m_wordmark;
};

} // namespace

AboutPage::AboutPage(const ObsRuntimeSummary &obsSummary, QWidget *parent)
    : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 16);
    root->setSpacing(0);

    root->addWidget(new AboutBanner(this));
    root->addSpacing(26);

    auto *h1 = new QLabel(QStringLiteral("License Information"), this);
    h1->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(h1);
    root->addSpacing(8);

    auto *licBox = new QLabel(
        QStringLiteral("Licensed under the GNU General Public License v3.0 or later\n"
                       "(GPL-3.0-or-later). Free and open-source software with no\n"
                       "recording time limits, watermarks, or online activation."),
        this);
    licBox->setObjectName(QStringLiteral("SummaryBox"));
    licBox->setWordWrap(false);
    licBox->setMinimumHeight(68);
    licBox->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    root->addWidget(licBox);

    root->addSpacing(28);
    auto *h2 = new QLabel(QStringLiteral("Runtime Components"), this);
    h2->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(h2);
    root->addSpacing(8);
    auto *div = new QFrame(this);
    div->setObjectName(QStringLiteral("HorizontalDivider"));
    root->addWidget(div);
    root->addSpacing(12);

    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(6);
    grid->setColumnMinimumWidth(0, 110);
    grid->setColumnStretch(1, 1);

    auto addRow = [&](int row, const QString &k, const QString &v) {
        auto *kl = new QLabel(k, this);
        kl->setObjectName(QStringLiteral("MutedNote"));
        kl->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:12px;"));
        auto *vl = new QLabel(v, this);
        vl->setStyleSheet(QStringLiteral("color:#e2e8f0; font-size:12px;"));
        vl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(kl, row, 0);
        grid->addWidget(vl, row, 1);
    };

    const QString obsVer = obsSummary.version.isEmpty() ? QStringLiteral("not initialized") : obsSummary.version;
    addRow(0, QStringLiteral("Qt"), QString::fromLatin1(qVersion()));
    addRow(1, QStringLiteral("libobs"), QStringLiteral("%1 (%2 modules loaded)").arg(obsVer).arg(obsSummary.loadedModules.size()));
    addRow(2, QStringLiteral("Video encoders"), QString::number(obsSummary.videoEncoders.size()));
    const QString fullLog = Log::logFilePath();
    auto *logKey = new QLabel(QStringLiteral("Log file"), this);
    logKey->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:12px;"));
    auto *logVal = new QLabel(this);
    logVal->setStyleSheet(QStringLiteral("color:#e2e8f0; font-size:12px;"));
    logVal->setText(logVal->fontMetrics().elidedText(fullLog, Qt::ElideMiddle, 320));
    logVal->setToolTip(fullLog);
    logVal->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(logKey, 3, 0);
    grid->addWidget(logVal, 3, 1);
    root->addLayout(grid);
    root->addStretch();
}

} // namespace obscam::ui
