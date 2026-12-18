#pragma once

#include <QPixmap>
#include <QWidget>

class QLabel;
class QTimer;
class QToolButton;

namespace obscam {
class AppState;
}

namespace obscam::ui {

// 35px navigation and target-status strip (y 95..129).
class NavStrip final : public QWidget {
    Q_OBJECT

public:
    explicit NavStrip(AppState *state, QWidget *parent = nullptr);

signals:
    void openPlayerRequested();

private:
    void refreshFromState();
    void showTransientMessage(const QString &message);
    void setTabActive(QToolButton *btn, bool active);

    AppState *m_state = nullptr;
    QToolButton *m_homeBtn = nullptr;
    QToolButton *m_settingsBtn = nullptr;
    QToolButton *m_playerBtn = nullptr;
    QLabel *m_statusIcon = nullptr;
    QLabel *m_statusLabel = nullptr;
    QToolButton *m_collapseBtn = nullptr;
    QTimer *m_transientTimer = nullptr;
    QString m_transientMessage;
    quintptr m_cachedIconHwnd = 0;
    QPixmap m_cachedIconPm;
};

} // namespace obscam::ui
