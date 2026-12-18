#include "ui/shell/GeneralPage.h"

#include "core/AppState.h"
#include "platform/WindowUtils.h"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace obscam::ui {
namespace {

void addSectionHeader(QVBoxLayout *parent, const QString &title, QWidget *owner)
{
    auto *lbl = new QLabel(title, owner);
    lbl->setObjectName(QStringLiteral("SectionHeading"));
    parent->addWidget(lbl);
    parent->addSpacing(8);
    auto *div = new QFrame(owner);
    div->setObjectName(QStringLiteral("HorizontalDivider"));
    parent->addWidget(div);
    parent->addSpacing(16);
}

} // namespace

GeneralPage::GeneralPage(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 16);
    root->setSpacing(0);

    addSectionHeader(root, QStringLiteral("Options"), this);

    auto *folderLbl = new QLabel(QStringLiteral("Output folder"), this);
    root->addWidget(folderLbl);
    root->addSpacing(6);

    auto *folderRow = new QHBoxLayout();
    folderRow->setSpacing(2);
    m_folderEdit = new QLineEdit(this);
    m_folderEdit->setObjectName(QStringLiteral("OutputFolderField"));
    m_folderEdit->setReadOnly(true);
    m_folderEdit->setFixedHeight(28);
    folderRow->addWidget(m_folderEdit, 1);

    auto *browseBtn = new QPushButton(QStringLiteral("..."), this);
    browseBtn->setObjectName(QStringLiteral("ActionBtn"));
    browseBtn->setFixedSize(40, 28);
    browseBtn->setCursor(Qt::PointingHandCursor);
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const QString chosen = QFileDialog::getExistingDirectory(
            this, QStringLiteral("Select Output Folder"), m_state->settings().general.outputFolder);
        if (!chosen.isEmpty()) {
            m_state->updateSettings([chosen](Settings &s) {
                s.general.outputFolder = QDir::toNativeSeparators(chosen);
            });
        }
    });
    folderRow->addWidget(browseBtn);

    auto *openBtn = new QPushButton(QStringLiteral("Open"), this);
    openBtn->setObjectName(QStringLiteral("ActionBtn"));
    openBtn->setFixedSize(70, 28);
    openBtn->setCursor(Qt::PointingHandCursor);
    connect(openBtn, &QPushButton::clicked, this, [this]() {
        platform::openFolderInExplorer(m_state->settings().general.outputFolder);
    });
    folderRow->addWidget(openBtn);
    root->addLayout(folderRow);

    root->addSpacing(14);
    m_alwaysOnTop = new QCheckBox(QStringLiteral("Obscam window always on top"), this);
    connect(m_alwaysOnTop, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.general.alwaysOnTop = on; });
        }
    });
    root->addWidget(m_alwaysOnTop);

    root->addSpacing(11);
    m_startMinimized = new QCheckBox(QStringLiteral("Start Obscam minimized to tray"), this);
    connect(m_startMinimized, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.general.startMinimizedToTray = on; });
        }
    });
    root->addWidget(m_startMinimized);

    root->addSpacing(8);
    auto *startupRow = new QHBoxLayout();
    m_runOnStartup = new QCheckBox(QStringLiteral("Run Obscam on Windows startup"), this);
    connect(m_runOnStartup, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) {
            m_state->updateSettings([on](Settings &s) { s.general.runOnStartup = on; });
        }
    });
    startupRow->addWidget(m_runOnStartup);
    startupRow->addStretch();

    auto *advBtn = new QPushButton(QStringLiteral("Advanced"), this);
    advBtn->setObjectName(QStringLiteral("ActionBtn"));
    advBtn->setFixedSize(110, 28);
    advBtn->setCursor(Qt::PointingHandCursor);
    connect(advBtn, &QPushButton::clicked, this, &GeneralPage::openAdvancedRequested);
    startupRow->addWidget(advBtn);
    root->addLayout(startupRow);

    root->addSpacing(34);
    addSectionHeader(root, QStringLiteral("Scheduled Recording"), this);

    auto *schedRow = new QHBoxLayout();
    schedRow->setSpacing(2);
    m_scheduleSummary = new QLabel(QStringLiteral("There are no scheduled recordings."), this);
    m_scheduleSummary->setObjectName(QStringLiteral("SummaryBox"));
    m_scheduleSummary->setFixedHeight(28);
    schedRow->addWidget(m_scheduleSummary, 1);

    auto *schedBtn = new QPushButton(QStringLiteral("Settings"), this);
    schedBtn->setObjectName(QStringLiteral("ActionBtn"));
    schedBtn->setFixedSize(110, 28);
    schedBtn->setCursor(Qt::PointingHandCursor);
    connect(schedBtn, &QPushButton::clicked, this, &GeneralPage::openScheduleRequested);
    schedRow->addWidget(schedBtn);
    root->addLayout(schedRow);

    root->addSpacing(30);
    addSectionHeader(root, QStringLiteral("Auto Complete Recording"), this);

    auto *acRow = new QHBoxLayout();
    acRow->setSpacing(2);
    m_autoCompleteSummary = new QLabel(QStringLiteral("Disable"), this);
    m_autoCompleteSummary->setObjectName(QStringLiteral("SummaryBox"));
    m_autoCompleteSummary->setFixedHeight(28);
    acRow->addWidget(m_autoCompleteSummary, 1);

    auto *acBtn = new QPushButton(QStringLiteral("Settings"), this);
    acBtn->setObjectName(QStringLiteral("ActionBtn"));
    acBtn->setFixedSize(110, 28);
    acBtn->setCursor(Qt::PointingHandCursor);
    connect(acBtn, &QPushButton::clicked, this, &GeneralPage::openAutoCompleteRequested);
    acRow->addWidget(acBtn);
    root->addLayout(acRow);

    root->addStretch();

    connect(m_state, &AppState::settingsChanged, this, &GeneralPage::refreshFromState);
    refreshFromState();
}

void GeneralPage::setScheduleSummary(const QString &text)
{
    if (m_scheduleSummary) {
        m_scheduleSummary->setText(text.isEmpty() ? QStringLiteral("There are no scheduled recordings.") : text);
    }
}

void GeneralPage::refreshFromState()
{
    m_syncing = true;
    const Settings &s = m_state->settings();
    m_folderEdit->setText(s.general.outputFolder);
    m_alwaysOnTop->setChecked(s.general.alwaysOnTop);
    m_startMinimized->setChecked(s.general.startMinimizedToTray);
    m_runOnStartup->setChecked(s.general.runOnStartup);
    m_autoCompleteSummary->setText(s.autoComplete.summaryText());
    m_syncing = false;
}

} // namespace obscam::ui
