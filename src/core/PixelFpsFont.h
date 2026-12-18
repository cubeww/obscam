#pragma once

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPoint>
#include <QSize>
#include <QString>
#include <cstdint>

namespace obscam {

// Classic 3x5 blocky pixel-grid FPS digit renderer (4x4 cells + 1 px outline =
// 14x22 px per digit at default scale), shared by FpsHudOverlay, SceneGraph's
// burned-in video FPS source, and FpsPage's anchor preview grid.
namespace pixel_fps {

constexpr int kGlyphCols = 3;
constexpr int kGlyphRows = 5;
constexpr int kHudCellPx = 4;
constexpr int kHudOutlinePx = 1;
constexpr int kHudGapPx = 4;

inline uint16_t glyphMask(QChar ch)
{
    // 15-bit row-major mask: bit 14 = (0, 0), bit 0 = (2, 4).
    switch (ch.unicode()) {
    case '0': return 0b111'101'101'101'111;
    case '1': return 0b010'110'010'010'111;
    case '2': return 0b111'001'111'100'111;
    case '3': return 0b111'001'111'001'111;
    case '4': return 0b101'101'111'001'001;
    case '5': return 0b111'100'111'001'111;
    case '6': return 0b111'100'111'101'111;
    case '7': return 0b111'001'001'001'001;
    case '8': return 0b111'101'111'101'111;
    case '9': return 0b111'101'111'001'111;
    case '-': return 0b000'000'111'000'000;
    default: return 0;
    }
}

inline QColor statusColor(bool recording, bool paused)
{
    if (recording) {
        return QColor(0xff, 0x00, 0x00);
    }
    if (paused) {
        return QColor(0xff, 0xd4, 0x00);
    }
    return QColor(0x00, 0xff, 0x00);
}

inline QSize measure(const QString &text, int cellPx = kHudCellPx, int outlinePx = kHudOutlinePx,
                     int gapPx = kHudGapPx)
{
    int count = 0;
    for (QChar ch : text) {
        if (glyphMask(ch) != 0) {
            ++count;
        }
    }
    if (count == 0 || cellPx <= 0) {
        return {};
    }
    const int digitW = kGlyphCols * cellPx;
    const int digitH = kGlyphRows * cellPx;
    const int fillW = count * digitW + (count - 1) * gapPx;
    return {fillW + outlinePx * 2, digitH + outlinePx * 2};
}

inline void draw(QPainter *painter, const QPoint &origin, const QString &text, const QColor &fillColor,
                 int cellPx = kHudCellPx, int outlinePx = kHudOutlinePx, int gapPx = kHudGapPx)
{
    if (!painter || cellPx <= 0) {
        return;
    }
    const int stride = kGlyphCols * cellPx + gapPx;
    const int baseX = origin.x() + outlinePx;
    const int baseY = origin.y() + outlinePx;

    auto paintPass = [&](const QColor &color, int expand) {
        int gx = baseX;
        for (QChar ch : text) {
            const uint16_t mask = glyphMask(ch);
            if (mask == 0) {
                continue;
            }
            for (int r = 0; r < kGlyphRows; ++r) {
                for (int c = 0; c < kGlyphCols; ++c) {
                    const int bit = (kGlyphRows - 1 - r) * kGlyphCols + (kGlyphCols - 1 - c);
                    if ((mask & (1u << bit)) != 0u) {
                        painter->fillRect(gx + c * cellPx - expand,
                                          baseY + r * cellPx - expand,
                                          cellPx + expand * 2,
                                          cellPx + expand * 2,
                                          color);
                    }
                }
            }
            gx += stride;
        }
    };

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    if (outlinePx > 0) {
        paintPass(Qt::black, outlinePx);
    }
    paintPass(fillColor, 0);
    painter->restore();
}

inline QImage renderImage(const QString &text, const QColor &fillColor, int cellPx = kHudCellPx,
                          int outlinePx = kHudOutlinePx, int gapPx = kHudGapPx)
{
    const QSize sz = measure(text, cellPx, outlinePx, gapPx);
    if (sz.isEmpty()) {
        return {};
    }
    QImage img(sz, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter p(&img);
    draw(&p, QPoint(0, 0), text, fillColor, cellPx, outlinePx, gapPx);
    return img;
}

} // namespace pixel_fps
} // namespace obscam
