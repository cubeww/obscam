#include "ui/dialogs/FpsModeDialog.h"

#include "platform/WindowUtils.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

FpsModeDialog::FpsModeDialog(bool preferCfr, QWidget *centerOver)
    : QDialog(nullptr)
    , m_preferCfr(preferCfr)
{
    setWindowTitle(QStringLiteral("FPS Settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    auto *box = new QGroupBox(QStringLiteral("Frame Rate Mode"), this);
    auto *bl = new QVBoxLayout(box);
    bl->setContentsMargins(16, 14, 16, 14);
    bl->setSpacing(8);

    m_vfrRadio = new QRadioButton(QStringLiteral("Use VFR - Variable Frame Rate"), box);
    m_cfrRadio = new QRadioButton(QStringLiteral("Prefer CFR - Constant Frame Rate (Recommended)"), box);
    m_cfrRadio->setChecked(m_preferCfr);
    m_vfrRadio->setChecked(!m_preferCfr);

    auto *note = new QLabel(
        QStringLiteral("Obscam captures on a fixed compositor cadence (CFR). "
                       "VFR is stored as a preference; duplicate frames may be skipped when supported."),
        box);
    note->setWordWrap(true);
    note->setContentsMargins(20, 0, 0, 0);
    note->setStyleSheet(QStringLiteral("color: #4b5563;"));

    bl->addWidget(m_vfrRadio);
    bl->addWidget(m_cfrRadio);
    bl->addWidget(note);
    root->addWidget(box);

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(92, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(92, 26);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        m_preferCfr = m_cfrRadio->isChecked();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    setFixedWidth(410);
    adjustSize();
    setFixedSize(width(), qMax(205, height()));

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
