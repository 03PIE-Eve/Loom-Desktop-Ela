#include "brand_p.hpp"
#include "desktop_text.hpp"
#include <ElaTheme.h>
#include <QApplication>
#include <QVariant>

namespace plugin_runtime::ui::detail {
QString productText(const char* key)
{
    return desktopText(key).arg(QApplication::applicationDisplayName());
}

QString productText(const char* key, const QString& argument)
{
    return desktopText(key).arg(QApplication::applicationDisplayName(), argument);
}

QIcon themedProductIcon()
{
    const char* property = eTheme->getThemeMode() == ElaThemeType::Dark ? "workbench.brand.dark" : "workbench.brand.light";
    const auto themeIcon = qApp->property(property).value<QIcon>();
    return themeIcon.isNull() ? QApplication::windowIcon() : themeIcon;
}
}
