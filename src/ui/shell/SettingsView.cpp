#include "ui/shell/SettingsView.h"

#include "core/AppState.h"
#include "ui/shell/AboutPage.h"
#include "ui/shell/AudioPage.h"
#include "ui/shell/FpsPage.h"
#include "ui/shell/GeneralPage.h"
#include "ui/shell/ImagePage.h"
#include "ui/shell/VideoPage.h"
#include "ui/theme/IconProvider.h"

#include <QCursor>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>

namespace obscam::ui {

SettingsView::SettingsView(AppState *state, const ObsRuntimeSummary &obsSummary, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 20, 0);
    root->setSpacing(0);

    // Left rail (x 0..149, width 150) — promotional Bandicut button omitted.
    auto *rail = new QWidget(this);
    rail->setFixedWidth(150);
    auto *rl = new QVBoxLayout(rail);
    rl->setContentsMargins(0, 8, 0, 12);
    rl->setSpacing(2);

    auto addRailItem = [&](SettingsPage page, const QString &icon, const QString &label) {
        auto *btn = new QPushButton(QStringLiteral("   ") + label, rail);
        btn->setObjectName(QStringLiteral("RailBtn"));
        btn->setFixedHeight(48);
        btn->setIconSize({18, 18});
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, page]() {
            m_state->setSettingsPage(page);
        });
        rl->addWidget(btn);
        m_railButtons.insert(page, btn);
        m_railIcons.insert(page, icon);
    };

    addRailItem(SettingsPage::General, QStringLiteral("gear"), QStringLiteral("General"));
    addRailItem(SettingsPage::Fps, QStringLiteral("settings-fps"), QStringLiteral("FPS"));
    addRailItem(SettingsPage::Video, QStringLiteral("settings-video"), QStringLiteral("Video"));
    addRailItem(SettingsPage::Audio, QStringLiteral("mode-audio"), QStringLiteral("Audio"));
    addRailItem(SettingsPage::Image, QStringLiteral("settings-image"), QStringLiteral("Image"));
    addRailItem(SettingsPage::About, QStringLiteral("settings-info"), QStringLiteral("About"));
    rl->addStretch();
    root->addWidget(rail);

    root->addSpacing(20);

    // Right content stack (x 170..629, width 460)
    m_pageStack = new QStackedWidget(this);

    m_generalPage = new GeneralPage(m_state, this);
    connect(m_generalPage, &GeneralPage::openAdvancedRequested, this, &SettingsView::openAdvancedRequested);
    connect(m_generalPage, &GeneralPage::openScheduleRequested, this, &SettingsView::openScheduleRequested);
    connect(m_generalPage, &GeneralPage::openAutoCompleteRequested, this, &SettingsView::openAutoCompleteRequested);

    auto *fpsPage = new FpsPage(m_state, this);

    m_videoPage = new VideoPage(m_state, this);
    connect(m_videoPage, &VideoPage::openRecordSettingsRequested, this, &SettingsView::openRecordSettingsRequested);
    connect(m_videoPage, &VideoPage::openFormatSettingsRequested, this, &SettingsView::openFormatSettingsRequested);
    connect(m_videoPage, &VideoPage::openPresetsRequested, this, &SettingsView::openPresetsRequested);

    auto *audioPage = new AudioPage(m_state, this);
    connect(audioPage, &AudioPage::openAudioRecordSettingsRequested, this, &SettingsView::openAudioRecordSettingsRequested);
    connect(audioPage, &AudioPage::openAudioFormatSettingsRequested, this, &SettingsView::openAudioFormatSettingsRequested);

    auto *imagePage = new ImagePage(m_state, this);
    connect(imagePage, &ImagePage::openImageLogoSettingsRequested, this, &SettingsView::openImageLogoSettingsRequested);

    auto *aboutPage = new AboutPage(obsSummary, this);

    auto registerPage = [&](SettingsPage id, QWidget *w) {
        m_pageStack->addWidget(w);
        m_pages.insert(id, w);
    };
    registerPage(SettingsPage::General, m_generalPage);
    registerPage(SettingsPage::Fps, fpsPage);
    registerPage(SettingsPage::Video, m_videoPage);
    registerPage(SettingsPage::Audio, audioPage);
    registerPage(SettingsPage::Image, imagePage);
    registerPage(SettingsPage::About, aboutPage);

    root->addWidget(m_pageStack, 1);

    connect(m_state, &AppState::modeChanged, this, &SettingsView::refreshFromState);
    connect(m_state, &AppState::settingsPageChanged, this, &SettingsView::refreshFromState);
    refreshFromState();
}

QPoint SettingsView::presetsAnchorGlobal() const
{
    return m_videoPage ? m_videoPage->presetsAnchorGlobal() : QCursor::pos();
}

void SettingsView::setScheduleSummary(const QString &text)
{
    if (m_generalPage) {
        m_generalPage->setScheduleSummary(text);
    }
}

void SettingsView::refreshFromState()
{
    const CaptureMode mode = m_state->mode();
    const bool isGame = (mode == CaptureMode::Game);
    const bool isAudio = (mode == CaptureMode::AudioOnly);

    m_railButtons[SettingsPage::General]->setVisible(true);
    m_railButtons[SettingsPage::Fps]->setVisible(isGame);
    m_railButtons[SettingsPage::Video]->setVisible(!isAudio);
    m_railButtons[SettingsPage::Audio]->setVisible(isAudio);
    m_railButtons[SettingsPage::Image]->setVisible(!isAudio);
    m_railButtons[SettingsPage::About]->setVisible(true);

    const SettingsPage cur = m_state->settingsPage();
    const QColor activeColor(0x47, 0xa3, 0xff);
    const QColor idleColor(0x94, 0xa3, 0xb8);

    for (auto it = m_railButtons.cbegin(); it != m_railButtons.cend(); ++it) {
        const bool active = (it.key() == cur);
        QPushButton *btn = it.value();
        if (btn->property("active").toBool() != active) {
            btn->setProperty("active", active);
            btn->style()->unpolish(btn);
            btn->style()->polish(btn);
        }
        btn->setIcon(makeTintedIcon(m_railIcons[it.key()], {18, 18}, active ? activeColor : idleColor));
    }

    if (QWidget *w = m_pages.value(cur)) {
        m_pageStack->setCurrentWidget(w);
    }
}

} // namespace obscam::ui
