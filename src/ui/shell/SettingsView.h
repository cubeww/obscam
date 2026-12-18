#pragma once

#include "core/AppTypes.h"
#include "obs/ObsEngine.h"

#include <QMap>
#include <QWidget>

class QPushButton;
class QStackedWidget;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class GeneralPage;
class VideoPage;

// Settings shell with a dynamic 150px left rail (General, optional FPS in Game
// mode, Video+Image or Audio in Audio-only mode, About) and right content stack.
class SettingsView final : public QWidget {
    Q_OBJECT

public:
    SettingsView(AppState *state, const ObsRuntimeSummary &obsSummary, QWidget *parent = nullptr);
    QPoint presetsAnchorGlobal() const;
    void setScheduleSummary(const QString &text);

signals:
    void openAdvancedRequested();
    void openScheduleRequested();
    void openAutoCompleteRequested();
    void openRecordSettingsRequested();
    void openFormatSettingsRequested();
    void openPresetsRequested();
    void openAudioRecordSettingsRequested();
    void openAudioFormatSettingsRequested();
    void openImageLogoSettingsRequested();

private:
    void refreshFromState();

    AppState *m_state = nullptr;
    QMap<SettingsPage, QPushButton *> m_railButtons;
    QMap<SettingsPage, QString> m_railIcons;
    QStackedWidget *m_pageStack = nullptr;
    GeneralPage *m_generalPage = nullptr;
    VideoPage *m_videoPage = nullptr;
    QMap<SettingsPage, QWidget *> m_pages;
};

} // namespace obscam::ui
