#include "ui/overlays/DrawingToolbar.h"

#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"
#include "ui/theme/IconProvider.h"

#include <QColorDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QShowEvent>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kToolbarW = 67;
constexpr int kToolbarH = 354;
constexpr int kHeaderH = 22;

QIcon drawToolIcon(const QString &kind, const QColor &c)
{
    QPixmap pm(18, 18);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(c, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);

    if (kind == QLatin1String("board")) {
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 190));
        p.drawRect(3, 3, 12, 8);
        p.setBrush(Qt::NoBrush);
        p.drawLine(9, 11, 9, 14);
        p.drawLine(6, 15, 9, 12);
        p.drawLine(12, 15, 9, 12);
    } else if (kind == QLatin1String("cursor")) {
        QPolygonF poly{{5, 2}, {5, 14}, {8, 11}, {10.5, 15.5}, {12.2, 14.6}, {9.8, 10.2}, {13.5, 10.2}};
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawPolygon(poly);
    } else if (kind == QLatin1String("pen")) {
        p.drawLine(3, 15, 6, 14);
        p.drawLine(3, 15, 4, 12);
        p.drawLine(4, 12, 13, 3);
        p.drawLine(6, 14, 15, 5);
        p.drawLine(13, 3, 15, 5);
    } else if (kind == QLatin1String("highlighter")) {
        p.setBrush(c);
        QPolygonF poly{{5, 11}, {12, 4}, {15, 7}, {8, 14}};
        p.drawPolygon(poly);
        p.drawLine(3, 15, 7, 15);
    } else if (kind == QLatin1String("line")) {
        p.drawLine(3, 15, 15, 3);
    } else if (kind == QLatin1String("arrow")) {
        p.drawLine(3, 15, 14, 4);
        p.setBrush(c);
        QPolygonF head{{15, 3}, {9, 4.5}, {13.5, 9}};
        p.drawPolygon(head);
    } else if (kind == QLatin1String("box")) {
        p.drawRect(3, 4, 12, 10);
    } else if (kind == QLatin1String("ellipse")) {
        p.drawEllipse(3, 4, 12, 10);
    } else if (kind == QLatin1String("number")) {
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(6.5, 7.5), 4.0, 4.0);
        p.drawEllipse(QPointF(12.0, 8.5), 3.6, 3.6);
        p.drawEllipse(QPointF(8.5, 12.2), 3.6, 3.6);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(6);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(18, 25, 36));
        p.drawText(QRectF(2.5, 3.5, 8, 8), Qt::AlignCenter, QStringLiteral("1"));
        p.drawText(QRectF(8.4, 4.9, 7.2, 7.2), Qt::AlignCenter, QStringLiteral("2"));
        p.drawText(QRectF(4.9, 8.6, 7.2, 7.2), Qt::AlignCenter, QStringLiteral("3"));
    } else if (kind == QLatin1String("text")) {
        p.drawLine(4, 4, 14, 4);
        p.drawLine(9, 4, 9, 14);
        p.drawLine(6.5, 14, 11.5, 14);
    } else if (kind == QLatin1String("eraser")) {
        QPolygonF poly{{3, 11}, {10, 4}, {15, 9}, {9, 15}, {6, 15}};
        p.drawPolygon(poly);
        p.drawLine(7, 7, 12, 12);
    } else if (kind == QLatin1String("clear")) {
        p.drawLine(4, 5, 14, 5);
        p.drawRect(5, 5, 8, 10);
        p.drawLine(7, 3, 11, 3);
        p.drawLine(7.5, 8, 7.5, 12.5);
        p.drawLine(10.5, 8, 10.5, 12.5);
    } else if (kind == QLatin1String("undo")) {
        p.drawArc(4, 6, 10, 8, 0, 180 * 16);
        p.drawLine(4, 10, 4, 6);
        p.drawLine(4, 10, 8, 10);
    } else if (kind == QLatin1String("redo")) {
        p.drawArc(4, 6, 10, 8, 0, 180 * 16);
        p.drawLine(14, 10, 14, 6);
        p.drawLine(14, 10, 10, 10);
    }
    return QIcon(pm);
}

QFrame *makeSep(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setFixedHeight(1);
    f->setStyleSheet(QStringLiteral("background-color: #2b3a4e; border: none;"));
    return f;
}

} // namespace

