#include "ui/dialogs/PresetManagerDialog.h"

#include "core/FormatPresets.h"
#include "platform/WindowUtils.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWindow>
#include <utility>

namespace obscam::ui {

bool PresetManagerDialog::promptPresetName(const QString &title,
                                           const QString &prompt,
                                           const QString &initial,
                                           const QVector<UserFormatPreset> &existing,
                                           int ignoreIndex,
                                           QWidget *centerOver,
                                           QString *outName)
{
    QDialog dlg(nullptr);
    dlg.setWindowTitle(title);
    dlg.setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    dlg.setWindowModality(Qt::ApplicationModal);
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        dlg.setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    auto *lbl = new QLabel(prompt, &dlg);
    lbl->setWordWrap(true);
    root->addWidget(lbl);

    auto *edit = new QLineEdit(initial, &dlg);
    edit->setMaxLength(80);
    root->addWidget(edit);

    auto *errLbl = new QLabel(&dlg);
    errLbl->setStyleSheet(QStringLiteral("color: #b91c1c; font-size: 11px;"));
    errLbl->setVisible(false);
    root->addWidget(errLbl);

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), &dlg);
    okBtn->setDefault(true);
    okBtn->setFixedSize(88, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setFixedSize(88, 26);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    auto validate = [&]() {
        const QString norm = FormatPresets::normalizeName(edit->text());
        if (norm.isEmpty()) {
            okBtn->setEnabled(false);
            if (!edit->text().isEmpty()) {
                errLbl->setText(QStringLiteral("Preset name cannot be blank or whitespace only."));
                errLbl->setVisible(true);
            } else {
                errLbl->setVisible(false);
            }
            return;
        }
        if (FormatPresets::hasDuplicateName(existing, norm, ignoreIndex)) {
            okBtn->setEnabled(false);
            errLbl->setText(QStringLiteral("A preset with this name already exists."));
            errLbl->setVisible(true);
            return;
        }
        errLbl->setVisible(false);
        okBtn->setEnabled(true);
    };

    QObject::connect(edit, &QLineEdit::textChanged, &dlg, validate);
    QObject::connect(okBtn, &QPushButton::clicked, &dlg, [&]() {
        const QString norm = FormatPresets::normalizeName(edit->text());
        if (!norm.isEmpty() && !FormatPresets::hasDuplicateName(existing, norm, ignoreIndex)) {
            if (outName) {
                *outName = norm;
            }
            dlg.accept();
        }
    });
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    validate();
    dlg.setFixedWidth(404);
    dlg.adjustSize();
    dlg.setFixedSize(dlg.width(), qMax(160, dlg.height() + 14));

    if (centerOver) {
        if (!dlg.windowHandle()) dlg.winId();
        if (dlg.windowHandle() && centerOver->windowHandle()) {
            dlg.windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        dlg.move(centerOver->frameGeometry().center().x() - dlg.width() / 2,
                 centerOver->frameGeometry().center().y() - dlg.height() / 2);
    }

    edit->setFocus();
    edit->selectAll();
    return dlg.exec() == QDialog::Accepted;
}

PresetManagerDialog::PresetManagerDialog(const QVector<UserFormatPreset> &presets,
                                         const VideoFormatSettings &currentFormat,
                                         QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(presets)
    , m_currentFormat(currentFormat)
{
    setWindowTitle(QStringLiteral("Edit Presets"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(390, 296);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    m_list = new QListWidget(this);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { updateButtonStates(); });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) { onRename(); });
    root->addWidget(m_list, 1);

    auto *col = new QVBoxLayout();
    col->setSpacing(6);
    auto makeBtn = [&](const QString &text) {
        auto *b = new QPushButton(text, this);
        b->setFixedSize(104, 27);
        return b;
    };

    m_addBtn = makeBtn(QStringLiteral("Add"));
    m_deleteBtn = makeBtn(QStringLiteral("Delete"));
    m_renameBtn = makeBtn(QStringLiteral("Rename"));
    m_upBtn = makeBtn(QStringLiteral("Up"));
    m_downBtn = makeBtn(QStringLiteral("Down"));
    auto *okBtn = makeBtn(QStringLiteral("OK"));
    okBtn->setDefault(true);
    auto *cancelBtn = makeBtn(QStringLiteral("Cancel"));

    connect(m_addBtn, &QPushButton::clicked, this, &PresetManagerDialog::onAdd);
    connect(m_deleteBtn, &QPushButton::clicked, this, &PresetManagerDialog::onDelete);
    connect(m_renameBtn, &QPushButton::clicked, this, &PresetManagerDialog::onRename);
    connect(m_upBtn, &QPushButton::clicked, this, [this]() { onMove(-1); });
    connect(m_downBtn, &QPushButton::clicked, this, [this]() { onMove(1); });
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    col->addWidget(m_addBtn);
    col->addWidget(m_deleteBtn);
    col->addWidget(m_renameBtn);
    col->addSpacing(12);
    col->addWidget(m_upBtn);
    col->addWidget(m_downBtn);
    col->addStretch();
    col->addWidget(okBtn);
    col->addWidget(cancelBtn);
    root->addLayout(col);

    rebuildList(m_draft.isEmpty() ? -1 : 0);

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

void PresetManagerDialog::rebuildList(int selectRow)
{
    m_list->clear();
    for (const UserFormatPreset &up : m_draft) {
        auto *item = new QListWidgetItem(up.name, m_list);
        item->setToolTip(QStringLiteral("%1 — %2 / %3")
                             .arg(up.format.containerLabel(),
                                  up.format.videoSummaryLine1(),
                                  up.format.videoSummaryLine2()));
    }
    if (selectRow >= 0 && selectRow < m_list->count()) {
        m_list->setCurrentRow(selectRow);
    }
    updateButtonStates();
}

void PresetManagerDialog::updateButtonStates()
{
    const int row = m_list->currentRow();
    const bool hasSel = (row >= 0 && row < m_draft.size());
    m_deleteBtn->setEnabled(hasSel);
    m_renameBtn->setEnabled(hasSel);
    m_upBtn->setEnabled(hasSel && row > 0);
    m_downBtn->setEnabled(hasSel && row < m_draft.size() - 1);
}

void PresetManagerDialog::onAdd()
{
    QString name;
    if (promptPresetName(QStringLiteral("Add a New Preset"),
                         QStringLiteral("You can save the current format settings as a new preset.\n"
                                        "Enter a name for the new preset."),
                         QString(), m_draft, -1, this, &name)) {
        m_draft.push_back(UserFormatPreset{name, m_currentFormat});
        rebuildList(m_draft.size() - 1);
    }
    m_addBtn->setFocus();
}

void PresetManagerDialog::onDelete()
{
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_draft.size()) {
        return;
    }
    m_draft.removeAt(row);
    const int next = m_draft.isEmpty() ? -1 : qMin(row, m_draft.size() - 1);
    rebuildList(next);
}

void PresetManagerDialog::onRename()
{
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_draft.size()) {
        return;
    }
    QString name;
    if (promptPresetName(QStringLiteral("Rename Preset"),
                         QStringLiteral("Enter a new name for the selected preset."),
                         m_draft[row].name, m_draft, row, this, &name)) {
        m_draft[row].name = name;
        rebuildList(row);
    }
}

void PresetManagerDialog::onMove(int delta)
{
    const int row = m_list->currentRow();
    const int target = row + delta;
    if (row < 0 || target < 0 || row >= m_draft.size() || target >= m_draft.size()) {
        return;
    }
    m_draft.swapItemsAt(row, target);
    rebuildList(target);
}

} // namespace obscam::ui
