/** @file extension_catalog_p.hpp
 * @brief 仅用于发现候选的内置清单。不会写入宿主目录或工作区。
 */
#pragma once
#include <plugin_runtime/ui/extensions.hpp>
#include <QVector>

namespace plugin_runtime::ui::detail {
/** @brief 完整仓库身份与模块身份一起绑定在线查询。 */
struct CatalogEntry {
    ExtensionItem item;
    qint64 repositoryId = 0;
    bool online = false;
};
/** @brief 当前桌面随包携带的只读候选，支持断网浏览。 */
const QVector<CatalogEntry>& extensionCatalog();
/** @brief 以模块标识查找明确登记的候选。 */
const CatalogEntry* catalogEntry(const QString& id);
/** @brief 缺包引用、遗留实例和安装冲突均优先于目录展示。 */
QVector<const ExtensionItem*> discoverExtensions(const std::vector<ExtensionItem>& inventory);
/** @brief 筛掉非登记来源或非登记模块，歧义一律不猜。 */
std::optional<ExtensionRelease> catalogRelease(const CatalogEntry& source, const std::vector<ExtensionRelease>& releases);
} // namespace plugin_runtime::ui::detail
