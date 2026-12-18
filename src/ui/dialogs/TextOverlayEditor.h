#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QSize>
#include <array>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;

namespace obscam::ui {

class TextPreviewCanvas;

// Native light 938x491 modal editor for a single Text Overlay item (B091-B095).
class TextOverlayEditor final : public QDialog {
    Q_OBJECT

public:
    TextOverlayEditor(const TextOverlayItem &current, const QSize &videoSize,
                      bool selectAllOnOpen, QWidget *centerOver = nullptr);

    const TextOverlayItem &resultItem() const { return m_draft; }

private:
    void openMacroMenu();
    void updateAlignButtons();
    void updateSwatches();
    void refreshPreview();

    TextOverlayItem m_draft;
    QSize m_videoSize;

    TextPreviewCanvas *m_preview = nullptr;
    QTimer *m_tickTimer = nullptr;
    std::array<QToolButton *, 3> m_hAlignBtns{};
    std::array<QToolButton *, 3> m_vAlignBtns{};
    QPlainTextEdit *m_textEdit = nullptr;
    QPushButton *m_macroBtn = nullptr;
    QPushButton *m_fontBtn = nullptr;
    QSlider *m_sizeSlider = nullptr;
    QLabel *m_sizeVal = nullptr;
    QSlider *m_marginSlider = nullptr;
    QLabel *m_marginVal = nullptr;
    QSlider *m_alphaSlider = nullptr;
    QLabel *m_alphaVal = nullptr;
    QPushButton *m_textColorBtn = nullptr;
    QCheckBox *m_outlineCheck = nullptr;
    QPushButton *m_outlineColorBtn = nullptr;
    QCheckBox *m_shadowCheck = nullptr;
    QPushButton *m_shadowColorBtn = nullptr;
};

} // namespace obscam::ui
