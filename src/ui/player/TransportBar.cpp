#include "ui/player/TransportBar.h"

#include "ui/player/TrimTimeline.h"
#include "ui/theme/IconProvider.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtGlobal>
#include <array>
#include <cmath>
#include <functional>

namespace obscam::ui {
namespace {

constexpr std::array<double, 10> kPlaybackRates = {
    0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0,
};

QString formatRateLabel(double rate)
{
    if (std::fabs(rate - std::round(rate)) < 0.005) {
        return QString::number(static_cast<int>(std::round(rate))) + QLatin1Char('x');
    }
    QString s = QString::number(rate, 'f', 2);
    while (s.endsWith(QLatin1Char('0'))) {
        s.chop(1);
    }
    return s + QLatin1Char('x');
}

QString formatFloorHms(double seconds)
{
    const qint64 total = qMax<qint64>(0, static_cast<qint64>(std::floor(seconds + 1e-6)));
    const qint64 h = total / 3600;
    const qint64 m = (total % 3600) / 60;
    const qint64 s = total % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

QString formatTrimHms(double seconds, bool nonZeroFloor = false)
{
    const double clamped = qMax(0.0, seconds);
    qint64 totalCs = static_cast<qint64>(std::floor(clamped * 100.0 + 1e-4));
    if (nonZeroFloor && clamped > 1e-4 && totalCs == 0) {
        totalCs = 1;
    }
    const qint64 cs = totalCs % 100;
    const qint64 totalSec = totalCs / 100;
    const qint64 h = totalSec / 3600;
    const qint64 m = (totalSec % 3600) / 60;
    const qint64 s = totalSec % 60;
    return QStringLiteral("%1:%2:%3.%4")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(cs, 2, 10, QLatin1Char('0'));
}

} // namespace

namespace detail {

class PlayerSlider final : public QWidget {
public:
    PlayerSlider(QColor fillColor, std::function<void(double)> onChange, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_fillColor(fillColor)
        , m_onChange(std::move(onChange))
    {
        setFixedHeight(20);
        setCursor(Qt::PointingHandCursor);
    }

    void setValue(double fraction)
    {
        const double clamped = qBound(0.0, fraction, 1.0);
        if (std::fabs(m_value - clamped) > 1e-4) {
            m_value = clamped;
            update();
        }
    }

    double value() const { return m_value; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const int pad = 7;
        const int trackW = qMax(4, width() - pad * 2);
        const int cy = height() / 2;
        const int trackH = 3;

        const QRectF track(pad, cy - trackH * 0.5, trackW, trackH);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x0f, 0x17, 0x22));
        p.drawRoundedRect(track, 1.5, 1.5);

        const qreal fillW = trackW * m_value;
        if (fillW > 0.5) {
            p.setBrush(isEnabled() ? m_fillColor : QColor(0x47, 0x55, 0x69));
            p.drawRoundedRect(QRectF(pad, cy - trackH * 0.5, fillW, trackH), 1.5, 1.5);
        }

        const qreal thumbX = pad + fillW;
        const qreal radius = 6.0;
        p.setBrush(isEnabled() ? QColor(0xf8, 0xfa, 0xfc) : QColor(0x64, 0x74, 0x8b));
        p.drawEllipse(QPointF(thumbX, cy), radius, radius);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && isEnabled()) {
            m_dragging = true;
            updateFromX(event->position().x());
            event->accept();
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging && isEnabled()) {
            updateFromX(event->position().x());
            event->accept();
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && m_dragging) {
            m_dragging = false;
            updateFromX(event->position().x());
            event->accept();
        }
    }

private:
    void updateFromX(qreal x)
    {
        const qreal pad = 7.0;
        const qreal trackW = qMax(1.0, static_cast<qreal>(width()) - pad * 2.0);
        const double next = qBound(0.0, (x - pad) / trackW, 1.0);
        m_value = next;
        update();
        if (m_onChange) {
            m_onChange(next);
        }
    }

    QColor m_fillColor;
    std::function<void(double)> m_onChange;
    double m_value = 0.0;
    bool m_dragging = false;
};

class HwToggleSwitch final : public QAbstractButton {
public:
    explicit HwToggleSwitch(QWidget *parent = nullptr)
        : QAbstractButton(parent)
    {
        setCheckable(true);
        setChecked(true);
        setFixedSize(32, 18);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(QCoreApplication::translate("Obscam", "Hardware encoder"));
        setToolTip(QCoreApplication::translate("Obscam", "Toggle hardware-accelerated H.264 export (NVENC / AMF)"));
    }

