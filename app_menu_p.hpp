/** @file app_menu_p.hpp
 * @brief 首页菜单统一处理标题、来源、命令图标和弹出显示。
 */
#pragma once
#include <ElaMenu.h>
#include <utility>

namespace plugin_runtime::ui::detail {
/** @brief 已安装、未安装和工具栏共用的快捷菜单，操作授权仍由各自的控件检查。 */
class AppMenu final : public ElaMenu {
public:
    /** @brief 标题和来源只提供信息，不参与命令选择。 */
    AppMenu(QWidget* parent, const char* name, const QString& title = {}, const QString& source = {});
    /** @brief 在 Ela 释放样式之前解除标题的控件关联。 */
    ~AppMenu() override;
    /** @brief 限制动态文字宽度，名称中的与号始终按字面显示。 */
    QString caption(const QString& value) const;
    /** @brief 命令生命周期绑定接收者，返回动作供调用方设置权限与无障碍标识。 */
    template<typename Receiver, typename Callback>
    QAction* command(ElaIconType::IconName symbol, const QString& text, Receiver* receiver, Callback callback)
    {
        auto* entry = createCommand(symbol, text);
        connect(entry, &QAction::triggered, receiver, std::move(callback));
        return entry;
    }

protected:
    /** @brief 原生菜单只绘制一次，避免滑入快照与静止的标题控件重叠。 */
    void showEvent(QShowEvent* event) override { QMenu::showEvent(event); }

private:
    /** @brief 普通命令使用可缩放字形，移除操作使用主题警示色。 */
    QAction* createCommand(ElaIconType::IconName symbol, const QString& text);
};
} // namespace plugin_runtime::ui::detail
