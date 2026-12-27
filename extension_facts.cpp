#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "extension_facts_p.hpp"
#include "extension_links_p.hpp"
#include "appearance_p.hpp"
#include "theme_palette_p.hpp"

#include <plugin_runtime/ui/extensions.hpp>
#include <ElaFlowLayout.h>
#include <QDesktopServices>
#include <QGridLayout>
#include <QLocale>
#include <QTextDocument>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
class FactValue final : public QTextEdit {
public:
    explicit FactValue(QWidget* parent) : QTextEdit(parent)
    {
        setReadOnly(true);
        setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        setFocusPolicy(Qt::ClickFocus);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        // QTextEdit supplies the document painter with its editor palette on PaletteChange.
        bindWorkbenchContentPalette(this);
        auto typeface = font();
        typeface.setPixelSize(13);
        typeface.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
        setFont(typeface);
        document()->setDefaultFont(typeface);
        document()->setDocumentMargin(0);
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    QSize sizeHint() const override
    {
        return {qMin(fontMetrics().horizontalAdvance(toPlainText()), 160), minimumSizeHint().height()};
    }

    QSize minimumSizeHint() const override { return {1, fontMetrics().lineSpacing()}; }

    int heightForWidth(int width) const override
    {
        QTextDocument measure;
        measure.setDefaultFont(document()->defaultFont());
        measure.setDefaultTextOption(document()->defaultTextOption());
        measure.setDocumentMargin(0);
        measure.setPlainText(toPlainText());
        measure.setTextWidth(qMax(1, width));
        return qCeil(measure.size().height());
    }

protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

ElaText* label(QWidget* parent, int size, const char* id)
{
    auto text = new ElaText(parent);
    text->setObjectName(id);
    text->setTextPixelSize(size);
    text->setTextFormat(Qt::PlainText);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->setWordWrap(true);
    text->setMinimumWidth(1);
    return text;
}

QVBoxLayout* section(QVBoxLayout* body, const QString& title, const char* id)
{
    auto panel = new QWidget(body->parentWidget());
    panel->setObjectName(id);
    auto section = new QVBoxLayout(panel);
    section->setContentsMargins(0, 4, 0, 0);
    section->setSpacing(7);
    auto heading = label(panel, 17, "PluginRuntimeExtensionSectionHeading");
    heading->setText(title);
    heading->setIsBold(true);
    section->addWidget(heading);
    body->addWidget(panel);
    return section;
}

QGridLayout* factsGrid(QVBoxLayout* section)
{
    auto grid = new QGridLayout;
    grid->setColumnStretch(0, 2);
    grid->setColumnStretch(1, 3);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(7);
    section->addLayout(grid);
    return grid;
}

ActionButton* sidebarButton(QWidget* parent, const QString& text, const char* id)
{
    auto button = new ActionButton(text, parent);
    button->setObjectName(id);
    button->setAutoDefault(false);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setFixedHeight(25);
    auto font = button->font();
    font.setPixelSize(13);
    button->setFont(font);
    return button;
}

}

QTextEdit* extensionFactValue(QWidget* parent)
{
    return new FactValue(parent);
}

ExtensionFacts::FactRow::FactRow(QGridLayout* grid, const QString& caption, const char* id)
{
    name = label(grid->parentWidget(), 13, "PluginRuntimeExtensionFactLabel");
    name->setText(caption);
    name->setMinimumWidth(0);
    secondaryText(name);
    value = extensionFactValue(grid->parentWidget());
    value->setObjectName(id);
    value->setAccessibleName(caption);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignTop);
    grid->addWidget(value, row, 1);
}

void ExtensionFacts::FactRow::setValue(const QString& text) const
{
    if (value->toPlainText() != text) {
        value->setPlainText(text);
        value->updateGeometry();
    }
    name->setVisible(!text.isEmpty());
    value->setVisible(!text.isEmpty());
}