    QSize sizeHint() const override { return {32, 18}; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r(1.0, 1.0, width() - 2.0, height() - 2.0);
        QColor track;
        if (!isEnabled()) {
            track = QColor(0x3a, 0x47, 0x59);
        } else if (isChecked()) {
            track = QColor(0x2d, 0x92, 0xfe);
        } else {
            track = QColor(0x55, 0x65, 0x7a);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(track);
        p.drawRoundedRect(r, r.height() / 2.0, r.height() / 2.0);

        const qreal knobD = 12.0;
        const qreal knobX = isChecked() ? (width() - knobD - 3.0) : 3.0;
        const qreal knobY = (height() - knobD) / 2.0;
        p.setBrush(isEnabled() ? QColor(0xf8, 0xfa, 0xfc) : QColor(0x94, 0xa3, 0xb8));
        p.drawEllipse(QRectF(knobX, knobY, knobD, knobD));
    }
};

} // namespace detail

TransportBar::TransportBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("PlayerTransportBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral(
        "QWidget#PlayerTransportBar {"
        "  background-color: #253244;"
        "  border-top: 1px solid #33445a;"
        "}"
        "QWidget#PlayerTransportBar QLabel { background: transparent; }"
        "QToolButton#PlayerIconBtn {"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 3px;"
        "}"
        "QToolButton#PlayerIconBtn:hover:enabled { background-color: rgba(255, 255, 255, 0.10); }"
        "QPushButton#RateBtn {"
        "  background-color: #344358;"
        "  color: #e2e8f0;"
        "  border: 1px solid #44566f;"
        "  border-radius: 3px;"
        "  font-family: \"Segoe UI\", sans-serif;"
        "  font-size: 11.5px;"
        "  padding: 0 10px;"
        "}"
        "QPushButton#RateBtn:hover { background-color: #3f516a; }"
        "QPushButton#PlayerPrimaryBtn {"
        "  background-color: #2d92fe;"
        "  color: #ffffff;"
        "  border: none;"
        "  border-radius: 4px;"
        "  font-family: \"Segoe UI\", sans-serif;"
        "  font-size: 12.5px;"
        "  font-weight: 600;"
        "}"
        "QPushButton#PlayerPrimaryBtn:hover:enabled { background-color: #45a0ff; }"
        "QPushButton#PlayerPrimaryBtn:disabled { background-color: #36455a; color: #75869e; }"
        "QPushButton#PlayerSecondaryBtn {"
        "  background-color: #536379;"
        "  color: #f1f5f9;"
        "  border: none;"
        "  border-radius: 4px;"
        "  font-family: \"Segoe UI\", sans-serif;"
        "  font-size: 12.5px;"
        "  font-weight: 600;"
        "}"
        "QPushButton#PlayerSecondaryBtn:hover:enabled { background-color: #63758e; }"
        "QMenu#PlayerMenu {"
        "  background-color: #1f2b3c;"
        "  border: 1px solid #3c4e66;"
        "  border-radius: 4px;"
        "  padding: 4px 0;"
        "  color: #e2e8f0;"
        "  font-size: 12.5px;"
        "}"
        "QMenu#PlayerMenu::item { padding: 5px 22px 5px 28px; }"
        "QMenu#PlayerMenu::item:selected { background-color: #2d92fe; color: #ffffff; }"
        "QMenu#PlayerMenu::indicator { width: 12px; height: 12px; left: 8px; }"
        "QMenu#PlayerMenu::indicator:checked { image: url(:/icons/check.svg); }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 6, 14, 10);
    root->setSpacing(6);

    m_topStack = new QStackedWidget(this);

    // Page 0: normal seek + volume + fullscreen row
    auto *seekPage = new QWidget(this);
    auto *sr = new QHBoxLayout(seekPage);
    sr->setContentsMargins(0, 4, 0, 4);
    sr->setSpacing(10);

    m_seekSlider = new detail::PlayerSlider(
        QColor(0xfa, 0xcc, 0x15),
        [this](double frac) {
            if (m_loaded && m_durationSec > 0.0) {
                emit seekRequested(frac * m_durationSec);
            }
        },
        seekPage);
    m_seekSlider->setEnabled(false);
    m_seekSlider->setAccessibleName(tr("Seek"));
    sr->addWidget(m_seekSlider, 1);

    m_muteBtn = new QToolButton(seekPage);
    m_muteBtn->setObjectName(QStringLiteral("PlayerIconBtn"));
    m_muteBtn->setFixedSize(24, 24);
    m_muteBtn->setIconSize({16, 16});
    m_muteBtn->setCursor(Qt::PointingHandCursor);
    m_muteBtn->setToolTip(tr("Mute / Unmute"));
    m_muteBtn->setAccessibleName(tr("Mute"));
    connect(m_muteBtn, &QToolButton::clicked, this, &TransportBar::muteToggled);
    sr->addWidget(m_muteBtn);

    m_volSlider = new detail::PlayerSlider(
        QColor(0xfa, 0xcc, 0x15),
        [this](double frac) { emit volumeChangedByUser(static_cast<int>(std::lround(frac * 100.0))); },
        seekPage);
    m_volSlider->setFixedWidth(96);
    m_volSlider->setValue(1.0);
    m_volSlider->setAccessibleName(tr("Volume"));
    sr->addWidget(m_volSlider);

    m_fsBtn = new QToolButton(seekPage);
    m_fsBtn->setObjectName(QStringLiteral("PlayerIconBtn"));
    m_fsBtn->setFixedSize(24, 24);
    m_fsBtn->setIconSize({15, 15});
    m_fsBtn->setCursor(Qt::PointingHandCursor);
    m_fsBtn->setToolTip(tr("Fullscreen"));
    m_fsBtn->setAccessibleName(tr("Fullscreen"));
    connect(m_fsBtn, &QToolButton::clicked, this, &TransportBar::fullscreenToggled);
    sr->addWidget(m_fsBtn);

    // Page 1: edit trim timeline + vertical mute/fullscreen
    auto *editPage = new QWidget(this);
    auto *er = new QHBoxLayout(editPage);
    er->setContentsMargins(0, 0, 0, 0);
    er->setSpacing(10);

    m_timeline = new TrimTimeline(editPage);
    connect(m_timeline, &TrimTimeline::trimChanged, this, [this](double a, double b) {
        refreshTimeLabel();
        emit trimChanged(a, b);
    });
    connect(m_timeline, &TrimTimeline::seekRequested, this, &TransportBar::seekRequested);
    er->addWidget(m_timeline, 1);

    auto *sideBtns = new QVBoxLayout();
    sideBtns->setContentsMargins(0, 6, 0, 6);
    sideBtns->setSpacing(4);
    m_editMuteBtn = new QToolButton(editPage);
    m_editMuteBtn->setObjectName(QStringLiteral("PlayerIconBtn"));
    m_editMuteBtn->setFixedSize(24, 24);
    m_editMuteBtn->setIconSize({16, 16});
    m_editMuteBtn->setCursor(Qt::PointingHandCursor);
    m_editMuteBtn->setToolTip(tr("Mute / Unmute"));
    m_editMuteBtn->setAccessibleName(tr("Mute"));
    connect(m_editMuteBtn, &QToolButton::clicked, this, &TransportBar::muteToggled);
    sideBtns->addWidget(m_editMuteBtn);

    m_editFsBtn = new QToolButton(editPage);
    m_editFsBtn->setObjectName(QStringLiteral("PlayerIconBtn"));
    m_editFsBtn->setFixedSize(24, 24);
    m_editFsBtn->setIconSize({15, 15});
    m_editFsBtn->setCursor(Qt::PointingHandCursor);
    m_editFsBtn->setToolTip(tr("Fullscreen"));
    m_editFsBtn->setAccessibleName(tr("Fullscreen"));
    connect(m_editFsBtn, &QToolButton::clicked, this, &TransportBar::fullscreenToggled);
    sideBtns->addWidget(m_editFsBtn);
    er->addLayout(sideBtns);

    m_topStack->addWidget(seekPage);
    m_topStack->addWidget(editPage);
    root->addWidget(m_topStack);

    // Subtle divider between top row and transport buttons in normal mode
    m_ctrlRow = new QHBoxLayout();
    auto *ctrlRow = m_ctrlRow;
    ctrlRow->setContentsMargins(0, 2, 0, 0);
    ctrlRow->setSpacing(12);

    m_playBtn = new QToolButton(this);
    m_playBtn->setObjectName(QStringLiteral("PlayerIconBtn"));
    m_playBtn->setFixedSize(28, 28);
    m_playBtn->setIconSize({16, 16});
    m_playBtn->setCursor(Qt::PointingHandCursor);
    m_playBtn->setEnabled(false);
    connect(m_playBtn, &QToolButton::clicked, this, &TransportBar::playPauseRequested);
    ctrlRow->addWidget(m_playBtn);

    m_stopBtn = new QToolButton(this);
    m_stopBtn->setObjectName(QStringLiteral("PlayerIconBtn"));
    m_stopBtn->setFixedSize(28, 28);
    m_stopBtn->setIconSize({14, 14});
    m_stopBtn->setCursor(Qt::PointingHandCursor);
    m_stopBtn->setToolTip(tr("Stop"));
    m_stopBtn->setAccessibleName(tr("Stop"));
    m_stopBtn->setEnabled(false);
    connect(m_stopBtn, &QToolButton::clicked, this, &TransportBar::stopRequested);
    ctrlRow->addWidget(m_stopBtn);

    m_timeLabel = new QLabel(QStringLiteral("00:00:00 / 00:00:00"), this);
    m_timeLabel->setObjectName(QStringLiteral("PlayerTimeLabel"));
    m_timeLabel->setTextFormat(Qt::PlainText);
    ctrlRow->addWidget(m_timeLabel);

    m_rateBtn = new QPushButton(QStringLiteral("1x"), this);
    m_rateBtn->setObjectName(QStringLiteral("RateBtn"));
    m_rateBtn->setFixedHeight(24);
    m_rateBtn->setMinimumWidth(42);
    m_rateBtn->setCursor(Qt::PointingHandCursor);
    m_rateBtn->setToolTip(tr("Playback speed"));
    connect(m_rateBtn, &QPushButton::clicked, this, &TransportBar::showRateMenu);
    ctrlRow->addWidget(m_rateBtn);

    ctrlRow->addStretch(1);

    m_modeBtn = new QPushButton(this);
    m_modeBtn->setObjectName(QStringLiteral("RateBtn"));
    m_modeBtn->setFixedHeight(26);
    m_modeBtn->setCursor(Qt::PointingHandCursor);
    m_modeBtn->setVisible(false);
    connect(m_modeBtn, &QPushButton::clicked, this, &TransportBar::showExportModeMenu);
    ctrlRow->addWidget(m_modeBtn);

    m_hwGroup = new QWidget(this);
    auto *hwLay = new QHBoxLayout(m_hwGroup);
    hwLay->setContentsMargins(0, 0, 6, 0);
    hwLay->setSpacing(6);
    auto *hwLbl = new QLabel(tr("HW"), m_hwGroup);
    hwLbl->setStyleSheet(QStringLiteral("color:#cbd5e1; font-size:12px; font-weight:600;"));
    hwLay->addWidget(hwLbl);
    m_hwSwitch = new detail::HwToggleSwitch(m_hwGroup);
    connect(m_hwSwitch, &QAbstractButton::toggled, this, &TransportBar::hardwareToggled);
    hwLay->addWidget(m_hwSwitch);
    m_hwGroup->setVisible(false);
    ctrlRow->addWidget(m_hwGroup);

    m_editBtn = new QPushButton(QStringLiteral(" ") + tr("Edit"), this);
    m_editBtn->setObjectName(QStringLiteral("PlayerPrimaryBtn"));
    m_editBtn->setFixedSize(90, 34);
    m_editBtn->setIcon(makeStatefulIcon(QStringLiteral("scissors"), {14, 14},
                                        QColor(0xff, 0xff, 0xff), QColor(0x75, 0x86, 0x9e)));
    m_editBtn->setIconSize({14, 14});
    m_editBtn->setCursor(Qt::PointingHandCursor);
    m_editBtn->setEnabled(false);
    connect(m_editBtn, &QPushButton::clicked, this, &TransportBar::editRequested);
    ctrlRow->addWidget(m_editBtn);

    m_exportBtn = new QPushButton(tr("Export"), this);
    m_exportBtn->setObjectName(QStringLiteral("PlayerPrimaryBtn"));
    m_exportBtn->setFixedSize(84, 34);
    m_exportBtn->setCursor(Qt::PointingHandCursor);
    m_exportBtn->setVisible(false);
    connect(m_exportBtn, &QPushButton::clicked, this, &TransportBar::exportRequested);
    ctrlRow->addWidget(m_exportBtn);

    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    m_cancelBtn->setObjectName(QStringLiteral("PlayerSecondaryBtn"));
    m_cancelBtn->setFixedSize(84, 34);
    m_cancelBtn->setCursor(Qt::PointingHandCursor);
    m_cancelBtn->setVisible(false);
    connect(m_cancelBtn, &QPushButton::clicked, this, &TransportBar::cancelEditRequested);
    ctrlRow->addWidget(m_cancelBtn);

    root->addLayout(ctrlRow);

    for (QAbstractButton *b : {static_cast<QAbstractButton *>(m_muteBtn),
                               static_cast<QAbstractButton *>(m_fsBtn),
                               static_cast<QAbstractButton *>(m_editMuteBtn),
                               static_cast<QAbstractButton *>(m_editFsBtn),
                               static_cast<QAbstractButton *>(m_playBtn),
                               static_cast<QAbstractButton *>(m_stopBtn),
                               static_cast<QAbstractButton *>(m_rateBtn),
                               static_cast<QAbstractButton *>(m_modeBtn),
                               static_cast<QAbstractButton *>(m_hwSwitch),
                               static_cast<QAbstractButton *>(m_editBtn),
                               static_cast<QAbstractButton *>(m_exportBtn),
                               static_cast<QAbstractButton *>(m_cancelBtn)}) {
        if (b) b->setFocusPolicy(Qt::NoFocus);
    }

    setFixedHeight(88);
    refreshIcons();
    refreshExportControls();
    refreshTimeLabel();
}

void TransportBar::setLoaded(bool loaded, bool isVideo, double durationSec, double frameDurationSec)
{
    m_loaded = loaded;
    m_isVideo = isVideo;
    m_durationSec = loaded ? qMax(0.0, durationSec) : 0.0;
    m_positionSec = 0.0;

    m_seekSlider->setEnabled(loaded && m_durationSec > 0.0);
    m_seekSlider->setValue(0.0);
    m_playBtn->setEnabled(loaded);
    m_stopBtn->setEnabled(loaded);
    m_editBtn->setEnabled(loaded && m_durationSec > 0.05);
    m_exportBtn->setEnabled(loaded && m_durationSec > 0.05);

    m_timeline->setMedia(m_durationSec, frameDurationSec, isVideo);
    if (!loaded && m_editMode) {
        setEditMode(false);
    } else if (m_editMode) {
        refreshExportControls();
    }
    refreshTimeLabel();
}

void TransportBar::setPlaying(bool playing)
{
    if (m_playing != playing) {
        m_playing = playing;
        refreshIcons();
    }
}

void TransportBar::setPosition(double positionSec)
{
    m_positionSec = qBound(0.0, positionSec, qMax(0.0, m_durationSec));
    if (m_durationSec > 0.0) {
        m_seekSlider->setValue(m_positionSec / m_durationSec);
    } else {
        m_seekSlider->setValue(0.0);
    }
    m_timeline->setPosition(m_positionSec);
    refreshTimeLabel();
}

void TransportBar::setVolume(int effectiveVolume, bool muted)
{
    m_muted = muted;
    m_volSlider->setValue(qBound(0, effectiveVolume, 100) / 100.0);
    refreshIcons();
}

void TransportBar::setPlaybackRate(double rate)
{
    m_rate = rate;
    m_rateBtn->setText(formatRateLabel(rate));
}

void TransportBar::setEditMode(bool editing)
{
    if (m_editMode == editing) {
        return;
    }
    m_editMode = editing;
    m_topStack->setCurrentIndex(editing ? 1 : 0);
    m_editBtn->setVisible(!editing);
    m_exportBtn->setVisible(editing);
    m_cancelBtn->setVisible(editing);
    refreshExportControls();
    if (m_ctrlRow) {
        m_ctrlRow->setSpacing(editing ? 8 : 12);
    }
    setFixedHeight(editing ? 124 : 88);
    refreshTimeLabel();
}

void TransportBar::setHardwareAvailable(bool available)
{
    m_hwAvailable = available;
    m_hwSwitch->setEnabled(available);
    if (!available) {
        m_hwSwitch->setChecked(false);
        m_hwSwitch->setToolTip(tr("No NVENC/AMF hardware encoder detected; using CPU x264"));
    }
}

void TransportBar::setHardwareEnabled(bool enabled)
{
    m_hwSwitch->setChecked(enabled && m_hwAvailable);
}

bool TransportBar::isHardwareEnabled() const
{
    return m_hwAvailable && m_hwSwitch->isChecked();
}

void TransportBar::setLosslessExport(bool lossless)
{
    if (m_losslessExport != lossless) {
        m_losslessExport = lossless;
        refreshExportControls();
    }
}

void TransportBar::setFullscreen(bool fullscreen)
{
    if (m_fullscreen != fullscreen) {
        m_fullscreen = fullscreen;
        refreshIcons();
    }
}

void TransportBar::showRateMenu()
{
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("PlayerMenu"));
    for (double rate : kPlaybackRates) {
        QAction *a = menu.addAction(formatRateLabel(rate));
        a->setCheckable(true);
        a->setChecked(std::fabs(rate - m_rate) < 0.01);
        connect(a, &QAction::triggered, this, [this, rate]() {
            emit playbackRateSelected(rate);
        });
    }
    menu.exec(m_rateBtn->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
}

void TransportBar::showExportModeMenu()
{
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("PlayerMenu"));
    QAction *aLossless = menu.addAction(tr("Lossless (fast, stream copy)"));
    aLossless->setCheckable(true);
    aLossless->setChecked(m_losslessExport);
    connect(aLossless, &QAction::triggered, this, [this]() { setLosslessExport(true); });