DrawingToolbar::DrawingToolbar(DrawingOverlay *overlay, QWidget *parent)
    : QWidget(parent)
    , m_overlay(overlay)
{
    setObjectName(QStringLiteral("DrawingToolbar"));
    setWindowTitle(QStringLiteral("Obscam Drawing Toolbar"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setFixedSize(kToolbarW, kToolbarH);
    setStyleSheet(QStringLiteral(
        "QWidget#DrawingToolbar { background-color: #141c27; border: 1px solid #2b3a4e; }"
        "QToolButton { background: transparent; border: none; border-radius: 2px; color: #e2e8f0; font-size: 11px; font-weight: 600; }"
        "QToolButton:hover:enabled { background-color: rgba(255,255,255,0.10); }"
        "QToolButton[active=\"true\"] { background-color: #2d92fe; }"
        "QToolButton:disabled { color: #475569; }"
        "QToolButton#CloseBtn:hover { background-color: #c42b1c; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(3, 2, 3, 4);
    root->setSpacing(4);

    // Header
    auto *hdr = new QHBoxLayout();
    hdr->setContentsMargins(0, 0, 0, 0);
    hdr->addStretch();
    auto *closeBtn = new QToolButton(this);
    closeBtn->setObjectName(QStringLiteral("CloseBtn"));
    closeBtn->setFixedSize(22, kHeaderH - 2);
    closeBtn->setIcon(makeTintedIcon(QStringLiteral("win-close"), {10, 10}, QColor(0xcb, 0xd5, 0xe1)));
    closeBtn->setToolTip(tr("Exit drawing mode") + QStringLiteral(" (Ctrl+Alt+D)"));
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QToolButton::clicked, this, &DrawingToolbar::closeRequested);
    hdr->addWidget(closeBtn);
    root->addLayout(hdr);
    root->addWidget(makeSep(this));

    // 2x6 tool grid
    auto *grid = new QGridLayout();
    grid->setContentsMargins(1, 2, 1, 2);
    grid->setHorizontalSpacing(2);
    grid->setVerticalSpacing(2);

    auto makeBtn = [&](const QString &iconKind, const QString &tip) {
        auto *b = new QToolButton(this);
        b->setFixedSize(28, 28);
        b->setIconSize({18, 18});
        b->setProperty("iconKind", iconKind);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_boardBtn = makeBtn(QStringLiteral("board"), tr("Whiteboard") + QStringLiteral(" (Ctrl+Alt+Q)"));
    connect(m_boardBtn, &QToolButton::clicked, this, [this]() { m_overlay->toggleWhiteboard(); });
    grid->addWidget(m_boardBtn, 0, 0);

    auto addTool = [&](int r, int c, DrawingTool t, const QString &kind, const QString &tip) {
        auto *b = makeBtn(kind, tip);
        connect(b, &QToolButton::clicked, this, [this, t]() { m_overlay->setTool(t); });
        grid->addWidget(b, r, c);
        m_toolBtns.insert(t, b);
    };
    addTool(0, 1, DrawingTool::Cursor, QStringLiteral("cursor"), tr("Cursor") + QStringLiteral(" (Ctrl+Alt+1)"));
    addTool(1, 0, DrawingTool::Pen, QStringLiteral("pen"), tr("Pen") + QStringLiteral(" (Ctrl+Alt+2)"));
    addTool(1, 1, DrawingTool::Highlighter, QStringLiteral("highlighter"), tr("Highlighter") + QStringLiteral(" (Ctrl+Alt+3)"));
    addTool(2, 0, DrawingTool::Line, QStringLiteral("line"), tr("Line") + QStringLiteral(" (Ctrl+Alt+4)"));
    addTool(2, 1, DrawingTool::Arrow, QStringLiteral("arrow"), tr("Arrow") + QStringLiteral(" (Ctrl+Alt+5)"));
    addTool(3, 0, DrawingTool::Box, QStringLiteral("box"), tr("Box") + QStringLiteral(" (Ctrl+Alt+6)"));
    addTool(3, 1, DrawingTool::Ellipse, QStringLiteral("ellipse"), tr("Ellipse") + QStringLiteral(" (Ctrl+Alt+O)"));
    addTool(4, 0, DrawingTool::Numbering, QStringLiteral("number"), tr("Numbering") + QStringLiteral(" (Ctrl+Alt+7)"));
    addTool(4, 1, DrawingTool::Text, QStringLiteral("text"), tr("Text") + QStringLiteral(" (Ctrl+Alt+8)"));
    addTool(5, 0, DrawingTool::Eraser, QStringLiteral("eraser"), tr("Eraser") + QStringLiteral(" (Ctrl+Alt+9)"));

    m_clearBtn = makeBtn(QStringLiteral("clear"), tr("Clear all") + QStringLiteral(" (Ctrl+Alt+0)"));
    m_clearBtn->setIcon(drawToolIcon(QStringLiteral("clear"), QColor(0xcb, 0xd5, 0xe1)));
    connect(m_clearBtn, &QToolButton::clicked, this, [this]() { m_overlay->clearAll(); });
    grid->addWidget(m_clearBtn, 5, 1);
    root->addLayout(grid);

    root->addWidget(makeSep(this));

    // Active color swatch + width/size selector
    auto *cwRow = new QHBoxLayout();
    cwRow->setContentsMargins(2, 3, 2, 2);
    cwRow->setSpacing(4);
    m_colorSwatch = new QPushButton(this);
    m_colorSwatch->setFixedSize(24, 22);
    m_colorSwatch->setToolTip(tr("Custom color..."));
    m_colorSwatch->setCursor(Qt::PointingHandCursor);
    connect(m_colorSwatch, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_overlay->activeColor(), this, tr("Drawing color"));
        if (c.isValid()) {
            m_overlay->setActiveColor(c);
        }
    });
    cwRow->addWidget(m_colorSwatch);

    m_widthBtn = new QToolButton(this);
    m_widthBtn->setFixedSize(28, 22);
    m_widthBtn->setToolTip(tr("Line width / size"));
    m_widthBtn->setCursor(Qt::PointingHandCursor);
    connect(m_widthBtn, &QToolButton::clicked, this, &DrawingToolbar::openWidthMenu);
    cwRow->addWidget(m_widthBtn);
    root->addLayout(cwRow);

    // 3x3 palette dots (matching u-drawfull.jpg)
    static const char *kPalette[9] = {
        "#ff0000", "#ff8000", "#ffff00",
        "#00ff00", "#00ffff", "#0080ff",
        "#0000ff", "#8000ff", "#ff00ff",
    };
    auto *pal = new QGridLayout();
    pal->setContentsMargins(2, 2, 2, 2);
    pal->setHorizontalSpacing(3);
    pal->setVerticalSpacing(3);
    for (int i = 0; i < 9; ++i) {
        const QColor c(QString::fromLatin1(kPalette[i]));
        auto *dot = new QPushButton(this);
        dot->setFixedSize(16, 16);
        dot->setCursor(Qt::PointingHandCursor);
        dot->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: %1; border: 1px solid #0f1722; border-radius: 8px; }"
            "QPushButton:hover { border: 1.5px solid #ffffff; }").arg(c.name()));
        connect(dot, &QPushButton::clicked, this, [this, c]() { m_overlay->setActiveColor(c); });
        pal->addWidget(dot, i / 3, i % 3);
    }
    root->addLayout(pal);

    root->addWidget(makeSep(this));

    // Undo / Redo row
    auto *urRow = new QHBoxLayout();
    urRow->setContentsMargins(1, 1, 1, 0);
    urRow->setSpacing(2);
    m_undoBtn = makeBtn(QStringLiteral("undo"), tr("Undo") + QStringLiteral(" (Ctrl+Z)"));
    connect(m_undoBtn, &QToolButton::clicked, this, [this]() { m_overlay->undo(); });
    m_redoBtn = makeBtn(QStringLiteral("redo"), tr("Redo") + QStringLiteral(" (Ctrl+Y)"));
    connect(m_redoBtn, &QToolButton::clicked, this, [this]() { m_overlay->redo(); });
    urRow->addWidget(m_undoBtn);
    urRow->addWidget(m_redoBtn);
    root->addLayout(urRow);

    connect(m_overlay, &DrawingOverlay::stateChanged, this, &DrawingToolbar::refreshFromOverlay);
    connect(m_overlay, &DrawingOverlay::activated, this, &QWidget::raise);
    refreshFromOverlay();
}

