#include "ui/dialogs/CustomSizeDialog.h"

#include "platform/WindowUtils.h"

#include <QCheckBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWindow>
#include <QtMath>

namespace obscam::ui {

CustomSizeDialog::CustomSizeDialog(const QSize &initialSize, const QString &title, QWidget *centerOver)
    : QDialog(nullptr)
    , m_initial(initialSize.isValid() ? initialSize : QSize(1280, 720))
    , m_result(m_initial)
{
    setWindowTitle(title);
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    auto *box = new QGroupBox(QStringLiteral("Size"), this);
    auto *bl = new QVBoxLayout(box);
    bl->setContentsMargins(14, 14, 14, 14);
    bl->setSpacing(10);

    auto *row = new QHBoxLayout();
    row->setSpacing(8);
    row->addWidget(new QLabel(QStringLiteral("Width"), box));
    m_widthEdit = new QLineEdit(QString::number(qMax(16, m_initial.width())), box);
    m_widthEdit->setValidator(new QIntValidator(1, 16384, m_widthEdit));
    m_widthEdit->setAlignment(Qt::AlignCenter);
    m_widthEdit->setFixedWidth(84);
    row->addWidget(m_widthEdit);

    row->addWidget(new QLabel(QStringLiteral("×"), box));
    row->addWidget(new QLabel(QStringLiteral("Height"), box));
    m_heightEdit = new QLineEdit(QString::number(qMax(16, m_initial.height())), box);
    m_heightEdit->setValidator(new QIntValidator(1, 16384, m_heightEdit));
    m_heightEdit->setAlignment(Qt::AlignCenter);
    m_heightEdit->setFixedWidth(84);
    row->addWidget(m_heightEdit);
    bl->addLayout(row);

    m_keepAspectCheck = new QCheckBox(QStringLiteral("Keep aspect ratio"), box);
    bl->addWidget(m_keepAspectCheck);
    root->addWidget(box);

    connect(m_widthEdit, &QLineEdit::textEdited, this, [this](const QString &txt) {
        if (m_syncing || !m_keepAspectCheck->isChecked() || m_initial.width() <= 0) {
            return;
        }
        bool ok = false;
        const int w = txt.toInt(&ok);
        if (ok && w > 0) {
            m_syncing = true;
            const int h = qBound(1, qRound(static_cast<double>(w) * m_initial.height() / m_initial.width()), 16384);
            m_heightEdit->setText(QString::number(h));
            m_syncing = false;
        }
    });
    connect(m_heightEdit, &QLineEdit::textEdited, this, [this](const QString &txt) {
        if (m_syncing || !m_keepAspectCheck->isChecked() || m_initial.height() <= 0) {
            return;
        }
        bool ok = false;
        const int h = txt.toInt(&ok);
        if (ok && h > 0) {
            m_syncing = true;
            const int w = qBound(1, qRound(static_cast<double>(h) * m_initial.width() / m_initial.height()), 16384);
            m_widthEdit->setText(QString::number(w));
            m_syncing = false;
        }
    });

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(84, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(84, 26);
    connect(okBtn, &QPushButton::clicked, this, &CustomSizeDialog::onAccept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    setFixedSize(sizeHint().expandedTo(QSize(316, 152)));

    if (centerOver) {
        if (!windowHandle()) {
            winId();
        }
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
    m_widthEdit->selectAll();
    m_widthEdit->setFocus();
}

void CustomSizeDialog::onAccept()
{
    bool okW = false;
    bool okH = false;
    const int w = m_widthEdit->text().trimmed().toInt(&okW);
    const int h = m_heightEdit->text().trimmed().toInt(&okH);
    if (!okW || !okH || w < 16 || h < 16 || w > 16384 || h > 16384) {
        QMessageBox::warning(this, QStringLiteral("Invalid size"),
                             QStringLiteral("Please enter a valid width and height between 16 and 16384 pixels."));
        return;
    }
    m_result = QSize(w, h);
    accept();
}

} // namespace obscam::ui
