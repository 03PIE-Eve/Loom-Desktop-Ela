/** @file start_liquid.cpp
 * @brief 移植 v83 的双重扭曲、绳结引导和圆点色散。参数来源见 docs/start-page.md。
 */
#include "start_liquid_p.hpp"
#include <QThread>
#include <atomic>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugin_runtime::ui::detail {
namespace {
constexpr double pi = 3.141592653589793;
const float cosine = std::cos(-4.f * float(pi) / 180.f);
const float sine = std::sin(-4.f * float(pi) / 180.f);
constexpr float density = 180.f;

double targetSpeed(StartActivity activity)
{
    if (activity == StartActivity::Work) return pi * .12 * 1.43 / .30;
    if (activity == StartActivity::Approval) return pi * .12 * .07 / .30;
    return .19;
}

double approach(double from, double to, double step, double threshold)
{
    const double next = to + (from - to) * std::exp(-step);
    return std::abs(next - to) < threshold ? to : next;
}

template<class T>
T smooth(T low, T high, T x)
{
    const T t = std::clamp((x - low) / (high - low), T(0), T(1));
    return t * t * (3.f - 2.f * t);
}

float mix(float a, float b, float t) { return a + t * (b - a); }

// 四维单纯形的后两个坐标取自相位圆，跨过 2π 时流场连续。
float noise(float x, float y, float z, float w)
{
    constexpr float skew = .3090169944f, unskew = .1381966011f;
    const float offset = (x + y + z + w) * skew;
    const int i = int(std::floor(x + offset)), j = int(std::floor(y + offset));
    const int k = int(std::floor(z + offset)), l = int(std::floor(w + offset));
    const float back = float(i + j + k + l) * unskew;
    x += back - float(i);
    y += back - float(j);
    z += back - float(k);
    w += back - float(l);
    const int rx = (x > y) + (x > z) + (x > w);
    const int ry = (y >= x) + (y > z) + (y > w);
    const int rz = (z >= x) + (z >= y) + (z > w);
    const int rw = 6 - rx - ry - rz;
    float sum = 0;
    for (int vertex = 0; vertex <= 4; ++vertex) {
        const int a = rx >= 4 - vertex, b = ry >= 4 - vertex;
        const int c = rz >= 4 - vertex, d = rw >= 4 - vertex;
        const float shift = float(vertex) * unskew;
        const float dx = x - float(a) + shift, dy = y - float(b) + shift;
        const float dz = z - float(c) + shift, dw = w - float(d) + shift;
        float t = .60f - dx * dx - dy * dy - dz * dz - dw * dw;
        if (t <= 0) continue;
        std::uint32_t h = std::uint32_t(i + a) * 1597334677u ^ std::uint32_t(j + b) * 3812015801u ^
                          std::uint32_t(k + c) * 958689733u ^ std::uint32_t(l + d) * 2798796415u;
        h = (h ^ (h >> 16)) * 2246822519u;
        h = (h ^ (h >> 13)) * 3266489917u;
        h ^= h >> 16;
        const auto skip = (h >> 4) & 3;
        const float dot = (skip == 0 ? 0.f : h & 1 ? dx : -dx) + (skip == 1 ? 0.f : h & 2 ? dy : -dy)
                        + (skip == 2 ? 0.f : h & 4 ? dz : -dz) + (skip == 3 ? 0.f : h & 8 ? dw : -dw);
        t *= t;
        sum += t * t * dot;
    }
    return 30 * sum;
}

struct Reflection {
    float x, y, width, height, angle;
    float c = std::cos(angle), s = std::sin(angle);
    float operator()(float u, float v) const
    {
        u -= x;
        v -= y;
        const float a = (u * c + v * s) / width;
        const float b = (v * c - u * s) / height;
        return std::exp(-a * a - b * b);
    }
};

template<class Read>
float sample(float x, float y, int side, Read read)
{
    const float scale = .5f * float(side);
    x = std::clamp((x + 1.f) * scale - .5f, 0.f, float(side - 1));
    y = std::clamp((y + 1.f) * scale - .5f, 0.f, float(side - 1));
    const int i = std::min(int(x), side - 2), j = std::min(int(y), side - 2);
    const float t = x - float(i);
    return mix(mix(read(i, j), read(i + 1, j), t), mix(read(i, j + 1), read(i + 1, j + 1), t), y - float(j));
}

struct Flow { float value, dx, dy; };

// 只在固定尺寸的场上计算噪声，点阵按显示像素采样，窗口放大不增加噪声次数。
struct Field {
    static constexpr int side = 152;
    std::array<Flow, side * side> cells;
    void fill(const QImage* guide, double phase, float weave, float offset, int begin, int end);
    float at(float u, float v, float Flow::*channel = &Flow::value) const
    {
        return sample(u, v, side, [&](int x, int y) { return cells[y * side + x].*channel; });
    }
};

void Field::fill(const QImage* guide, double phase, float weave, float offset, int begin, int end)
{
    const float c = float(std::cos(phase)), s = float(std::sin(phase));
    const auto n = [=](float x, float y, float shift) {
        return noise(x, y, c * .53f + shift, s * .53f + shift * 1.23f);
    };
    const Reflection a{-.42f+.29f*c, .40f+.25f*s, .48f, .29f, .66f+1.1f*s};
    const Reflection b{.46f+.23f*s, .24f-.30f*c, .37f, .52f, -.75f+.72f*c};
    const Reflection k{-.34f+.33f*s, -.57f+.22f*c, .54f, .28f, -.46f-1.05f*s};
    const Reflection e{.54f-.33f*c, -.56f-.16f*s, .33f, .23f, .9f+s};
    const Reflection shade{-.11f+.21f*s, .03f-.13f*c, .51f, .33f, -1.f+.55f*s};
    const float carry = 1.f - .91f * smooth(.10f, .96f, weave);
    const float gather = .98f * smooth(.02f, .88f, weave);
    for (int j = begin; j < end; ++j) {
        for (int i = 0; i < side; ++i) {
            const float px = (2.f * float(i) + 1.f) / side - 1.f;
            const float py = (2.f * float(j) + 1.f) / side - 1.f;
            // 空闲时原型的绳结宽度最多为画布高度的 63%，为波峰、偏移采样和外描边保留余量。
            if (weave == 1.f && (std::abs(py - offset) > .56f || std::abs(px) > .91f)) {
                cells[j * side + i] = {.015f, 0, 0};
                continue;
            }
            const float x = px + (px + sine * offset) * .94f * weave;
            const float y = py + (py - cosine * offset) * .94f * weave;
            constexpr float d = 1.12f + .25f * 1.18f;
            const float dx = n(x * d, y * d, 2.1f), dy = n(x * d + 2.f, y * d - 1.3f, 6.2f);
            const float qx = x + .475f * dx, qy = y + .475f * dy;
            const float u = qx + .2364f * n(qx * d * .82f - 1.4f, qy * d * .82f + .6f, 3.2f);
            const float v = qy + .2364f * n(qx * d * .96f + .8f, qy * d * .96f + 3.1f, 5.7f);
            const float relief = n(u * 1.775f, v * 1.775f, .21f);
            const float fold = n(u * 3.015f + .52f, v * 3.015f - .3f, 4.47f);
            const float body = 1.f - (1.f - a(u,v) * (.71f + .29f*c)) * (1.f - b(u,v) * (.75f + .23f*s))
                                   * (1.f - k(u,v) * (.71f - .26f*c)) * (1.f - e(u,v) * (.56f - .33f*s));
            float volume = std::max(0.f, body * (1.f - .67f * shade(u,v)) +
                                         (.19f * relief + .08f * fold) * std::sqrt(body));
            if (guide) {
                const float gx = px + .079f * (u - x) + .022f * relief;
                const float gy = py + .079f * (v - y) + .0265f * fold;
                const float rope = sample(gx, gy, guide->width(), [guide](int col, int row) {
                    return float(qAlpha(reinterpret_cast<const QRgb*>(guide->constScanLine(row))[col])) / 255.f;
                });
                const float wake = rope * (.80f + .39f * smooth(-.27f, .27f, .77f * relief + .51f * fold));
                volume = volume * carry + wake * gather;
            }
            const float sheen = .65f + .47f * relief + .25f * fold;
            const float light = .015f + .64f * std::pow(volume, 1.42f) + .868f * std::pow(volume, 2.7f) * sheen;
            cells[j * side + i] = {std::clamp(light, 0.f, 1.f), dx, dy};
        }
    }
}

struct Dot {
    float radius, red, green, blue, alpha;
};

Dot illuminate(const Field& field, float u, float v, float weave, float base, float edgeX, float px, float py, float dispersion)
{
    const float value = field.at(u, v);
    const float glow = .78f * weave * smooth(.055f, .53f, value);
    float alpha = 0;
    if (base > 0 && value > .014f) {
        const float x = std::abs(px) - edgeX + .26f;
        const float y = std::abs(py) - .84f + .26f;
        const float corner = std::min(std::max(x, y), 0.f) +
            std::sqrt(std::max(0.f,x) * std::max(0.f,x) + std::max(0.f,y) * std::max(0.f,y)) - .26f;
        alpha = base * (1 - smooth(-.17f, .012f, corner)) * smooth(.014f, .19f, value);
    }
    alpha += (1 - alpha) * glow;
    if (alpha < .5f / 255.f) return {};

    // 沿流场梯度分开 RGB 三个采样点，绳结收拢后减弱色散。
    const float gx = field.at(u + .033f, v) - field.at(u - .033f, v);
    const float gy = field.at(u, v + .033f) - field.at(u, v - .033f);
    const float contrast = smooth(.008f, .11f, std::sqrt(gx * gx + gy * gy)) * (1 - .8f * smooth(.56f, .92f, value));
    const float chromatic = dispersion * (1 - .66f * weave);
    const float dx = chromatic * contrast * (.092f + .126f * field.at(u, v, &Flow::dx));
    const float dy = chromatic * contrast * (-.074f + .126f * field.at(u, v, &Flow::dy));
    const float sep = smooth(0.f, .24f, chromatic) * (.51f + .35f * contrast);
    const auto band = [&](float distance, float gain) {
        return mix(value, gain * field.at(u + dx * distance, v + dy * distance), sep);
    };
    return {.56f * std::min(1.f, .12f + std::pow(value, .68f) * 1.06f),
            band(1, .96f), band(.06f, 1), band(-1.20f, 1.04f), alpha};
}

/** @brief 各分区只写自己的像素行，跨界圆点按原有次序分别裁切。 */
void paintDots(QRgb* bits, QSize size, int begin, int end, const Field& field, float artHeight, float centerY,
               float spread, float openness, float weave, bool dark, float dispersion)
{
    const int w = size.width(), h = size.height();
    const float centerX = .5f * float(w), pitch = artHeight / density;
    const float extent = (cosine - sine) * .5f * pitch;
    const float aa = .70710678f * (cosine - sine) / pitch;
    const float edgeX = std::min(.86f * float(w) / artHeight, 1.04f);
    const float base = std::min(.925f, .89f * smooth(.05f, 1.f, openness) + .60f * weave * (1 - weave));
    // 先在反射色上调整饱和度，再按当前主题反色和预乘。
    const float saturation = 1.f + .86f * (dispersion - .50f);
    const int cols = int(std::ceil(std::min(1.08f * spread, (float(w) - sine * 2.f * float(h)) / artHeight) * .5f * density)) + 1;
    const int rows = int(.5f * density) + int(std::ceil(-sine * float(cols)));

    for (int j = -rows; j < rows; ++j) {
        const float y = float(j) + .5f;
        for (int i = -cols; i < cols; ++i) {
            const float x = float(i) + .5f;
            const float cx = centerX + (x * cosine + y * sine) * pitch;
            const float cy = centerY + (x * sine - y * cosine) * pitch;
            if (cx < -extent || cy < float(begin) - extent || cx > float(w) + extent || cy > float(end) + extent) continue;
            // 流场沿旋转后的点阵采样，外框的羽化仍与窗口边缘对齐。
            const auto dot = illuminate(field, 2*x / density / spread, 2*y / density, weave, base, edgeX,
                                        2 * (cx - centerX) / artHeight / spread, 2 * (centerY - cy) / artHeight, dispersion);
            if (dot.alpha == 0) continue;
            const float r = 1.46f * std::pow(dot.red, .93f);
            const float g = 1.46f * std::pow(dot.green, .93f);
            const float b = 1.46f * std::pow(dot.blue, .93f);
            const int alpha = qRound(255.f * dot.alpha);
            const int right = std::min(w, int(cx + extent + .5f)), bottom = std::min(end, int(cy + extent + .5f));
            for (int py = std::max(begin, int(cy - extent + .5f)); py < bottom; ++py) {
                for (int px = std::max(0, int(cx - extent + .5f)); px < right; ++px) {
                    const float dx = (float(px) + .5f - cx) / pitch;
                    const float dy = (float(py) + .5f - cy) / pitch;
                    const float tx = cosine * dx + sine * dy, ty = sine * dx - cosine * dy;
                    if (tx < -.5f || tx >= .5f || ty < -.5f || ty >= .5f) continue;
                    const float mask = 1 - smooth(dot.radius - aa, dot.radius + aa, std::sqrt(dx*dx + dy*dy));
                    const float red = std::min(1.f, .035f + .033f * dot.red + r * mask);
                    const float green = std::min(1.f, .039f + .033f * dot.green + g * mask);
                    const float blue = std::min(1.f, .049f + .033f * dot.blue + b * mask);
                    const float luma = saturation == 1.f ? 0.f : .299f * red + .587f * green + .114f * blue;
                    const auto channel = [&](float value) {
                        if (saturation != 1.f) value = std::clamp(mix(luma, value, saturation), 0.f, 1.f);
                        return qRound(float(alpha) * (dark ? value : 1 - value));
                    };
                    bits[py*w + px] = qRgba(channel(red), channel(green), channel(blue), alpha);
                }
            }
        }
    }
}

/** @brief 调用线程也处理分区。每批全部完成后才可读取流场或移交背面图像。 */
template<class Render>
void bands(QThreadPool* pool, QSemaphore& completed, int height, Render render)
{
    if (!pool) return render(0, height);
    constexpr int count = 6;
    std::atomic<int> next{0};
    const auto draw = [&] {
        for (;;) {
            const int index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= count) break;
            render(height * index / count, height * (index + 1) / count);
        }
    };
    int started = 0;
    for (int i = 0; i < pool->maxThreadCount(); ++i) {
        const auto assist = [&] {
            draw();
            completed.release();
        };
        if (pool->tryStart(assist)) ++started;
    }
    draw();
    completed.acquire(started);
}
} // namespace

