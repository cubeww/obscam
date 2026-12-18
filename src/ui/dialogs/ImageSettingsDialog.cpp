#include "ui/dialogs/ImageSettingsDialog.h"

#include "platform/WindowUtils.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

ImageSettingsDialog::ImageSettingsDialog(const ImageSettings &current, QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(current)
{
    setWindowTitle(QStringLiteral("Image capture settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    auto *tabs = new QTabWidget(this);
    auto *logoTab = new QWidget(tabs);
    auto *tl = new QVBoxLayout(logoTab);
    tl->setContentsMargins(16, 16, 16, 16);
    tl->setSpacing(12);

    m_enableCheck = new QCheckBox(QStringLiteral("Add logo to image"), logoTab);
    m_enableCheck->setChecked(m_draft.addLogoOverlay);
    tl->addWidget(m_enableCheck);

    m_settingsBox = new QGroupBox(QStringLiteral("Settings"), logoTab);
    auto *g = new QGridLayout(m_settingsBox);
    g->setContentsMargins(16, 16, 16, 16);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(12);
    g->setColumnMinimumWidth(0, 68);
    g->setColumnStretch(1, 1);

    auto rightLbl = [&](const QString &t) {
        auto *l = new QLabel(t, m_settingsBox);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return l;
    };

    g->addWidget(rightLbl(QStringLiteral("Image:")), 0, 0);
    auto *pathRow = new QHBoxLayout();
    pathRow->setSpacing(6);
    m_pathEdit = new QLineEdit(m_draft.logo.imagePath, m_settingsBox);
    m_pathEdit->setReadOnly(true);
    m_pathEdit->setPlaceholderText(QStringLiteral("Select a PNG, JPG, or BMP image..."));
    auto *browseBtn = new QPushButton(QStringLiteral("..."), m_settingsBox);
    browseBtn->setFixedWidth(36);
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const QString startDir = m_pathEdit->text().isEmpty()
                                     ? QDir::homePath()
                                     : QFileInfo(m_pathEdit->text()).absolutePath();
        const QString file = QFileDialog::getOpenFileName(
            this, QStringLiteral("Select Logo Image"), startDir,
            QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp)"));
        if (!file.isEmpty()) {
            m_pathEdit->setText(QDir::toNativeSeparators(file));
        }
    });
    pathRow->addWidget(m_pathEdit, 1);
    pathRow->addWidget(browseBtn);
    g->addLayout(pathRow, 0, 1);

    g->addWidget(rightLbl(QStringLiteral("Opacity:")), 1, 0);
    auto *opRow = new QHBoxLayout();
    opRow->setSpacing(6);
    m_opacitySpin = new QSpinBox(m_settingsBox);
    m_opacitySpin->setRange(0, 100);
    m_opacitySpin->setValue(qBound(0, m_draft.logo.opacityPct, 100));
    m_opacitySpin->setFixedWidth(92);
    opRow->addWidget(m_opacitySpin);
    opRow->addWidget(new QLabel(QStringLiteral("%"), m_settingsBox));
    opRow->addStretch();
    g->addLayout(opRow, 1, 1);

    auto *posLbl = rightLbl(QStringLiteral("Position:"));
    posLbl->setAlignment(Qt::AlignRight | Qt::AlignTop);
    posLbl->setContentsMargins(0, 4, 0, 0);
    g->addWidget(posLbl, 2, 0);

    auto *posAndMargins = new QHBoxLayout();
    posAndMargins->setSpacing(18);

    auto *posGrid = new QGridLayout();
    posGrid->setHorizontalSpacing(10);
    posGrid->setVerticalSpacing(10);
    auto *posGroup = new QButtonGroup(m_settingsBox);
    const int curPos = qBound(0, m_draft.logo.positionIndex, 8);
    for (int i = 0; i < 9; ++i) {
        auto *r = new QRadioButton(m_settingsBox);
        r->setChecked(i == curPos);
        posGroup->addButton(r, i);
        posGrid->addWidget(r, i / 3, i % 3);
        m_posRadios[static_cast<size_t>(i)] = r;
    }
    posAndMargins->addLayout(posGrid);

    auto *mg = new QGridLayout();
    mg->setHorizontalSpacing(8);
    mg->setVerticalSpacing(10);
    mg->addWidget(rightLbl(QStringLiteral("Left/R Margins:")), 0, 0);
    m_marginXSpin = new QSpinBox(m_settingsBox);
    m_marginXSpin->setRange(0, 50);
    m_marginXSpin->setValue(qBound(0, m_draft.logo.marginXPct, 50));
    m_marginXSpin->setFixedWidth(92);
    mg->addWidget(m_marginXSpin, 0, 1);
    mg->addWidget(new QLabel(QStringLiteral("%"), m_settingsBox), 0, 2);

    mg->addWidget(rightLbl(QStringLiteral("Top/B Margins:")), 1, 0);
    m_marginYSpin = new QSpinBox(m_settingsBox);
    m_marginYSpin->setRange(0, 50);
    m_marginYSpin->setValue(qBound(0, m_draft.logo.marginYPct, 50));
    m_marginYSpin->setFixedWidth(92);
    mg->addWidget(m_marginYSpin, 1, 1);
    mg->addWidget(new QLabel(QStringLiteral("%"), m_settingsBox), 1, 2);
    mg->setRowStretch(2, 1);
    posAndMargins->addLayout(mg);
    posAndMargins->addStretch();
    g->addLayout(posAndMargins, 2, 1);

    tl->addWidget(m_settingsBox);
    tl->addStretch();

    m_settingsBox->setEnabled(m_enableCheck->isChecked());
    connect(m_enableCheck, &QCheckBox::toggled, m_settingsBox, &QWidget::setEnabled);

    tabs->addTab(logoTab, QStringLiteral("Logo"));
    root->addWidget(tabs, 1);

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setDefault(true);
    okBtn->setFixedSize(92, 26);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(92, 26);
    connect(okBtn, &QPushButton::clicked, this, [this, posGroup]() {
        m_draft.addLogoOverlay = m_enableCheck->isChecked();
        m_draft.logo.imagePath = m_pathEdit->text().trimmed();
        m_draft.logo.opacityPct = m_opacitySpin->value();
        m_draft.logo.positionIndex = qBound(0, posGroup->checkedId(), 8);
        m_draft.logo.marginXPct = m_marginXSpin->value();
        m_draft.logo.marginYPct = m_marginYSpin->value();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    adjustSize();
    setFixedSize(qMax(528, width()), qMax(360, height()));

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
