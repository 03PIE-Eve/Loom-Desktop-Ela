/** @file extension_catalog.cpp
 * @brief 读取扩展的展示数据和固定来源，不做网络发现或授权。
 */
#include "extension_catalog_p.hpp"
#include "desktop_text.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

namespace plugin_runtime::ui::detail {
namespace {
#include "extension_catalog_data.hpp"

/** @brief 目录有歧义时不展示任何候选，原有本地导入和已装扩展保持可用。 */
QVector<CatalogEntry> readCatalog()
{
    const auto root = QJsonDocument::fromJson(catalogJson).object();
    if (root.value("formatVersion").toInt() != 1) return {};
    QVector<CatalogEntry> result;
    QSet<QString> modules;
    const QRegularExpression repository(QStringLiteral(R"(\Ahttps://github\.com/[A-Za-z0-9-]+/[A-Za-z0-9_-][A-Za-z0-9_.-]*\z)"));
    const auto entries = root.value("entries").toArray();
    for (const auto& entry : entries) {
        const auto object = entry.toObject();
        CatalogEntry source;
        auto& item = source.item;
        item.id = object.value("moduleId").toString();
        item.pluginId = object.value("pluginId").toString();
        item.name = object.value("title").toString();
        item.publisher = object.value("publisher").toString();
        item.repository = object.value("repository").toString();
        const auto mode = object.value("install").toString();
        source.repositoryId = object.value("repositoryId").toVariant().toLongLong();
        source.online = mode == "github";
        if (item.id.isEmpty() || modules.contains(item.id) || item.name.isEmpty() || item.publisher.isEmpty() ||
            !repository.match(item.repository).hasMatch() || source.repositoryId <= 0 ||
            (!source.online && mode != "local")) return {};
        item.actions = {ExtensionAction::Install};
        modules.insert(item.id);
        result.append(source);
    }
    return result;
}
} // namespace

ExtensionSource ExtensionSource::github(const QString& url, const QString& catalogId)
{
    ExtensionSource source;
    source.origin = QStringLiteral("GitHub");
    if (const auto* entry = catalogEntry(catalogId)) {
        source.item = entry->item;
        source.catalogInstall = true;
        source.item.description = desktopText(("extensions.catalog." + catalogId).toUtf8().constData());
    } else {
        const QUrl address(url);
        const auto path = address.path().section('/', 1, 2);
        if (address.host() == "github.com" && path.count('/') == 1) {
            source.item.repository = QStringLiteral("https://github.com/") + path;
            source.item.name = path.section('/', 1);
        }
        if (source.item.name.isEmpty()) source.item.name = source.origin;
    }
    return source;
}

void ExtensionSource::select(const ExtensionRelease& selected)
{
    release = selected;
    if (!catalogInstall) {
        item.id = selected.moduleId;
        if (item.name == origin && !selected.moduleId.isEmpty()) item.name = selected.moduleId;
    }
    item.version = selected.version;
    item.packageBytes = selected.bytes;
}

QString ExtensionSource::introduction() const
{
    QStringList text;
    if (!item.repository.isEmpty()) text << item.repository;
    if (release) {
        if (!release->platform.isEmpty()) text << desktopText("extensions.targetPlatform").arg(release->platform);
        if (!release->workbenchVersion.isEmpty())
            text << desktopText("extensions.targetWorkbench").arg(release->workbenchVersion);
        text << QString{} << desktopText("extensions.fileSHA256").arg(release->name, release->sha256).trimmed();
        text << QString{} << desktopText("extensions.downloadReviewHint");
    } else if (item.repository.isEmpty()) {
        text << item.name;
    }
    return text.join('\n');
}

const QVector<CatalogEntry>& extensionCatalog()
{
    static const auto sources = readCatalog();
    return sources;
}

const CatalogEntry* catalogEntry(const QString& id)
{
    for (const auto& entry : extensionCatalog())
        if (entry.item.id == id) return &entry;
    return nullptr;
}

QVector<const ExtensionItem*> discoverExtensions(const std::vector<ExtensionItem>& inventory)
{
    QSet<QString> known, plugins;
    for (const auto& item : inventory) {
        known.insert(item.id);
        if (!item.moduleId.isEmpty()) known.insert(item.moduleId);
        if (!item.pluginId.isEmpty()) plugins.insert(item.pluginId);
    }
    QVector<const ExtensionItem*> result;
    for (const auto& entry : extensionCatalog()) {
        if (known.contains(entry.item.id) || plugins.contains(entry.item.pluginId)) continue;
        result.append(&entry.item);
    }
    return result;
}

bool matchesCatalogInstall(const QString& id, const ExtensionPreview& preview)
{
    const auto* target = catalogEntry(id);
    return target && preview.item.id == id && preview.item.pluginId == target->item.pluginId &&
        !preview.item.builtin && !preview.item.missing && !preview.sha256.isEmpty() &&
        preview.installedHash.isEmpty() && preview.installedVersion.isEmpty();
}

std::optional<ExtensionRelease> catalogRelease(const CatalogEntry& source, const std::vector<ExtensionRelease>& releases)
{
    if (!source.online) return {};
    std::optional<ExtensionRelease> result;
    for (const auto& release : releases) {
        if (release.moduleId != source.item.id) continue;
        if (result || release.repositoryId != source.repositoryId || release.sha256.isEmpty() ||
            release.repository.compare(source.item.repository, Qt::CaseInsensitive) != 0) return {};
        result = release;
    }
    return result;
}
} // namespace plugin_runtime::ui::detail
