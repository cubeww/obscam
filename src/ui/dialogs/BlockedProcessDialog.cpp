#include "ui/dialogs/BlockedProcessDialog.h"

#include "platform/WindowUtils.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

BlockedProcessDialog::BlockedProcessDialog(const QStringList &processes, QWidget *centerOver)
    : QDialog(nullptr)
    , m_result(processes)
{
    setWindowTitle(QStringLiteral("Blocked process list"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(360, 360);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    root->addWidget(new QLabel(QStringLiteral("The following processes are not allowed to hook."), this));

    root->addSpacing(4);
    root->addWidget(new QLabel(QStringLiteral("Example:"), this));

    auto *example = new QPlainTextEdit(this);
    example->setReadOnly(true);
    example->setPlainText(QStringLiteral("iexplore.exe\nchrome.exe\n..."));
    example->setFixedHeight(64);
    example->setFocusPolicy(Qt::NoFocus);
    example->setStyleSheet(QStringLiteral("background-color: #f3f4f6; color: #374151;"));
    root->addWidget(example);

    m_editor = new QPlainTextEdit(this);
    m_editor->setPlainText(m_result.join(QLatin1Char('\n')));
    m_editor->setPlaceholderText(QStringLiteral("Enter one executable name per line..."));
    root->addWidget(m_editor, 1);

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(88, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(88, 26);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        QStringList cleaned;
        const QStringList lines = m_editor->toPlainText().split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            const QString proc = line.trimmed();
            if (!proc.isEmpty() && !cleaned.contains(proc, Qt::CaseInsensitive)) {
                cleaned.append(proc);
            }
        }
        m_result = cleaned;
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

} // namespace obscam::ui
