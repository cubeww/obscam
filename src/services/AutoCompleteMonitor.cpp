#include "services/AutoCompleteMonitor.h"

#include "core/AppState.h"
#include "obs/ObsEngine.h"
#include "services/RecorderController.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>

namespace obscam {
namespace {

// AudioRouter::dbToNormalized maps [-60 dBFS, 0 dBFS] -> [0.0, 1.0].
// 0.08 corresponds to roughly -55.2 dBFS.
constexpr float kSilenceThresholdNormalized = 0.08f;

} // namespace

AutoCompleteMonitor::AutoCompleteMonitor(AppState *state, ObsEngine *obsEngine,
                                         RecorderController *recorder, QObject *parent)
    : QObject(parent)
    , m_state(state)
    , m_obs(obsEngine)
    , m_recorder(recorder)
{
    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &AutoCompleteMonitor::onTick);

    connect(m_state, &AppState::phaseChanged, this, &AutoCompleteMonitor::onPhaseChanged);
}

AutoCompleteMonitor::~AutoCompleteMonitor()
{
    shutdown();
}

void AutoCompleteMonitor::shutdown()
{
    if (m_timer) {
        m_timer->stop();
    }
    closeSilenceWarning();
    m_silenceRunning = false;
    m_triggered = false;
}

void AutoCompleteMonitor::onPhaseChanged()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Recording) {
        m_triggered = false;
        resetSilence();
        if (!m_timer->isActive()) {
            m_timer->start();
        }
    } else if (phase == RecorderPhase::Paused) {
        // Hold silence clock suspended while paused.
        resetSilence();
    } else {
        m_timer->stop();
        m_triggered = false;
        resetSilence();
    }
}

void AutoCompleteMonitor::resetSilence()
{
    m_silenceRunning = false;
    m_lastWarnSec = -1;
    closeSilenceWarning();
}