ExtensionFacts::ExtensionFacts(QWidget* parent, CategorySelected categorySelected)
    : ElaScrollArea(parent), categorySelected_(std::move(categorySelected))
{
    setObjectName("PluginRuntimeExtensionInstallInfo");
    setAccessibleName(plugin_runtime::desktopText("extensions.extensionInformation"));
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto page = new QWidget(this);
    auto body = new QVBoxLayout(page);
    body->setContentsMargins(10, 3, 12, 10);
    body->setSpacing(12);

    auto installGrid = factsGrid(section(body, plugin_runtime::desktopText("extensions.installation"), "PluginRuntimeExtensionInstallation"));
    identity_ = {installGrid, plugin_runtime::desktopText("extensions.moduleID"), "PluginRuntimeExtensionIdentity"};
    plugin_ = {installGrid, plugin_runtime::desktopText("extensions.pluginID"), "PluginRuntimeExtensionPluginId"};
    version_ = {installGrid, plugin_runtime::desktopText("extensions.version2"), "PluginRuntimeExtensionVersion"};
    source_ = {installGrid, plugin_runtime::desktopText("extensions.source"), "PluginRuntimeExtensionSource"};
    state_ = {installGrid, plugin_runtime::desktopText("extensions.status"), "PluginRuntimeExtensionState"};
    enablement_ = {installGrid, plugin_runtime::desktopText("extensions.enablement"), "PluginRuntimeExtensionEnablement"};
    defaultSelection_ = {installGrid, plugin_runtime::desktopText("extensions.nextLaunch"), "PluginRuntimeExtensionDefaultSelection"};
    currentSelection_ = {installGrid, plugin_runtime::desktopText("extensions.thisRun"), "PluginRuntimeExtensionCurrentSelection"};
    installedAt_ = {installGrid, plugin_runtime::desktopText("extensions.installedOn"), "PluginRuntimeExtensionInstalledAt"};
    packageBytes_ = {installGrid, plugin_runtime::desktopText("extensions.packageSize"), "PluginRuntimeExtensionPackageBytes"};

    auto workspaceLayout = section(body, plugin_runtime::desktopText("extensions.currentWorkspace"), "PluginRuntimeExtensionWorkspaceInfo");
    workspace_ = workspaceLayout->parentWidget();
    auto workspaceGrid = factsGrid(workspaceLayout);
    instances_ = {workspaceGrid, plugin_runtime::desktopText("extensions.instances"), "PluginRuntimeExtensionInstanceCount"};

    auto categoryLayout = section(body, plugin_runtime::desktopText("extensions.categories"), "PluginRuntimeExtensionCategories");
    categories_ = categoryLayout->parentWidget();
    tags_ = new ElaFlowLayout(0, 6, 5);
    tags_->setIsAnimation(false);
    categoryLayout->addLayout(tags_);

    auto resourceLayout = section(body, plugin_runtime::desktopText("extensions.resources"), "PluginRuntimeExtensionResources");
    resources_ = resourceLayout->parentWidget();
    const std::pair<QString, const char*> resources[] = {
        {plugin_runtime::desktopText("extensions.homepage"), "PluginRuntimeExtensionHomepage"},
        {plugin_runtime::desktopText("extensions.sourceCode"), "PluginRuntimeExtensionRepository"},
        {plugin_runtime::desktopText("extensions.reportAnIssue"), "PluginRuntimeExtensionIssues"},
        {plugin_runtime::desktopText("extensions.license"), "PluginRuntimeExtensionLicenseLink"},
    };
    for (std::size_t index = 0; index < links_.size(); ++index) {
        const auto& [caption, id] = resources[index];
        auto button = sidebarButton(resources_, QStringLiteral("↗ %1").arg(caption), id);
        button->setAccessibleName(caption);
        button->setLightDefaultColor(Qt::transparent);
        button->setDarkDefaultColor(Qt::transparent);
        links_[index].button = button;
        resourceLayout->addWidget(button, 0, Qt::AlignLeft);
        connect(button, &QPushButton::clicked, this, [this, index] {
            const auto target = links_[index].target;
            if (!target.isEmpty()) QDesktopServices::openUrl(target);
        });
    }
    license_ = label(resources_, 13, "PluginRuntimeExtensionLicense");
    resourceLayout->addWidget(license_);
    body->addStretch();

    setWidget(page);
    // The sidebar inherits the Ela dialog surface.
    page->setAutoFillBackground(false);
    bindWorkbenchContentPalette(this);
}

