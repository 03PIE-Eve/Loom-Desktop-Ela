/** @file workbench_p.hpp
 * @brief 宿主工作台复用 Ela Example 的菜单、搜索、设置和窗口内路由，不授予插件窗口能力。
 */
#pragma once
#include "output_p.hpp"
#include "platform_update_access_p.hpp"
#include "status_p.hpp"
#include "workbench_github_account_p.hpp"
#include <QMap>
#include <QSet>
#include <QString>
#include <plugin_runtime/result.hpp>
#include <plugin_runtime/ui/extensions.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
namespace plugin_runtime::qt { class QtScheduler; }
class ElaWindow;
class ElaNavigationBar;
class QAction;
class QWidget;
class QTabBar;
class QTabWidget;
class QPlainTextEdit;
namespace plugin_runtime::ui::detail {
struct WorkbenchControl;
class ExtensionDialog;
std::vector<QAction*> bindWorkbenchExtensions(const std::shared_ptr<WorkbenchControl>& control, ExtensionDialog* dialog,
    const std::shared_ptr<ExtensionControls>& extensions, std::shared_ptr<qt::QtScheduler> scheduler,
    const std::function<void()>& refresh, PlatformUpdateAccess platformUpdate, GitHubAccountAccess gitHubAccount);
void refreshWorkbenchUpdates(const std::shared_ptr<WorkbenchControl>& control);
void resumeWorkbenchUpdatesAfterCloseCancellation(const std::shared_ptr<WorkbenchControl>& control);
/** @brief 首页只展示插件值状态，电源操作由宿主按实例身份重新校验。 */
struct HomePlugin {
    QString id, title, subtitle;
    bool canStop = false, canLoad = false, canRetry = false, busy = false;
    bool enabled = false;
    std::uint64_t revision = 0;
    QString identity{};
    bool configuration = false;
    StatusPresentation status{};
    bool running = false, needsAttention = false;
    QString pluginId{};
    bool canInspect = true;
    InstanceId actualInstance{};
    bool catalogOnly = false;
};
/** @brief 扩展目录按变更更新；实例状态轮询只重用此快照。 */
void setWorkbenchHomeExtensions(const std::shared_ptr<WorkbenchControl>& control, std::vector<ExtensionItem> inventory,
                                bool canRestart, QMap<QString, QString> unreadChangelogs,
                                std::function<void(const QString&, const QString&)> showDetails,
                                std::function<Result<void>(const QString&, ExtensionAction)> requestAction,
                                std::function<Result<void>(const QStringList&)> reviewUpdates);
/** @brief 一次刷新使用的宿主值目录，遍历页面时不再执行权限回调。 */
struct HomeCatalogue {
    std::vector<HomePlugin> plugins;
    QSet<QString> hidden;
    bool allowFallback = false;
    bool canAddPlugin = false;
};
/** @brief 所有导航仍由 Shell 校验贡献及 epoch，刷新只调用宿主管理器。 */
struct WorkbenchActions {
    std::function<Result<void>(const QString&, bool)> navigate;
    std::function<void()> refresh;
    std::function<void()> empty;
    std::function<HomeCatalogue()> plugins;
    /** @brief 在控件写入期间保留根窗口，关闭任务等访问栈返回后才允许销毁。 */
    std::function<void(const std::function<void()>&)> withWindowAccess;
    std::function<Result<void>(const QString&, bool, std::uint64_t)> power;
    /** @brief 宿主提供通知历史视图入口，只有用户显式操作时打开。 */
    std::function<Result<void>()> showNotifications{};
    std::function<Result<void>(const QString&, bool)> managePlugin{};
    std::function<Result<void>()> addPlugin{};
    std::function<Result<void>()> configurationFile{};
    std::function<bool()> hasConfigurationFile{};
    /** @brief 模块窗口由具体宿主提供，可用性只检查 handler，不读取业务目录。 */
    std::function<Result<void>()> modules{};
    std::function<bool()> hasModules{};
};
/** @brief 构造宿主菜单/搜索/历史与设置页，已有页签和底部面板继续由外壳拥有。 */
std::shared_ptr<WorkbenchControl> createWorkbench(ElaWindow* window, ElaNavigationBar* navigation,
                                                  QTabBar* tabs, QTabWidget* panel,
                                                  QPlainTextEdit* output, QWidget* quickAccess,
                                                  const QString& homeKey, const QString& managementKey,
                                                  WorkbenchActions actions, const QString& preferencesFile = {},
                                                  std::shared_ptr<OutputControl> logs = {});
/** @brief 永久宿主页由 ElaWindow 接管，页面通过 key 加入同一导航。 */
QWidget* workbenchSettings(const std::shared_ptr<WorkbenchControl>& control);
std::vector<QAction*> workbenchCommands(const std::shared_ptr<WorkbenchControl>& control);
/** @brief 先登记完整键/标题，再刷新搜索结果；同名标题仍以不同 key 区分。 */
void registerWorkbenchPage(const std::shared_ptr<WorkbenchControl>& control, const QString& key, const QString& title,
                           const QString& category = {}, const QString& plugin = {},
                           std::function<bool()> presentation = {});
/** @brief 发布通知只刷新既有建议、卡片和历史投影，不执行工厂或重新登记页面。 */
void refreshWorkbenchPresentation(const std::shared_ptr<WorkbenchControl>& control);
/** @brief 晚绑定宿主入口只刷新菜单状态，不触发 Home 或配置 provider 读取。 */
void refreshWorkbenchHostActions(const std::shared_ptr<WorkbenchControl>& control);
/** @brief 页面撤销同步裁剪历史、建议和页签，旧搜索结果不能恢复旧贡献。 */
void removeWorkbenchPage(const std::shared_ptr<WorkbenchControl>& control, const QString& key);
/** @brief 所有鼠标/键盘/程序入口统一记录选择，历史重放不产生新分支。 */
void selectWorkbenchPage(const std::shared_ptr<WorkbenchControl>& control, const QString& key);
/** @brief 无活动页签时清空当前选择，可通过历史重新打开已关闭视图。 */
void selectWorkbenchEmpty(const std::shared_ptr<WorkbenchControl>& control);
/** @brief 同步关闭所有新入口，清除搜索弹层与快捷键，控件仍由窗口清理屏障销毁。 */
void closeWorkbench(const std::shared_ptr<WorkbenchControl>& control);
} // namespace plugin_runtime::ui::detail
