#include "ui/dialogs/ThresholdDialogs.h"

#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace obscam::ui {

MaxTimeDialog::MaxTimeDialog(int totalSeconds, QWidget *parent)
    : QDialog(parent)
    , m_totalSeconds(qBound(1, totalSeconds, 359999))
{
    setWindowTitle(QStringLiteral("Max recording time"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setFixedSize(301, 165);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 12);
    root->setSpacing(12);

    auto *box = new QGroupBox(QStringLiteral("Setting"), this);
    auto *g = new QGridLayout(box);
    g->setContentsMargins(16, 16, 16, 12);
    g->setHorizontalSpacing(6);
    g->setVerticalSpacing(4);

    auto makeNumEdit = [&](int val, int maxVal) {
        auto *e = new QLineEdit(QString::number(val), box);
        e->setValidator(new QIntValidator(0, maxVal, e));
        e->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        e->setFixedSize(48, 26);
        return e;
    };

    const int h = m_totalSeconds / 3600;
    const int m = (m_totalSeconds % 3600) / 60;
    const int s = m_totalSeconds % 60;

    g->setColumnStretch(0, 1);
    g->addWidget(new QLabel(QStringLiteral("Max"), box), 0, 1);
    m_hourEdit = makeNumEdit(h, 99);
    g->addWidget(m_hourEdit, 0, 2);
    g->addWidget(new QLabel(QStringLiteral(":"), box), 0, 3, Qt::AlignCenter);
    m_minEdit = makeNumEdit(m, 59);
    g->addWidget(m_minEdit, 0, 4);
    g->addWidget(new QLabel(QStringLiteral(":"), box), 0, 5, Qt::AlignCenter);
    m_secEdit = makeNumEdit(s, 59);
    g->addWidget(m_secEdit, 0, 6);
    g->setColumnStretch(7, 1);

    g->addWidget(new QLabel(QStringLiteral("Hour"), box), 1, 2, Qt::AlignCenter);
    g->addWidget(new QLabel(QStringLiteral("Min"), box), 1, 4, Qt::AlignCenter);
    g->addWidget(new QLabel(QStringLiteral("Sec"), box), 1, 6, Qt::AlignCenter);
    root->addWidget(box, 1);

    auto *row = new QHBoxLayout();
    row->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setFixedSize(82, 27);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        const int hh = qBound(0, m_hourEdit->text().toInt(), 99);
        const int mm = qBound(0, m_minEdit->text().toInt(), 59);
        const int ss = qBound(0, m_secEdit->text().toInt(), 59);
        m_totalSeconds = qMax(1, hh * 3600 + mm * 60 + ss);
        accept();
    });
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(82, 27);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(okBtn);
    row->addSpacing(8);
    row->addWidget(cancelBtn);
    root->addLayout(row);

    m_hourEdit->setFocus();
    m_hourEdit->selectAll();
}

MaxFileSizeDialog::MaxFileSizeDialog(int value, const QString &unit, QWidget *parent)
    : QDialog(parent)
    , m_value(qBound(1, value, 1048576))
    , m_unit(unit.compare(QStringLiteral("GB"), Qt::CaseInsensitive) == 0 ? QStringLiteral("GB") : QStringLiteral("MB"))
{
    setWindowTitle(QStringLiteral("Max recorded file size"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setFixedSize(263, 152);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 12);
    root->setSpacing(12);

    auto *box = new QGroupBox(QStringLiteral("Setting"), this);
    auto *hl = new QHBoxLayout(box);
    hl->setContentsMargins(16, 18, 16, 14);
    hl->setSpacing(8);
    hl->addStretch();
    hl->addWidget(new QLabel(QStringLiteral("Max"), box));

    m_valueEdit = new QLineEdit(QString::number(m_value), box);
    m_valueEdit->setValidator(new QIntValidator(1, 1048576, m_valueEdit));
    m_valueEdit->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_valueEdit->setFixedSize(68, 26);
    hl->addWidget(m_valueEdit);

    m_unitCombo = new QComboBox(box);
    m_unitCombo->addItems({QStringLiteral("MB"), QStringLiteral("GB")});
    m_unitCombo->setCurrentText(m_unit);
    m_unitCombo->setFixedSize(68, 26);
    hl->addWidget(m_unitCombo);
    hl->addStretch();
    root->addWidget(box, 1);

    auto *row = new QHBoxLayout();
    row->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setFixedSize(82, 27);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        m_value = qBound(1, m_valueEdit->text().toInt(), 1048576);
        m_unit = m_unitCombo->currentText();
        accept();
    });
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(82, 27);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(okBtn);
    row->addSpacing(8);
    row->addWidget(cancelBtn);
    root->addLayout(row);

    m_valueEdit->setFocus();
    m_valueEdit->selectAll();
}

ShutdownCountdownDialog::ShutdownCountdownDialog(bool hibernate, int seconds, QWidget *parent)
    : QDialog(parent)
    , m_hibernate(hibernate)
    , m_remaining(qMax(1, seconds))
{
    setWindowTitle(hibernate ? QStringLiteral("Hibernate") : QStringLiteral("Shutdown"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Dialog | Qt::WindowStaysOnTopHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    setFixedSize(350, 146);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 14);
    root->setSpacing(12);

    m_label = new QLabel(this);
    m_label->setWordWrap(true);
    updateLabel();
    root->addWidget(m_label, 1);

    auto *row = new QHBoxLayout();
    row->addStretch();
    auto *nowBtn = new QPushButton(hibernate ? QStringLiteral("Hibernate now") : QStringLiteral("Shutdown now"), this);
    nowBtn->setFixedHeight(28);
    connect(nowBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(84, 28);
    cancelBtn->setDefault(true);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(nowBtn);
    row->addSpacing(8);
    row->addWidget(cancelBtn);
    root->addLayout(row);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, [this]() {
        --m_remaining;
        if (m_remaining <= 0) {
            m_timer->stop();
            accept();
        } else {
            updateLabel();
        }
    });
    m_timer->start();
}

void ShutdownCountdownDialog::updateLabel()
{
    const QString verb = m_hibernate ? QStringLiteral("hibernate") : QStringLiteral("shut down");
    m_label->setText(
        QStringLiteral("Recording has finished.\nYour computer will %1 in %2 second(s).\nClick Cancel to keep it running.")
            .arg(verb)
            .arg(m_remaining));
}

} // namespace obscam::ui
