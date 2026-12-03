#pragma once
#include <plugin_runtime/ui/management.hpp>

namespace plugin_runtime::ui {
namespace detail { struct ContributionServices; struct ManagementControl; }

/** @brief 宿主适配能力，不注册为普通插件可消费服务；快照无业务副作用。 */
class IConfigurationManagement {
public:
    /** @brief facade 释放不替代所属会话的关闭。 */
    virtual ~IConfigurationManagement() = default;
    /** @brief owner 读取值，可同步重入宿主；失败时管理器禁止配置动作。 */
    virtual Result<ConfigurationManagementSnapshot> snapshot() const = 0;
    /** @brief 按捕获的目标修订修改路径期望，不允许用实例停止代替。 */
    virtual Result<Task<ConfigurationActionReport>> setEnabled(const std::string& path, bool enabled,
                                                               std::uint64_t expectedRevision) = 0;
    /** @brief 显式重新协调完整配置目标；path 用于权限及失败选择校验。 */
    virtual Result<Task<ConfigurationActionReport>> reconcile(const std::string& path,
                                                              std::uint64_t expectedRevision) = 0;
    /** @brief 添加顶层配置实例，完整校验及 CAS 后接受；不会隐式保存。 */
    virtual Result<Task<ConfigurationActionReport>> addInstance(const std::string&, const std::string&,
                                                                const std::string&, std::uint64_t)
    {
        return Result<Task<ConfigurationActionReport>>::failure(
            makeError(ErrorCode::InvalidArgument, "adding configuration unsupported"));
    }
    /** @brief 修改指定路径自己的配置，保留其他字段、子树和其他实例。 */
    virtual Result<Task<ConfigurationActionReport>> updateConfiguration(const std::string&, const std::string&,
                                                                        std::uint64_t)
    {
        return Result<Task<ConfigurationActionReport>>::failure(
            makeError(ErrorCode::InvalidArgument, "editing configuration unsupported"));
    }
    /** @brief 显式保存当前已接受目标，不保存未应用的编辑内容。 */
    virtual Result<Task<void>> saveConfiguration(std::uint64_t)
    {
        return Result<Task<void>>::failure(makeError(ErrorCode::InvalidArgument, "saving configuration unsupported"));
    }
};

/** @brief 仅宿主持有的管理入口；每个手动实例或配置路径最多一个在途请求，派发时重校验。 */
class ManagementController {
public:
    /** @brief 管理历史及停止后可加载缓存各自最多保留 100 条。 */
    static constexpr std::size_t historyLimit = 100;
    /** @brief owner 绑定同 scheduler 的 Kernel，只持弱引用；相同 Kernel 重复绑定幂等。 */
    Result<void> attach(const std::shared_ptr<Kernel>& kernel) const;
    /** @brief 一次绑定弱配置适配器；宿主须保活并独占保护定义，其所有实例禁止手动操作。 */
    Result<void> attachConfiguration(const std::shared_ptr<IConfigurationManagement>& provider,
                                     std::vector<RuntimeId> protectedRuntimes) const;
    /** @brief 排队修改路径期望；接受和执行都核对修订、权限及路径忙状态。 */
    Result<std::uint64_t> setConfigurationEnabled(const std::string& path, bool enabled,
                                                  std::uint64_t expectedRevision) const;
    /** @brief 显式重试配置收敛，不向配置实例调用手动 retry。 */
    Result<std::uint64_t> reconcileConfiguration(const std::string& path, std::uint64_t expectedRevision) const;
    /** @brief owner 按真实快照刷新管理页，刷新不执行插件回调或服务调用。 */
    Result<void> refresh() const;
    /** @brief 接受后立即锁定该实例并排队停止，返回管理请求号；双击不重复接受。 */
    Result<std::uint64_t> stop(InstanceId instance) const;
    /** @brief 接受后排队重试，记录新 OperationId 和最终 StableReport，不改配置修订。 */
    Result<std::uint64_t> retry(InstanceId instance) const;
    /** @brief 为本控制器停止并保留的实例创建新身份；复用配置/realm，不恢复旧页签内容。 */
    Result<std::uint64_t> load(InstanceId instance) const;

private:
    friend struct detail::ContributionServices;
    /** @brief 控制器不强持 Kernel 或原生窗口，宿主关闭后不得发起新操作。 */
    explicit ManagementController(std::weak_ptr<detail::ManagementControl> control) : control_(std::move(control)) {}
    std::weak_ptr<detail::ManagementControl> control_;
};
}