void DrawingToolbar::showDockedTo(const QRect &physicalBounds)
{
    const QRect logical = platform::DisplayInfo::physicalToLogical(physicalBounds);
    const auto disp = platform::DisplayInfo::displayContaining(physicalBounds.center());
    const QRect dispLog = platform::DisplayInfo::physicalToLogical(disp.physicalRect);

    int x = logical.right() + 6;
    if (x + width() > dispLog.right()) {
        x = qMax(dispLog.left(), logical.right() - width() - 6);
    }
    const int y = qBound(dispLog.top() + 8, logical.top() + 24, qMax(dispLog.top() + 8, dispLog.bottom() - height() - 8));
    move(x, y);
    refreshFromOverlay();
    show();
    raise();
}

void DrawingToolbar::hideToolbar()
{
    if (isVisible()) {
        hide();
    }
}

void DrawingToolbar::refreshFromOverlay()
{
    if (!m_overlay) return;
    const QColor normal(0xcb, 0xd5, 0xe1);
    const QColor disabled(0x47, 0x55, 0x69);

    auto applyActive = [&](QToolButton *b, bool active) {
        b->setProperty("active", active);
        b->setIcon(drawToolIcon(b->property("iconKind").toString(), active ? Qt::white : normal));
        b->style()->unpolish(b);
        b->style()->polish(b);
    };

    applyActive(m_boardBtn, m_overlay->isWhiteboard());
    const DrawingTool cur = m_overlay->tool();
    for (auto it = m_toolBtns.cbegin(); it != m_toolBtns.cend(); ++it) {
        applyActive(it.value(), it.key() == cur);
    }

    m_colorSwatch->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: 1.5px solid #e2e8f0; border-radius: 1px; }")
                                     .arg(m_overlay->activeColor().name()));

    const bool isSizedText = (cur == DrawingTool::Text || cur == DrawingTool::Numbering);
    if (isSizedText) {
        m_widthBtn->setIcon(QIcon());
        m_widthBtn->setText(QString::number(m_overlay->fontSize()));
    } else {
        m_widthBtn->setText(QString());
        QPixmap pm(22, 16);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        const int h = qBound(1, m_overlay->activeStrokeWidth() / 2, 12);
        p.fillRect(1, (16 - h) / 2, 20, h, QColor(0xe2, 0xe8, 0xf0));
        m_widthBtn->setIcon(QIcon(pm));
        m_widthBtn->setIconSize({22, 16});
    }

    const bool canU = m_overlay->canUndo();
    const bool canR = m_overlay->canRedo();
    m_undoBtn->setEnabled(canU);
    m_undoBtn->setIcon(drawToolIcon(QStringLiteral("undo"), canU ? normal : disabled));
    m_redoBtn->setEnabled(canR);
    m_redoBtn->setIcon(drawToolIcon(QStringLiteral("redo"), canR ? normal : disabled));
}

