#include "ui/dialogs/TextOverlayEditor.h"

#include "core/TextMacros.h"
#include "platform/WindowUtils.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QFont>
#include <QFontDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {
namespace {

void paintCheckerboard(QPainter &p, const QRect &r, int tile = 10)
{
    const QColor c0(255, 255, 255);
    const QColor c1(188, 188, 188);
    for (int y = r.top(); y <= r.bottom(); y += tile) {
        for (int x = r.left(); x <= r.right(); x += tile) {
            const bool alt = (((x / tile) + (y / tile)) & 1) != 0;
            p.fillRect(x, y, tile, tile, alt ? c1 : c0);
        }
    }
}

QIcon makeHAlignIcon(int mode)
{
    QPixmap pm(18, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setPen(QPen(QColor(30, 41, 59), 1.4));
    const int widths[4] = {14, 10, 14, 8};
    for (int i = 0; i < 4; ++i) {
        const int y = 2 + i * 3;
        const int w = widths[i];
        int x = 2;
        if (mode == 1) x = (18 - w) / 2;
        else if (mode == 2) x = 16 - w;
        p.drawLine(x, y, x + w, y);
    }
    return QIcon(pm);
}

QIcon makeVAlignIcon(int mode)
{
    QPixmap pm(18, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setPen(QPen(QColor(30, 41, 59), 1.6));
    int y = 2;
    if (mode == 1) y = 7;
    else if (mode == 2) y = 11;
    p.drawLine(2, y, 16, y);
    p.setPen(QPen(QColor(100, 116, 139), 1.2));
    p.drawLine(4, y == 2 ? 5 : (y == 11 ? 8 : 4), 14, y == 2 ? 5 : (y == 11 ? 8 : 4));
    return QIcon(pm);
}

void styleLightSwatch(QPushButton *btn, const QColor &c)
{
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: 1px solid #334155; border-radius: 1px; }"
        "QPushButton:disabled { opacity: 0.4; }").arg(c.name()));
}

} // namespace

class TextPreviewCanvas final : public QWidget {
public:
    explicit TextPreviewCanvas(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent, true);
    }

    TextOverlayItem item;
    QSize videoSize{1920, 1080};

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter p(this);
        paintCheckerboard(p, rect(), 10);
        TextMacros::paintItem(p, QRectF(rect().adjusted(2, 2, -2, -2)), item, 0, videoSize);
        p.setPen(QColor(100, 116, 139));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
};

