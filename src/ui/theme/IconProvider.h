#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QSize>
#include <QString>

class QWidget;

namespace obscam::ui {

QWidget *makeObscamWordmark(QWidget *parent, int height = 11);
QPixmap loadTintedSvg(const QString &name, const QSize &logicalSize, const QColor &color, qreal dpr = 1.0);
QIcon makeTintedIcon(const QString &name, const QSize &logicalSize, const QColor &color, qreal dpr = 1.0);
QIcon makeStatefulIcon(const QString &name, const QSize &logicalSize,
                       const QColor &normal, const QColor &disabled, qreal dpr = 1.0);
QString loadDarkThemeStyleSheet();

} // namespace obscam::ui
