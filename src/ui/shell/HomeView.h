#pragma once

#include "core/AppTypes.h"

#include <QMap>
#include <QWidget>

class QPushButton;
class QStackedWidget;

namespace obscam {
class AppState;
class LibraryIndex;
}

namespace obscam::ui {

class GetStartedView;
class ModeDetailView;

class HomeView final : public QWidget {
    Q_OBJECT

public:
    HomeView(AppState *state, LibraryIndex *libraryIndex, QWidget *parent = nullptr);

signals:
    void startStopRequested();
    void selectAreaRequested();
    void pickWindowRequested();
    void windowSelectedByHandle(quintptr hwnd);
    void showRegionFrameRequested();
    void showRegionToolbarRequested();
    void openPlayerRequested();
    void openAdvancedRequested();
    void openRecordSettingsRequested();
    void openFormatSettingsRequested();
    void openScheduleRequested();
    void playMediaRequested(const QString &filePath, obscam::MediaKind kind);
    void editMediaRequested(const QString &filePath, obscam::MediaKind kind);

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    LibraryIndex *m_libraryIndex = nullptr;
    QMap<HomeTab, QPushButton *> m_tabButtons;
    QStackedWidget *m_tabStack = nullptr;
    QStackedWidget *m_startStack = nullptr;
};

} // namespace obscam::ui
