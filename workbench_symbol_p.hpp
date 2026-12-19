/** @file workbench_symbol_p.hpp
 * @brief 复用工作台的 Ela 符号原图，避免每次刷新向 Qt 写入内容相同的新图。
 */
#pragma once
#include <ElaIcon.h>
#include <QColor>
#include <QIcon>
#include <QPixmapCache>

namespace plugin_runtime::ui::detail {

/** @brief 只缓存固定像素的原图，调用者仍通过 QIcon 选择显示尺寸和缩放。 */
inline QIcon workbenchSymbol(ElaIconType::IconName glyph, int pixels, const QColor& ink)
{
    const auto key = QStringLiteral("Loom/ElaAwesome/%1/%2/%3")
                         .arg(static_cast<int>(glyph)).arg(pixels).arg(ink.rgba());
    QPixmap image;
    if (!QPixmapCache::find(key, &image)) {
        image = ElaIcon::getInstance()->getElaIcon(glyph, pixels, ink).pixmap(pixels, pixels);
        QPixmapCache::insert(key, image);
    }
    return QIcon(image);
}
} // namespace plugin_runtime::ui::detail
