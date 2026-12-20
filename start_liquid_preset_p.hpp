/** @file start_liquid_preset_p.hpp
 * @brief 开始页绳结与展开流场共用的半调液面参数，单位沿用网页原型。
 */
#pragma once

namespace plugin_runtime::ui::detail {
/** @brief 圆点最大半径以网格间距为单位，旋转角使用度，速度以五秒一周为基准。 */
struct LiquidPreset {
    static constexpr float density = 159.f;
    static constexpr float rotation = 32.f;
    static constexpr double chromatic = 1.6;
    static constexpr double speed = 1.5;
    static constexpr float dot = .56f;
    static constexpr float swirl = 0.f;
    static constexpr float scale = .25f;
    static constexpr float sheen = 1.3f;
    static constexpr float feather = .17f;
    static constexpr float corner = .26f;
    static constexpr float vignette = 0.f;

    static constexpr double turn = 6.283185307179586;
    static constexpr double radians = rotation * turn / 360.;
    static constexpr double angularSpeed = speed * turn / 5.;
};
}
