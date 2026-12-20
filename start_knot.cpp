/** @file start_knot.cpp
 * @brief 按 Loom v83 的 idle-knot 生成液态场采样的透明度，颜色由背景绘制器决定。
 */
#include "start_knot_p.hpp"
#include "start_liquid_preset_p.hpp"
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <array>
#include <cmath>

namespace plugin_runtime::ui::detail {
namespace {
#include "start_centerlines.inc"
#include "start_outlines.inc"

/** @brief 中心线保留两个端点，只有轮廓闭合。 */
template<class Point, std::size_t N>
QPainterPath path(const Point (&points)[N], bool closed)
{
    QPainterPath line(points[0]);
    for (std::size_t i = 1; i < N; ++i) line.lineTo(points[i]);
    if (closed) line.closeSubpath();
    return line;
}

/** @brief 折线按弧长取点，波峰与静态描边使用同一条轨迹。 */
const std::array<QPainterPath, 2>& strands()
{
    static const std::array<QPainterPath, 2> lines{path(strandA, false), path(strandB, false)};
    return lines;
}

/** @brief 引导图只取透明度，各层统一用白色按原型顺序叠加。 */
QColor ink(double alpha)
{
    return QColor::fromRgbF(1., 1., 1., alpha);
}
}

const std::array<QPainterPath, 8>& knotOutlines()
{
    static const auto outlines = [] {
        const auto mirror = QTransform::fromScale(1, -1);
        const auto right = path(rightTail, true);
        const auto left = path(leftTail, true);
        const auto middle = path(crossing, true);
        return std::array<QPainterPath, 8>{
            path(leftLoop, true), right, mirror.map(right), left, middle,
            path(rightBend, true), mirror.map(middle), mirror.map(left)};
    }();
    return outlines;
}

void StartKnot::place(double scale, double offset)
{
    scale_ = scale;
    offset_ = offset;
    unit_ = std::clamp(scale * 10.5, .20, .58);
    projection_.reset();
    // 引导图与采样格使用同一角度，屏幕上的绳结保持水平。
    projection_.translate(side * .5, side * .5).rotate(LiquidPreset::rotation).translate(0, offset).scale(scale, scale);

    steady_.fill(Qt::transparent);
    QPainter painter(&steady_);
    painter.setRenderHint(QPainter::Antialiasing);
    constexpr double layers[][2]{{20, .024}, {14, .038}, {9, .060}, {5, .071}, {3, .048}};
    for (const auto& strand : strands()) {
        const auto route = projection_.map(strand);
        for (const auto& [width, alpha] : layers)
            painter.strokePath(route, QPen(ink(alpha), width * unit_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    }

    painter.setTransform(projection_);
    const QPen border(ink(.065), 10, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    for (const auto& outline : knotOutlines()) {
        painter.strokePath(outline, border);
        painter.fillPath(outline, ink(.49));
    }
}

const QImage& StartKnot::render(double seconds, double width, double virtualHeight, double chatMix)
{
    const auto height = std::min(virtualHeight, width * 1.12);
    const auto boost = 1.50 * (1. + .20 * chatMix);
    const auto scale = side * std::min(.48 * width, boost * std::min(.24 * width, .35 * height)) / (859. * height);
    const auto offset = .05 * virtualHeight * side / height;
    if (scale != scale_ || offset != offset_) place(scale, offset);

    QPainter painter(&guide_);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.drawImage(0, 0, steady_);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    // 两股反向流动。每股相隔半周的两个波峰在端点淡出，底图保持可见。
    constexpr double pi = 3.141592653589793;
    const auto radius = 12. * unit_;
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            const auto p = std::fmod(seconds / 8. + .39 * k + .50 * j, 1.);
            const auto force = std::pow(std::sin(pi * p), .84) * (.21 - .05 * j);
            if (force < .003) continue;
            const auto point = projection_.map(strands()[k].pointAtPercent(k == 1 ? 1. - p : p));
            QRadialGradient drift(point, radius);
            drift.setColorAt(0., ink(force));
            drift.setColorAt(.45, ink(force * .54));
            drift.setColorAt(1., Qt::transparent);
            painter.fillRect(QRectF(point.x() - radius, point.y() - radius, 2. * radius, 2. * radius), drift);
        }
    }
    return guide_;
}
}
