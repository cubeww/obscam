#include "ui/shell/ImagePage.h"

#include "core/AppState.h"
#include "platform/HotkeyManager.h"
#include "ui/widgets/HotkeyField.h"

#include <QCheckBox>
#include <QDoubleValidator>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace obscam::ui {

ImagePage::ImagePage(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 16);
    root->setSpacing(0);

    auto *h1 = new QLabel(QStringLiteral("Capture"), this);
    h1->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(h1);
    root->addSpacing(8);
    auto *div1 = new QFrame(this);
    div1->setObjectName(QStringLiteral("HorizontalDivider"));
    root->addWidget(div1);
    root->addSpacing(14);

    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(7);
    grid->setColumnStretch(0, 1);

    m_hotkeyCheck = new QCheckBox(QStringLiteral("Hotkey"), this);
    m_hotkeyField = new HotkeyField(this);
    m_hotkeyField->setFixedWidth(171);
    connect(m_hotkeyCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.image.captureHotkey.enabled = on; });
    });
    connect(m_hotkeyField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing)
            m_state->updateSettings([seq](Settings &s) { s.image.captureHotkey.sequence = seq; });
    });
    connect(m_hotkeyField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    grid->addWidget(m_hotkeyCheck, 0, 0);
    grid->addWidget(m_hotkeyField, 0, 1);

    m_repeatCheck = new QCheckBox(QStringLiteral("Repeat screen capture"), this);
    connect(m_repeatCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.image.repeatCapture = on; });
    });
    auto *repRow = new QHBoxLayout();
    repRow->setSpacing(8);
    m_repeatEdit = new QLineEdit(this);
    m_repeatEdit->setObjectName(QStringLiteral("DarkField"));
    auto *repVal = new QDoubleValidator(0.1, 3600.0, 1, m_repeatEdit);
    repVal->setLocale(QLocale::c());
    repVal->setNotation(QDoubleValidator::StandardNotation);
    m_repeatEdit->setValidator(repVal);
    m_repeatEdit->setFixedSize(64, 28);
    connect(m_repeatEdit, &QLineEdit::editingFinished, this, [this]() {
        if (m_syncing)
            return;
        bool ok = false;
        const double v = QLocale::c().toDouble(m_repeatEdit->text(), &ok);
        const double clamped = ok ? qBound(0.1, v, 3600.0) : m_state->settings().image.repeatIntervalSec;
        m_repeatEdit->setText(QString::number(clamped, 'f', 1));
        m_state->updateSettings([clamped](Settings &s) { s.image.repeatIntervalSec = clamped; });
    });
    repRow->addWidget(m_repeatEdit);
    repRow->addWidget(new QLabel(QStringLiteral("seconds"), this));
    repRow->addStretch();
    grid->addWidget(m_repeatCheck, 1, 0);
    grid->addLayout(repRow, 1, 1);

    m_cursorCheck = new QCheckBox(QStringLiteral("Show mouse cursor"), this);
    connect(m_cursorCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.image.showCursor = on; });
    });
    grid->addWidget(m_cursorCheck, 2, 0);

    m_logoCheck = new QCheckBox(QStringLiteral("Add logo overlay"), this);
    connect(m_logoCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.image.addLogoOverlay = on; });
    });
    grid->addWidget(m_logoCheck, 3, 0);

    m_shutterCheck = new QCheckBox(QStringLiteral("Enable shutter sound"), this);
    connect(m_shutterCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.image.shutterSound = on; });
    });
    auto *logoBtn = new QPushButton(QStringLiteral("Settings"), this);
    logoBtn->setObjectName(QStringLiteral("ActionBtn"));
    logoBtn->setFixedSize(171, 28);
    logoBtn->setCursor(Qt::PointingHandCursor);
    connect(logoBtn, &QPushButton::clicked, this, &ImagePage::openImageLogoSettingsRequested);
    grid->addWidget(m_shutterCheck, 4, 0);
    grid->addWidget(logoBtn, 4, 1);

    root->addLayout(grid);
    root->addSpacing(34);

    auto *h2 = new QLabel(QStringLiteral("Format"), this);
    h2->setObjectName(QStringLiteral("SectionHeading"));
    root->addWidget(h2);
    root->addSpacing(8);
    auto *div2 = new QFrame(this);
    div2->setObjectName(QStringLiteral("HorizontalDivider"));
    root->addWidget(div2);
    root->addSpacing(12);

    auto bindRadio = [&](const QString &label, ImageFormat fmt) {
        auto *r = new QRadioButton(label, this);
        connect(r, &QRadioButton::toggled, this, [this, fmt](bool on) {
            if (on && !m_syncing)
                m_state->updateSettings([fmt](Settings &s) { s.image.format = fmt; });
        });
        return r;
    };

    m_bmpRadio = bindRadio(QStringLiteral("BMP"), ImageFormat::Bmp);
    m_pngRadio = bindRadio(QStringLiteral("PNG"), ImageFormat::Png);
    m_jpgNormRadio = bindRadio(QStringLiteral("JPG - Normal"), ImageFormat::JpgNormal);
    m_jpgHighRadio = bindRadio(QStringLiteral("JPG - High quality"), ImageFormat::JpgHigh);
    m_jpgCustomRadio = bindRadio(QStringLiteral("JPG - Custom quality (20~100)"), ImageFormat::JpgCustom);

    root->addWidget(m_bmpRadio);
    root->addSpacing(8);
    root->addWidget(m_pngRadio);
    root->addSpacing(8);
    root->addWidget(m_jpgNormRadio);
    root->addSpacing(8);
    root->addWidget(m_jpgHighRadio);
    root->addSpacing(6);

    auto *customRow = new QHBoxLayout();
    customRow->addWidget(m_jpgCustomRadio);
    customRow->addStretch();
    m_customQualityEdit = new QLineEdit(this);
    m_customQualityEdit->setObjectName(QStringLiteral("DarkField"));
    m_customQualityEdit->setValidator(new QIntValidator(20, 100, m_customQualityEdit));
    m_customQualityEdit->setFixedSize(171, 28);
    connect(m_customQualityEdit, &QLineEdit::editingFinished, this, [this]() {
        if (m_syncing)
            return;
        bool ok = false;
        const int v = m_customQualityEdit->text().toInt(&ok);
        const int clamped = ok ? qBound(20, v, 100) : m_state->settings().image.customJpgQuality;
        m_customQualityEdit->setText(QString::number(clamped));
        m_state->updateSettings([clamped](Settings &s) { s.image.customJpgQuality = clamped; });
    });
    customRow->addWidget(m_customQualityEdit);
    root->addLayout(customRow);
    root->addStretch();

    connect(m_state, &AppState::settingsChanged, this, &ImagePage::refreshFromState);
    connect(m_state, &AppState::hotkeyStatusChanged, this, &ImagePage::refreshFromState);
    refreshFromState();
}

