#pragma once

#include "core/Settings.h"

#include <QPainter>
#include <QPair>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QVector>

namespace obscam {

// Live macro expander and shared QPainter renderer for Text Overlays so the
// editor preview, Recording Settings preview, and recorded OBS frames match.
class TextMacros {
public:
    static QString expand(const QString &templ, qint64 elapsedMs, const QSize &videoSize);
    static QVector<QPair<QString, QString>> menuEntries(qint64 elapsedMs, const QSize &videoSize);
    static bool containsMacro(const QString &text);

    static void paintItem(QPainter &painter, const QRectF &canvasRect, const TextOverlayItem &item,
                          qint64 elapsedMs, const QSize &videoSize);
    static void paintAll(QPainter &painter, const QRectF &canvasRect, const QVector<TextOverlayItem> &items,
                         qint64 elapsedMs, const QSize &videoSize);
};

} // namespace obscam
