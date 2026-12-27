/** @file app_tile_p.hpp
 * @brief 首页应用图标，集中处理单击、长按、拖动和键盘输入。
 */
#pragma once
#include "extension_apps_p.hpp"
#include <QAbstractButton>
#include <QTimer>

namespace plugin_runtime::ui::detail {
/** @brief 所有指针操作均使用按钮的同一命中区域，标题没有独立的悬停层。 */
class AppTile final : public QAbstractButton {
public:
    /** @brief 排序空位与合并高亮互斥。 */
    enum class Drop { None, Before, After, Join };
    /** @brief 键是模块、独立实例或文件夹的稳定标识。 */
    AppTile(ExtensionApps* owner, const QString& key, bool group);
    /** @brief 复制宿主快照，更新状态和无障碍描述。 */
    void present(const HomeEntry& entry);
    /** @brief 把多成员的状态投影到同一个文件夹。 */
    void summarize();
    /** @brief 文件夹和应用都以实际模块为顺序单元。 */
    QStringList ids() const;
    /** @brief 设置拖放时的目标提示。 */
    void mark(Drop value);
    /** @brief 撤销拖放后即使鼠标仍然按下，也不会重开手势或触发详情。 */
    void cancelGesture();
    /** @brief 实例状态图标同时用于菜单和电源操作。 */
    QIcon indicator(const HomePlugin& instance) const;
    /** @brief 抬起、移动或停在预览槽内的图标和提示点只由拖动层绘制。 */
    bool inMotion() const { return inMotion_; }
    /** @brief 绘制和合并命中共用的图标区域，不含标题。 */
    QRect artworkRect() const;
    const QString id;
    const bool folder;
    ExtensionItem item;
    std::vector<HomePlugin> instances;
    bool independent = false;
    QList<AppTile*> members;
    QAction* power = nullptr;
    QAction* configure = nullptr;
    Drop drop = Drop::None;
protected:
    /** @brief 按设备像素比绘制图标和文件夹预览。 */
    void paintEvent(QPaintEvent*) override;
    /** @brief 支持方向键、排列快捷键和菜单键。 */
    void keyPressEvent(QKeyEvent* event) override;
    /** @brief 右键与长按打开同一个菜单。 */
    void contextMenuEvent(QContextMenuEvent* event) override;
    /** @brief 按下后开始长按计时。 */
    void mousePressEvent(QMouseEvent* event) override;
    /** @brief 拖动和菜单操作均消费释放事件。 */
    void mouseReleaseEvent(QMouseEvent* event) override;
    /** @brief 超过系统阈值才开始拖动。 */
    void mouseMoveEvent(QMouseEvent* event) override;
    /** @brief 失去捕获或隐藏时终止手势。 */
    bool event(QEvent* event) override;
private:
    friend class AppDrag;
    /** @brief 原控件和拖动层复用同一份图标、角标及标题。 */
    void drawTile(QPainter& painter, qreal merge = 0, qreal detailOpacity = 1);
    /** @brief 合并预览与静态文件夹中的第一个到第四个缩略图使用相同位置。 */
    static QRect folderCell(const QRect& image, int index);
    /** @brief 以原始图标绘制应用与文件夹，合并时逐步缩入预览。 */
    void drawArtwork(QPainter& painter, const QRect& image, qreal merge = 0);
    /** @brief 生成只出现在单实例快捷菜单中的管理操作。 */
    void bindInstance();
    /** @brief 复用当前设备的图标，避免悬停时重新解码。 */
    void drawIcon(QPainter& painter, const QRect& target);
    ExtensionApps* owner_;
    QWidget* unread_;
    QPoint press_;
    QTimer hold_;
    QPixmap pixmap_;
    QString badge_;
    bool active_ = false, attention_ = false, tracking_ = false, inMotion_ = false;
};
} // namespace plugin_runtime::ui::detail