void ExtensionFacts::setCategories(const QStringList& categories, bool navigationEnabled)
{
    for (int index = 0; index < categories.size(); ++index) {
        if (index == categoryButtons_.size()) {
            auto button = sidebarButton(categories_, {}, "PluginRuntimeExtensionCategory");
            categoryButtons_.push_back(button);
            tags_->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, button] {
                const auto selected = categorySelected_;
                const auto category = button->accessibleName();
                if (selected) selected(category);
            });
        }
        auto button = categoryButtons_[index];
        const auto& category = categories.at(index);
        const auto fit = button->fontMetrics().elidedText(category, Qt::ElideRight, 165);
        button->setText(fit);
        button->setAccessibleName(category);
        button->setToolTip(QStringLiteral("<span>%1</span>").arg(category.toHtmlEscaped()));
        button->setFixedWidth(button->fontMetrics().horizontalAdvance(fit) + 18);
        button->setEnabled(navigationEnabled);
        button->show();
    }
    for (int index = categories.size(); index < categoryButtons_.size(); ++index)
        categoryButtons_[index]->hide();
    categories_->setVisible(!categories.isEmpty());
}

void ExtensionFacts::setResources(const ExtensionItem& item)
{
    const QString urls[] = {item.homepage, item.repository, item.issues, item.license};
    bool hasLinks = false;
    for (std::size_t index = 0; index < links_.size(); ++index) {
        auto& resource = links_[index];
        const QUrl url(urls[index], QUrl::StrictMode);
        resource.target = isExtensionWebLink(url) ? url : QUrl{};
        const bool visible = !resource.target.isEmpty();
        resource.button->setVisible(visible);
        if (visible)
            resource.button->setToolTip(QStringLiteral("<span>%1</span>").arg(resource.target.toDisplayString().toHtmlEscaped()));
        hasLinks = hasLinks || visible;
    }
    const bool plainLicense = !item.license.isEmpty() && links_.back().target.isEmpty();
    license_->setVisible(plainLicense);
    license_->setText(plainLicense ? plugin_runtime::desktopText("extensions.license2").arg(item.license) : QString{});
    resources_->setVisible(hasLinks || plainLicense);
}

void ExtensionFacts::setItem(const ExtensionItem* item, const QString& packageSource, bool categoryNavigationEnabled)
{
    if (!item) return;
    const auto& module = item->moduleId.isEmpty() ? item->id : item->moduleId;
    identity_.setValue(item->legacyReference ? QString{} : module);
    plugin_.setValue(item->pluginId);
    version_.setValue(item->version);
    state_.setValue(item->state);
    const bool preview = !packageSource.isEmpty();
    if (preview) {
        source_.setValue(packageSource);
    } else {
        source_.setValue(item->builtin ? productText("extensions.originInstallation") :
                         !item->packageHash.isEmpty() ? plugin_runtime::desktopText("extensions.originUser") :
                         item->missing ? plugin_runtime::desktopText("extensions.workspaceReference")
                                       : plugin_runtime::desktopText("extensions.developmentModule"));
    }
    QString enablement;
    if (!preview) {
        switch (item->enablement) {
        case ExtensionEnablement::Enabled: enablement = plugin_runtime::desktopText("extensions.enabled"); break;
        case ExtensionEnablement::Disabled: enablement = plugin_runtime::desktopText("extensions.disabled"); break;
        case ExtensionEnablement::Mixed: enablement = plugin_runtime::desktopText("extensions.someInstancesEnabled"); break;
        case ExtensionEnablement::Unspecified: break;
        }
    }
    enablement_.setValue(enablement);
    defaultSelection_.setValue(!preview && item->defaultOnNextLaunch ? plugin_runtime::desktopText("extensions.defaultSelection") : QString{});
    currentSelection_.setValue(!preview && item->current ? plugin_runtime::desktopText("extensions.activeSelection") : QString{});
    const QLocale locale;
    installedAt_.setValue(!preview && item->installedAt.isValid()
        ? locale.toString(item->installedAt.toLocalTime(), QLocale::ShortFormat) : QString{});
    packageBytes_.setValue(item->packageBytes > 0
        ? locale.formattedDataSize(item->packageBytes, 1) : QString{});
    workspace_->setVisible(!preview && !item->builtin &&
                           (item->kind == ExtensionKind::Business || item->kind == ExtensionKind::Service));
    instances_.setValue(QString::number(item->instances));
    setCategories(item->categories, categoryNavigationEnabled && !preview);
    setResources(*item);
}
}
