#pragma once

#include <QAbstractButton>

namespace obscam::ui {

// Overhanging 62px circular record/stop disc rendered atop the upper chrome.
class RecButton final : public QAbstractButton {
    Q_OBJECT

public:
    enum class VisualState {
        Waiting,   // Dark center, red ring, dim REC text
        Ready,     // Solid red disc, bold white REC text
        Recording, // Solid red disc, centered white square
    };

    explicit RecButton(QWidget *parent = nullptr);

    void setVisualState(VisualState state);
    VisualState visualState() const { return m_state; }

    QSize sizeHint() const override { return {66, 66}; }

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    VisualState m_state = VisualState::Waiting;
    bool m_hovered = false;
};

} // namespace obscam::ui
