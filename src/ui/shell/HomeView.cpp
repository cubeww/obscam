#include "ui/shell/HomeView.h"

#include "core/AppState.h"
#include "services/LibraryIndex.h"
#include "ui/shell/GetStartedView.h"
#include "ui/shell/LibraryView.h"
#include "ui/shell/ModeDetailView.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>

namespace obscam::ui {

HomeView::HomeView(AppState *state, LibraryIndex *libraryIndex, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
    , m_libraryIndex(libraryIndex)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 0);
    root->setSpacing(0);

    // Centered home sub-tabs (AI Studio omitted per project scope).
    auto *tabRow = new QHBoxLayout();
    tabRow->setSpacing(0);
    tabRow->addStretch();

    struct TabDef {
        HomeTab tab;
        const char *label;
    };
    const TabDef defs[] = {
        {HomeTab::GetStarted, "Get Started"},
        {HomeTab::Videos, "Videos"},
        {HomeTab::Audios, "Audios"},
        {HomeTab::Images, "Images"},
    };
    for (int i = 0; i < 4; ++i) {
        auto *btn = new QPushButton(QString::fromLatin1(defs[i].label), this);
        btn->setObjectName(QStringLiteral("HomeTabBtn"));
        btn->setCursor(Qt::PointingHandCursor);
        const HomeTab tab = defs[i].tab;
        connect(btn, &QPushButton::clicked, this, [this, tab]() {
            m_state->setHomeTab(tab);
        });
        tabRow->addWidget(btn);
        m_tabButtons.insert(tab, btn);
        if (i < 3) {
            auto *sep = new QLabel(QStringLiteral("|"), this);
            sep->setObjectName(QStringLiteral("HomeTabSep"));
            tabRow->addWidget(sep);
        }
    }
    tabRow->addStretch();
    root->addLayout(tabRow);
    root->addSpacing(12);

    m_tabStack = new QStackedWidget(this);

    m_startStack = new QStackedWidget(this);
    auto *getStarted = new GetStartedView(m_state, this);
    connect(getStarted, &GetStartedView::openPlayerRequested, this, &HomeView::openPlayerRequested);
    connect(getStarted, &GetStartedView::openAdvancedRequested, this, &HomeView::openAdvancedRequested);
    connect(getStarted, &GetStartedView::openRecordSettingsRequested, this, &HomeView::openRecordSettingsRequested);
    connect(getStarted, &GetStartedView::openFormatSettingsRequested, this, &HomeView::openFormatSettingsRequested);
    connect(getStarted, &GetStartedView::openScheduleRequested, this, &HomeView::openScheduleRequested);

    auto *modeDetail = new ModeDetailView(m_state, this);
    connect(modeDetail, &ModeDetailView::startStopRequested, this, &HomeView::startStopRequested);
    connect(modeDetail, &ModeDetailView::selectAreaRequested, this, &HomeView::selectAreaRequested);
    connect(modeDetail, &ModeDetailView::pickWindowRequested, this, &HomeView::pickWindowRequested);
    connect(modeDetail, &ModeDetailView::windowSelectedByHandle, this, &HomeView::windowSelectedByHandle);
    connect(modeDetail, &ModeDetailView::showRegionFrameRequested, this, &HomeView::showRegionFrameRequested);
    connect(modeDetail, &ModeDetailView::showRegionToolbarRequested, this, &HomeView::showRegionToolbarRequested);
    connect(modeDetail, &ModeDetailView::openRecordSettingsRequested, this, &HomeView::openRecordSettingsRequested);
    connect(modeDetail, &ModeDetailView::openFormatSettingsRequested, this, &HomeView::openFormatSettingsRequested);

    m_startStack->addWidget(getStarted); // 0: mode == None
    m_startStack->addWidget(modeDetail); // 1: mode != None

    m_tabStack->addWidget(m_startStack);
    auto addLibrary = [&](MediaKind kind) {
        auto *view = new LibraryView(kind, m_state, m_libraryIndex, this);
        connect(view, &LibraryView::playFileRequested, this, &HomeView::playMediaRequested);
        connect(view, &LibraryView::editFileRequested, this, &HomeView::editMediaRequested);
        m_tabStack->addWidget(view);
    };
    addLibrary(MediaKind::Video);
    addLibrary(MediaKind::Audio);
    addLibrary(MediaKind::Image);

    root->addWidget(m_tabStack, 1);

    connect(m_state, &AppState::homeTabChanged, this, &HomeView::refreshFromState);
    connect(m_state, &AppState::modeChanged, this, &HomeView::refreshFromState);
    refreshFromState();
}

void HomeView::refreshFromState()
{
    const HomeTab cur = m_state->homeTab();
    for (auto it = m_tabButtons.cbegin(); it != m_tabButtons.cend(); ++it) {
        const bool active = (it.key() == cur);
        QPushButton *btn = it.value();
        if (btn->property("active").toBool() != active) {
            btn->setProperty("active", active);
            btn->style()->unpolish(btn);
            btn->style()->polish(btn);
        }
    }

    switch (cur) {
    case HomeTab::GetStarted:
        m_tabStack->setCurrentIndex(0);
        break;
    case HomeTab::Videos:
        m_tabStack->setCurrentIndex(1);
        if (m_libraryIndex) {
            m_libraryIndex->setActiveKind(MediaKind::Video);
            m_libraryIndex->refreshNow(false);
        }
        break;
    case HomeTab::Audios:
        m_tabStack->setCurrentIndex(2);
        if (m_libraryIndex) {
            m_libraryIndex->setActiveKind(MediaKind::Audio);
            m_libraryIndex->refreshNow(false);
        }
        break;
    case HomeTab::Images:
        m_tabStack->setCurrentIndex(3);
        if (m_libraryIndex) {
            m_libraryIndex->setActiveKind(MediaKind::Image);
            m_libraryIndex->refreshNow(false);
        }
        break;
    }

    m_startStack->setCurrentIndex(m_state->mode() == CaptureMode::None ? 0 : 1);
}

} // namespace obscam::ui
