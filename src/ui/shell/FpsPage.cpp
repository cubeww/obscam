#include "ui/shell/FpsPage.h"

#include "core/AppState.h"
#include "core/PixelFpsFont.h"
#include "platform/HotkeyManager.h"
#include "ui/widgets/HotkeyField.h"

#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <functional>

namespace obscam::ui {
namespace {

// 3x2 FPS overlay anchor selector matching B165-B174.
// Clicking while hidden/disabled intentionally leaves the stored anchor intact.
class FpsAnchorGrid final : public QWidget {
public:
    explicit FpsAnchorGrid(std::function<void(int)> onSelect, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_onSelect(std::move(onSelect))
    {
        setFixedSize(171, 90);
        setCursor(Qt::PointingHandCursor);
    }

    void setAnchor(int index, bool visible)
    {
        m_anchor = qBound(0, index, 5);
        m_visible = visible;
        setCursor(visible ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.fillRect(rect(), QColor(0x21, 0x2f, 0x42));

        const int cw = width() / 3;
        const int ch = height() / 2;

        p.setPen(QColor(0x4a, 0x5d, 0x76));
        p.drawRect(0, 0, width() - 1, height() - 1);
        p.drawLine(cw, 0, cw, height() - 1);
        p.drawLine(cw * 2, 0, cw * 2, height() - 1);
        p.drawLine(0, ch, width() - 1, ch);

        if (!m_visible) {
            return;
        }

        const int col = m_anchor % 3;
        const int row = m_anchor / 3;
        const QRect cell(col * cw, row * ch, (col == 2 ? width() - col * cw - 1 : cw),
                         (row == 1 ? height() - row * ch - 1 : ch));

        p.fillRect(cell.adjusted(1, 1, 0, 0), QColor(0x16, 0x21, 0x30));
        p.setPen(QColor(0xf8, 0xfa, 0xfc));
        p.drawRect(cell);

        const QString sample = QStringLiteral("60");
        const QSize sz = pixel_fps::measure(sample, 2, 0, 2);
        const QRect inner = cell.adjusted(6, 5, -6, -5);
        int tx = inner.left();
        if (col == 1)
            tx = inner.left() + (inner.width() - sz.width()) / 2;
        else if (col == 2)
            tx = inner.right() - sz.width() + 1;
        const int ty = (row == 0) ? inner.top() : (inner.bottom() - sz.height() + 1);
        pixel_fps::draw(&p, QPoint(tx, ty), sample, QColor(0x00, 0xff, 0x00), 2, 0, 2);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (m_visible && event->button() == Qt::LeftButton && m_onSelect) {
            const int col = qBound(0, event->pos().x() * 3 / width(), 2);
            const int row = qBound(0, event->pos().y() * 2 / height(), 1);
            m_onSelect(row * 3 + col);
        }
        QWidget::mousePressEvent(event);
    }

private:
    int m_anchor = 0;
    bool m_visible = true;
    std::function<void(int)> m_onSelect;
};

void addSectionHeader(QVBoxLayout *parent, const QString &title, QWidget *owner)
{
    auto *lbl = new QLabel(title, owner);
    lbl->setObjectName(QStringLiteral("SectionHeading"));
    parent->addWidget(lbl);
    parent->addSpacing(8);
    auto *div = new QFrame(owner);
    div->setObjectName(QStringLiteral("HorizontalDivider"));
    parent->addWidget(div);
    parent->addSpacing(14);
}

} // namespace

FpsPage::FpsPage(AppState *state, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 14, 0, 16);
    root->setSpacing(0);

    addSectionHeader(root, QStringLiteral("FPS Overlay"), this);

    auto *ovGrid = new QGridLayout();
    ovGrid->setHorizontalSpacing(12);
    ovGrid->setVerticalSpacing(8);
    ovGrid->setColumnStretch(0, 1);

