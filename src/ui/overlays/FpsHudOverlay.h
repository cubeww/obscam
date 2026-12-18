#pragma once

#include <QRect>
#include <QString>
#include <QWidget>

namespace obscam::ui {

// External transparent, click-through FPS counter anchored to the active game
// window. Preserves official signed graphics-hook binaries (Decision 3) and
// excludes itself from screen capture via WDA_EXCLUDEFROMCAPTURE.
class FpsHudOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit FpsHudOverlay(QWidget *parent = nullptr);

    void updateOverlay(bool visible, const QRect &physicalGameRect, int anchorIndex,
                       const QString &text, bool recording, bool paused);
    void hideOverlay();

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    QString m_text;
    bool m_recording = false;
    bool m_paused = false;
};

} // namespace obscam::ui
