/** @file knot_motion_p.hpp
 * @brief 工作台处理状态与安装进度共享的单色绳结。
 */
#pragma once
#include <QElapsedTimer>
#include <QPainter>
#include <QProgressBar>
#include <QTimer>
#include <array>

namespace plugin_runtime::ui::detail {
/** @brief 生长标记只画当前绳股，安装标记在完整描边上叠加进度。 */
struct KnotFrame {
    enum class Style { Growth, Installation };
    double first, second;
    Style style = Style::Growth;
    /** @brief 每 4240 毫秒轮换先进入的绳股，时间由可见页面提供。 */
    static KnotFrame growth(qint64 milliseconds);
    /** @brief 将 [0, 1] 的实际安装进度映射到两股绳。 */
    static KnotFrame installation(double progress);
    /** @brief 在目标区域内等比绘制，交叠处仅影响独立透明层。 */
    void paint(QPainter& painter, QRectF area, bool dark) const;
};

/** @brief 每个已报告的百分点独立缓动，连续回调不会重启前一个百分点。 */
class InstallMotion final {
public:
    static constexpr int frameMs = 16;
    /** @brief 按单调时钟登记目标，回退、重置或减少动效时直接就位。 */
    void report(int percent, qint64 now, bool animate);
    /** @brief 采样 [0, 1] 内的显示进度，跳过已完成的百分点。 */
    double sample(qint64 now);
    bool active() const { return settled_ < target_; }
private:
    std::array<qint64, 100> starts_{};
    int settled_ = 0;
    int target_ = 0;
};

/** @brief 可访问性读取真实进度，补间只影响图标绘制。 */
class KnotProgress final : public QProgressBar {
public:
    explicit KnotProgress(QWidget* parent);
private:
    void paintEvent(QPaintEvent*) override;
    void hideEvent(QHideEvent*) override;
    void advance();
    QElapsedTimer clock_;
    QTimer timer_;
    InstallMotion motion_;
    double shown_ = 0.;
};
}
