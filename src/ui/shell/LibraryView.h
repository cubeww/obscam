#pragma once

#include "core/AppTypes.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;
class QToolButton;

namespace obscam {
class AppState;
class LibraryIndex;
}

namespace obscam::ui {

namespace detail {
class InspectorPreviewWidget;
class LibraryItemDelegate;
class LibraryListModel;
class LibraryListView;
}

// Media library tab (Videos / Audios / Images) replicating Bandicam's layout:
// path & subfolder switcher, list/thumbnail grid toggle, async thumbnails and
// metadata inspector, inline F2 stem rename, Recycle Bin delete, Ctrl+A
// multi-select, and kind-specific context menus (cloud upload omitted).
class LibraryView final : public QWidget {
    Q_OBJECT

public:
    LibraryView(MediaKind kind, AppState *state, LibraryIndex *index, QWidget *parent = nullptr);

signals:
    void playFileRequested(const QString &filePath, obscam::MediaKind kind);
    void editFileRequested(const QString &filePath, obscam::MediaKind kind);

private:
    void refreshFromState();
    void refreshPathBar();
    void reloadEntries(const QString &selectPathOverride = {});
    void updateViewMode(bool grid);
    void updateInspector();
    void updateFooter();
    void chooseFolder();
    void showSubfolderMenu();
    void showSortMenu();
    void showContextMenu(const QPoint &viewportPos);
    void startRenameSelected();
    void performRename(const QString &oldPath, const QString &rawInput);
    void deleteSelected();
    void activateSelected();
    void editSelected();
    void selectAllItems();
    QStringList selectedPaths() const;
    QString currentPath() const;
    void restoreSelection(const QSet<QString> &keys, const QString &preferredCurrentKey);

    MediaKind m_kind = MediaKind::Video;
    AppState *m_state = nullptr;
    LibraryIndex *m_index = nullptr;

    QPushButton *m_rootPathBtn = nullptr;
    QToolButton *m_subMenuBtn = nullptr;
    QLabel *m_subPathLabel = nullptr;
    QToolButton *m_folderBtn = nullptr;
    QToolButton *m_listBtn = nullptr;
    QToolButton *m_gridBtn = nullptr;

    detail::LibraryListView *m_listView = nullptr;
    detail::LibraryListModel *m_model = nullptr;
    detail::LibraryItemDelegate *m_delegate = nullptr;
    QLabel *m_emptyLabel = nullptr;

    QLabel *m_statusLabel = nullptr;
    QPushButton *m_sortBtn = nullptr;

    detail::InspectorPreviewWidget *m_preview = nullptr;
    QLabel *m_infoLabel = nullptr;
    QToolButton *m_trashBtn = nullptr;
    QPushButton *m_primaryBtn = nullptr;
    QPushButton *m_editBtn = nullptr;

    bool m_gridMode = false;
    LibrarySort m_lastSort = LibrarySort::Date;
    bool m_modalBusy = false;
    bool m_pendingReload = false;
};

} // namespace obscam::ui
