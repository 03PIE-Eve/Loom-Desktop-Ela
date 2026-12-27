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
/** @brief 下载或导入前的只读资料，不能授权安装或管理已安装的扩展。 */
struct ExtensionSource {
    ExtensionItem item;
    QString origin;
    bool catalogInstall = false;
    std::optional<ExtensionRelease> release;

    /** @brief 仓库链接只展示所有者和仓库名，目录身份仅来自明确选中的条目。 */
    static ExtensionSource github(const QString& url, const QString& catalogId);
    /** @brief 展示本次选定的发布信息，不读取归档。 */
    void select(const ExtensionRelease& selected);
    /** @brief 发布描述使用纯文本，归档内的说明在审阅后展示。 */
    QString introduction() const;
};
/** @brief 当前桌面随包携带的只读候选，支持断网浏览。 */
const QVector<CatalogEntry>& extensionCatalog();
/** @brief 以模块标识查找明确登记的候选。 */
const CatalogEntry* catalogEntry(const QString& id);
/** @brief 缺包引用、遗留实例和安装冲突均优先于目录展示。 */
QVector<const ExtensionItem*> discoverExtensions(const std::vector<ExtensionItem>& inventory);
/** @brief 发现页只允许首次安装目标，同一模块下的不同插件也不能替代。 */
bool matchesCatalogInstall(const QString& id, const ExtensionPreview& preview);
/** @brief 筛掉非登记来源或非登记模块，歧义一律不猜。 */
std::optional<ExtensionRelease> catalogRelease(const CatalogEntry& source, const std::vector<ExtensionRelease>& releases);
} // namespace plugin_runtime::ui::detail
