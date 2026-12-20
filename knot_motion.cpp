/** @file knot_motion.cpp
 * @brief 按 Loom 单色绳结原型的截面、遮罩和时间曲线绘制两股绳。
 */
#include "knot_motion_p.hpp"
#include "start_knot_p.hpp"
#include <QVariant>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace plugin_runtime::ui::detail {
namespace {
constexpr double pi = 3.141592653589793;
struct EdgePair { double lx, ly, rx, ry; };
#include "knot_sections.inc"
constexpr auto sectionCount = 2 * std::size(sections) - 1;
constexpr double tip = 35;

/** @brief 预积分速度曲线，在交叉处反查距离以放慢绳头。 */
class Curve {
    static constexpr int steps = 1600;
    std::array<double, steps + 1> values_{};
public:
    template<class Weight>
    explicit Curve(Weight weight)
    {
        for (int i = 0; i < steps; ++i)
            values_[i + 1] = values_[i] + weight((double(i) + .5) / steps);
        const double total = values_.back();
        for (auto& value : values_) value /= total;
    }

    double sample(double time) const
    {
        const double index = time * steps;
        const int i = std::min(int(index), steps - 1);
        return values_[i] + (values_[i + 1] - values_[i]) * (index - i);
    }

    double distance(double progress) const
    {
        if (progress <= 0 || progress >= 1) return progress;
        const auto high = std::lower_bound(values_.begin(), values_.end(), progress);
        const double low = *(high - 1);
        return (double(high - values_.begin() - 1) + (progress - low) / (*high - low)) / steps;
    }
};

struct Section {
    QPointF center, halfWidth;
    double distance;
};

/** @brief 只缓存静态弧长与横截面，不按帧取整绳头位置。 */
const auto& strand()
{
    static const auto path = [] {
        std::array<Section, sectionCount> result;
        double distance = 0;
        for (size_t i = 0; i < result.size(); ++i) {
            const auto& pair = sections[std::min(i, result.size() - i - 1)];
            const double y = i < std::size(sections) ? 1. : -1.;
            const QPointF left(pair.lx, y * pair.ly), right(pair.rx, y * pair.ry);
            const auto center = (left + right) / 2;
            if (i) distance += QLineF(result[i - 1].center, center).length();
            result[i] = {center, (left - right) / 2, distance};
        }
        return result;
    }();
    return path;
}

/** @brief 按可见面积分配安装进度，避免绳头在下穿另一股时连续几个百分点被完全挡住。 */
double visibleDistance(double fraction, bool mirror)
{
    if (fraction <= 0 || fraction >= 1) return fraction;
    static const auto areas = [] {
        std::array<std::array<double, sectionCount>, 2> result{};
        const auto& path = strand();
        for (bool other : {false, true}) {
            QPainterPath visible;
            for (int i = other ? 3 : 0; i < (other ? 8 : 3); ++i) visible.addPath(knotOutlines()[i]);
            auto& area = result[other];
            for (size_t i = 1; i < path.size(); ++i) {
                const auto& a = path[i - 1];
                const auto& b = path[i];
                const auto center = (a.center + b.center) / 2;
                const auto width = a.halfWidth + b.halfWidth;
                const auto point = QPointF(other ? -center.x() : center.x(), -center.y());
                const auto exposed = visible.contains(point) ? std::hypot(width.x(), width.y()) : 0.;
                area[i] = area[i - 1] + exposed * (b.distance - a.distance);
            }
        }
        return result;
    }();
    const auto& area = areas[mirror];
    const double target = fraction * area.back();
    const auto i = std::lower_bound(area.begin(), area.end(), target) - area.begin();
    const double t = (target - area[i - 1]) / (area[i] - area[i - 1]);
    const auto& path = strand();
    const double distance = path[i - 1].distance + t * (path[i].distance - path[i - 1].distance);
    // 圆头占等宽矩形面积的 π/4，补上缺少的部分，在首尾渐入、渐出。
    const double offset = std::clamp(tip * (1 - pi / 4), tip - (path.back().distance - distance), distance);
    return (distance + offset) / (path.back().distance + tip);
}

/** @brief 截面向前端逐渐收窄，头部保留 35 个原型单位的圆弧。 */
QPainterPath ribbon(double fraction, bool mirror, double margin = 0.)
{
    const auto& path = strand();
    const double edge = fraction * (path.back().distance + tip);
    QPolygonF border, opposite;
    const auto* previous = &path.front();
    for (const auto& row : path) {
        if (row.distance > edge) {
            const double t = (edge - previous->distance) / (row.distance - previous->distance);
            border << previous->center + (row.center - previous->center) * t;
            break;
        }
        const double t = std::min(1., (edge - row.distance) / tip);
        const auto width = row.halfWidth * (std::sqrt(t * (2. - t)) * (1. + t * margin / tip));
        border << row.center + width;
        opposite << row.center - width;
        previous = &row;
    }
    std::reverse(opposite.begin(), opposite.end());
    border += opposite;
    QPainterPath result;
    result.setFillRule(Qt::WindingFill);
    result.addPolygon(border);
    result.closeSubpath();
    return mirror ? QTransform::fromScale(-1, 1).map(result) : result;
}

/** @brief 原型的连续绳股用于交叠尚未形成的阶段，完整结保留分段间隙。 */
const QPainterPath& solid(bool mirror)
{
    static const auto first = [] {
        QPainterPath line(silhouette[0]);
        for (const auto& point : silhouette) line.lineTo(point);
        line.closeSubpath();
        return line;
    }();
    static const auto second = QTransform::fromScale(-1, 1).map(first);
    return mirror ? second : first;
}
} // namespace