    QAction *aReenc = menu.addAction(tr("Re-encode (frame-accurate)"));
    aReenc->setCheckable(true);
    aReenc->setChecked(!m_losslessExport);
    connect(aReenc, &QAction::triggered, this, [this]() { setLosslessExport(false); });

    menu.exec(m_modeBtn->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
}

void TransportBar::refreshExportControls()
{
    if (!m_modeBtn || !m_hwGroup) {
        return;
    }
    const QString label = m_losslessExport ? tr("Lossless") : tr("Re-encode");
    m_modeBtn->setText(label + QStringLiteral(" ▾"));
    m_modeBtn->setToolTip(
        m_losslessExport
            ? tr("Lossless stream copy — instant export with no quality loss (start snaps to nearest keyframe)")
            : tr("Re-encode — slower, frame-accurate trim"));
    m_modeBtn->setVisible(m_editMode);
    m_hwGroup->setVisible(m_editMode && m_isVideo && !m_losslessExport);
}

void TransportBar::refreshTimeLabel()
{
    if (m_editMode && m_loaded) {
        const double span = qMax(0.0, m_timeline->outSec() - m_timeline->inSec());
        const double rel = qBound(0.0, m_positionSec - m_timeline->inSec(), span);
        m_timeLabel->setText(QStringLiteral("%1 / %2").arg(formatTrimHms(rel), formatTrimHms(span, true)));
        m_timeLabel->setStyleSheet(QStringLiteral("color:#facc15; font-size:12px;"));
    } else {
        m_timeLabel->setText(QStringLiteral("%1 / %2").arg(formatFloorHms(m_positionSec), formatFloorHms(m_durationSec)));
        m_timeLabel->setStyleSheet(QStringLiteral("color:#cbd5e1; font-size:12.5px;"));
    }
}

void TransportBar::refreshIcons()
{
    const QColor normal(0xf1, 0xf5, 0xf9);
    const QColor disabled(0x64, 0x74, 0x8b);
    const qreal dpr = devicePixelRatioF();

    m_playBtn->setIcon(makeStatefulIcon(m_playing ? QStringLiteral("pause") : QStringLiteral("play"),
                                        {16, 16}, normal, disabled, dpr));
    m_playBtn->setToolTip((m_playing ? tr("Pause") : tr("Play")) + QStringLiteral(" (Space)"));
    m_playBtn->setAccessibleName(m_playing ? tr("Pause") : tr("Play"));

    m_stopBtn->setIcon(makeStatefulIcon(QStringLiteral("stop-square"), {14, 14}, normal, disabled, dpr));

    const QIcon volIcon = makeTintedIcon(m_muted ? QStringLiteral("speaker-muted") : QStringLiteral("speaker"),
                                         {16, 16}, normal, dpr);
    m_muteBtn->setIcon(volIcon);
    m_editMuteBtn->setIcon(volIcon);

    const QIcon fsIcon = makeTintedIcon(m_fullscreen ? QStringLiteral("fullscreen-exit") : QStringLiteral("fullscreen"),
                                        {15, 15}, normal, dpr);
    m_fsBtn->setIcon(fsIcon);
    m_editFsBtn->setIcon(fsIcon);
}

} // namespace obscam::ui
