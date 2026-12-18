#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QVector>

class QListWidget;
class QPushButton;

namespace obscam::ui {

// Native light Edit Presets dialog (B353) with Add/Delete/Rename/Up/Down and
// atomic Cancel/Esc rollback.
class PresetManagerDialog final : public QDialog {
    Q_OBJECT

public:
    PresetManagerDialog(const QVector<UserFormatPreset> &presets,
                        const VideoFormatSettings &currentFormat,
                        QWidget *centerOver = nullptr);

    const QVector<UserFormatPreset> &resultPresets() const { return m_draft; }

    // Modal name prompt enforcing trimmed non-empty, case-insensitive unique names.
    static bool promptPresetName(const QString &title,
                                 const QString &prompt,
                                 const QString &initial,
                                 const QVector<UserFormatPreset> &existing,
                                 int ignoreIndex,
                                 QWidget *centerOver,
                                 QString *outName);

private:
    void rebuildList(int selectRow);
    void updateButtonStates();
    void onAdd();
    void onDelete();
    void onRename();
    void onMove(int delta);

    QVector<UserFormatPreset> m_draft;
    VideoFormatSettings m_currentFormat;
    QListWidget *m_list = nullptr;
    QPushButton *m_addBtn = nullptr;
    QPushButton *m_deleteBtn = nullptr;
    QPushButton *m_renameBtn = nullptr;
    QPushButton *m_upBtn = nullptr;
    QPushButton *m_downBtn = nullptr;
};

} // namespace obscam::ui
