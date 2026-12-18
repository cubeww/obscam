#include "ui/shell/NavStrip.h"

#include "core/AppState.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

namespace obscam::ui {

NavStrip::NavStrip(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    setObjectName(QStringLiteral("NavStrip"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(35);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(7, 0, 2, 0);
    layout->setSpacing(0);

    m_homeBtn = new QToolButton(this);
    m_homeBtn->setObjectName(QStringLiteral("NavTabBtn"));
    m_homeBtn->setFixedSize(48, 30);
    m_homeBtn->setIconSize({18, 18});
    m_homeBtn->setCursor(Qt::PointingHandCursor);
    m_homeBtn->setToolTip(QStringLiteral("Home"));
    m_homeBtn->setAccessibleName(QStringLiteral("Home"));
    connect(m_homeBtn, &QToolButton::clicked, this, [this]() {
        m_state->setSection(MainSection::Home);
        if (m_state->isCollapsed()) {
            m_state->setCollapsed(false);
        }
    });
    layout->addWidget(m_homeBtn, 0, Qt::AlignBottom);

    layout->addSpacing(2);

    m_settingsBtn = new QToolButton(this);
    m_settingsBtn->setObjectName(QStringLiteral("NavTabBtn"));
    m_settingsBtn->setFixedSize(48, 30);
    m_settingsBtn->setIconSize({18, 18});
    m_settingsBtn->setCursor(Qt::PointingHandCursor);
    m_settingsBtn->setToolTip(QStringLiteral("Settings"));
    m_settingsBtn->setAccessibleName(QStringLiteral("Settings"));
    connect(m_settingsBtn, &QToolButton::clicked, this, [this]() {
        m_state->setSection(MainSection::Settings);
        if (m_state->isCollapsed()) {
            m_state->setCollapsed(false);
        }
    });
    layout->addWidget(m_settingsBtn, 0, Qt::AlignBottom);

    m_playerBtn = new QToolButton(this);
    m_playerBtn->setObjectName(QStringLiteral("NavActionBtn"));
    m_playerBtn->setFixedSize(48, 35);
    m_playerBtn->setIconSize({19, 19});
    m_playerBtn->setIcon(makeTintedIcon(QStringLiteral("player"), {19, 19}, QColor(0x94, 0xa3, 0xb8)));
    m_playerBtn->setCursor(Qt::PointingHandCursor);
    m_playerBtn->setToolTip(QStringLiteral("Play & Edit"));
    m_playerBtn->setAccessibleName(QStringLiteral("Play & Edit"));
    connect(m_playerBtn, &QToolButton::clicked, this, &NavStrip::openPlayerRequested);
    layout->addWidget(m_playerBtn);

    layout->addSpacing(8);
    auto *sepL = new QFrame(this);
    sepL->setObjectName(QStringLiteral("NavSep"));
    sepL->setFixedSize(1, 18);
    layout->addWidget(sepL, 0, Qt::AlignVCenter);
    layout->addSpacing(12);

    m_statusIcon = new QLabel(this);
    m_statusIcon->setFixedSize(16, 16);
    m_statusIcon->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_statusIcon, 0, Qt::AlignVCenter);
    layout->addSpacing(8);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("TargetStatusLabel"));
    m_statusLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_statusLabel->setMinimumWidth(0);
    layout->addWidget(m_statusLabel, 1, Qt::AlignVCenter);

    layout->addSpacing(8);
    auto *sepR = new QFrame(this);
    sepR->setObjectName(QStringLiteral("NavSep"));
    sepR->setFixedSize(1, 18);
    layout->addWidget(sepR, 0, Qt::AlignVCenter);
    layout->addSpacing(2);

    m_collapseBtn = new QToolButton(this);
    m_collapseBtn->setObjectName(QStringLiteral("NavActionBtn"));
    m_collapseBtn->setFixedSize(36, 35);
    m_collapseBtn->setIconSize({16, 16});
    m_collapseBtn->setCursor(Qt::PointingHandCursor);
    m_collapseBtn->setToolTip(QStringLiteral("Simple / Extended UI"));
    m_collapseBtn->setAccessibleName(QStringLiteral("Simple / Extended UI"));
    connect(m_collapseBtn, &QToolButton::clicked, this, [this]() {
        m_state->setCollapsed(!m_state->isCollapsed());
    });
    layout->addWidget(m_collapseBtn);

    m_transientTimer = new QTimer(this);
    m_transientTimer->setSingleShot(true);
    m_transientTimer->setInterval(3000);
    connect(m_transientTimer, &QTimer::timeout, this, [this]() {
        m_transientMessage.clear();
        refreshFromState();
    });

    connect(m_state, &AppState::sectionChanged, this, &NavStrip::refreshFromState);
    connect(m_state, &AppState::collapsedChanged, this, &NavStrip::refreshFromState);
    connect(m_state, &AppState::modeChanged, this, [this]() {
        m_transientMessage.clear();
        m_transientTimer->stop();
        refreshFromState();
    });
    connect(m_state, &AppState::targetChanged, this, &NavStrip::refreshFromState);
    connect(m_state, &AppState::readinessChanged, this, &NavStrip::refreshFromState);
    connect(m_state, &AppState::transientStatusRequested, this, &NavStrip::showTransientMessage);
    refreshFromState();
}

void NavStrip::setTabActive(QToolButton *btn, bool active)
{
    if (btn->property("active").toBool() != active) {
        btn->setProperty("active", active);
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    }
}

void NavStrip::showTransientMessage(const QString &message)
{
    m_transientMessage = message;
    m_transientTimer->start();
    refreshFromState();
}

void NavStrip::refreshFromState()
{
    const bool collapsed = m_state->isCollapsed();
    const bool homeActive = !collapsed && m_state->section() == MainSection::Home;
    const bool settingsActive = !collapsed && m_state->section() == MainSection::Settings;

    setTabActive(m_homeBtn, homeActive);
    setTabActive(m_settingsBtn, settingsActive);

    const QColor activeColor(0xff, 0xff, 0xff);
    const QColor idleColor(0x94, 0xa3, 0xb8);
    m_homeBtn->setIcon(makeTintedIcon(QStringLiteral("home"), {18, 18}, homeActive ? activeColor : idleColor));
    m_settingsBtn->setIcon(makeTintedIcon(QStringLiteral("gear"), {18, 18}, settingsActive ? activeColor : idleColor));

    if (!m_transientMessage.isEmpty()) {
        m_statusIcon->setPixmap(loadTintedSvg(QStringLiteral("settings-info"), {14, 14}, QColor(0x60, 0xa5, 0xfa)));
        const int avail = (m_statusLabel->width() > 40) ? m_statusLabel->width() : 375;
        const QString elided = m_statusLabel->fontMetrics().elidedText(m_transientMessage, Qt::ElideRight, avail);
        m_statusLabel->setText(elided);
        m_statusLabel->setToolTip(m_transientMessage);
    } else {
        quintptr targetHwnd = 0;
        const CaptureMode mode = m_state->mode();
        const CaptureTarget &target = m_state->target();
        if (mode == CaptureMode::SpecificWindow
            && (target.windowState == TargetWindowState::Selected
                || target.windowState == TargetWindowState::Minimized)) {
            targetHwnd = target.windowHandle;
        } else if (mode == CaptureMode::Game && !target.gameProcess.isEmpty()) {
            targetHwnd = target.gameWindowHandle;
        }

        if (targetHwnd != m_cachedIconHwnd) {
            m_cachedIconHwnd = targetHwnd;
            m_cachedIconPm = (targetHwnd != 0)
                                 ? platform::extractWindowIcon(targetHwnd, 16, devicePixelRatioF())
                                 : QPixmap();
        }
        if (!m_cachedIconPm.isNull()) {
            m_statusIcon->setPixmap(m_cachedIconPm);
        } else {
            m_statusIcon->setPixmap(loadTintedSvg(m_state->statusStripIcon(), {14, 14}, QColor(0xcb, 0xd5, 0xe1)));
        }

        const QString fullText = m_state->statusStripText();
        const QString elided = m_statusLabel->fontMetrics().elidedText(fullText, Qt::ElideRight, 375);
        m_statusLabel->setText(elided);
        m_statusLabel->setToolTip(fullText);
    }

    m_collapseBtn->setIcon(makeTintedIcon(collapsed ? QStringLiteral("chevron-down") : QStringLiteral("chevron-up"),
                                          {16, 16}, QColor(0x94, 0xa3, 0xb8)));
}

} // namespace obscam::ui
