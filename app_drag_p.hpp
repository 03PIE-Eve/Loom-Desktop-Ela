/** @file app_drag_p.hpp
 * @brief 拖动层复用真实图标绘制，命中与持久化仍由应用网格负责。
 */
#pragma once
#include "app_tile_p.hpp"
#include <QVariantAnimation>

namespace plugin_runtime::ui::detail {

/** @brief 用一条可中断的时间线呈现抬起、让位、归组与落下。 */
class AppDrag final : public QWidget {
public:
    /** @brief 覆盖网格且不参与命中，原按钮始终持有鼠标。 */
    explicit AppDrag(ExtensionApps* owner);
    /** @brief 记录拖动开始时可见的逻辑位置，不保存插件或偏好快照。 */
    void begin(AppTile* source);
    /** @brief 在当前容器内预留插入空位，悬停中央短暂稳定后预览组合。 */
    void follow(QPoint pointer, AppTile* hit);
    /** @brief 当前实际绘制的插入空位。合并或未命中时没有空位。 */
    QRect gap() const { return gap_; }
    /** @brief 松开在应用中央时保持合并预览，待命名结果返回。 */
    void hold();
    /** @brief 布局提交或取消后回到真实位置。合并成功时在新的文件夹区域内展开成员。 */
    void settle(AppTile* group = nullptr);
    /** @brief 切页、布局失效或新手势开始时立即交还绘制权。 */
    void clear();

protected:
    /** @brief 不移动实际按钮，跨行时分两段滑出和滑入。 */
    void paintEvent(QPaintEvent*) override;

private:
    /** @brief 成员可在宿主刷新时销毁，时间线只弱引用控件。 */
    struct Shift {
        /** @brief 新建的文件夹也从被覆盖的图标位置开始，避免首帧落在网格原点。 */
        Shift(AppTile* item, QPointF origin) : tile(item), position(origin) {}
        QPointer<AppTile> tile;
        QPointF start, position, destination;
        qreal initialMerge = 0, merge = 0, finalMerge = 0;
        qreal initialOpacity = 1, opacity = 1, finalOpacity = 1;
        bool reveal = false;
    };
    /** @brief 从当前画面启动过渡，快速反向拖动不会返回第一帧。 */
    void animate(int duration);
    /** @brief 用统一进度更新位移、显隐和合并比例，邻居始终保持原尺寸。 */
    void advance(qreal progress);
    /** @brief 合并预览将落点分解成文件夹中的小图标位置。 */
    void combine();
    /** @brief 计算脱离网格的图标在拖动层中的实时矩形。 */
    QRectF floatingRect() const;
    /** @brief 将控件局部图标位置映射到网格。 */
    static QRect iconAt(const AppTile& tile);
    /** @brief 读取工作台的系统及用户动效偏好。 */
    bool reduced() const;

    ExtensionApps* owner_;
    QVector<Shift> shifts_;
    QPointer<AppTile> source_, hit_;
    AppTile::Drop drop_ = AppTile::Drop::None;
    QVariantAnimation motion_;
    QTimer dwell_;
    QPoint pointer_;
    QRect gap_;
    QRectF startIcon_, targetIcon_;
    qreal progress_ = 0;
    bool settling_ = false, joined_ = false;
};
} // namespace plugin_runtime::ui::detail
