/** @file app_actions.hpp
 * @brief 从真实图标的上下文菜单检查操作，覆盖入口、授权和动作分派。
 */
#pragma once
#include <plugin_runtime/ui/extensions.hpp>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QPointer>

namespace {
/** @brief 通过键盘上下文事件打开与鼠标右键同一路径的菜单。 */
inline QMenu* appMenu(QWidget* tile)
{
    if (!tile || !tile->isVisible() || !tile->isEnabled()) return nullptr;
    const auto center = tile->rect().center();
    QContextMenuEvent event(QContextMenuEvent::Keyboard, center, tile->mapToGlobal(center));
    QApplication::sendEvent(tile, &event);
    for (auto* menu : tile->parentWidget()->findChildren<QMenu*>("PluginRuntimeAppActions"))
        if (menu->isVisible()) return menu;
    return nullptr;
}

/** @brief 根据类型选中操作，未授权或未展示时返回空指针。 */
inline QAction* appAction(QWidget* tile, plugin_runtime::ui::ExtensionAction type)
{
    auto* menu = appMenu(tile);
    if (!menu) return nullptr;
    QPointer<QAction> result;
    for (auto* action : menu->actions()) {
        const auto value = action->property("PluginRuntimeExtensionAction");
        if (value.isValid() && value.toInt() == static_cast<int>(type) && action->isVisible() && action->isEnabled())
            result = action;
    }
    menu->close();
    tile->window()->activateWindow();
    return result;
}

/** @brief 同步触发菜单项，确保测试没有绕过权限或生命周期检查。 */
inline bool triggerAppAction(QWidget* tile, plugin_runtime::ui::ExtensionAction type)
{
    auto* action = appAction(tile, type);
    if (!action) return false;
    action->trigger();
    return true;
}
} // namespace
