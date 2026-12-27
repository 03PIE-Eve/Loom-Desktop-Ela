/** @file app_menu.cpp
 * @brief 为应用菜单提供独立的信息行和统一的命令栏。
 */
#include "app_menu_p.hpp"
#include "appearance_p.hpp"
#include "theme_palette_p.hpp"
#include "workbench_symbol_p.hpp"
#include <ElaText.h>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace plugin_runtime::ui::detail {
AppMenu::AppMenu(QWidget* parent, const char* name, const QString& title, const QString& source)
    : ElaMenu(parent)
{
    setObjectName(name);
    setMenuItemHeight(30);
    // 先完成从工作台继承的样式初始化，确保单列滚动提示在菜单计算高度前生效。
    ensurePolished();
    setStyleSheet(QStringLiteral("QMenu { menu-scrollable: 1; }"));
    bindWorkbenchPalette(this, ElaThemeType::PopupBase);
    if (!title.isEmpty()) {
        // 信息行没有命令语义。图标、勾选和子菜单箭头全部交给工作台菜单布局。
        auto* heading = new QWidgetAction(this);
        heading->setText(caption(title));
        auto* panel = new QWidget(this);
        panel->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* layout = new QVBoxLayout(panel);
        layout->setContentsMargins(12, 5, 12, 6);
        layout->setSpacing(3);
        const auto line = [panel, layout](const QString& value, bool detail) {
            auto* label = new ElaText(panel);
            label->setTextPixelSize(detail ? 12 : 13);
            label->setIsBold(!detail);
            if (detail) secondaryText(label);
            label->setTextFormat(Qt::PlainText);
            label->setWordWrap(false);
            label->setAccessibleName(value);
            auto visible = value.simplified();
            const auto github = QStringLiteral("https://github.com/");
            if (detail && visible.startsWith(github))
                visible = QStringLiteral("GitHub · ") + visible.mid(github.size());
            label->setText(label->fontMetrics().elidedText(visible, Qt::ElideMiddle, 260));
            layout->addWidget(label);
        };
        line(title, false);
        if (!source.isEmpty()) line(source, true);
        heading->setDefaultWidget(panel);
        heading->setEnabled(false);
        addAction(heading);
        addSeparator();
    }
}

AppMenu::~AppMenu()
{
    // QMenu 析构时仍会重新挂接标题控件，必须在其继承的 Ela 样式销毁前完成。
    for (auto* action : actions())
        if (qobject_cast<QWidgetAction*>(action)) removeAction(action);
}

QString AppMenu::caption(const QString& value) const
{
    return fontMetrics().elidedText(value.simplified(), Qt::ElideMiddle, 300)
        .replace(QLatin1Char('&'), QStringLiteral("&&"));
}

QAction* AppMenu::createCommand(ElaIconType::IconName symbol, const QString& text)
{
    if (symbol != ElaIconType::TrashCan) return addElaIconAction(symbol, text);
    const auto ink = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::StatusDanger);
    return addAction(workbenchSymbol(symbol, 32, ink), text);
}
} // namespace plugin_runtime::ui::detail
