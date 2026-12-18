#include "ui/widgets/HotkeyField.h"

#include "ui/theme/IconProvider.h"

#include <QAction>
#include <QColor>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QStyle>

namespace obscam::ui {

HotkeyField::HotkeyField(QWidget *parent)
    : QLineEdit(parent)
{
    setObjectName(QStringLiteral("HotkeyField"));
    setReadOnly(true);
    setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    setFocusPolicy(Qt::ClickFocus);
    setFixedHeight(28);
    setCursor(Qt::PointingHandCursor);

    m_retryAction = addAction(makeTintedIcon(QStringLiteral("refresh"), {13, 13}, QColor(0xef, 0x44, 0x44)),
                              QLineEdit::TrailingPosition);
    m_retryAction->setToolTip(QStringLiteral("Retry registering this hotkey"));
    m_retryAction->setVisible(false);
    connect(m_retryAction, &QAction::triggered, this, [this]() {
        if (hasFocus()) {
            clearFocus();
        }
        emit retryRequested();
    });
}

void HotkeyField::setSequence(const QString &sequence)
{
    m_committed = sequence;
    updateDisplayText();
}

void HotkeyField::setErrorState(bool hasError, const QString &reason)
{
    const bool activeErr = hasError && !m_committed.trimmed().isEmpty();
    if (m_hasError == activeErr && m_errorReason == (activeErr ? reason : QString())) {
        return;
    }
    m_hasError = activeErr;
    m_errorReason = activeErr ? reason : QString();
    setProperty("conflict", m_hasError);
    if (QStyle *st = style()) {
        st->unpolish(this);
        st->polish(this);
    }
    m_retryAction->setVisible(m_hasError);
    if (m_hasError) {
        const QString detail = m_errorReason.isEmpty() ? QStringLiteral("Unavailable") : m_errorReason;
        setToolTip(QStringLiteral("%1 unavailable: %2.\nClick the field to choose another shortcut, or click Retry.")
                       .arg(m_committed, detail));
        setAccessibleDescription(QStringLiteral("Unavailable: %1").arg(detail));
    } else {
        setToolTip(QString());
        setAccessibleDescription(QString());
    }
    updateDisplayText();
    update();
}

void HotkeyField::updateDisplayText()
{
    if (m_hasError && !hasFocus() && !m_committed.isEmpty()) {
        setText(m_committed + QStringLiteral(" (Unavailable)"));
    } else {
        setText(m_committed);
    }
    setCursorPosition(0);
}

void HotkeyField::focusInEvent(QFocusEvent *event)
{
    QLineEdit::focusInEvent(event);
    updateDisplayText();
    selectAll();
}

void HotkeyField::focusOutEvent(QFocusEvent *event)
{
    QLineEdit::focusOutEvent(event);
    updateDisplayText();
}

void HotkeyField::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_unknown) {
        return;
    }
    if (key == Qt::Key_Escape) {
        clearFocus();
        return;
    }
    if (key == Qt::Key_Backspace || key == Qt::Key_Delete) {
        if (!m_committed.isEmpty()) {
            m_committed.clear();
            setText(m_committed);
            emit sequenceChanged(m_committed);
        }
        return;
    }
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta) {
        return;
    }

    const Qt::KeyboardModifiers mods = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    const QKeyCombination combo(mods, static_cast<Qt::Key>(key));
    const QString formatted = QKeySequence(combo).toString(QKeySequence::PortableText);
    if (!formatted.isEmpty() && formatted != m_committed) {
        m_committed = formatted;
        setText(m_committed);
        emit sequenceChanged(m_committed);
    }
}

} // namespace obscam::ui
