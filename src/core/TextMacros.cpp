#include "core/TextMacros.h"

#include <QDateTime>
#include <QFont>
#include <QFontMetricsF>
#include <QLocale>
#include <QPainterPath>
#include <QPen>
#include <QStringList>
#include <QtMath>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam {
namespace {

int queryCpuPercent()
{
#ifdef _WIN32
    static std::mutex m;
    static quint64 prevIdle = 0;
    static quint64 prevKernel = 0;
    static quint64 prevUser = 0;
    static int lastPct = 0;

    auto toU64 = [](const FILETIME &ft) -> quint64 {
        return (static_cast<quint64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    };
    FILETIME idleFt{}, kernelFt{}, userFt{};
    if (!GetSystemTimes(&idleFt, &kernelFt, &userFt)) {
        return lastPct;
    }
    const quint64 idle = toU64(idleFt);
    const quint64 kernel = toU64(kernelFt);
    const quint64 user = toU64(userFt);

    std::lock_guard<std::mutex> lock(m);
    if (prevKernel != 0 || prevUser != 0) {
        const quint64 dIdle = idle - prevIdle;
        const quint64 dTotal = (kernel - prevKernel) + (user - prevUser);
        if (dTotal > 0) {
            const double busy = 1.0 - static_cast<double>(dIdle) / static_cast<double>(dTotal);
            lastPct = qBound(0, qRound(busy * 100.0), 100);
        }
    }
    prevIdle = idle;
    prevKernel = kernel;
    prevUser = user;
    return lastPct;
#else
    return 0;
#endif
}

QString queryMemoryText()
{
#ifdef _WIN32
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
        constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
        const double totalGb = static_cast<double>(ms.ullTotalPhys) / kGiB;
        const double usedGb = static_cast<double>(ms.ullTotalPhys - ms.ullAvailPhys) / kGiB;
        return QStringLiteral("%1/%2 GB (%3%)")
            .arg(usedGb, 0, 'f', 1)
            .arg(totalGb, 0, 'f', 1)
            .arg(ms.dwMemoryLoad);
    }
#endif
    return QStringLiteral("0.0/0.0 GB (0%)");
}

QString formatRecTime(qint64 ms)
{
    const qint64 totalSec = qMax<qint64>(0, ms / 1000);
    const qint64 h = totalSec / 3600;
    const qint64 m = (totalSec % 3600) / 60;
    const qint64 s = totalSec % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

} // namespace

bool TextMacros::containsMacro(const QString &text)
{
    return text.contains(QLatin1String("<#"));
}

QVector<QPair<QString, QString>> TextMacros::menuEntries(qint64 elapsedMs, const QSize &videoSize)
{
    const QDateTime now = QDateTime::currentDateTime();
    const QLocale loc;
    const int w = videoSize.width() > 0 ? videoSize.width() : 1920;
    const int h = videoSize.height() > 0 ? videoSize.height() : 1080;

    return {
        {QStringLiteral("<#date1>"), now.toString(QStringLiteral("MM/dd/yy"))},
        {QStringLiteral("<#date2>"), now.toString(QStringLiteral("yyyy-MM-dd"))},
        {QStringLiteral("<#date3>"), loc.toString(now.date(), QLocale::LongFormat)},
        {QStringLiteral("<#date4>"), now.toString(QStringLiteral("yyyy-MM-dd (ddd)"))},
        {QStringLiteral("<#time1>"), now.toString(QStringLiteral("HH:mm:ss"))},
        {QStringLiteral("<#time2>"), now.toString(QStringLiteral("hh:mm:ss AP"))},
        {QStringLiteral("<#rectime>"), formatRecTime(elapsedMs)},
        {QStringLiteral("<#cpu>"), QStringLiteral("%1%").arg(queryCpuPercent())},
        {QStringLiteral("<#memory>"), queryMemoryText()},
        {QStringLiteral("<#vsize>"), QStringLiteral("%1x%2").arg(w).arg(h)},
    };
}

QString TextMacros::expand(const QString &templ, qint64 elapsedMs, const QSize &videoSize)
{
    if (!containsMacro(templ)) {
        return templ;
    }
    QString out = templ;
    const auto entries = menuEntries(elapsedMs, videoSize);
    for (const auto &e : entries) {
        out.replace(e.first, e.second);
    }
    return out;
}

void TextMacros::paintItem(QPainter &painter, const QRectF &canvasRect, const TextOverlayItem &item,
                           qint64 elapsedMs, const QSize &videoSize)
{
    if (!item.enabled || canvasRect.width() < 4.0 || canvasRect.height() < 4.0) {
        return;
    }
    const QString resolved = expand(item.text, elapsedMs, videoSize);
    if (resolved.isEmpty()) {
        return;
    }
    const double opacity = qBound(0.0, 1.0 - (static_cast<double>(item.transparencyPct) / 100.0), 1.0);
    if (opacity <= 0.005) {
        return;
    }

    const double scale = canvasRect.height() / 360.0;
    QFont font(item.fontFamily.isEmpty() ? QStringLiteral("Segoe UI") : item.fontFamily);
    font.setBold(item.bold);
    font.setItalic(item.italic);
    font.setPixelSize(qMax(8, qRound(static_cast<double>(qBound(6, item.fontSize, 80)) * scale * 1.35)));

    const QFontMetricsF fm(font);
    const QStringList lines = resolved.split(QLatin1Char('\n'));
    const double lineH = fm.lineSpacing();
    const double blockH = lineH * static_cast<double>(lines.size());

    const double pad = qMax(4.0, 6.0 * scale);
    const double marginX = pad + canvasRect.width() * (qBound(0.0, item.marginPct, 25.0) / 100.0);
    const double marginY = pad + canvasRect.height() * (qBound(0.0, item.marginPct, 25.0) / 100.0);

    double startY = canvasRect.top() + marginY;
    if (item.vAlign == 1) {
        startY = canvasRect.top() + (canvasRect.height() - blockH) * 0.5;
    } else if (item.vAlign == 2) {
        startY = canvasRect.bottom() - marginY - blockH;
    }

    QPainterPath path;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        const double lw = fm.horizontalAdvance(line);
        double x = canvasRect.left() + marginX;
        if (item.hAlign == 1) {
            x = canvasRect.left() + (canvasRect.width() - lw) * 0.5;
        } else if (item.hAlign == 2) {
            x = canvasRect.right() - marginX - lw;
        }
        const double baseline = startY + i * lineH + fm.ascent();
        path.addText(x, baseline, font, line);
    }

    painter.save();
    painter.setClipRect(canvasRect);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setOpacity(opacity);

    if (item.shadow) {
        const double off = qMax(1.0, 2.0 * scale);
        QColor sc = item.shadowColor;
        sc.setAlpha(185);
        painter.fillPath(path.translated(off, off), sc);
    }
    if (item.outline) {
        const double sw = qMax(1.2, 2.6 * scale);
        QPen pen(item.outlineColor, sw, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.strokePath(path, pen);
    }
    painter.fillPath(path, item.textColor);
    painter.restore();
}

void TextMacros::paintAll(QPainter &painter, const QRectF &canvasRect, const QVector<TextOverlayItem> &items,
                          qint64 elapsedMs, const QSize &videoSize)
{
    for (const auto &item : items) {
        paintItem(painter, canvasRect, item, elapsedMs, videoSize);
    }
}

} // namespace obscam