void StartMotion::advance(double seconds, StartActivity activity, bool browsing, double dispersion)
{
    const double target = targetSpeed(activity);
    const double rate = target < speed ? 2.65 : 2.25;
    // 对速度曲线积分，工作、确认和撤销之间快速切换也不重新起相。
    phase = std::fmod(phase + target * seconds + (speed - target) * -std::expm1(-rate * seconds) / rate, 2*pi);
    speed = target + (speed - target) * std::exp(-rate * seconds);
    openness = approach(openness, activity == StartActivity::Idle ? 0. : 1., 1.6 * seconds, .0008);
    chatMix = approach(chatMix, browsing ? 0. : 1., 5 * seconds, .001);
    chromatic = approach(chromatic, dispersion, 4.6 * seconds, .0005);
    if (openness < 1.) weaveSeconds = std::fmod(weaveSeconds + seconds, 8.);
}

void StartMotion::settle(StartActivity activity, bool browsing, double dispersion)
{
    phase = .34;
    speed = targetSpeed(activity);
    weaveSeconds = 2.26;
    openness = activity == StartActivity::Idle ? 0. : 1.;
    chatMix = browsing ? 0. : 1.;
    chromatic = dispersion;
}

StartLayout::StartLayout(const StartMotion& motion, QSize viewport, int readingBottom)
{
    const double w = viewport.width(), h = viewport.height();
    weave = smooth(0., 1., 1. - motion.openness);
    const double room = smooth(500., 580., w);
    const double idleHeight = std::max(245. + 85. * room, std::min(390. + 160. * room, h * (.90 - .02 * room)));
    virtualHeight = h + (idleHeight - h) * weave;
    artHeight = std::min(virtualHeight, w * 1.12);
    // 空闲绳结居中于阅读区，展开后流体仍以完整画布定位。
    const double readingHeight = readingBottom > 0 && readingBottom < h ? readingBottom : h;
    const double idleY = .5 * (h + (readingHeight - h) * motion.chatMix) + .05 * idleHeight;
    centerY = h * .53 + (idleY - h * .53) * weave;
    spread = 1. + (std::max(1., w / artHeight) - 1.) * (1. - weave) * .88;
}