void ImagePage::refreshFromState()
{
    m_syncing = true;
    const ImageSettings &img = m_state->settings().image;
    const QString capErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::CaptureImage));
    m_hotkeyCheck->setChecked(img.captureHotkey.enabled);
    m_hotkeyField->setSequence(img.captureHotkey.sequence);
    m_hotkeyField->setEnabled(img.captureHotkey.enabled);
    m_hotkeyField->setErrorState(img.captureHotkey.enabled && !capErr.isEmpty(), capErr);

    m_repeatCheck->setChecked(img.repeatCapture);
    m_repeatEdit->setText(QString::number(img.repeatIntervalSec, 'f', 1));
    m_repeatEdit->setEnabled(img.repeatCapture);

    m_cursorCheck->setChecked(img.showCursor);
    m_logoCheck->setChecked(img.addLogoOverlay);
    m_shutterCheck->setChecked(img.shutterSound);

    m_bmpRadio->setChecked(img.format == ImageFormat::Bmp);
    m_pngRadio->setChecked(img.format == ImageFormat::Png);
    m_jpgNormRadio->setChecked(img.format == ImageFormat::JpgNormal);
    m_jpgHighRadio->setChecked(img.format == ImageFormat::JpgHigh);
    m_jpgCustomRadio->setChecked(img.format == ImageFormat::JpgCustom);
    m_customQualityEdit->setText(QString::number(img.customJpgQuality));
    m_customQualityEdit->setEnabled(img.format == ImageFormat::JpgCustom);
    m_syncing = false;
}

} // namespace obscam::ui
