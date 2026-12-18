#include "ui/dialogs/ScheduleListDialog.h"

#include "platform/WindowUtils.h"
#include "services/ScheduleManager.h"
#include "ui/dialogs/ScheduleEditorDialog.h"
#include "ui/theme/IconProvider.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {
namespace {

QString formatDur(int totalSec)
{
    const int s = qMax(0, totalSec);
    return QStringLiteral("%1:%2:%3")
        .arg(s / 3600, 2, 10, QLatin1Char('0'))
        .arg((s % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString formatStartCol(const ScheduleEntry &e)
{
    if (e.recurrence == ScheduleRecurrence::Daily) {
        return QCoreApplication::translate("Obscam", "Daily %1")
            .arg(e.startDateTime.time().toString(QStringLiteral("HH:mm:ss")));
    }
    if (e.recurrence == ScheduleRecurrence::Weekly) {
        const QString shortDays[7] = {
            QCoreApplication::translate("Obscam", "Sun"),
            QCoreApplication::translate("Obscam", "Mon"),
            QCoreApplication::translate("Obscam", "Tue"),
            QCoreApplication::translate("Obscam", "Wed"),
            QCoreApplication::translate("Obscam", "Thu"),
            QCoreApplication::translate("Obscam", "Fri"),
            QCoreApplication::translate("Obscam", "Sat"),
        };
        QStringList days;
        for (int i = 0; i < 7; ++i) {
            if (e.weekdayMask & (1 << i)) days << shortDays[i];
        }
        return QStringLiteral("%1 %2").arg(days.join(QLatin1Char(',')),
                                           e.startDateTime.time().toString(QStringLiteral("HH:mm:ss")));
    }
    return e.startDateTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

QString formatEndCol(const ScheduleEntry &e)
{
    if (e.recurrence == ScheduleRecurrence::OneTime) {
        const QDateTime endDt = e.useDuration ? e.startDateTime.addSecs(e.durationSeconds) : e.endDateTime;
        return endDt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    const QTime endT = e.useDuration ? e.startDateTime.time().addSecs(e.durationSeconds) : e.endDateTime.time();
    return endT.toString(QStringLiteral("HH:mm:ss"));
}

} // namespace

ScheduleListDialog::ScheduleListDialog(ScheduleManager *manager, const QRect &defaultRegionRect, QWidget *parent)
    : QDialog(nullptr)
    , m_manager(manager)
    , m_defaultRegionRect(defaultRegionRect)
{
    setWindowTitle(tr("Scheduled Recording List"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (parent && platform::isWindowAlwaysOnTop(parent)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    resize(797, 430);
    setMinimumSize(640, 340);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 14, 14, 12);
    root->setSpacing(12);

    auto *hdr = new QHBoxLayout();
    hdr->setSpacing(12);
    auto *iconLbl = new QLabel(this);
    iconLbl->setPixmap(makeTintedIcon(QStringLiteral("clock"), {30, 30}, QColor(0x2d, 0x7b, 0xe5)).pixmap(30, 30));
    iconLbl->setFixedSize(32, 32);
    hdr->addWidget(iconLbl);
    auto *desc = new QLabel(
        tr("Schedule a time to start recording automatically. (This function is available while Obscam is running.)"),
        this);
    desc->setWordWrap(true);
    hdr->addWidget(desc, 1);
    root->addLayout(hdr);

    m_tree = new QTreeWidget(this);
    m_tree->setRootIsDecorated(false);
    m_tree->setAlternatingRowColors(true);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setUniformRowHeights(true);
    m_tree->setHeaderLabels({
        tr("Name"),
        tr("Status"),
        tr("Start time"),
        tr("End time"),
        tr("Duration"),
        tr("Target"),
        tr("After recording"),
    });
    m_tree->header()->setStretchLastSection(true);
    m_tree->setColumnWidth(0, 110);
    m_tree->setColumnWidth(1, 78);
    m_tree->setColumnWidth(2, 140);
    m_tree->setColumnWidth(3, 140);
    m_tree->setColumnWidth(4, 78);
    m_tree->setColumnWidth(5, 112);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &ScheduleListDialog::refreshButtons);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *, int) { onEdit(); });
    root->addWidget(m_tree, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    m_addBtn = new QPushButton(tr("Add"), this);
    m_editBtn = new QPushButton(tr("Edit"), this);
    m_deleteBtn = new QPushButton(tr("Delete"), this);
    m_copyBtn = new QPushButton(tr("Copy"), this);
    auto *closeBtn = new QPushButton(tr("Close"), this);
    for (QPushButton *b : {m_addBtn, m_editBtn, m_deleteBtn, m_copyBtn, closeBtn}) {
        b->setFixedSize(108, 28);
    }
    connect(m_addBtn, &QPushButton::clicked, this, &ScheduleListDialog::onAdd);
    connect(m_editBtn, &QPushButton::clicked, this, &ScheduleListDialog::onEdit);
    connect(m_deleteBtn, &QPushButton::clicked, this, &ScheduleListDialog::onDelete);
    connect(m_copyBtn, &QPushButton::clicked, this, &ScheduleListDialog::onCopy);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    btnRow->addWidget(m_addBtn);
    btnRow->addWidget(m_editBtn);
    btnRow->addWidget(m_deleteBtn);
    btnRow->addWidget(m_copyBtn);
    btnRow->addStretch();
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    if (m_manager) {
        connect(m_manager, &ScheduleManager::schedulesChanged, this, &ScheduleListDialog::refreshList);
    }

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(5000);
    connect(m_refreshTimer, &QTimer::timeout, this, &ScheduleListDialog::refreshList);
    m_refreshTimer->start();

    refreshList();
    m_addBtn->setFocus();

    if (parent) {
        if (!windowHandle()) winId();
        if (windowHandle() && parent->windowHandle()) {
            windowHandle()->setTransientParent(parent->windowHandle());
        }
        move(parent->frameGeometry().center().x() - width() / 2,
             parent->frameGeometry().center().y() - height() / 2);
    }
}

QString ScheduleListDialog::selectedId() const
{
    QTreeWidgetItem *it = m_tree ? m_tree->currentItem() : nullptr;
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

void ScheduleListDialog::refreshList()
{
    const QString prevId = selectedId();
    m_tree->clear();
    if (!m_manager) {
        refreshButtons();
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    QTreeWidgetItem *toSelect = nullptr;
    for (const ScheduleEntry &e : m_manager->entries()) {
        auto *it = new QTreeWidgetItem(m_tree);
        it->setData(0, Qt::UserRole, e.id);
        it->setText(0, e.name);
        it->setText(1, m_manager->statusTextFor(e, now));
        it->setText(2, formatStartCol(e));
        it->setText(3, formatEndCol(e));
        it->setText(4, formatDur(ScheduleManager::resolvedDurationSeconds(e)));
        it->setText(5, ScheduleManager::formatTargetSummary(e));
        it->setText(6, ScheduleManager::formatAfterAction(e.afterAction));
        if (e.id == prevId) {
            toSelect = it;
        }
    }
    if (toSelect) {
        m_tree->setCurrentItem(toSelect);
    }
    refreshButtons();
}

void ScheduleListDialog::refreshButtons()
{
    const bool hasSel = !selectedId().isEmpty();
    m_editBtn->setEnabled(hasSel);
    m_deleteBtn->setEnabled(hasSel);
    m_copyBtn->setEnabled(hasSel);
}

void ScheduleListDialog::onAdd()
{
    if (!m_manager) return;
    ScheduleEntry draft;
    draft.name = m_manager->nextAutoName();
    draft.active = true;
    draft.recurrence = ScheduleRecurrence::OneTime;
    const QDateTime now = QDateTime::currentDateTime();
    draft.startDateTime = QDateTime(now.date(), QTime(now.time().hour(), now.time().minute(), now.time().second()));
    draft.endDateTime = draft.startDateTime.addSecs(3600);
    draft.targetType = ScheduleTargetType::Fullscreen;
    draft.displayIndex = 0;
    if (m_defaultRegionRect.isValid() && m_defaultRegionRect.width() >= 16 && m_defaultRegionRect.height() >= 16) {
        draft.regionRect = m_defaultRegionRect;
    }

    ScheduleEditorDialog dlg(draft, true, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_manager->addEntry(dlg.resultEntry());
    } else if (m_tree->topLevelItemCount() == 0) {
        m_addBtn->setFocus();
    }
}

void ScheduleListDialog::onEdit()
{
    const QString id = selectedId();
    if (!m_manager || id.isEmpty()) return;
    for (const ScheduleEntry &e : m_manager->entries()) {
        if (e.id == id) {
            ScheduleEditorDialog dlg(e, false, this);
            if (dlg.exec() == QDialog::Accepted) {
                m_manager->updateEntry(dlg.resultEntry());
            }
            return;
        }
    }
}

void ScheduleListDialog::onDelete()
{
    const QString id = selectedId();
    if (!m_manager || id.isEmpty()) return;
    m_manager->removeEntry(id);
}

void ScheduleListDialog::onCopy()
{
    const QString id = selectedId();
    if (!m_manager || id.isEmpty()) return;
    const ScheduleEntry copy = m_manager->copyEntry(id);
    if (!copy.id.isEmpty()) {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            if (m_tree->topLevelItem(i)->data(0, Qt::UserRole).toString() == copy.id) {
                m_tree->setCurrentItem(m_tree->topLevelItem(i));
                break;
            }
        }
    }
}

} // namespace obscam::ui
