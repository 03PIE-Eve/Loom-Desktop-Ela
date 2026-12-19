/** @file start_glass.cpp
 * @brief 在缩小的预乘 RGBA 画布上以三轮可分离盒式滤波近似高斯模糊。
 */
#include "start_glass_p.hpp"

#include <algorithm>

namespace plugin_runtime::ui::detail {
namespace {
// 横向滑窗后转置写入，使第二遍仍可逐行读取。透明像素的 RGB 已预乘。
template<int radius>
void sweep(const QImage& input, QImage& out)
{
    const int width = input.width();
    constexpr int divisor = 2 * radius + 1;
    auto* dst = reinterpret_cast<QRgb*>(out.bits());
    const int stride = out.bytesPerLine() / int(sizeof(QRgb));
    for (int y = 0; y < input.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(input.constScanLine(y));
        int r = radius, g = radius, b = radius, a = radius;
        for (int x = -radius; x < width; ++x) {
            const auto add = row[std::min(width - 1, x + radius)];
            r += qRed(add);
            g += qGreen(add);
            b += qBlue(add);
            a += qAlpha(add);
            if (x < 0) {
                const auto edge = row[0];
                r += qRed(edge);
                g += qGreen(edge);
                b += qBlue(edge);
                a += qAlpha(edge);
                continue;
            }
            dst[x * stride + y] = qRgba(r / divisor, g / divisor, b / divisor, a / divisor);
            const auto remove = row[std::max(0, x - radius)];
            r -= qRed(remove);
            g -= qGreen(remove);
            b -= qBlue(remove);
            a -= qAlpha(remove);
        }
    }
}

/** @brief 固定半径便于编译器优化像素归一化。先写临时转置图，允许输入与输出复用同一张图。 */
template<int radius>
void pass(const QImage& input, QImage& result, QImage& temp)
{
    if (result.size() != input.size()) result = QImage(input.size(), temp.format());
    if (result.isNull()) return;
    sweep<radius>(input, temp);
    sweep<radius>(temp, result);
}
}

void BackdropFrame::frost(QSize logicalSize, bool needPanels, bool needMessages)
{
    if (!needPanels || clear.isNull()) panels = {};
    if (!needMessages || clear.isNull()) messages = {};
    if ((!needPanels && !needMessages) || clear.isNull()) return;
    const auto size = (logicalSize / 6).expandedTo(QSize(1, 1));
    // 滑窗只读预乘 ARGB，兼容通道顺序不同的帧输入。
    const auto seed = clear.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                          .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage temp(size.transposed(), QImage::Format_ARGB32_Premultiplied);
    if (seed.isNull() || temp.isNull()) {
        panels = messages = {};
        return;
    }
    // 每格约 6 个逻辑像素。方差按遍数相加，消息与侧栏共享前两遍。
    QImage common;
    pass<1>(seed, common, temp);
    if (!common.isNull()) pass<2>(common, common, temp);
    if (common.isNull()) {
        panels = messages = {};
        return;
    }
    if (needMessages) pass<2>(common, messages, temp);
    if (needPanels) pass<4>(common, panels, temp);
}
}
