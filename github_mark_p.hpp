/** @file github_mark_p.hpp
 * @brief 仓库入口和账号对话框共用同一份随主题切换的 GitHub 标记。
 */
#pragma once
#include <ElaTheme.h>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>

namespace plugin_runtime::ui::detail {
/** @brief 使用 GitHub Octicons 的 mark-github-16 轮廓，随主题绘制，许可见 licenses/github-mark.txt。 */
inline QIcon githubMark(ElaThemeType::ThemeMode mode)
{
    const auto key = QStringLiteral("Loom/GitHub/%1").arg(static_cast<int>(mode));
    QPixmap mark;
    if (QPixmapCache::find(key, &mark)) return QIcon(mark);
    QPainterPath path;
    path.moveTo(6.766, 11.328);
    path.cubicTo(4.703, 11.078, 3.25, 9.594, 3.25, 7.672);
    path.cubicTo(3.25, 6.891, 3.531, 6.047, 4, 5.484);
    path.cubicTo(3.797, 4.969, 3.828, 3.875, 4.063, 3.422);
    path.cubicTo(4.688, 3.344, 5.531, 3.672, 6.031, 4.125);
    path.cubicTo(6.625, 3.938, 7.25, 3.844, 8.016, 3.844);
    path.cubicTo(8.781, 3.844, 9.406, 3.938, 9.969, 4.109);
    path.cubicTo(10.453, 3.672, 11.313, 3.344, 11.938, 3.422);
    path.cubicTo(12.156, 3.844, 12.188, 4.937, 11.984, 5.469);
    path.cubicTo(12.484, 6.062, 12.75, 6.859, 12.75, 7.672);
    path.cubicTo(12.75, 9.594, 11.297, 11.047, 9.203, 11.312);
    path.cubicTo(9.734, 11.656, 10.093, 12.406, 10.093, 13.266);
    path.lineTo(10.093, 14.891);
    path.cubicTo(10.093, 15.359, 10.484, 15.625, 10.953, 15.438);
    path.cubicTo(13.781, 14.359, 16, 11.53, 16, 8.03);
    path.cubicTo(16, 3.61, 12.406, 0, 7.984, 0);
    path.cubicTo(3.563, 0, 0, 3.61, 0, 8.031);
    path.cubicTo(-0.0092, 11.3467, 2.0582, 14.3135, 5.172, 15.453);
    path.cubicTo(5.594, 15.609, 6, 15.328, 6, 14.906);
    path.lineTo(6, 13.656);
    path.cubicTo(5.781, 13.75, 5.5, 13.812, 5.25, 13.812);
    path.cubicTo(4.219, 13.812, 3.61, 13.25, 3.172, 12.203);
    path.cubicTo(3, 11.781, 2.812, 11.531, 2.453, 11.484);
    path.cubicTo(2.266, 11.469, 2.203, 11.391, 2.203, 11.297);
    path.cubicTo(2.203, 11.109, 2.516, 10.969, 2.828, 10.969);
    path.cubicTo(3.281, 10.969, 3.672, 11.25, 4.078, 11.829);
    path.cubicTo(4.391, 12.281, 4.718, 12.484, 5.109, 12.484);
    path.cubicTo(5.5, 12.484, 5.75, 12.344, 6.109, 11.984);
    path.cubicTo(6.375, 11.719, 6.579, 11.484, 6.766, 11.328);
    mark = QPixmap(64, 64);
    mark.fill(Qt::transparent);
    QPainter painter(&mark);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(4, 4);
    painter.fillPath(path, mode == ElaThemeType::Dark ? Qt::white : Qt::black);
    painter.end();
    QPixmapCache::insert(key, mark);
    return QIcon(mark);
}
} // namespace plugin_runtime::ui::detail