TextOverlayEditor::TextOverlayEditor(const TextOverlayItem &current, const QSize &videoSize,
                                     bool selectAllOnOpen, QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(current)
    , m_videoSize(videoSize.width() >= 16 ? videoSize : QSize(1920, 1080))
{
    setWindowTitle(QStringLiteral("Text overlay settings"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::MSWindowsFixedSizeDialogHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(938, 491);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 14, 14, 12);
    root->setSpacing(10);

    auto *mainRow = new QHBoxLayout();
    mainRow->setSpacing(14);

    m_preview = new TextPreviewCanvas(this);
    m_preview->setMinimumSize(596, 408);
    mainRow->addWidget(m_preview, 1);

    auto *box = new QGroupBox(QStringLiteral("Settings"), this);
    box->setFixedWidth(298);
    auto *bl = new QVBoxLayout(box);
    bl->setContentsMargins(12, 16, 12, 12);
    bl->setSpacing(10);

    // Alignment row
    auto *alignRow = new QHBoxLayout();
    alignRow->setSpacing(4);
    for (int i = 0; i < 3; ++i) {
        auto *b = new QToolButton(box);
        b->setFixedSize(30, 26);
        b->setCheckable(true);
        b->setIcon(makeHAlignIcon(i));
        b->setIconSize({18, 14});
        b->setToolTip(i == 0 ? QStringLiteral("Align left") : (i == 1 ? QStringLiteral("Align center") : QStringLiteral("Align right")));
        connect(b, &QToolButton::clicked, this, [this, i]() {
            m_draft.hAlign = i;
            updateAlignButtons();
            refreshPreview();
        });
        alignRow->addWidget(b);
        m_hAlignBtns[static_cast<size_t>(i)] = b;
    }
    alignRow->addStretch();
    for (int i = 0; i < 3; ++i) {
        auto *b = new QToolButton(box);
        b->setFixedSize(30, 26);
        b->setCheckable(true);
        b->setIcon(makeVAlignIcon(i));
        b->setIconSize({18, 14});
        b->setToolTip(i == 0 ? QStringLiteral("Align top") : (i == 1 ? QStringLiteral("Align middle") : QStringLiteral("Align bottom")));
        connect(b, &QToolButton::clicked, this, [this, i]() {
            m_draft.vAlign = i;
            updateAlignButtons();
            refreshPreview();
        });
        alignRow->addWidget(b);
        m_vAlignBtns[static_cast<size_t>(i)] = b;
    }
    bl->addLayout(alignRow);

    m_textEdit = new QPlainTextEdit(m_draft.text, box);
    m_textEdit->setObjectName(QStringLiteral("TextOverlayEdit"));
    m_textEdit->setFixedHeight(78);
    connect(m_textEdit, &QPlainTextEdit::textChanged, this, [this]() {
        m_draft.text = m_textEdit->toPlainText();
        refreshPreview();
    });
    bl->addWidget(m_textEdit);

    m_macroBtn = new QPushButton(QStringLiteral("Add text macro (Date, Time...)"), box);
    m_macroBtn->setFixedHeight(26);
    connect(m_macroBtn, &QPushButton::clicked, this, &TextOverlayEditor::openMacroMenu);
    bl->addWidget(m_macroBtn);

    bl->addSpacing(4);
    auto *g = new QGridLayout();
    g->setHorizontalSpacing(8);
    g->setVerticalSpacing(8);
    g->setColumnMinimumWidth(0, 74);
    g->setColumnStretch(1, 1);
    g->setColumnMinimumWidth(2, 34);

    g->addWidget(new QLabel(QStringLiteral("Font:"), box), 0, 0);
    m_fontBtn = new QPushButton(m_draft.fontFamily, box);
    m_fontBtn->setFixedHeight(26);
    connect(m_fontBtn, &QPushButton::clicked, this, [this]() {
        QFont cur(m_draft.fontFamily);
        cur.setBold(m_draft.bold);
        cur.setItalic(m_draft.italic);
        cur.setPointSize(12);
        bool ok = false;
        const QFont chosen = QFontDialog::getFont(&ok, cur, this, QStringLiteral("Select Font"));
        if (ok) {
            m_draft.fontFamily = chosen.family();
            m_draft.bold = chosen.bold();
            m_draft.italic = chosen.italic();
            m_fontBtn->setText(m_draft.fontFamily);
            refreshPreview();
        }
    });
    g->addWidget(m_fontBtn, 0, 1, 1, 2);

    g->addWidget(new QLabel(QStringLiteral("Size:"), box), 1, 0);
    m_sizeSlider = new QSlider(Qt::Horizontal, box);
    m_sizeSlider->setRange(6, 80);
    m_sizeSlider->setValue(m_draft.fontSize);
    m_sizeVal = new QLabel(QString::number(m_draft.fontSize), box);
    m_sizeVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_sizeSlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.fontSize = v;
        m_sizeVal->setText(QString::number(v));
        refreshPreview();
    });
    g->addWidget(m_sizeSlider, 1, 1);
    g->addWidget(m_sizeVal, 1, 2);

    g->addWidget(new QLabel(QStringLiteral("Margin:"), box), 2, 0);
    m_marginSlider = new QSlider(Qt::Horizontal, box);
    m_marginSlider->setRange(0, 250);
    m_marginSlider->setValue(qRound(m_draft.marginPct * 10.0));
    m_marginVal = new QLabel(QString::number(m_draft.marginPct, 'f', 1), box);
    m_marginVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_marginSlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.marginPct = static_cast<double>(v) / 10.0;
        m_marginVal->setText(QString::number(m_draft.marginPct, 'f', 1));
        refreshPreview();
    });
    g->addWidget(m_marginSlider, 2, 1);
    g->addWidget(m_marginVal, 2, 2);

    g->addWidget(new QLabel(QStringLiteral("Alpha:"), box), 3, 0);
    m_alphaSlider = new QSlider(Qt::Horizontal, box);
    m_alphaSlider->setRange(0, 100);
    m_alphaSlider->setValue(m_draft.transparencyPct);
    m_alphaVal = new QLabel(QStringLiteral("%1%").arg(m_draft.transparencyPct), box);
    m_alphaVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_alphaSlider, &QSlider::valueChanged, this, [this](int v) {
        m_draft.transparencyPct = v;
        m_alphaVal->setText(QStringLiteral("%1%").arg(v));
        refreshPreview();
    });
    g->addWidget(m_alphaSlider, 3, 1);
    g->addWidget(m_alphaVal, 3, 2);

    g->setRowMinimumHeight(4, 6);

    g->addWidget(new QLabel(QStringLiteral("Text color:"), box), 5, 0);
    m_textColorBtn = new QPushButton(box);
    m_textColorBtn->setFixedSize(60, 22);
    connect(m_textColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.textColor, this, QStringLiteral("Text color"));
        if (c.isValid()) {
            m_draft.textColor = c;
            updateSwatches();
            refreshPreview();
        }
    });
    g->addWidget(m_textColorBtn, 5, 1, 1, 2, Qt::AlignRight);

    m_outlineCheck = new QCheckBox(QStringLiteral("Outline:"), box);
    m_outlineCheck->setChecked(m_draft.outline);
    connect(m_outlineCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.outline = on;
        m_outlineColorBtn->setEnabled(on);
        refreshPreview();
    });
    m_outlineColorBtn = new QPushButton(box);
    m_outlineColorBtn->setFixedSize(60, 22);
    m_outlineColorBtn->setEnabled(m_draft.outline);
    connect(m_outlineColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.outlineColor, this, QStringLiteral("Outline color"));
        if (c.isValid()) {
            m_draft.outlineColor = c;
            updateSwatches();
            refreshPreview();
        }
    });
    g->addWidget(m_outlineCheck, 6, 0);
    g->addWidget(m_outlineColorBtn, 6, 1, 1, 2, Qt::AlignRight);

    m_shadowCheck = new QCheckBox(QStringLiteral("Shadow:"), box);
    m_shadowCheck->setChecked(m_draft.shadow);
    connect(m_shadowCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.shadow = on;
        m_shadowColorBtn->setEnabled(on);
        refreshPreview();
    });
    m_shadowColorBtn = new QPushButton(box);
    m_shadowColorBtn->setFixedSize(60, 22);
    m_shadowColorBtn->setEnabled(m_draft.shadow);
    connect(m_shadowColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_draft.shadowColor, this, QStringLiteral("Shadow color"));
        if (c.isValid()) {
            m_draft.shadowColor = c;
            updateSwatches();
            refreshPreview();
        }
    });
    g->addWidget(m_shadowCheck, 7, 0);
    g->addWidget(m_shadowColorBtn, 7, 1, 1, 2, Qt::AlignRight);

    bl->addLayout(g);
    bl->addStretch();
    mainRow->addWidget(box);
    root->addLayout(mainRow, 1);

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setFixedSize(96, 26);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(96, 26);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(okBtn);
    btns->addSpacing(8);
    btns->addWidget(cancelBtn);
    root->addLayout(btns);

    m_tickTimer = new QTimer(this);
    m_tickTimer->setInterval(1000);
    connect(m_tickTimer, &QTimer::timeout, this, [this]() {
        if (TextMacros::containsMacro(m_draft.text)) {
            refreshPreview();
        }
    });
    m_tickTimer->start();

    updateAlignButtons();
    updateSwatches();
    refreshPreview();

    if (selectAllOnOpen) {
        m_textEdit->setFocus();
        m_textEdit->selectAll();
    }

    if (centerOver) {
        if (!windowHandle()) winId();
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

void TextOverlayEditor::openMacroMenu()
{
    QMenu menu(this);
    menu.setMinimumWidth(296);
    const auto entries = TextMacros::menuEntries(0, m_videoSize);
    for (const auto &e : entries) {
        const QString token = e.first;
        connect(menu.addAction(token + QLatin1Char('\t') + e.second), &QAction::triggered, this, [this, token]() {
            m_textEdit->insertPlainText(token);
            m_textEdit->setFocus();
        });
    }
    menu.exec(m_macroBtn->mapToGlobal(QPoint(0, m_macroBtn->height())));
}

void TextOverlayEditor::updateAlignButtons()
{
    for (int i = 0; i < 3; ++i) {
        m_hAlignBtns[static_cast<size_t>(i)]->setChecked(m_draft.hAlign == i);
        m_vAlignBtns[static_cast<size_t>(i)]->setChecked(m_draft.vAlign == i);
    }
}

void TextOverlayEditor::updateSwatches()
{
    styleLightSwatch(m_textColorBtn, m_draft.textColor);
    styleLightSwatch(m_outlineColorBtn, m_draft.outlineColor);
    styleLightSwatch(m_shadowColorBtn, m_draft.shadowColor);
}

void TextOverlayEditor::refreshPreview()
{
    m_preview->item = m_draft;
    m_preview->videoSize = m_videoSize;
    m_preview->update();
}

} // namespace obscam::ui