KnotFrame KnotFrame::growth(qint64 milliseconds)
{
    static const Curve enter([](double t) { return std::pow(std::sin(pi * t), 1.22) * (1.12 - .24 * t); });
    static const Curve follow([](double t) { return std::pow(std::sin(pi * t), 1.33) * (.96 + .16 * t); });
    static const Curve leave([](double t) { return std::pow(std::sin(pi * t), 1.18) * (.93 + .14 * t); });
    static const Curve crossing([](double p) {
        const auto bump = [p](double mean, double width) {
            const double x = (p - mean) / width;
            return std::exp(-.5 * x * x);
        };
        return 1. + 1.05 * bump(.49, .077) + .13 * (bump(.271, .053) + bump(.711, .053));
    });
    const int t = int(milliseconds % 4240);
    KnotFrame frame{1, 1};
    if (t < 970) frame = {enter.sample(t / 970.), 0};
    else if (t < 2070) frame.second = crossing.distance(follow.sample((t - 970) / 1100.));
    else if (t >= 4140) frame = {0, 0};
    else if (t >= 3430) frame = {0, 1. - leave.sample((t - 3430) / 710.)};
    else if (t >= 2660) frame.first = crossing.distance(1. - leave.sample((t - 2660) / 770.));
    if ((milliseconds / 4240) % 2) std::swap(frame.first, frame.second);
    return frame;
}

KnotFrame KnotFrame::installation(double progress)
{
    return {visibleDistance(std::clamp(progress / .49, 0., 1.), false),
            visibleDistance(std::clamp((progress - .49) / .51, 0., 1.), true), Style::Installation};
}

