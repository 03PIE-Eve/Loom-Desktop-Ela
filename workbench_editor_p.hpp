/** @file workbench_editor_p.hpp
 * @brief 统一工作台多行文本控件的调色板和样式寿命。
 */
#pragma once
#include "theme_palette_p.hpp"
#include <ElaPlainTextEdit.h>

namespace plugin_runtime::ui::detail {
/** @brief 编辑和只读输出共用一个 Ela 控件边界。 */
class WorkbenchEditor : public ElaPlainTextEdit {
public:
    /** @brief 由父窗口持有，随工作台主题更新内容区域。 */
    explicit WorkbenchEditor(QWidget* parent) : ElaPlainTextEdit(parent)
    {
        bindWorkbenchContentPalette(this);
    }

    /** @brief Ela 先于 QWidget 清除焦点释放样式，提前解除 Qt 对该样式的引用。 */
    ~WorkbenchEditor() override { setStyle(nullptr); }
};
} // namespace plugin_runtime::ui::detail
