/** @file knot_motion_p.hpp
 * @brief 工作台处理状态与安装进度共享的单色绳结。
 */
#pragma once
#include <QPainter>
#include <QProgressBar>
#include <QVariantAnimation>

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

/** @brief 可访问性读取真实进度，补间只影响图标绘制。 */
class KnotProgress final : public QProgressBar {
public:
    explicit KnotProgress(QWidget* parent);
private:
    void paintEvent(QPaintEvent*) override;
    void hideEvent(QHideEvent*) override;
    QVariantAnimation transition_;
    double shown_ = 0.;
};
}
