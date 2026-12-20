/** @file start_liquid_preset_p.hpp
 * @brief 开始页绳结与展开流场共用的半调液面参数，单位沿用网页原型。
 */
#pragma once

namespace plugin_runtime::ui::detail {
/** @brief 最大半径以网格间距为单位，角度使用度，三个活动状态沿用 v83 的弧度每秒。 */
struct LiquidPreset {
    static constexpr float density = 159.f;
    static constexpr float rotation = 32.f;
    static constexpr double chromatic = 1.6;
    static constexpr float dot = .56f;
    static constexpr float swirl = 0.f;
    static constexpr float scale = .25f;
    static constexpr float sheen = 1.3f;
    static constexpr float feather = .17f;
    static constexpr float corner = .26f;
    static constexpr float vignette = 0.f;

    static constexpr double turn = 6.283185307179586;
    static constexpr double radians = rotation * turn / 360.;
    static constexpr double idleSpeed = .19;
    static constexpr double workSpeed = 1.43 * turn / 5.;
    static constexpr double approvalSpeed = .07 * turn / 5.;
};
}
