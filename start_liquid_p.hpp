/** @file start_liquid_p.hpp
 * @brief 开始页原生点阵。时间由页面提供，渲染不持有窗口或会话。
 */
#pragma once
#include "start_knot_p.hpp"
#include <QImage>

namespace plugin_runtime::ui::detail {
enum class StartActivity { Idle, Work, Approval };

struct StartMotion {
    void advance(double seconds, StartActivity activity, bool browsing);
    void settle(StartActivity activity, bool browsing);

    double phase = .34;
    double speed = .19;
    double weaveSeconds = 0;
    double openness = 0;
    double chatMix = 1;
    double opacity = .44;
};

class StartLiquid {
public:
    void render(QImage& image, const StartMotion& motion, QSize viewport, double pixelRatio,
                bool dark, int readingBottom = 0);
private:
    StartKnot knot_;
};
}
