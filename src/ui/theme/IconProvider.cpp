#include "ui/theme/IconProvider.h"

#include <QFile>
#include <QPainter>
#include <QSvgRenderer>
#include <QSvgWidget>

namespace obscam::ui {

QWidget *makeObscamWordmark(QWidget *parent, int height)
{
    auto *text = new QSvgWidget(QStringLiteral(":/artwork/obscam-wordmark.svg"), parent);
    text->setAccessibleName(QStringLiteral("OBSCAM"));
    text->setAttribute(Qt::WA_TransparentForMouseEvents);
    const QSize source = text->renderer()->defaultSize();
    text->setFixedSize(qRound(qreal(height) * source.width() / qMax(1, source.height())), height);
    return text;
}

QPixmap loadTintedSvg(const QString &name, const QSize &logicalSize, const QColor &color, qreal dpr)
{
    const qreal scale = qMax<qreal>(1.0, dpr);
    const QSize phys(qMax(1, qRound(logicalSize.width() * scale)),
                     qMax(1, qRound(logicalSize.height() * scale)));
    QPixmap pm(phys);
    pm.setDevicePixelRatio(scale);
    pm.fill(Qt::transparent);

    const QString path = name.startsWith(QLatin1String(":/"))
                             ? name
                             : QStringLiteral(":/icons/%1.svg").arg(name);
    QSvgRenderer renderer(path);
    if (!renderer.isValid()) {
        return pm;
    }

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&p, QRectF(0, 0, logicalSize.width(), logicalSize.height()));

    if (color.isValid()) {
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(QRectF(0, 0, logicalSize.width(), logicalSize.height()), color);
    }
    return pm;
}

QIcon makeTintedIcon(const QString &name, const QSize &logicalSize, const QColor &color, qreal dpr)
{
    QIcon icon;
    icon.addPixmap(loadTintedSvg(name, logicalSize, color, dpr));
    icon.addPixmap(loadTintedSvg(name, logicalSize, color, qMax<qreal>(2.0, dpr)));
    return icon;
}

QIcon makeStatefulIcon(const QString &name, const QSize &logicalSize,
                       const QColor &normal, const QColor &disabled, qreal dpr)
{
    QIcon icon;
    icon.addPixmap(loadTintedSvg(name, logicalSize, normal, dpr), QIcon::Normal);
    icon.addPixmap(loadTintedSvg(name, logicalSize, normal, qMax<qreal>(2.0, dpr)), QIcon::Normal);
    icon.addPixmap(loadTintedSvg(name, logicalSize, disabled, dpr), QIcon::Disabled);
    icon.addPixmap(loadTintedSvg(name, logicalSize, disabled, qMax<qreal>(2.0, dpr)), QIcon::Disabled);
    return icon;
}

QString loadDarkThemeStyleSheet()
{
    QFile f(QStringLiteral(":/theme/DarkTheme.qss"));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(f.readAll());
    }
    return {};
}

} // namespace obscam::ui