void KnotFrame::paint(QPainter& painter, QRectF area, bool dark) const
{
    if (area.isEmpty() || (style == Style::Growth && first == 0 && second == 0)) return;
    const auto ink = dark ? Qt::white : Qt::black;
    const double ratio = painter.device()->devicePixelRatioF();
    // 小图标放大两倍再下采样，避免一像素宽的交叉间隙在缩放时闪烁。
    const double density = 2 * ratio;
    const auto size = (area.size() * density).toSize().expandedTo(QSize(1, 1));
    QImage layer(size, QImage::Format_ARGB32_Premultiplied);
    if (layer.isNull()) return;
    layer.fill(Qt::transparent);
    QPainter p(&layer);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(size.width() * .5, size.height() * .5);
    const double scale = std::min(size.width() / 858.8657, size.height() / 427.6193);
    p.scale(scale, scale);
    if (style == Style::Installation) {
        // 八段共用一次描边，保留交叉间隙。原型线宽为 3.8，标题栏至少留 0.7 个逻辑像素。
        static const auto track = [] {
            QPainterPath path;
            for (const auto& segment : knotOutlines()) path.addPath(segment);
            return QTransform::fromScale(1, -1).map(path);
        }();
        QColor edge(ink);
        edge.setAlphaF(.46);
        const double width = std::max(3.8, .7 * density / scale);
        p.strokePath(track, QPen(edge, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    }
    const auto fillStrand = [&](bool other) {
        const double length = other ? second : first;
        if (length <= 0) return;
        p.save();
        // 安装遮罩向外留一个采样像素，防止边缘双重抗锯齿在换股时突然变亮。
        if (length < 1) p.setClipPath(ribbon(length, other, style == Style::Installation ? 1. / scale : 0.));
        const double peer = other ? first : second;
        if (style == Style::Growth && peer < 1) {
            p.fillPath(solid(other), ink);
            if (peer > 0) {
                const auto mask = ribbon(peer, !other);
                p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
                p.fillPath(mask, Qt::black);
                p.strokePath(mask, QPen(Qt::black, 30, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            }
        }
        p.scale(1, -1);
        for (int i = other ? 3 : 0; i < (other ? 8 : 3); ++i) p.fillPath(knotOutlines()[i], ink);
        p.restore();
    };
    // 先处理尚未闭合的遮罩，再覆盖已进入交叉处的绳股。
    const bool secondLeads = second > first;
    fillStrand(secondLeads);
    fillStrand(!secondLeads);
    p.end();
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(area, layer);
    painter.restore();
}

void InstallMotion::report(int percent, qint64 now, bool animate)
{
    percent = std::clamp(percent, 0, 100);
    if (!animate || percent < target_) {
        settled_ = target_ = percent;
        return;
    }
    // 合并到达的回执也逐点起步。每帧按实际时间取样，不按定时器触发次数计数。
    while (target_ < percent) {
        starts_[target_] = active() ? std::max(now, starts_[target_ - 1] + frameMs) : now;
        ++target_;
    }
}

double InstallMotion::sample(qint64 now)
{
    constexpr int duration = 270;
    while (active() && now - starts_[settled_] >= duration) ++settled_;
    double position = settled_;
    for (int i = settled_; i < target_ && starts_[i] < now; ++i) {
        const double t = double(now - starts_[i]) / duration;
        position += t * t * (3. - 2. * t);
    }
    return position / 100.;
}

KnotProgress::KnotProgress(QWidget* parent) : QProgressBar(parent)
{
    setTextVisible(false);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    clock_.start();
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.setInterval(InstallMotion::frameMs);
    connect(&timer_, &QTimer::timeout, this, &KnotProgress::advance);
    connect(this, &QProgressBar::valueChanged, this, &KnotProgress::advance);
}

void KnotProgress::advance()
{
    const auto now = clock_.elapsed();
    const bool animate = isVisible() && !window()->property("PluginRuntimeReducedMotion").toBool();
    motion_.report(maximum() ? value() : 0, now, animate);
    shown_ = motion_.sample(now);
    if (!motion_.active()) timer_.stop();
    else if (!timer_.isActive()) timer_.start();
    update();
}

void KnotProgress::hideEvent(QHideEvent* event)
{
    timer_.stop();
    motion_.report(value(), clock_.elapsed(), false);
    shown_ = std::max(0, value()) / 100.;
    QProgressBar::hideEvent(event);
}

void KnotProgress::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const bool dark = palette().color(QPalette::Active, QPalette::Window).lightness() < 128;
    // 长度未知时只保留空心轮廓，进度由下载与校验回执驱动。
    const bool reduced = window()->property("PluginRuntimeReducedMotion").toBool();
    const double fraction = reduced ? std::max(0, value()) / 100. : shown_;
    const auto mark = KnotFrame::installation(maximum() ? fraction : 0.);
    mark.paint(painter, QRectF((width() - 32) * .5, (height() - 16) * .5, 32, 16), dark);
}
}
