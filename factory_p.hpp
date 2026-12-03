/** @file factory_p.hpp
 * @brief Official desktop module. The resident Qt root creates one QObject for each kernel instance.
 */
#pragma once
#include "desktop_contract.hpp"
#include <plugin_runtime/module/qt_plugin.hpp>

namespace plugin_runtime::workbench {
Task<void> activateDesktop(Context context);

class DesktopInstance final : public QObject, public module::IQtInstanceV1 {
    Q_OBJECT
    Q_INTERFACES(plugin_runtime::module::IQtInstanceV1)
public:
    Task<void> activate(Context context) override { return activateDesktop(std::move(context)); }
};

class DesktopFactory final : public QObject, public module::IQtPluginV1 {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.pluginruntime.IQtPluginV1/1.0" FILE "desktop_metadata.json")
    Q_INTERFACES(plugin_runtime::module::IQtPluginV1)
public:
    QStringList pluginIds() const override { return {QString::fromLatin1(desktopId)}; }
    QObject* create(const QString& id) override
    {
        return id == QString::fromLatin1(desktopId) ? new DesktopInstance : nullptr;
    }
};
} // namespace plugin_runtime::workbench