void StartLiquid::render(QImage& image, const StartMotion& motion, QSize viewport, double pixelRatio,
                         bool dark, int readingBottom)
{
    if (viewport.isEmpty()) return;
    const double w = viewport.width(), h = viewport.height();
    // 按实际像素计算圆点和抗锯齿，限制超大窗口的图像容量。
    const double ratio = std::min(pixelRatio, std::sqrt(960000. / (w * h)));
    const QSize size(std::max(1, qRound(w * ratio)), std::max(1, qRound(h * ratio)));
    if (image.size() != size || image.format() != QImage::Format_ARGB32_Premultiplied)
        image = QImage(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return;
    const StartLayout layout(motion, viewport, readingBottom);
    const auto* guide = layout.weave > 0
        ? &knot_.render(motion.weaveSeconds, w, layout.virtualHeight, motion.chatMix) : nullptr;
    Field field;
    if (!pool_ && QThread::idealThreadCount() >= 4) {
        pool_ = std::make_unique<QThreadPool>();
        pool_->setMaxThreadCount(2);
        pool_->setExpiryTimeout(3000);
    }
    bands(pool_.get(), completed_, Field::side, [&](int first, int last) {
        field.fill(guide, motion.phase, float(layout.weave), float(.1 * layout.virtualHeight / layout.artHeight), first, last);
    });
    image.fill(Qt::transparent);
    auto* bits = reinterpret_cast<QRgb*>(image.bits());
    bands(pool_.get(), completed_, size.height(), [&](int first, int last) {
        paintDots(bits, size, first, last, field, float(layout.artHeight * ratio), float(layout.centerY * ratio),
                  float(layout.spread), float(motion.openness), float(layout.weave), dark, float(motion.chromatic));
    });
}
}
