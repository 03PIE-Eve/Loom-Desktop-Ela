/** @file start_glass_p.hpp
 * @brief 开始页同一帧的清晰图和两档磨砂图。仅处理桌面生成的背景。
 */
#pragma once

#include <QImage>
#include <QRegion>

namespace plugin_runtime::ui::detail {
/** @brief 两个视图区域都使用开始页逻辑坐标，不随显卡像素比改变。 */
struct GlassAreas {
    QRegion panels;
    QRegion messages;
};

/** @brief 在渲染线程对预乘图做低分辨率卷积。只为使用中的材质分配缓冲。 */
struct BackdropFrame {
    QImage clear, panels, messages;
    void frost(QSize logicalSize, bool needPanels, bool needMessages);
};
}
