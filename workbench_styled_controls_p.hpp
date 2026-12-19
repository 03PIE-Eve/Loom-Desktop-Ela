/** @file workbench_styled_controls_p.hpp
 * @brief 把实际样式归还给创建它的工作台控件，避免继承的样式表隐藏所有权。
 */
#pragma once
#include <ElaLineEdit.h>
#include <ElaMenuBar.h>

namespace plugin_runtime::ui::detail {

/** @brief 构造带专用样式的输入框，保留 Ela 自带的边距和可见性。 */
ElaLineEdit* createWorkbenchLineEdit(QWidget* parent);

/** @brief 菜单栏持有自己的绘制样式，弹出菜单仍由 Ela 创建。 */
ElaMenuBar* createWorkbenchMenuBar(QWidget* parent);

} // namespace plugin_runtime::ui::detail
