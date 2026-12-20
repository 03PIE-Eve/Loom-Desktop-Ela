/** @file suite_access_p.hpp
 * @brief 桌面每次只通过当时有效的管理器借用组合服务，不持有跨代服务指针。
 */
#pragma once
#include "suite_service.hpp"
#include <functional>

class QAction;
namespace plugin_runtime::ui::detail {
/** @brief 组合审阅是同步快照，提交由服务调用租约保护到结束。 */
struct SuiteAccess {
    std::function<Result<workbench::SuiteReview>(const workbench::SuiteRequest&)> review;
    std::function<Task<void>(workbench::SuiteRequest, QString, std::shared_ptr<workbench::SuiteProgress>)> apply;
};

/** @brief 配套变更与独立更新使用不同的审阅入口，共享文件夹选择。 */
struct FolderActions {
    std::function<Result<void>(const QStringList&)> updates;
    std::function<Result<void>(const QStringList&, QAction*)> manage;
};
}
