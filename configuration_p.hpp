/** @file configuration_p.hpp
 * @brief Ela 桌面内部的配置页和会话适配。
 */
#pragma once
#include "management_controller_p.hpp"
#include <plugin_runtime/loader/session.hpp>
#include <plugin_runtime/ui/output.hpp>
#include <functional>
#include <memory>
#include <string>
class QWidget;
namespace plugin_runtime::loader {
class QtConfigurationWatcher;
}
namespace plugin_runtime::ui {
/** @brief owner 创建无 parent 的 Ela 配置页；宿主须强持会话并用页面资源屏障销毁控件。 */
std::unique_ptr<QWidget> createConfigurationPage(const std::shared_ptr<loader::ConfigurationSession>& session,
                                                 std::string initialText = {},
                                                 std::shared_ptr<loader::QtConfigurationWatcher> watcher = {});
/** @brief 撤下桌面前检查未应用的页面编辑，不修改编辑器或工作区。 */
bool canDetachConfiguration(const QWidget* page);
/** @brief 宿主接入本页操作结果与定位入口，记录仅含动作、目标修订及结果码。 */
void bindConfigurationFeedback(QWidget* page, std::function<std::uint64_t(std::string, OutputLevel)> publish,
                               std::function<void(std::uint64_t, QWidget*)> locate);
void bindConfigurationFeedback(QWidget* page,
                               std::function<std::uint64_t(std::string, OutputLevel, OutputDiagnostic)> publish,
                               std::function<void(std::uint64_t, QWidget*)> locate);
/** @brief 可选模块将 Session 适配为通用管理值协议，适配器弱持会话；宿主保留返回值。 */
std::shared_ptr<IConfigurationManagement>
createConfigurationManagement(const std::shared_ptr<loader::ConfigurationSession>& session,
                              std::shared_ptr<IScheduler> scheduler);
} // namespace plugin_runtime::ui
