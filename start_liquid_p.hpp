/** @file start_liquid_p.hpp
 * @brief 开始页流体时钟、逻辑画布和 CPU 兼容渲染。
 */
#pragma once
#include "start_knot_p.hpp"
#include "start_liquid_preset_p.hpp"
#include <QImage>
#include <QSemaphore>
#include <QThreadPool>
#include <memory>

namespace plugin_runtime::ui::detail {
/** @brief 仅当前挂载的视图可提供活动提示。 */
enum class StartActivity { Idle, Work, Approval };

/** @brief 时钟由界面线程推进，切换绘制后端时保留相位。 */
struct StartMotion {
    /** @brief 按实际经过的秒数推进，隐藏期间不补帧。 */
    void advance(double seconds, StartActivity activity, bool browsing, double targetStrength = .50);
    /** @brief 减少动效时直接到达目标形态。 */
    void settle(StartActivity activity, bool browsing, double targetStrength = .50);

    /** @brief 模型面板三档按原型色散上限的 25%、50%、100% 分开 RGB 采样点。 */
    float chromatic() const { return float(LiquidPreset::chromatic * strength); }

    double phase = .34;
    double speed = LiquidPreset::idleSpeed;
    double weaveSeconds = 0;
    double openness = 0;
    double chatMix = 1;
    double strength = .50;
};

/** @brief 两个后端共享的逻辑布局，物理像素只参与最终点阵采样。 */
struct StartLayout {
    /** @brief 在非空画布中从阅读区的绳结过渡到整页流体。 */
    StartLayout(const StartMotion& motion, QSize viewport, int readingBottom);
    double weave;
    double virtualHeight;
    double artHeight;
    double centerY;
    double spread;
    QSize gridRadius;
};

/** @brief CPU 工作线程独占的点阵渲染器。 */
class StartLiquid {
public:
    /** @brief 渲染带原始透明度的预乘图层。 */
    void render(QImage& image, const StartMotion& motion, QSize viewport, double pixelRatio,
                bool dark, int readingBottom = 0);
private:
    StartKnot knot_;
    // 逆序析构时先等待私有线程池，最后一次唤醒不会越过信号量的生命周期。
    QSemaphore completed_;
    std::unique_ptr<QThreadPool> pool_;
};
}
