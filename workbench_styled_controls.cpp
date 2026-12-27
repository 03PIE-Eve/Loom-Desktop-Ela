/** @file workbench_styled_controls.cpp
 * @brief 统一输入控件的样式所有权和工作台弹窗的布局。
 */
#include "workbench_styled_controls_p.hpp"
#include "workbench_dialog_p.hpp"
#include "appearance_p.hpp"
#include <ElaCheckBoxStyle.h>
#include <ElaLineEditStyle.h>
#include <ElaMenuBarStyle.h>
#include <QScreen>
#include <QVBoxLayout>
#include <algorithm>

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

ActionCheckBox* createWorkbenchCheckBox(const QString& text, QWidget* parent)
{
    auto* option = createStyledControl<ActionCheckBox, ElaCheckBoxStyle>(parent);
    option->setText(text);
    return option;
}

ElaLineEdit* createWorkbenchLineEdit(QWidget* parent)
{
    return createStyledControl<ElaLineEdit, ElaLineEditStyle>(parent);
}

ElaMenuBar* createWorkbenchMenuBar(QWidget* parent)
{
    return createStyledControl<ElaMenuBar, ElaMenuBarStyle>(parent);
}

void prepareWorkbenchInput(ElaDialog& dialog, QLabel* caption, QWidget* field,
                           QPushButton* confirm, QPushButton* cancel, int preferredWidth)
{
    dialog.setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
    dialog.setIsStayTop(false);
    dialog.setIsFixedSize(true);
    auto title = dialog.windowTitle();
    if (title.endsWith(QChar(0x2026))) title.chop(1);
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 14, 20, 18);
    layout->setSpacing(10);
    caption->setBuddy(field);
    layout->addWidget(caption);
    layout->addWidget(field);
    layout->addSpacing(4);
    auto* actions = new QHBoxLayout;
    actions->addStretch();
    for (auto* button : {cancel, confirm}) {
        button->setAutoDefault(false);
        button->setMinimumWidth(92);
        actions->addWidget(button);
    }
    layout->addLayout(actions);
    confirm->setDefault(true);
    QObject::connect(confirm, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    fitWorkbenchDialog(dialog, preferredWidth);
    field->setFocus();
}

void fitWorkbenchDialog(ElaDialog& dialog, int preferredWidth)
{
    const auto* owner = dialog.isVisible() ? &dialog : dialog.parentWidget()->window();
    auto* layout = dialog.layout();
    layout->invalidate();
    // 为窗口边缘和分数缩放下的原生像素取整留出余量。
    const auto available = owner->screen()->availableGeometry().adjusted(10, 10, -10, -10);
    const int width = std::min(preferredWidth, available.width());
    dialog.setFixedWidth(width);
    const int height = layout->hasHeightForWidth() ? layout->totalHeightForWidth(width) : dialog.sizeHint().height();
    dialog.setFixedHeight(std::min(height, available.height()));
    QRect bounds(QPoint{}, dialog.size());
    if (dialog.isVisible()) bounds.moveTopLeft(dialog.pos());
    else bounds.moveCenter(owner->frameGeometry().center());
    bounds.moveLeft(std::clamp(bounds.left(), available.left(), available.right() - bounds.width() + 1));
    bounds.moveTop(std::clamp(bounds.top(), available.top(), available.bottom() - bounds.height() + 1));
    dialog.move(bounds.topLeft());
}
} // namespace plugin_runtime::ui::detail
