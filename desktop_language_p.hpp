#pragma once
#include <QJsonObject>
#include <QTranslator>
#include <memory>

namespace plugin_runtime::ui::detail {
/** Acquire the process's desktop translator on the application thread. */
std::shared_ptr<QTranslator> acquireDesktopTranslator(const QJsonObject& translations);
}
