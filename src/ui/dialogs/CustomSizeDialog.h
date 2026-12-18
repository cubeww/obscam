#pragma once

#include <QDialog>
#include <QSize>

class QCheckBox;
class QLineEdit;

namespace obscam::ui {

// Native Windows 11 light dialog for entering a custom capture width and height
// (shared by Rectangle mode, Around Mouse mode, and RegionToolbar).
class CustomSizeDialog final : public QDialog {
    Q_OBJECT

public:
    CustomSizeDialog(const QSize &initialSize, const QString &title = QStringLiteral("Custom size"),
                     QWidget *centerOver = nullptr);

    QSize resultSize() const { return m_result; }

private:
    void onAccept();

    QLineEdit *m_widthEdit = nullptr;
    QLineEdit *m_heightEdit = nullptr;
    QCheckBox *m_keepAspectCheck = nullptr;
    QSize m_initial;
    QSize m_result;
    bool m_syncing = false;
};

} // namespace obscam::ui
