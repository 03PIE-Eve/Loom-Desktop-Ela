#pragma once

class ElaNavigationBar;
class ElaWindow;
class QWidget;

namespace plugin_runtime::ui::detail {

/** @brief 装配由工作台控制的导航分隔把手和 Ela 的底部面板。 */
void installWorkbenchPanes(ElaWindow* window, ElaNavigationBar* navigation, QWidget* panel);

}
