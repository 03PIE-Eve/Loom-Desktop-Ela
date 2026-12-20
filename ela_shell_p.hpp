/** @file ela_shell_p.hpp
 * @brief Ela 桌面内部外壳，提供页面、命令和通知服务。
 */
#pragma once
#include "management_controller_p.hpp"
#include "platform_update_access_p.hpp"
#include "suite_access_p.hpp"
#include "workbench_github_account_p.hpp"
#include <plugin_runtime/desktop/layout.hpp>
#include <plugin_runtime/qt/scheduler.hpp>
#include <plugin_runtime/ui/commands.hpp>
#include <plugin_runtime/ui/notifications.hpp>
#include <plugin_runtime/ui/output.hpp>
#include <plugin_runtime/ui/pages.hpp>
#include <plugin_runtime/ui/start_page.hpp>
#include <plugin_runtime/ui/status_bar.hpp>
#include <functional>
#include <memory>
#include <string>

class QJsonObject;
namespace plugin_runtime::module { struct NativeLogEvent; }
namespace plugin_runtime::ui {
class ElaShell;
struct ExtensionControls;
namespace detail {
class DesktopArchive;
Result<void> attachDesktopArchive(ElaShell& shell, const std::shared_ptr<DesktopArchive>& archive);
ElaShell createDesktopShell(std::shared_ptr<qt::QtScheduler> scheduler, std::string preferencesFile,
                            const QJsonObject& translations);
}
/** @brief 外壳在应用线程操作，清理完成前保持调度器与 Qt 事件循环运行。 */
class ElaShell {
public:
    /** @brief 创建 Ela 安全页；可选 UTF-8 偏好文件只保存外观/布局，空路径不落盘。 */
    explicit ElaShell(std::shared_ptr<qt::QtScheduler> scheduler, std::string preferencesFile = {});
    /** @brief 不在不确定线程强制删除窗口；宿主必须显式等待 close。 */
    ~ElaShell();
    /** @brief 禁止复制外壳身份，服务及贡献句柄可共享。 */
    ElaShell(const ElaShell&) = delete;
    /** @brief 禁止覆盖仍有窗口与贡献的外壳。 */
    ElaShell& operator=(const ElaShell&) = delete;
    /** @brief 获取可注册为 ui.pages/v1 的服务；服务本身不拥有窗口。 */
    std::shared_ptr<UiPagesService> pages() const;
    std::shared_ptr<StartPageServiceV1> startPage() const;
    /** @brief 获取可注册为 ui.commands/v1 的命令贡献服务。 */
    std::shared_ptr<CommandService> commands() const;
    std::shared_ptr<StatusBarServiceV1> statusBar() const;
    /** @brief 获取可注册为 ui.notifications/v1 的纯值通知服务。 */
    std::shared_ptr<NotificationService> notifications() const;
    /** @brief ui.output/v1，按插件实例/代次隔离的有界输出。 */
    std::shared_ptr<OutputService> output() const;
    /** @brief 仅宿主写入平台输出；插件使用带 Context 的 OutputService。 */
    Result<std::uint64_t> writeOutput(std::string text, OutputLevel level = OutputLevel::Info) const;
    Result<std::uint64_t> writeOutput(std::string text, OutputLevel level, OutputDiagnostic diagnostic) const;
    /** @brief 宿主组装层接入经过 Native 生命周期门禁的值。 */
    Result<std::uint64_t> writeNativeOutput(const module::NativeLogEvent& event) const;
    /** @brief Register provenance copied by the host from the inspected Qt runtime and module generation. */
    Result<void> registerQtOutputRuntime(RuntimeId runtime, GenerationId generation, const std::string& moduleId,
                                         const std::string& moduleVersion, const std::string& pluginId) const;
    /** @brief 从平台操作定位本次运行的已接纳输出，关闭面板时返回原控件。 */
    Result<void> showOutputEvent(std::uint64_t sequence, QWidget* origin) const;
    /** @brief 获取仅宿主持有的管理入口；绑定 Kernel 后可刷新、停止和重试实例。 */
    std::shared_ptr<ManagementController> management() const;
    /** @brief 在应用线程撤回归档订阅并恢复内存输出。 */
    Result<void> detachArchive() const;
    Result<void> bindExtensions(std::shared_ptr<ExtensionControls> controls,
                                std::function<Task<qint64>(QString)> repositoryStars = {},
                                detail::PlatformUpdateAccess platformUpdate = {},
                                detail::GitHubAccountAccess gitHubAccount = {}, detail::SuiteAccess suites = {}) const;
    /** @brief 获取可注册为 diagnostics/v1 的只读值快照服务。 */
    std::shared_ptr<DiagnosticsService> diagnostics() const;
    /** @brief owner 打开宿主诊断窗口，不占中央页签；部分插件缺依赖仍可进入。 */
    Result<void> showManagement() const;
    /** @brief owner 显示实际 Ela 窗口。 */
    Result<void> show() const;
    Result<void> attachLayout(const Context& owner, desktop::Window window) const;
    Result<void> invokeLayoutAction(const Context& owner, desktop::Action action) const;
    bool hasExternalLayout() const;
    bool isVisible() const;
    /** @brief owner 设置异步退出入口；窗口关闭请求先交宿主，不直接 quit。 */
    Result<void> onCloseRequested(std::function<void()> callback) const;
    /** @brief 宿主绑定平台配置文件窗口入口；普通插件仍通过页面服务贡献内容。 */
    Result<void> onConfigurationRequested(std::function<Result<void>()> callback) const;
    /** @brief 宿主绑定模块管理窗口入口；不向普通插件授予模块或升级能力。 */
    Result<void> onModulesRequested(std::function<Result<void>()> callback) const;
    /** @brief 宿主保存失败而保留窗口时恢复关闭按钮；已经开始销毁后不能撤销关闭。 */
    Result<void> cancelCloseRequest() const;
    /** @brief owner 关门，等待页面/命令 effects 与窗口完整销毁，清理失败保留资源。 */
    Task<void> close() const;
private:
    friend Result<void> detail::attachDesktopArchive(ElaShell&, const std::shared_ptr<detail::DesktopArchive>&);
    friend ElaShell detail::createDesktopShell(std::shared_ptr<qt::QtScheduler>, std::string, const QJsonObject&);
    ElaShell(std::shared_ptr<qt::QtScheduler>, std::string, const QJsonObject&);
    std::shared_ptr<detail::ShellControl> control_;
    std::shared_ptr<UiPagesService> pages_;
    std::shared_ptr<StartPageServiceV1> startPage_;
    std::shared_ptr<CommandService> commands_;
    std::shared_ptr<StatusBarServiceV1> statusBar_;
    std::shared_ptr<NotificationService> notifications_;
    std::shared_ptr<OutputService> output_;
    std::shared_ptr<ManagementController> management_;
    std::shared_ptr<DiagnosticsService> diagnostics_;
};
} // namespace plugin_runtime::ui