void DrawingToolbar::openWidthMenu()
{
    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background-color: #1f2b3a; border: 1px solid #38495e; color: #e2e8f0; padding: 4px 0; font-size: 12px; }"
        "QMenu::item { padding: 4px 20px; }"
        "QMenu::item:selected { background-color: #2d5f9e; color: #ffffff; }"));

    const DrawingTool cur = m_overlay->tool();
    if (cur == DrawingTool::Text || cur == DrawingTool::Numbering) {
        for (int sz : {12, 16, 20, 24, 28, 36, 48}) {
            QAction *a = menu.addAction(tr("%1 px").arg(sz));
            a->setCheckable(true);
            a->setChecked(m_overlay->fontSize() == sz);
            connect(a, &QAction::triggered, this, [this, sz]() { m_overlay->setFontSize(sz); });
        }
    } else {
        // Exact pen width choices from B256.
        for (int w : {1, 2, 3, 4, 6, 8, 10, 12, 14, 16, 20, 30}) {
            QAction *a = menu.addAction(tr("%1 px").arg(w));
            a->setCheckable(true);
            a->setChecked(m_overlay->activeStrokeWidth() == w);
            connect(a, &QAction::triggered, this, [this, w]() { m_overlay->setActiveStrokeWidth(w); });
        }
    }
    const QPoint gp = m_widthBtn->mapToGlobal(QPoint(0, 0));
    menu.exec(QPoint(gp.x() - menu.sizeHint().width() - 4, gp.y()));
}

void DrawingToolbar::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        event->accept();
        return;
    }
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        if (event->key() == Qt::Key_Z) { m_overlay->undo(); event->accept(); return; }
        if (event->key() == Qt::Key_Y) { m_overlay->redo(); event->accept(); return; }
    }
    QWidget::keyPressEvent(event);
}

void DrawingToolbar::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::applyWindows11RoundedCorners(this, true);
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowExcludeFromCapture(this, true);
}

bool DrawingToolbar::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST) {
            RECT wr{};
            if (GetWindowRect(msg->hwnd, &wr)) {
                const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
                const int lx = qRound((GET_X_LPARAM(msg->lParam) - wr.left) / dpr);
                const int ly = qRound((GET_Y_LPARAM(msg->lParam) - wr.top) / dpr);
                if (ly >= 0 && ly < kHeaderH && lx < width() - 26) {
                    *result = HTCAPTION;
                    return true;
                }
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

} // namespace obscam::ui
