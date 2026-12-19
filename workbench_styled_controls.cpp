#include "workbench_styled_controls_p.hpp"
#include <ElaLineEditStyle.h>
#include <ElaMenuBarStyle.h>

namespace plugin_runtime::ui::detail {
namespace {

/** @brief 在隐藏父级内构造，先取得明确类型的样式，再继承实际窗口的样式表。 */
template<class Widget, class Style>
Widget* createStyledControl(QWidget* parent)
{
    // ElaLineEdit 会在构造时显示自己，不能先创建为顶层窗口。
    QWidget staging;
    auto* widget = new Widget(&staging);
    const auto sheet = widget->styleSheet();
    if (!sheet.isEmpty()) widget->setStyleSheet({});
    if (auto* style = qobject_cast<Style*>(widget->style()))
        style->setParent(widget);
    if (!sheet.isEmpty()) widget->setStyleSheet(sheet);
    const bool visible = !widget->isHidden();
    widget->setParent(parent);
    if (visible) widget->show();
    return widget;
}
} // namespace

ElaLineEdit* createWorkbenchLineEdit(QWidget* parent)
{
    return createStyledControl<ElaLineEdit, ElaLineEditStyle>(parent);
}

ElaMenuBar* createWorkbenchMenuBar(QWidget* parent)
{
    return createStyledControl<ElaMenuBar, ElaMenuBarStyle>(parent);
}
} // namespace plugin_runtime::ui::detail
