/** @file extension_features.cpp
 * @brief 展示扩展的功能声明和默认配置。
 */
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "extension_features_p.hpp"
#include "appearance_p.hpp"
#include "theme_palette_p.hpp"
#include "workbench_editor_p.hpp"
#include <QFontDatabase>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVBoxLayout>
#include <algorithm>
#include <plugin_runtime/ui/extensions.hpp>

namespace plugin_runtime::ui::detail {
namespace {
QVBoxLayout* group(QVBoxLayout* body, const QString& title)
{
    auto section = new QWidget(body->parentWidget());
    auto layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);
    auto heading = new ElaText(title, 17, section);
    heading->setIsBold(true);
    layout->addWidget(heading);
    body->addWidget(section);
    return layout;
}
ElaText* contributionList(QVBoxLayout* section, const char* name)
{
    auto text = new ElaText(section->parentWidget());
    text->setObjectName(name);
    text->setTextPixelSize(14);
    text->setTextFormat(Qt::PlainText);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    text->setWordWrap(true);
    text->setMinimumWidth(1);
    section->addWidget(text);
    return text;
}
QString contributionText(const std::vector<ExtensionContribution>& entries)
{
    QStringList lines;
    for (const auto& entry : entries) {
        QStringList info;
        if (entry.window) info << plugin_runtime::desktopText("extensions.window");
        info << entry.id << entry.instance;
        lines << entry.title + QLatin1Char('\n') + info.join(QStringLiteral(" · "));
    }
    return lines.join(QStringLiteral("\n\n"));
}
void setList(QWidget* section, ElaText* label, const std::vector<ExtensionContribution>& entries)
{
    const auto text = contributionText(entries);
    if (text != label->text()) label->setText(text);
    section->setVisible(!entries.empty());
}
}

ExtensionFeaturesView::ExtensionFeaturesView(QWidget* parent) : ElaScrollArea(parent)
{
    setObjectName("PluginRuntimeExtensionFeatures");
    setAccessibleName(plugin_runtime::desktopText("extensions.extensionFeatures"));
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto content = new QWidget(this);
    auto body = new QVBoxLayout(content);
    body->setContentsMargins(10, 14, 18, 10);
    body->setSpacing(18);

    auto capabilities = group(body, plugin_runtime::desktopText("extensions.capabilities"));
    capabilities_ = capabilities->parentWidget();
    capabilityText_ = contributionList(capabilities, "PluginRuntimeExtensionCapabilities");

    auto desktop = group(body, plugin_runtime::desktopText("extensions.desktopInterface"));
    desktop_ = desktop->parentWidget();
    desktopText_ = contributionList(desktop, "PluginRuntimeExtensionDesktopInterface");

    auto language = group(body, plugin_runtime::desktopText("extensions.displayLanguage"));
    language_ = language->parentWidget();
    contributionList(language, "PluginRuntimeExtensionLanguageInfo")->setText(
        plugin_runtime::desktopText("extensions.providesWorkbenchTranslationsRestartTheWorkbenchTo"));

    auto config = group(body, plugin_runtime::desktopText("extensions.defaultInstanceConfiguration"));
    configuration_ = config->parentWidget();
    defaults_ = new WorkbenchEditor(configuration_);
    defaults_->setObjectName("PluginRuntimeExtensionDefaultConfig");
    defaults_->setAccessibleName(plugin_runtime::desktopText("extensions.defaultInstanceConfiguration"));
    defaults_->setReadOnly(true);
    defaults_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    defaults_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    config->addWidget(defaults_);

    runtimeVersion_ = new ElaText(plugin_runtime::desktopText("extensions.theseContributionsComeFromTheRunningVersion"), 14, content);
    runtimeVersion_->setObjectName("PluginRuntimeExtensionContributionVersion");
    runtimeVersion_->setWordWrap(true);
    secondaryText(runtimeVersion_);
    body->addWidget(runtimeVersion_);

    auto pages = group(body, plugin_runtime::desktopText("extensions.workspacePagesAndWindows"));
    pages_ = pages->parentWidget();
    pageList_ = contributionList(pages, "PluginRuntimeExtensionFeaturePages");
    auto commands = group(body, plugin_runtime::desktopText("extensions.workspaceCommands"));
    commands_ = commands->parentWidget();
    commandList_ = contributionList(commands, "PluginRuntimeExtensionFeatureCommands");
    body->addStretch();
    setWidget(content);
    content->setAutoFillBackground(false);
    bindWorkbenchContentPalette(this);
}

bool ExtensionFeaturesView::setContent(const ExtensionItem* item, const ExtensionWorkspace& workspace)
{
    const bool hasPackage = item && !item->missing && !item->legacyReference;
    const bool hasContributions = !workspace.pages.empty() || !workspace.commands.empty();
    // Static package information stays available before a workspace instance starts.
    const bool workspacePackage = hasPackage && (item->kind == ExtensionKind::Business || item->kind == ExtensionKind::Service);
    const auto description = workspacePackage ? item->description.trimmed() : QString{};
    const bool capabilities = workspacePackage && (!description.isEmpty() || !hasContributions);
    capabilities_->setVisible(capabilities);
    if (capabilities) {
        const auto text = description.isEmpty() ? plugin_runtime::desktopText("extensions.noExtensionDescriptionProvided") : description;
        if (text != capabilityText_->text()) capabilityText_->setText(text);
    }

    const bool desktop = hasPackage && item->kind == ExtensionKind::Desktop;
    desktop_->setVisible(desktop);
    if (desktop) {
        const auto text = !item->desktopServices.isEmpty()
            ? productText("extensions.hostsThePluginRuntimeWorkspaceAndProvidesServices", item->desktopServices.join(QLatin1Char('\n')))
            : productText("extensions.providesTheWorkbenchHostDesktop");
        if (text != desktopText_->text()) desktopText_->setText(text);
    }
    const bool language = hasPackage && item->kind == ExtensionKind::Language;
    language_->setVisible(language);

    const auto config = workspacePackage && !item->builtin ? item->defaultConfig : QString{};
    if (config != configSource_) {
        configSource_ = config;
        const auto document = QJsonDocument::fromJson(config.toUtf8());
        hasDefaults_ = document.isObject() && !document.object().isEmpty();
        const auto text = hasDefaults_ ? QString::fromUtf8(document.toJson()).trimmed() : QString{};
        defaults_->setPlainText(text);
        const auto lines = std::clamp(defaults_->blockCount() + 1, 5, 14);
        defaults_->setFixedHeight(lines * defaults_->fontMetrics().lineSpacing() + 10);
    }
    configuration_->setVisible(hasDefaults_);
    setList(pages_, pageList_, workspace.pages);
    setList(commands_, commandList_, workspace.commands);
    runtimeVersion_->setVisible(item && item->pending && hasContributions);
    return capabilities || desktop || language || hasDefaults_ || hasContributions;
}
}
