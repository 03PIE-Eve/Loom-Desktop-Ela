/** @file extension_review_p.hpp
 * @brief 单项和分组审阅共用的来源核对及换版影响报告。
 */
#pragma once
#include "desktop_text.hpp"
#include <plugin_runtime/ui/extensions.hpp>

namespace plugin_runtime::ui::detail {
/** @brief 归档、来源身份和被替换的安装记录必须对应同一份预览。 */
inline bool matchesUpdate(const ExtensionPreview& selection, const ExtensionRelease& release,
                          const QString& installedVersion, const QString& installedHash)
{
    return selection.item.id == release.moduleId && selection.item.version == release.version &&
        selection.sha256 == release.sha256 && selection.sourceRepository == release.repository &&
        selection.sourceRepositoryId == release.repositoryId && selection.installedVersion == installedVersion &&
        selection.installedHash == installedHash && selection.download;
}

/** @brief 只使用宿主返回的换版范围，不根据目录推测受影响实例。 */
inline QStringList impactLines(const ExtensionPreview& preview)
{
    const auto& item = preview.item;
    const auto& module = item.moduleId.isEmpty() ? item.id : item.moduleId;
    const auto heading = desktopText(preview.waitingForIdle ? "extensions.liveUpdateBusy" :
                                                            "extensions.liveUpdateWhenIdle").arg(module);
    QStringList lines{heading, desktopText("extensions.liveUpdateInstances").arg(preview.affectedInstances.size())};
    lines.append(preview.affectedInstances);
    return lines;
}
} // namespace plugin_runtime::ui::detail
