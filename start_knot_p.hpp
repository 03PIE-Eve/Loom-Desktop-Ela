/** @file start_knot_p.hpp
 * @brief 开始页液态背景使用的绳结引导纹理。
 */
#pragma once
#include <QImage>
#include <QPainterPath>
#include <array>
#include <QTransform>

namespace plugin_runtime::ui::detail {
/** @brief 依次返回第一股的三段和第二股的五段轮廓，坐标以中心为原点且纵轴向上。 */
const std::array<QPainterPath, 8>& knotOutlines();

/** @brief 分开缓存静止的绳结与移动的波峰，布局不变时只需重绘四处亮部。 */
class StartKnot final {
public:
    static constexpr int side = 144;
    /** @brief 按绳结时钟（秒）和正尺寸的逻辑画布采样，返回本对象持有的透明度图。 */
    const QImage& render(double seconds, double width, double virtualHeight, double chatMix);

private:
    /** @brief 按 v83 的画布变换重绘中心线与分段轮廓，保留交叉处的前后关系。 */
    void place(double scale, double offset);

    QImage steady_{side, side, QImage::Format_ARGB32_Premultiplied};
    QImage guide_{side, side, QImage::Format_ARGB32_Premultiplied};
    QTransform projection_;
    double scale_ = 0;
    double offset_ = 0;
    double unit_ = 0;
};
}
