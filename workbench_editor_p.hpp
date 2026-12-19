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

    /** @brief 在 Ela 释放样式前清除焦点，避免父页析构后再次解析其样式表。 */
    ~WorkbenchEditor() override
    {
        if (!hasFocus()) return;
        clearFocus();
        // 焦点回调可能同步将焦点交还给当前控件。此时仍须解除样式引用。
        if (hasFocus()) setStyle(nullptr);
    }
};
} // namespace plugin_runtime::ui::detail