void AutoCompleteMonitor::showSilenceWarning(int remainingSec)
{
    if (!m_warnDialog) {
        m_warnDialog = std::make_unique<QDialog>(nullptr);
        m_warnDialog->setWindowTitle(QStringLiteral("Auto Complete Recording"));
        m_warnDialog->setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
        m_warnDialog->setWindowFlags(Qt::Dialog | Qt::WindowStaysOnTopHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
        m_warnDialog->setWindowModality(Qt::NonModal);
        m_warnDialog->setFixedSize(380, 150);

        auto *l = new QVBoxLayout(m_warnDialog.get());
        l->setContentsMargins(18, 16, 18, 14);
        l->setSpacing(10);

        auto *title = new QLabel(QStringLiteral("No sound has been detected."), m_warnDialog.get());
        QFont f = title->font();
        f.setBold(true);
        title->setFont(f);
        l->addWidget(title);

        m_warnLabel = new QLabel(m_warnDialog.get());
        m_warnLabel->setWordWrap(true);
        l->addWidget(m_warnLabel, 1);

        auto *row = new QHBoxLayout();
        row->addStretch();
        auto *contBtn = new QPushButton(QStringLiteral("Continue recording"), m_warnDialog.get());
        contBtn->setFixedHeight(28);
        contBtn->setDefault(true);
        connect(contBtn, &QPushButton::clicked, this, [this]() {
            resetSilence();
            m_silenceClock.start();
            m_silenceRunning = true;
        });
        auto *stopBtn = new QPushButton(QStringLiteral("Stop now"), m_warnDialog.get());
        stopBtn->setFixedHeight(28);
        connect(stopBtn, &QPushButton::clicked, this, [this]() {
            if (!m_triggered && m_state->phase() == RecorderPhase::Recording) {
                m_triggered = true;
                const auto ac = m_state->settings().autoComplete;
                closeSilenceWarning();
                m_recorder->stopWithPostAction(ac.action, QStringLiteral("Auto-completed (silence)"));
            }
        });
        connect(m_warnDialog.get(), &QDialog::rejected, this, [this]() {
            // Closing the pop-up continues recording and restarts the silence timer.
            m_silenceClock.start();
            m_silenceRunning = true;
            m_lastWarnSec = -1;
        });
        row->addWidget(contBtn);
        row->addWidget(stopBtn);
        l->addLayout(row);
    }
    updateSilenceWarning(remainingSec);
    if (!m_warnDialog->isVisible()) {
        m_warnDialog->show();
        m_warnDialog->raise();
    }
}

void AutoCompleteMonitor::updateSilenceWarning(int remainingSec)
{
    if (!m_warnLabel || remainingSec == m_lastWarnSec) {
        return;
    }
    m_lastWarnSec = remainingSec;
    m_warnLabel->setText(
        QStringLiteral("Recording will stop automatically in %1 second(s) unless sound resumes.")
            .arg(qMax(1, remainingSec)));
}

void AutoCompleteMonitor::closeSilenceWarning()
{
    if (m_warnDialog && m_warnDialog->isVisible()) {
        m_warnDialog->blockSignals(true);
        m_warnDialog->hide();
        m_warnDialog->blockSignals(false);
    }
    m_lastWarnSec = -1;
}

void AutoCompleteMonitor::onTick()
{
    if (m_triggered || m_state->phase() != RecorderPhase::Recording) {
        return;
    }

    const AutoCompleteSettings ac = m_state->settings().autoComplete;
    if (ac.mode == AutoCompleteMode::Disabled) {
        resetSilence();
        return;
    }

    const RecordingTelemetry &t = m_state->telemetry();
    if (ac.mode == AutoCompleteMode::ByTime) {
        const qint64 limitMs = static_cast<qint64>(qMax(1, ac.maxSeconds)) * 1000;
        if (t.elapsedMs >= limitMs) {
            m_triggered = true;
            m_recorder->stopWithPostAction(ac.action, QStringLiteral("Auto-completed (time limit)"));
        }
        return;
    }

    if (ac.mode == AutoCompleteMode::ByFileSize) {
        const qint64 limitBytes = ac.maxSizeBytes();
        if (t.bytesWritten >= limitBytes) {
            m_triggered = true;
            m_recorder->stopWithPostAction(
                ac.action,
                QStringLiteral("Auto-completed (%1 %2)").arg(ac.maxSizeValue).arg(ac.maxSizeUnit));
        }
        return;
    }

    if (ac.mode == AutoCompleteMode::BySilence) {
        const float peak = (m_obs && m_obs->isInitialized())
                               ? m_obs->audioRouter().combinedPeakNormalized()
                               : 0.0f;
        if (peak >= kSilenceThresholdNormalized) {
            resetSilence();
            return;
        }
        if (!m_silenceRunning) {
            m_silenceClock.start();
            m_silenceRunning = true;
        }
        const int maxSec = qMax(1, ac.maxSilenceSeconds);
        const qint64 limitMs = static_cast<qint64>(maxSec) * 1000;
        const qint64 elapsedMs = m_silenceClock.elapsed();
        if (elapsedMs >= limitMs) {
            m_triggered = true;
            closeSilenceWarning();
            m_recorder->stopWithPostAction(
                ac.action,
                QStringLiteral("Auto-completed (%1s silence)").arg(maxSec));
            return;
        }
        if (ac.warnBeforeSilenceStop) {
            const int warnLeadSec = (maxSec > 10) ? 10 : qMax(1, maxSec / 2);
            const qint64 warnAtMs = limitMs - static_cast<qint64>(warnLeadSec) * 1000;
            if (elapsedMs >= warnAtMs) {
                const int remSec = qMax(1, qCeil(static_cast<double>(limitMs - elapsedMs) / 1000.0));
                showSilenceWarning(remSec);
            }
        } else {
            closeSilenceWarning();
        }
    }
}

} // namespace obscam
