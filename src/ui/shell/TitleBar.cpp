#include "ui/shell/TitleBar.h"

#include "ui/theme/IconProvider.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace obscam::ui {

TitleBar::TitleBar(bool isAdmin, QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TitleBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(35);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(11, 0, 0, 0);
    layout->setSpacing(0);

    layout->addWidget(makeObscamWordmark(this));

    if (isAdmin) {
        layout->addSpacing(8);
        m_adminBadge = new QLabel(QStringLiteral("ADMIN"), this);
        m_adminBadge->setObjectName(QStringLiteral("AdminBadge"));
        layout->addWidget(m_adminBadge, 0, Qt::AlignVCenter);
    }

    layout->addStretch();

    m_rightGroup = new QWidget(this);
    auto *rl = new QHBoxLayout(m_rightGroup);
    rl->setContentsMargins(0, 0, 2, 0);
    rl->setSpacing(0);

    auto makeBtn = [&](const QString &icon, const QString &tip, const QString &objName, int w, int iconSz) {
        auto *btn = new QToolButton(m_rightGroup);
        btn->setObjectName(objName);
        btn->setFixedSize(w, 35);
        btn->setToolTip(tip);
        btn->setIcon(makeTintedIcon(icon, {iconSz, iconSz}, QColor(0xa8, 0xb8, 0xcd)));
        btn->setIconSize({iconSz, iconSz});
        btn->setCursor(Qt::PointingHandCursor);
        rl->addWidget(btn);
        return btn;
    };

    auto *folderBtn = makeBtn(QStringLiteral("folder"), QStringLiteral("Open output folder"), QStringLiteral("TitleIconBtn"), 32, 15);
    auto *schedBtn = makeBtn(QStringLiteral("clock"), QStringLiteral("Scheduled Recording"), QStringLiteral("TitleIconBtn"), 32, 15);
    rl->addSpacing(10);
    auto *trayBtn = makeBtn(QStringLiteral("tray-dot"), QStringLiteral("Minimize to tray"), QStringLiteral("TitleIconBtn"), 28, 14);
    auto *minBtn = makeBtn(QStringLiteral("win-min"), QStringLiteral("Minimize"), QStringLiteral("TitleIconBtn"), 32, 14);
    auto *closeBtn = makeBtn(QStringLiteral("win-close"), QStringLiteral("Close"), QStringLiteral("TitleCloseBtn"), 36, 14);

    connect(folderBtn, &QToolButton::clicked, this, &TitleBar::openOutputFolderRequested);
    connect(schedBtn, &QToolButton::clicked, this, &TitleBar::scheduleRequested);
    connect(trayBtn, &QToolButton::clicked, this, &TitleBar::minimizeToTrayRequested);
    connect(minBtn, &QToolButton::clicked, this, &TitleBar::minimizeRequested);
    connect(closeBtn, &QToolButton::clicked, this, &TitleBar::closeRequested);

    layout->addWidget(m_rightGroup);
}

bool TitleBar::isInteractivePoint(const QPoint &localPos) const
{
    return m_rightGroup && m_rightGroup->geometry().contains(localPos);
}

} // namespace obscam::ui
