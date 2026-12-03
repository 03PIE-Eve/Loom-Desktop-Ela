#pragma once
#include <QIcon>
#include <QString>

namespace plugin_runtime::ui::detail {
// The launcher supplies presentation values before constructing the desktop.
QString productText(const char* key);
QString productText(const char* key, const QString& argument);
QIcon themedProductIcon();
}