    m_showHideCheck = new QCheckBox(QStringLiteral("Show/Hide Hotkey"), this);
    m_showHideField = new HotkeyField(this);
    m_showHideField->setFixedWidth(171);
    connect(m_showHideCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.fps.showHideHotkey.enabled = on; });
    });
    connect(m_showHideField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing)
            m_state->updateSettings([seq](Settings &s) { s.fps.showHideHotkey.sequence = seq; });
    });
    connect(m_showHideField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    ovGrid->addWidget(m_showHideCheck, 0, 0);
    ovGrid->addWidget(m_showHideField, 0, 1);

    m_posCheck = new QCheckBox(QStringLiteral("Position Hotkey"), this);
    m_posField = new HotkeyField(this);
    m_posField->setFixedWidth(171);
    connect(m_posCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.fps.positionHotkey.enabled = on; });
    });
    connect(m_posField, &HotkeyField::sequenceChanged, this, [this](const QString &seq) {
        if (!m_syncing)
            m_state->updateSettings([seq](Settings &s) { s.fps.positionHotkey.sequence = seq; });
    });
    connect(m_posField, &HotkeyField::retryRequested, m_state, &AppState::requestRetryHotkeys);
    ovGrid->addWidget(m_posCheck, 1, 0);
    ovGrid->addWidget(m_posField, 1, 1);

    m_showOverlayCheck = new QCheckBox(QStringLiteral("Show FPS Overlay"), this);
    connect(m_showOverlayCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing)
            m_state->updateSettings([on](Settings &s) { s.fps.showOverlay = on; });
    });
    m_anchorGrid = new FpsAnchorGrid([this](int idx) {
        m_state->updateSettings([idx](Settings &s) { s.fps.anchorIndex = idx; });
    }, this);
    ovGrid->addWidget(m_showOverlayCheck, 2, 0, Qt::AlignTop);
    ovGrid->addWidget(m_anchorGrid, 2, 1);
    root->addLayout(ovGrid);

    root->addSpacing(34);
    addSectionHeader(root, QStringLiteral("FPS Limit"), this);

    // True in-game render-thread FPS limiting requires an unsigned graphics hook,
    // which is not currently supported; controls stay visible and disabled per Decision 3.
    const QString limitTip = QStringLiteral("In-game FPS limiting is not currently supported (requires an unsigned graphics hook).");

    auto *limGrid = new QGridLayout();
    limGrid->setHorizontalSpacing(12);
    limGrid->setVerticalSpacing(8);
    limGrid->setColumnStretch(0, 1);

    m_limitHotkeyCheck = new QCheckBox(QStringLiteral("Hotkey"), this);
    m_limitHotkeyCheck->setEnabled(false);
    m_limitHotkeyCheck->setToolTip(limitTip);
    m_limitHotkeyField = new HotkeyField(this);
    m_limitHotkeyField->setFixedWidth(171);
    m_limitHotkeyField->setEnabled(false);
    m_limitHotkeyField->setToolTip(limitTip);
    limGrid->addWidget(m_limitHotkeyCheck, 0, 0);
    limGrid->addWidget(m_limitHotkeyField, 0, 1);

    m_limitCheck = new QCheckBox(QStringLiteral("Set FPS Limit to"), this);
    m_limitCheck->setEnabled(false);
    m_limitCheck->setToolTip(limitTip);
    m_limitEdit = new QLineEdit(this);
    m_limitEdit->setObjectName(QStringLiteral("DarkField"));
    m_limitEdit->setValidator(new QIntValidator(1, 1000, m_limitEdit));
    m_limitEdit->setFixedSize(171, 28);
    m_limitEdit->setEnabled(false);
    m_limitEdit->setToolTip(limitTip);
    limGrid->addWidget(m_limitCheck, 1, 0);
    limGrid->addWidget(m_limitEdit, 1, 1);

    m_limitOnlyCap = new QCheckBox(QStringLiteral("Only when capturing"), this);
    m_limitOnlyCap->setEnabled(false);
    m_limitOnlyCap->setToolTip(limitTip);
    limGrid->addWidget(m_limitOnlyCap, 2, 1);
    root->addLayout(limGrid);

    root->addSpacing(10);
    auto *note = new QLabel(limitTip, this);
    note->setObjectName(QStringLiteral("MutedNote"));
    note->setWordWrap(true);
    root->addWidget(note);
    root->addStretch();

    connect(m_state, &AppState::settingsChanged, this, &FpsPage::refreshFromState);
    connect(m_state, &AppState::hotkeyStatusChanged, this, &FpsPage::refreshFromState);
    refreshFromState();
}

void FpsPage::refreshFromState()
{
    m_syncing = true;
    const FpsSettings &f = m_state->settings().fps;
    const QString shErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::FpsShowHide));
    m_showHideCheck->setChecked(f.showHideHotkey.enabled);
    m_showHideField->setSequence(f.showHideHotkey.sequence);
    m_showHideField->setEnabled(f.showHideHotkey.enabled);
    m_showHideField->setErrorState(f.showHideHotkey.enabled && !shErr.isEmpty(), shErr);

    const QString posErr = m_state->hotkeyFailure(static_cast<int>(platform::HotkeyAction::FpsPosition));
    m_posCheck->setChecked(f.positionHotkey.enabled);
    m_posField->setSequence(f.positionHotkey.sequence);
    m_posField->setEnabled(f.positionHotkey.enabled);
    m_posField->setErrorState(f.positionHotkey.enabled && !posErr.isEmpty(), posErr);

    m_showOverlayCheck->setChecked(f.showOverlay);
    static_cast<FpsAnchorGrid *>(m_anchorGrid)->setAnchor(f.anchorIndex, f.showOverlay);

    m_limitHotkeyField->setSequence(f.limitHotkey.sequence);
    m_limitEdit->setText(QString::number(f.limitValue));
    m_limitOnlyCap->setChecked(f.limitOnlyWhenCapturing);
    m_syncing = false;
}

} // namespace obscam::ui
