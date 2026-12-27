/** @file extension_dialog.cpp
 * @brief 扩展目录、在线更新及受影响实例的安装确认。
 */
#include "desktop_text.hpp"
#include "workbench_styled_controls_p.hpp"
#include "brand_p.hpp"
#include "extension_dialog_p.hpp"
#include "extension_review_p.hpp"
#include "extension_apps_p.hpp"
#include "appearance_p.hpp"
#include "extension_actions_p.hpp"
#include "extension_facts_p.hpp"
#include "extension_features_p.hpp"
#include "extension_readme_p.hpp"
#include "fixed_tabs_p.hpp"
#include "workbench_dialog_p.hpp"
#include "workbench_editor_p.hpp"
#include <ElaDialog.h>
#include <ElaComboBox.h>
#include <ElaFlowLayout.h>
#include "workbench_symbol_p.hpp"
#include <ElaMenu.h>
#include <ElaProgressBar.h>
#include <ElaScrollArea.h>
#include <ElaToolButton.h>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLocale>
#include <QMetaObject>
#include <QPointer>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QShortcut>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
using Action = ExtensionAction;
constexpr auto updatedChangelogKey = "updatedChangelog";
constexpr auto automaticUpdatesGroup = "automaticUpdates";

QMap<QString, QString> readUpdatedChangelogs(const QSettings& state)
{
    QMap<QString, QString> entries;
    const auto values = state.value(updatedChangelogKey).toStringList();
    for (int i = 0; i + 1 < values.size(); i += 2)
        if (!values[i].isEmpty() && !values[i + 1].isEmpty()) entries.insert(values[i], values[i + 1]);
    return entries;
}

void writeUpdatedChangelogs(QSettings& state, const QMap<QString, QString>& entries)
{
    QStringList values;
    for (auto entry = entries.cbegin(); entry != entries.cend(); ++entry)
        values << entry.key() << entry.value();
    if (values.isEmpty()) state.remove(updatedChangelogKey);
    else state.setValue(updatedChangelogKey, values);
    state.sync();
}

bool advertisesOnlineUpdates(const ExtensionItem& item)
{
    const QUrl repository(item.repository);
    return item.update || (repository.scheme() == QStringLiteral("https") &&
                           repository.host() == QStringLiteral("github.com"));
}

bool isRemovalAction(Action action)
{
    return action == Action::Uninstall || action == Action::UninstallAndRemoveWorkspaceConfig ||
           action == Action::UninstallAndDeleteData;
}

QString actionTitle(Action action)
{
    switch (action) {
    case Action::Install: return plugin_runtime::desktopText("extensions.installAnotherVersionOrReinstall");
    case Action::Update: return plugin_runtime::desktopText("extensions.confirmUpdate");
    case Action::Uninstall: return extensionPackageCaption(action);
    case Action::UninstallAndRemoveWorkspaceConfig:
        return plugin_runtime::desktopText("extensions.uninstallAndClearWorkspaceSettings");
    case Action::UninstallAndDeleteData:
        return plugin_runtime::desktopText("extensions.uninstallAndDeletePluginData");
    case Action::UseDesktop: return plugin_runtime::desktopText("extensions.useDesktopOnNextLaunch");
    case Action::Enable: return plugin_runtime::desktopText("configuration.enable");
    case Action::Disable: return plugin_runtime::desktopText("configuration.disable");
    case Action::Recreate: return plugin_runtime::desktopText("extensions.recreateWorkspaceInstances");
    case Action::Recover: return plugin_runtime::desktopText("extensions.retryFailedInstances");
    case Action::Restart: return plugin_runtime::desktopText("extensions.restartWorkbench");
    case Action::AddInstance: return plugin_runtime::desktopText("extensions.addInstance");
    case Action::Configure: return plugin_runtime::desktopText("extensions.configureInstance");
    case Action::ShowLogs: return plugin_runtime::desktopText("extensions.viewLogs");
    }
    return {};
}
QString companionStatus(const ExtensionPreview& row)
{
    return desktopText(row.sha256.isEmpty() ? "extensions.companionUnavailable" :
        row.reuse ? "extensions.companionReuse" : row.optional ? "extensions.companionOptional" : "extensions.companionRequired");
}

QString installCaption(const ExtensionPreview& preview)
{
    if (preview.installedVersion.isEmpty()) return plugin_runtime::desktopText("extensions.confirmInstallation");
    // The manifest uses decimal components that can exceed a native integer.
    const auto current = preview.installedVersion.split('.');
    const auto next = preview.item.version.split('.');
    for (int i = 0; i < std::max(current.size(), next.size()); ++i) {
        const auto left = current.value(i, QStringLiteral("0"));
        const auto right = next.value(i, QStringLiteral("0"));
        if (left == right) continue;
        const bool newer = right.size() == left.size() ? right > left : right.size() > left.size();
        return newer ? plugin_runtime::desktopText("extensions.confirmUpdate") : plugin_runtime::desktopText("extensions.confirmDowngrade");
    }
    return plugin_runtime::desktopText("extensions.confirmReinstall");
}

/** @brief 仅展示宿主审阅时返回的模块和实例，列表可滚动复制，不根据当前目录重新推断范围。 */
void renderImpact(QPlainTextEdit& view, const ExtensionPreview* preview)
{
    if (!preview || preview->impactFingerprint.isEmpty()) {
        view.hide();
        view.clear();
        view.setAccessibleName({});
        return;
    }
    const auto lines = impactLines(*preview);
    const auto report = lines.join('\n');
    if (view.toPlainText() != report) {
        view.setAccessibleName(lines.at(0) + ' ' + lines.at(1));
        view.setPlainText(report);
        const auto height = std::clamp(view.blockCount() + 1, 4, 7) * view.fontMetrics().lineSpacing() + 12;
        view.setFixedHeight(height);
    }
    view.show();
}

QPixmap packageIcon(const ExtensionItem& item, int side, qreal scale)
{
    if (item.kind != ExtensionKind::Language || !item.icon.isEmpty())
        return extensionArtwork("extension:" + item.id, item.icon, side, scale);
    const auto tint = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal);
    const int pixels = qRound(side * scale);
    auto image = workbenchSymbol(ElaIconType::Language, pixels, tint).pixmap(pixels);
    image.setDevicePixelRatio(scale);
    return image;
}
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
ElaPushButton* button(QWidget* parent, const QString& caption, const char* id)
{
    auto result = new ActionButton(caption, parent);
    result->setObjectName(id);
    result->setAccessibleName(caption);
    return result;
}
bool acceptOnlineInput(ElaDialog& dialog, QWidget* field, const QString& labelText)
{
    auto caption = label(&dialog, 14, "PluginRuntimeGitHubPromptLabel");
    caption->setText(labelText);
    auto continueButton = button(&dialog, plugin_runtime::desktopText("extensions.continueOnlineInstall"), "PluginRuntimeGitHubContinue");
    primaryButton(continueButton);
    auto cancel = button(&dialog, plugin_runtime::desktopText("extensions.cancel"), "PluginRuntimeGitHubCancel");
    if (auto input = qobject_cast<QLineEdit*>(field)) {
        QObject::connect(input, &QLineEdit::textChanged, continueButton, [continueButton](const QString& value) {
            continueButton->setEnabled(!value.trimmed().isEmpty());
        });
        continueButton->setEnabled(!input->text().trimmed().isEmpty());
    }
    prepareWorkbenchInput(dialog, caption, field, continueButton, cancel, 480);
    return dialog.exec() == QDialog::Accepted;
}
bool hasEnabledActions(const ElaMenu* menu)
{
    const auto actions = menu->actions();
    return std::any_of(actions.begin(), actions.end(), [](const QAction* entry) {
        return !entry->isSeparator() && entry->isEnabled();
    });
}
ElaScrollArea* scrollArea(QWidget* parent)
{
    auto scroll = new ElaScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return scroll;
}
void setScrollPage(QScrollArea* scroll, QWidget* page)
{
    scroll->setWidget(page);
    // QScrollArea::setWidget enables native background filling; keep the Ela dialog surface visible.
    page->setAutoFillBackground(false);
    bindWorkbenchContentPalette(scroll);
}
QVBoxLayout* addTab(QTabWidget* tabs, const QString& title, int& index)
{
    auto scroll = scrollArea(tabs);
    auto page = new QWidget(scroll);
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 18, 8, 8);
    layout->setSpacing(12);
    setScrollPage(scroll, page);
    index = tabs->addTab(scroll, title);
    return layout;
}
QWidget* actionGroup(QWidget* parent, QWidget* action, ElaPushButton* options)
{
    auto group = new QWidget(parent);
    auto layout = new QHBoxLayout(group);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(action, 0, Qt::AlignVCenter);
    layout->addWidget(options);
    return group;
}
ElaPushButton* menuButton(QWidget* parent, const QString& caption, const char* id)
{
    auto result = button(parent, QString(QChar(ElaIconType::ChevronDown)), id);
    // ElaPushButton draws its own text rather than a QPushButton QIcon.
    auto font = result->font();
    font.setFamily(QStringLiteral("ElaAwesome"));
    font.setPixelSize(13);
    result->setFont(font);
    result->setFixedWidth(30);
    result->setAccessibleName(caption);
    result->setToolTip(caption);
    return result;
}

class DetailColumns final : public QWidget {
public:
    DetailColumns(QWidget* body, QWidget* facts, QWidget* parent)
        : QWidget(parent), facts_(facts), columns_(new QHBoxLayout(this))
    {
        columns_->setContentsMargins(2, 12, 0, 0);
        columns_->setSpacing(16);
        columns_->addWidget(body, 1);
        columns_->addWidget(facts_);
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        // 边栏至少占 225 像素，正文仍留出约 300 像素时优先并排，避免短窗口叠两块滚动区。
        const bool narrow = width() < 544;
        columns_->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        facts_->setMinimumWidth(narrow ? 0 : 225);
        facts_->setMaximumWidth(narrow ? QWIDGETSIZE_MAX : 290);
        facts_->setMaximumHeight(narrow ? 178 : QWIDGETSIZE_MAX);
    }

private:
    QWidget* facts_;
    QBoxLayout* columns_;
};

}

ExtensionDialog::ExtensionDialog(std::shared_ptr<qt::QtScheduler> scheduler, std::shared_ptr<ExtensionControls> controls,
                                 Workspace workspace, Present present, InstancePower power,
                                 std::function<void()> changed, QWidget* owner, QString updateStateFile,
                                 std::function<Task<qint64>(QString)> repositoryStars)
    : QObject(createWorkbenchDialog(owner)), scheduler_(std::move(scheduler)), controls_(std::move(controls)),
      workspace_(std::move(workspace)), present_(std::move(present)), instancePower_(std::move(power)), changed_(std::move(changed)),
      repositoryStars_(std::move(repositoryStars)), updateStateFile_(std::move(updateStateFile)),
      window_(static_cast<ElaDialog*>(parent()))
{
    window_->setObjectName("PluginRuntimeExtensionDialog");
    window_->setWindowTitle(desktopText("extensions.extensionDetails"));
    window_->setIsStayTop(false);
    auto layout = new QVBoxLayout(window_);
    // ElaAppBar already reserves its height in the window's contents margins.
    layout->setContentsMargins(24, 14, 24, 20);
    layout->setSpacing(14);
    auto header = new QHBoxLayout;
    header->setSpacing(24);
    back_ = new ElaToolButton(window_);
    back_->setObjectName("PluginRuntimeExtensionBack");
    back_->setElaIcon(ElaIconType::ArrowLeft);
    back_->setIsTransparent(true);
    back_->setFixedSize(32, 32);
    back_->setFocusPolicy(Qt::StrongFocus);
    back_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    back_->hide();
    header->addWidget(back_, 0, Qt::AlignTop);
    connect(back_, &QToolButton::clicked, this, [this] { showCompanion(std::nullopt); });
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), back_);
    connect(escape, &QShortcut::activated, back_, &QToolButton::click);
    icon_ = label(window_, 14, "PluginRuntimeExtensionIcon");
    icon_->setFixedSize(96, 96);
    icon_->setAlignment(Qt::AlignCenter);
    header->addWidget(icon_, 0, Qt::AlignTop);
    auto headerContent = new QWidget(window_);
    auto heading = new QVBoxLayout(headerContent);
    heading->setContentsMargins(0, 0, 0, 0);
    heading->setSpacing(7);
    title_ = new StatusBarText({}, headerContent);
    title_->setObjectName("PluginRuntimeExtensionTitle");
    title_->setTextPixelSize(30);
    title_->setIsBold(true);
    heading->addWidget(title_);
    metadataRow_ = new QWidget(headerContent);
    auto metadataLine = new QHBoxLayout(metadataRow_);
    metadataLine->setContentsMargins(0, 0, 0, 0);
    metadataLine->setSpacing(12);
    metadata_ = new StatusBarText({}, metadataRow_);
    metadata_->setObjectName("PluginRuntimeExtensionMetadata");
    metadataLine->addWidget(metadata_);
    stars_ = label(metadataRow_, 14, "PluginRuntimeExtensionGitHubStars");
    stars_->setTextFormat(Qt::RichText);
    stars_->setWordWrap(false);
    stars_->hide();
    metadataLine->addWidget(stars_);
    metadataLine->addStretch(1);
    heading->addWidget(metadataRow_);
    summary_ = new StatusBarText({}, window_);
    summary_->setObjectName("PluginRuntimeExtensionSummary");
    heading->addWidget(summary_);

    download_ = button(headerContent, desktopText("extensions.download"), "PluginRuntimeExtensionDownload");
    primaryButton(download_);
    download_->setAutoDefault(false);
    download_->hide();
    heading->addWidget(download_, 0, Qt::AlignLeft);
    connect(download_, &QPushButton::clicked, this, [this] {
        if (source_ && source_->release && !retry_ && !packageActionsBusy(Action::Install))
            previewGitHub(*source_->release, source_->catalogInstall);
    });
    headerActions_ = new QWidget(headerContent);
    headerActions_->setObjectName("PluginRuntimeExtensionHeaderActions");
    auto actions = new ElaFlowLayout(0, 8, 5);
    headerActions_->setLayout(actions);
    actions->setIsAnimation(false);
    auto switchSlot = new QWidget(window_);
    auto switchLayout = new QHBoxLayout(switchSlot);
    switchLayout->setContentsMargins(0, 0, 0, 0);
    primary_ = createExtensionSwitch(switchSlot, "PluginRuntimeExtensionPrimary");
    switchLayout->addWidget(primary_, 0, Qt::AlignVCenter);

    packageControl_ = new ExtensionPackageControl(window_, "PluginRuntimeExtensionPackage");
    package_ = packageControl_->button();
    switchSlot->setFixedHeight(package_->height());
    actions->addWidget(switchSlot);
    packageOptions_ = menuButton(window_, plugin_runtime::desktopText("extensions.morePackageActions"), "PluginRuntimeExtensionPackageOptions");
    packageMenu_ = new ElaMenu(packageOptions_);
    packageOptions_->setMenu(packageMenu_);
    actions->addWidget(actionGroup(window_, packageControl_, packageOptions_));

    autoUpdate_ = createWorkbenchCheckBox(plugin_runtime::desktopText("extensions.autoUpdate"), window_);
    autoUpdate_->setObjectName("PluginRuntimeExtensionAutoUpdate");
    autoUpdate_->setFixedHeight(package_->height());
    bindWorkbenchContentPalette(autoUpdate_);
    autoUpdate_->setEnabled(false);
    actions->addWidget(autoUpdate_);

    more_ = new ElaToolButton(window_);
    more_->setObjectName("PluginRuntimeExtensionMore");
    more_->setAccessibleName(plugin_runtime::desktopText("extensions.manageExtension"));
    more_->setToolTip(plugin_runtime::desktopText("extensions.manageExtension"));
    more_->setFocusPolicy(Qt::StrongFocus);
    more_->setFixedSize(32, 30);
    more_->setIsTransparent(true);
    more_->setElaIcon(ElaIconType::Gear);
    menu_ = new ElaMenu(more_);
    menu_->setObjectName("PluginRuntimeExtensionManageMenu");
    connect(more_, &QToolButton::clicked, this, [this] {
        menu_->popup(more_->mapToGlobal(QPoint(0, more_->height())));
    });

    actions->addWidget(more_);
    contextButton_ = button(window_, {}, "PluginRuntimeExtensionContextAction");
    primaryButton(contextButton_);
    actions->addWidget(contextButton_);
    heading->addWidget(headerActions_);
    header->addWidget(headerContent, 1, Qt::AlignTop);
    auto top = new QVBoxLayout;
    top->setSpacing(6);
    top->addLayout(header);
    downloadProgress_ = new ElaProgressBar(window_);
    downloadProgress_->setObjectName("PluginRuntimeExtensionDownloadProgress");
    downloadProgress_->setTextVisible(false);
    downloadProgress_->setProperty("ElaProgressSurfaceRadius", 2.);
    downloadProgress_->setFixedHeight(4);
    // 进度条显隐时不移动正文，查找、下载和提交共用这一行。
    auto policy = downloadProgress_->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    downloadProgress_->setSizePolicy(policy);
    downloadProgress_->hide();
    top->addWidget(downloadProgress_);
    layout->addLayout(top);

    // 主标签按译文各自度量，隐藏某一页时相邻标签不保留空槽。
    tabs_ = new QTabWidget(window_);
    tabs_->setObjectName("PluginRuntimeExtensionTabs");
    // 隐藏的实例页也参与 Qt 的最小尺寸计算。正文可滚动，切换确认栏时只调整可视区域。
    tabs_->setMinimumHeight(124);
    tabs_->setDocumentMode(true);
    tabs_->setElideMode(Qt::ElideNone);
    tabs_->tabBar()->setExpanding(false);
    tabs_->tabBar()->setDrawBase(false);
    tabs_->setStyleSheet("QTabWidget::pane{border:0;background:transparent;}");
    applyTabTheme(tabs_, eTheme->getThemeMode());
    connect(eTheme, &ElaTheme::themeModeChanged, this, [this](ElaThemeType::ThemeMode mode) {
        applyTabTheme(tabs_, mode);
    });
    reviewPage_ = scrollArea(tabs_);
    reviewPage_->setObjectName("PluginRuntimeExtensionReviewPage");
    reviewPage_->hide();
    auto reviewBody = new QWidget(reviewPage_);
    auto reviewLayout = new QVBoxLayout(reviewBody);
    reviewLayout->setContentsMargins(6, 14, 14, 10);
    reviewLayout->setSpacing(12);
    reviewLayout->setSizeConstraint(QLayout::SetMinimumSize);
    review_ = extensionFactValue(reviewBody);
    review_->setObjectName("PluginRuntimeExtensionPackageReview");
    reviewLayout->addWidget(review_);
    impact_ = new WorkbenchEditor(reviewBody);
    impact_->setObjectName("PluginRuntimeExtensionUpdateImpact");
    impact_->setReadOnly(true);
    impact_->hide();
    reviewLayout->addWidget(impact_);
    reviewLayout->addStretch();
    setScrollPage(reviewPage_, reviewBody);
    body_ = new ExtensionIntroduction(tabs_);
    facts_ = new ExtensionFacts(tabs_, [self = QPointer<ExtensionDialog>(this)](const QString& category) {
        if (!self || !self->categorySelected || !self->item_ || self->preview_ || self->removal_ ||
            self->reading_ || self->applying_) return;
        const auto selected = self->categorySelected;
        self->window_->reject();
        if (self) selected(category);
    });
    tabs_->addTab(new DetailColumns(body_, facts_, tabs_), plugin_runtime::desktopText("extensions.details"));

    features_ = new ExtensionFeaturesView(tabs_);
    tabs_->addTab(features_, plugin_runtime::desktopText("extensions.features"));
    management_ = new QWidget(tabs_);
    auto* pane = management_;
    auto manage = new QVBoxLayout(pane);
    manage->setContentsMargins(4, 18, 8, 8);
    manage->setSpacing(12);
    tabs_->addTab(pane, plugin_runtime::desktopText("extensions.workspaceInstances"));
    scope_ = label(pane, 16, "PluginRuntimeExtensionWorkspace");
    scope_->setIsBold(true);
    manage->addWidget(scope_);
    auto operations = new ElaFlowLayout(0, 8, 5);
    operations->setIsAnimation(false);
    add_ = button(pane, actionTitle(Action::AddInstance), "PluginRuntimeExtensionAddInstance");
    logs_ = button(pane, actionTitle(Action::ShowLogs), "PluginRuntimeExtensionShowLogs");
    operations->addWidget(add_);
    operations->addWidget(logs_);
    manage->addLayout(operations);
    noInstances_ = label(pane, 14, "PluginRuntimeExtensionNoInstances");
    noInstances_->setText(plugin_runtime::desktopText("workbench.noInstances"));
    secondaryText(noInstances_);
    manage->addWidget(noInstances_, 1, Qt::AlignTop);
    instanceTabs_ = new FixedDiagnosticsTabs(pane);
    instanceTabs_->setObjectName("PluginRuntimeExtensionInstanceTabs");
    instanceTabs_->setAccessibleName(plugin_runtime::desktopText("extensions.workspaceInstances"));
    instanceTabs_->tabBar()->setUsesScrollButtons(true);
    manage->addWidget(instanceTabs_, 1);
    changelog_ = new ExtensionReadmeView(tabs_);
    changelog_->setObjectName("PluginRuntimeExtensionChangelog");
    changelog_->setAccessibleName(plugin_runtime::desktopText("extensions.changelog"));
    tabs_->addTab(changelog_, plugin_runtime::desktopText("extensions.changelog"));
    layout->addWidget(tabs_, 1);

    status_ = label(window_, 14, "PluginRuntimeExtensionStatus");
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    feedback_ = new QVBoxLayout;
    feedback_->setSpacing(10);
    feedback_->addWidget(status_, 0, Qt::AlignVCenter);
    confirm_ = button(window_, {}, "PluginRuntimeExtensionConfirm");
    primaryButton(confirm_);
    cancel_ = button(window_, plugin_runtime::desktopText("extensions.cancel"), "PluginRuntimeExtensionCancel");
    retryButton_ = button(window_, plugin_runtime::desktopText("extensions.retry"), "PluginRuntimeExtensionRetry");
    logButton_ = button(window_, plugin_runtime::desktopText("extensions.viewLogs"), "PluginRuntimeExtensionErrorLogs");
    auto* footerActions = new QHBoxLayout;
    footerActions->setSpacing(8);
    footerActions->addWidget(logButton_);
    footerActions->addStretch();
    footerActions->addWidget(cancel_);
    footerActions->addWidget(retryButton_);
    footerActions->addWidget(confirm_);
    feedback_->addLayout(footerActions);
    layout->addLayout(feedback_);
    primaryButton(retryButton_);
    for (auto* control : {confirm_, retryButton_, cancel_, logButton_}) control->setAutoDefault(false);
    connect(primary_, &ElaToggleSwitch::toggled, this, [this](bool enabled) {
        const bool current = extensionEnabled(item_ ? &*item_ : nullptr);
        primary_->syncChecked(current);
        if (!primary_->isEnabled() || enabled == current) return;
        // Deliver after the Ela mouse handler finishes, since dispatch can replace the dialog contents.
        QMetaObject::invokeMethod(this, [this, ticket = presentation_, enabled] {
            if (ticket == presentation_ && primary_->isEnabled() && primary_->getIsToggled() != enabled)
                dispatch(extensionActivationAction(enabled));
        }, Qt::QueuedConnection);
    });
    connect(contextButton_, &QPushButton::clicked, this, [this] { if (contextAction_) dispatch(*contextAction_); });
    connect(package_, &QPushButton::clicked, this, [this] { dispatch(packageAction_); });
    connect(autoUpdate_, &QCheckBox::toggled, this, &ExtensionDialog::setAutomaticUpdates);
    connect(confirm_, &QPushButton::clicked, this, [this] {
        if (companion_) return;
        if (preview_) submit(Action::Install, preview_->item.id, preview_->path, preview_->sha256);
        else if (removal_) submit(removal_->action, removal_->id, {}, removal_->hash);
    });
    connect(cancel_, &QPushButton::clicked, this, [this] {
        if (companion_) return;
        if (!item_) { window_->reject(); return; }
        if (reading_) {
            ++presentation_;
            reading_ = false;
            cancelReading();
        }
        if (auto update = packageOperations_.find(item_->id); update != packageOperations_.end()) {
            if (installingPackage_ == item_->id) return;
            update->cancelled->store(true);
            packageOperations_.erase(update);
            notifyPackageProgress();
        }
        source_.reset();
        preview_.reset();
        repeatPreview_ = {};
        removal_.reset();
        retry_ = {};
        message_.clear();
        tabs_->setCurrentIndex(0);
        queueAutomaticUpdates();
        reloadItem(item_->id);
    });
    connect(instanceTabs_, &QTabWidget::currentChanged, this, [this](int index) {
        const auto page = instanceTabs_->widget(index);
        instanceKey_ = page ? page->property("PluginRuntimeInstanceKey").toString() : QString{};
        renderActions();
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { acknowledgeShownChangelog(); });
    connect(tabs_, &QTabWidget::tabBarClicked, this, [this](int index) {
        if (tabs_->widget(index) == changelog_) acknowledgeShownChangelog();
    });
    connect(add_, &QPushButton::clicked, this, [this] { dispatch(Action::AddInstance); });
    connect(logs_, &QPushButton::clicked, this, [this] { dispatch(Action::ShowLogs); });
    connect(retryButton_, &QPushButton::clicked, this, [this] { auto act = retry_; if (act) act(); });
    connect(logButton_, &QPushButton::clicked, this, [this] { presentWorkspaceAction(Action::ShowLogs, {}, {}); });
    connect(window_, &QDialog::finished, this, [this] { resetPresentation(); });
    connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { updateIcon(); });
    window_->installEventFilter(this);
    if (!updateStateFile_.isEmpty()) {
        QSettings state(updateStateFile_, QSettings::IniFormat);
        updatedChangelogs_ = readUpdatedChangelogs(state);
        state.beginGroup(automaticUpdatesGroup);
        for (const auto& id : state.allKeys()) {
            if (state.value(id).toBool()) automaticUpdates_.insert(id);
        }
    }
}

ExtensionDialog::~ExtensionDialog()
{
    cancelReading();
    for (const auto& operation : std::as_const(packageOperations_)) operation.cancelled->store(true);
}

bool ExtensionDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == window_ && event->type() == QEvent::Paint && afterPaint_) {
        // 不在绘制回调中调用宿主。关窗和切换目标会使已排队的请求失效。
        QTimer::singleShot(0, this, [this, ticket = presentation_, request = std::exchange(afterPaint_, {})] {
            if (ticket == presentation_ && window_->isVisible()) request();
        });
    }
    if (watched == window_ && event->type() == QEvent::Resize) {
        const auto width = static_cast<QResizeEvent*>(event)->size().width();
        const int size = width >= 900 ? 144 : width >= 600 ? 96 : 72;
        if (icon_->width() != size) {
            icon_->setFixedSize(size, size);
            updateIcon();
        }
    }
    return QObject::eventFilter(watched, event);
}

const ExtensionPreview* ExtensionDialog::displayedPreview() const
{
    if (!preview_) return nullptr;
    return companion_ ? &preview_->companions.at(*companion_) : &*preview_;
}

const ExtensionItem* ExtensionDialog::displayedItem() const
{
    if (const auto* preview = displayedPreview()) return &preview->item;
    if (source_) return &source_->item;
    return item_ ? &*item_ : nullptr;
}

void ExtensionDialog::updateIcon()
{
    if (const auto* item = displayedItem())
        icon_->setPixmap(packageIcon(*item, icon_->width(), icon_->devicePixelRatioF()));
}

void ExtensionDialog::resetPresentation()
{
    ++presentation_;
    renderRepositoryStars(nullptr);
    afterPaint_ = {};
    cancelReading();
    item_.reset();
    source_.reset();
    companion_.reset();
    preview_.reset();
    repeatPreview_ = {};
    removal_.reset();
    retry_ = {};
    retryLabel_.clear();
    contextAction_.reset();
    reading_ = false;
    instanceKey_.clear();
    message_.clear();
    tabs_->setCurrentIndex(0);
    body_->resetScroll();
    facts_->verticalScrollBar()->setValue(0);
    features_->verticalScrollBar()->setValue(0);
    changelog_->verticalScrollBar()->setValue(0);
    queueAutomaticUpdates();
}
void ExtensionDialog::placeWindow()
{
    window_->layout()->activate();
    const auto* owner = window_->parentWidget()->window();
    const auto screen = owner->screen()->availableGeometry();
    const auto frame = owner->frameGeometry();
    const auto ownerSize = frame.size().boundedTo(screen.size());
    const auto preferred = ownerSize == ownerSize_ ? window_->size() :
        QSize(qRound(ownerSize.width() * 0.80), qRound(ownerSize.height() * 0.77));
    const auto minimum = window_->minimumSizeHint().expandedTo(window_->minimumSize());
    const auto size = preferred.expandedTo(minimum).boundedTo(screen.size());
    QRect bounds(QPoint{}, size);
    bounds.moveCenter(frame.center());
    bounds.moveLeft(std::clamp(bounds.left(), screen.left(), screen.right() - size.width() + 1));
    bounds.moveTop(std::clamp(bounds.top(), screen.top(), screen.bottom() - size.height() + 1));
    window_->setGeometry(bounds);
    ownerSize_ = ownerSize;
}

void ExtensionDialog::showWindow()
{
    if (window_->isMinimized())
        window_->setWindowState(window_->windowState() & ~Qt::WindowMinimized);
    else if (!window_->isVisible() && !window_->isMaximized())
        placeWindow();
    window_->show();
    window_->raise();
    window_->activateWindow();
}
void ExtensionDialog::reloadItem(QString id, bool committed)
{
    const auto ticket = presentation_;
    const auto host = controls_;
    QPointer<ExtensionDialog> self(this);
    auto inventory = host->list();
    if (!self || ticket != presentation_) return;
    if (!inventory.hasValue()) {
        item_.reset();
        showFailure(inventory.error(), [this, id] {
            message_.clear();
            reloadItem(id);
        });
        return;
    }
    applyInventory(id, inventory.value(), committed);
}
void ExtensionDialog::managerOffline()
{
    if (groupReview_) groupReview_->done(QDialog::Rejected);
    for (const auto& operation : std::as_const(packageOperations_)) operation.cancelled->store(true);
    packageOperations_.clear();
    installingPackage_.clear();
    attemptedUpdates_.clear();
    window_->hide();
    resetPresentation();
}

void ExtensionDialog::syncInventory(const std::vector<ExtensionItem>& inventory)
{
    queueAutomaticUpdates();
    if (!window_->isVisible() || !item_ || selectedUpdate() || preview_ || removal_ || reading_ || applying_ || retry_)
        return;
    const auto id = item_->id;
    applyInventory(id, inventory);
}

QMap<QString, QString> ExtensionDialog::projectCardUpdates(std::vector<ExtensionItem>& inventory)
{
    for (auto& item : inventory) {
        const auto operation = packageOperations_.constFind(item.id);
        if (operation != packageOperations_.cend()) item.update = operation->progress;
    }
    QMap<QString, QString> unread, obsolete;
    for (auto entry = updatedChangelogs_.cbegin(); entry != updatedChangelogs_.cend(); ++entry) {
        const auto item = std::find_if(inventory.cbegin(), inventory.cend(), [&entry](const auto& candidate) {
            return candidate.id == entry.key();
        });
        if (item != inventory.cend() && item->pending) continue;
        auto& entries = item != inventory.cend() && item->version == entry.value() && !item->missing && !item->changelog.isEmpty()
            ? unread : obsolete;
        entries.insert(entry.key(), entry.value());
    }
    if (!obsolete.isEmpty()) discardUpdatedChangelogs(obsolete);
    return unread;
}
void ExtensionDialog::applyInventory(const QString& id, const std::vector<ExtensionItem>& inventory, bool committed)
{
    const auto found = std::find_if(inventory.begin(), inventory.end(), [&](const auto& entry) { return entry.id == id; });
    if (found == inventory.end()) {
        item_.reset();
        if (message_.isEmpty()) message_ = plugin_runtime::desktopText("extensions.thisExtensionHasBeenRemovedFromThe");
    } else {
        item_ = *found;
        if (committed && !item_->pending) message_ = desktopText("extensions.changesApplied");
    }
    retry_ = {};
    render();
}
void ExtensionDialog::openItem(const QString& moduleId, const QString& instanceKey)
{
    resetPresentation();
    QPointer<ExtensionDialog> self(this);
    const auto ticket = presentation_;
    instanceKey_ = instanceKey;
    reloadItem(moduleId);
    if (self && ticket == presentation_) {
        if (!instanceKey.isEmpty() && instancePages_.contains(instanceKey)) {
            tabs_->setCurrentWidget(management_);
        } else if (instanceKey.isEmpty() && item_ && !item_->pending && !item_->missing &&
                   !item_->changelog.isEmpty() && updatedChangelogs_.contains(item_->id) &&
                   updatedChangelogs_.value(item_->id) == item_->version) {
            changelog_->verticalScrollBar()->setValue(0);
            tabs_->setCurrentWidget(changelog_);
        }
        if (self && ticket == presentation_) {
            showWindow();
            if (self && ticket == presentation_) acknowledgeShownChangelog();
        }
    }
}
Result<void> ExtensionDialog::requestAction(const QString& moduleId, Action action)
{
    if (packageActionsBusy(action)) {
        return Result<void>::failure(makeError(ErrorCode::ConfigConflict,
            plugin_runtime::desktopText("home.anOperationIsAlreadyInProgress").toStdString()));
    }
    resetPresentation();
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    reloadItem(moduleId);
    if (!self || ticket != presentation_) return Result<void>::success();
    if (retry_ || (action == Action::Update && selectedUpdate())) {
        showWindow();
    } else if (action == Action::Install && !item_ && catalogEntry(moduleId)) {
        const auto& source = *catalogEntry(moduleId);
        if (source.online && controls_->findGitHub && controls_->previewGitHub && controls_->installReviewed)
            // 目录跟随发布者指定的正式版本。通用地址输入才枚举全部历史。
            findGitHub(source.item.repository + QStringLiteral("/releases/latest"), moduleId);
        else choosePackage(moduleId, true);
    } else if (!offers(action)) {
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument,
            plugin_runtime::desktopText("extensions.thisActionIsUnavailableForTheSelected").toStdString()));
    } else {
        if (isRemovalAction(action) || action == Action::Update) showWindow();
        if (self && ticket == presentation_) dispatch(action);
    }
    return Result<void>::success();
}
bool ExtensionDialog::offers(Action action) const
{
    return extensionOffers(item_ ? &*item_ : nullptr, action);
}
QString ExtensionDialog::workspacePlugin() const
{
    return item_ && !selectedUpdate() && !preview_ && !reading_ && item_->kind != ExtensionKind::Language &&
        (item_->kind != ExtensionKind::Desktop || item_->current)
        ? item_->pluginId : QString{};
}
QString ExtensionDialog::visibleWorkspacePlugin() const
{
    return window_->isVisible() && !removal_ ? workspacePlugin() : QString{};
}
void ExtensionDialog::refreshWorkspace(const QString& plugin, const ExtensionWorkspace& workspace)
{
    if (plugin.isEmpty() || plugin != visibleWorkspacePlugin()) return;
    const auto previousKey = instanceKey_;
    renderFeatures(&*item_, workspace);
    renderInstances(workspace);
    if (instanceKey_ != previousKey) renderActions();
}
void ExtensionDialog::renderFeatures(const ExtensionItem* item, const ExtensionWorkspace& workspace)
{
    const bool available = features_->setContent(item, workspace);
    // Inventory reconciliation can move the current tab; that is not a request to read release notes.
    const QSignalBlocker block(tabs_);
    const int index = tabs_->indexOf(features_);
    tabs_->setTabVisible(index, available);
    tabs_->setTabEnabled(index, !reading_ && !applying_ && !removal_);
}
void ExtensionDialog::renderRepositoryStars(const ExtensionItem* item)
{
    const auto key = item && !item->missing && repositoryStars_ ? item->id + '\n' + item->packageHash : QString{};
    if (starsKey_ == key) return;
    starsKey_ = key;
    const auto request = ++starsRequest_;
    stars_->hide();
    afterPaint_ = {};
    if (key.isEmpty()) return;
    afterPaint_ = [this, id = item->id, request] {
        if (request == starsRequest_) readRepositoryStars(id, request);
    };
    window_->update();
}

void ExtensionDialog::readRepositoryStars(const QString& id, quint64 request)
{
    const QPointer<ExtensionDialog> self(this);
    repositoryStars_(id).thenOn(scheduler_, [self, request](const Result<qint64>& result) {
        if (!self || request != self->starsRequest_ || !result.hasValue() || result.value() < 0) return;
        const auto count = QLocale().toString(result.value());
        const auto text = plugin_runtime::desktopText("extensions.githubStars").arg(count);
        self->stars_->setAccessibleName(text);
        self->stars_->setToolTip(text);
        self->stars_->setText(QStringLiteral("<span style=\"font-family: ElaAwesome\">%1</span>&nbsp; %2")
            .arg(QString(QChar(ElaIconType::Star)), count.toHtmlEscaped()));
        self->stars_->show();
    });
}
void ExtensionDialog::render()
{
    const auto* preview = displayedPreview();
    const auto* row = displayedItem();
    const bool incoming = source_ && !preview;
    const bool actionable = !reading_ && !applying_;
    back_->setVisible(companion_.has_value());
    if (companion_) {
        const auto caption = desktopText("extensions.backToPackage").arg(preview_->item.name);
        back_->setAccessibleName(caption);
        back_->setToolTip(caption.toHtmlEscaped());
    }
    title_->setText(row ? row->name : window_->windowTitle());
    title_->setToolTip(title_->text().toHtmlEscaped());
    icon_->setVisible(row != nullptr);
    updateIcon();
    QStringList metadata;
    if (row && (!incoming || !row->publisher.isEmpty()))
        metadata << (row->publisher.isEmpty() ? desktopText("extensions.noPublisher") : row->publisher);
    if (row && !row->version.isEmpty()) metadata << desktopText("extensions.version").arg(row->version);
    if (incoming) {
        if (metadata.isEmpty()) metadata << source_->origin;
        if (row->packageBytes > 0) metadata << QLocale().formattedDataSize(row->packageBytes, 1);
    } else if (row) {
        metadata << (row->kind == ExtensionKind::Desktop ? plugin_runtime::desktopText("extensions.desktopShell") :
                     row->kind == ExtensionKind::Language ? plugin_runtime::desktopText("extensions.languageExtension") :
                     row->kind == ExtensionKind::Service ? plugin_runtime::desktopText(row->builtin ? "extensions.platformService" : "extensions.serviceExtension") :
                     plugin_runtime::desktopText("extensions.businessExtension"));
        if (row->builtin) metadata << productText("extensions.originInstallation");
    }
    const auto subtitle = metadata.join(QStringLiteral("   ·   "));
    metadata_->setText(subtitle);
    metadata_->setToolTip(QStringLiteral("<span>%1</span>").arg(subtitle.toHtmlEscaped()));
    metadataRow_->setVisible(!subtitle.isEmpty());
    renderRepositoryStars(preview || incoming ? nullptr : row);
    const auto summary = row ? row->description.simplified() : QString{};
    summary_->setText(summary);
    summary_->setVisible(!summary.isEmpty());
    summary_->setToolTip(QStringLiteral("<span>%1</span>").arg(summary.toHtmlEscaped()));
    const auto introduction = incoming ? source_->introduction() :
        row && !row->description.isEmpty() ? row->description : desktopText("extensions.noExtensionDescriptionProvided");
    body_->setContent(row ? row->id : QString{}, row ? row->readme : QString{}, introduction);
    const bool hasChangelog = row && !row->changelog.isEmpty();
    {
        const QSignalBlocker block(tabs_);
        tabs_->setTabVisible(tabs_->indexOf(changelog_), hasChangelog);
    }
    changelog_->setContent(hasChangelog ? row->changelog : QString{}, {});
    QString origin;
    if (incoming) origin = source_->origin;
    else if (preview) {
        // 仅实际下载或复用的归档可以显示对应来源，本地包声明的更新仓库不代表本次来源。
        origin = preview->reuse ? desktopText("extensions.companionReuse") :
            preview->download ? QStringLiteral("GitHub") : desktopText("extensions.localPackage");
    }
    facts_->setItem(row, origin, actionable && !removal_ && bool(categorySelected));
    {
        const QSignalBlocker block(tabs_);
        const int index = tabs_->indexOf(reviewPage_);
        if (preview && index < 0) {
            tabs_->insertTab(0, reviewPage_, desktopText("extensions.packageReview"));
            tabs_->setCurrentWidget(reviewPage_);
            reviewPage_->verticalScrollBar()->setValue(0);
        } else if (preview) {
            tabs_->setTabVisible(index, !companion_);
            if (companion_) tabs_->setCurrentIndex(index + 1);
        } else if (index >= 0) {
            tabs_->removeTab(index);
            review_->clear();
        }
    }
    renderImpact(*impact_, companion_ ? nullptr : preview);
    if (companions_) companions_->setEnabled(!applying_ && !retry_);
    if (preview && !companion_) {
        const auto versions = preview->installedVersion.isEmpty() ? QString{} :
            plugin_runtime::desktopText("extensions.installedVersionSelectedVersion").arg(preview->installedVersion, preview->item.version);
        const auto file = plugin_runtime::desktopText("extensions.fileSHA256")
            .arg(QFileInfo(preview->path).fileName(), preview->sha256);
        const auto note = row->kind == ExtensionKind::Language
            ? plugin_runtime::desktopText("extensions.thisPackageContainsWorkbenchTranslationData")
            : plugin_runtime::desktopText("extensions.thisPackageRunsNativeCodeConfirmThat");
        const auto repository = preview->sourceRepository.isEmpty() ? QString{} :
            plugin_runtime::desktopText(preview->download ? "extensions.githubPackageSource" :
                                                           "extensions.declaredUpdateSource").arg(preview->sourceRepository);
        const auto text = repository + versions + file + note;
        if (review_->toPlainText() != text) {
            review_->setPlainText(text);
            review_->updateGeometry();
        }
    }

    tabs_->setVisible(row != nullptr);

    ExtensionWorkspace workspace;
    const auto plugin = workspacePlugin();
    if (!plugin.isEmpty()) {
        const auto ticket = presentation_;
        QPointer<ExtensionDialog> self(this);
        const auto read = workspace_;
        workspace = read(plugin);
        if (!self || ticket != presentation_) return;
    }
    const auto* featureItem = incoming ? nullptr : row;
    renderFeatures(featureItem, workspace);
    renderInstances(workspace);
    renderActions();
    auto message = message_;
    // 预览与实际目录分别提供生效状态，不能用下载完成或通用成功消息替代。
    if (row && row->pending && message.isEmpty() && !retry_ && !removal_) message = row->state;
    if (companion_) {
        message = desktopText("extensions.companionOf").arg(preview_->item.name, companionStatus(*preview));
    } else if (preview && !preview->impactFingerprint.isEmpty() && !retry_) {
        if (!message.isEmpty()) message += QLatin1Char(' ');
        message += desktopText("extensions.liveUpdateCancellation");
    }
    if (const auto* update = selectedUpdate()) {
        const bool reviewingComplete = update->review || installingPackage_ == item_->id;
        message = plugin_runtime::desktopText(reviewingComplete ? "extensions.applyingChanges" : "extensions.downloadingPackage");
    }
    if (removal_ && !applying_) {
        const auto& name = item_->name;
        QString warning;
        if (extensionRemovesWorkspaceReference(&*item_))
            warning = desktopText("extensions.removeWorkspaceReferenceOnly").arg(name);
        else if (removal_->action == Action::UninstallAndDeleteData)
            warning = desktopText("extensions.reviewUninstallPluginData").arg(name);
        else if (removal_->action == Action::UninstallAndRemoveWorkspaceConfig)
            warning = desktopText("extensions.reviewUninstallWorkspaceSettings").arg(name);
        else if (item_->kind == ExtensionKind::Language)
            warning = desktopText("extensions.uninstall2").arg(name);
        else if (allowsRemoval(Action::UninstallAndDeleteData) || allowsRemoval(Action::UninstallAndRemoveWorkspaceConfig))
            warning = desktopText("extensions.reviewKeepData").arg(name);
        else
            warning = desktopText("extensions.uninstallTheConfigurationForTheInstancesIn").arg(name).arg(item_->instances);
        message = message.isEmpty() ? warning : message + '\n' + warning;
    }
    const bool busy = reading_ || applying_;
    if (applying_) downloadProgress_->setRange(0, 0);
    // 短进度和取消共用一行，长错误与卸载后果仍使用整行宽度。
    feedback_->setDirection(busy ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    feedback_->setStretch(0, busy ? 1 : 0);
    status_->setText(message);
    status_->setVisible(!message.isEmpty());
    downloadProgress_->setVisible(busy);
    if (busy) downloadProgress_->setAccessibleName(message);
    else downloadProgress_->setMaximum(100);
    const auto retryCaption = !retryLabel_.isEmpty() ? retryLabel_ :
        desktopText(source_ && source_->release ? "extensions.downloadAgain" :
                    preview_ ? "extensions.previewAgain" : "extensions.retry");
    retryButton_->setText(retryCaption);
    retryButton_->setAccessibleName(retryCaption);
    retryButton_->setMinimumWidth(retryButton_->fontMetrics().horizontalAdvance(retryCaption) + 24);
    retryButton_->setVisible(!companion_ && actionable && bool(retry_));
    logButton_->setVisible(!companion_ && actionable && bool(retry_) && bool(present_));
}

void ExtensionDialog::renderInstances(const ExtensionWorkspace& workspace)
{
    const bool available = !workspacePlugin().isEmpty() &&
        (item_->kind == ExtensionKind::Business || (item_->kind == ExtensionKind::Service && !item_->builtin) ||
         !workspace.instances.empty());
    const bool ready = available && !applying_ && !removal_;
    {
        const QSignalBlocker block(tabs_);
        const int index = tabs_->indexOf(management_);
        tabs_->setTabVisible(index, available);
        tabs_->setTabEnabled(index, ready);
    }
    add_->setVisible(offers(Action::AddInstance));
    add_->setEnabled(ready);
    logs_->setVisible(offers(Action::ShowLogs));
    logs_->setEnabled(ready);

    const auto& instances = workspace.instances;
    scope_->setText(plugin_runtime::desktopText("extensions.currentWorkspaceInstances").arg(instances.size()));
    noInstances_->setVisible(instances.empty());
    instanceTabs_->setVisible(!instances.empty());
    QSignalBlocker block(instanceTabs_);
    QSet<QString> retained;
    QMap<QString, int> titles;
    for (const auto& instance : instances) ++titles[instance.title];
    for (const auto& instance : instances) {
        retained.insert(instance.id);
        const auto displayKey = instance.configuration ? instance.id.mid(QStringLiteral("configuration:").size()) : instance.identity;
        const auto title = titles.value(instance.title) == 1 ? instance.title : instance.title + QStringLiteral(" · ") + displayKey;
        auto found = instancePages_.find(instance.id);
        if (found == instancePages_.end()) {
            int index = -1;
            auto body = addTab(instanceTabs_, title, index);
            auto contents = body->parentWidget();
            auto page = instanceTabs_->widget(index);
            page->setProperty("PluginRuntimeInstanceKey", instance.id);
            InstancePage panel;
            panel.page = page;
            panel.identity = label(contents, 15, "PluginRuntimeExtensionInstanceIdentity");
            panel.state = label(contents, 14, "PluginRuntimeExtensionInstanceState");
            body->addWidget(panel.identity);
            body->addWidget(panel.state);
            auto controls = new ElaFlowLayout(0, 8, 5);
            controls->setIsAnimation(false);
            panel.power = button(contents, {}, "PluginRuntimeExtensionInstancePower");
            panel.configure = button(contents, actionTitle(Action::Configure), "PluginRuntimeExtensionInstanceConfigure");
            panel.logs = button(contents, actionTitle(Action::ShowLogs), "PluginRuntimeExtensionInstanceLogs");
            controls->addWidget(panel.power);
            controls->addWidget(panel.configure);
            controls->addWidget(panel.logs);
            body->addLayout(controls);
            body->addStretch();
            connect(panel.power, &QPushButton::clicked, this, [this, key = instance.id] { changeInstancePower(key); });
            connect(panel.configure, &QPushButton::clicked, this,
                    [this, key = instance.id] { openInstanceAction(Action::Configure, key); });
            connect(panel.logs, &QPushButton::clicked, this,
                    [this, key = instance.id] { openInstanceAction(Action::ShowLogs, key); });
            found = instancePages_.insert(instance.id, std::move(panel));
        }
        found->instance = instance;
        const auto index = instanceTabs_->indexOf(found->page);
        instanceTabs_->setTabText(index, title);
        instanceTabs_->setTabToolTip(index, QStringLiteral("<span>%1</span>").arg(instance.identity.toHtmlEscaped()));
        found->identity->setText(instance.identity.isEmpty() ? instance.title : instance.identity);
        found->state->setText(instance.subtitle);
        const auto power = instance.canRetry ? plugin_runtime::desktopText("home.retryLoading")
            : plugin_runtime::desktopText(instance.enabled ? "configuration.disable" : "configuration.enable");
        found->power->setText(power);
        found->power->setAccessibleName(power);
        found->power->setEnabled(ready && !instance.busy && (instance.canLoad || instance.canStop || instance.canRetry));
        found->configure->setEnabled(ready && instance.configuration && offers(Action::Configure));
        found->logs->setEnabled(ready && (instance.configuration || instance.actualInstance.valid()));
    }
    for (auto entry = instancePages_.begin(); entry != instancePages_.end();) {
        if (retained.contains(entry.key())) {
            ++entry;
            continue;
        }
        instanceTabs_->removeTab(instanceTabs_->indexOf(entry->page));
        entry->page->deleteLater();
        entry = instancePages_.erase(entry);
    }
    const auto selected = instancePages_.constFind(instanceKey_);
    if (selected != instancePages_.cend()) instanceTabs_->setCurrentWidget(selected->page);
    else {
        const auto page = instanceTabs_->currentWidget();
        instanceKey_ = page ? page->property("PluginRuntimeInstanceKey").toString() : QString{};
    }
}
void ExtensionDialog::changeInstancePower(const QString& key)
{
    const auto row = instancePages_.constFind(key);
    if (row == instancePages_.cend() || !row->power->isEnabled() || !item_) return;
    const auto instance = row->instance;
    const auto plugin = item_->pluginId;
    const auto ticket = presentation_;
    const auto request = instancePower_;
    QPointer<ExtensionDialog> self(this);
    row->power->setEnabled(false);
    if (!self || ticket != presentation_) return;
    clearFeedback();
    const auto result = request(plugin, key, !instance.enabled || instance.canRetry, instance.revision);
    if (!self || ticket != presentation_) return;
    if (!result.hasValue()) showFailure(result.error(), {});
}
void ExtensionDialog::openInstanceAction(Action action, const QString& key)
{
    const auto row = instancePages_.constFind(key);
    if (row == instancePages_.cend() || !item_) return;
    const auto button = action == Action::Configure ? row->configure : row->logs;
    if (button->isEnabled()) presentWorkspaceAction(action, item_->pluginId, key);
}
bool ExtensionDialog::allowsRemoval(Action action) const
{
    if (!offers(Action::Uninstall)) return false;
    if (action == Action::Uninstall) return true;
    // 缺少模块文件时可以有安装记录，但不能调用缺失模块的数据清理入口。
    if (item_->builtin || item_->packageHash.isEmpty() || !offers(action)) return false;
    return action == Action::UninstallAndRemoveWorkspaceConfig ||
        (action == Action::UninstallAndDeleteData && !item_->missing && !item_->pending);
}

QString ExtensionDialog::removalCaption(Action action) const
{
    if (action == Action::UninstallAndDeleteData) return actionTitle(action);
    const bool purge = allowsRemoval(Action::UninstallAndDeleteData);
    if (action == Action::UninstallAndRemoveWorkspaceConfig)
        return purge ? desktopText("extensions.uninstallAndClearCurrentWorkspaceSettings") : actionTitle(action);
    if (extensionRemovesWorkspaceReference(&*item_)) return desktopText("extensions.confirmRemoveWorkspaceReference");
    if (purge) return desktopText("extensions.uninstallAndKeepPluginData");
    if (allowsRemoval(Action::UninstallAndRemoveWorkspaceConfig)) return desktopText("extensions.uninstallAndKeepWorkspaceSettings");
    return desktopText("extensions.confirmUninstall");
}

void ExtensionDialog::renderActions()
{
    const auto* item = item_ ? &*item_ : nullptr;
    const bool enabled = extensionEnabled(item);
    const auto activation = extensionActivationAction(!enabled);
    const auto* operation = selectedUpdate();
    const auto update = operation ? std::optional{operation->progress} : item ? item->update : std::nullopt;
    packageAction_ = operation ? Action::Update : extensionPackageAction(item);
    contextAction_.reset();
    packageMenu_->clear();
    menu_->clear();
    const bool language = item_ && item_->kind == ExtensionKind::Language;
    const bool workspaceReference = extensionRemovesWorkspaceReference(item);
    const auto caption = [language, item, workspaceReference](Action action) {
        if (action == Action::Uninstall && workspaceReference)
            return plugin_runtime::desktopText("extensions.removeWorkspaceReference");
        if (action == Action::Install && item && item->missing) return plugin_runtime::desktopText("extensions.reinstall");
        if (language && (action == Action::Enable || action == Action::Disable))
            return actionTitle(action);
        if (action == Action::Enable) return plugin_runtime::desktopText("extensions.enableWorkspaceInstances");
        if (action == Action::Disable) return plugin_runtime::desktopText("extensions.disableWorkspaceInstances");
        return actionTitle(action);
    };
    const bool ready = !reading_ && !applying_;
    const auto* preview = preview_ ? &*preview_ : nullptr;
    const bool review = preview || removal_.has_value();
    download_->setVisible(source_ && source_->release && !retry_ && !review);
    download_->setEnabled(source_ && source_->release && !retry_ && !packageActionsBusy(Action::Install));
    headerActions_->setVisible(item && !review && !reading_);
    const bool canManage = ready && !hasPackageUpdates() && !review && item && !(update && update->downloading);
    const bool supportsAutoUpdate = canOfferAutomaticUpdates(item);
    {
        const QSignalBlocker blocker(autoUpdate_);
        autoUpdate_->setChecked(item && automaticUpdates_.contains(item->id));
    }
    autoUpdate_->setEnabled(canManage && supportsAutoUpdate);
    auto autoUpdateHint = autoUpdate_->text();
    if (!supportsAutoUpdate) autoUpdateHint = plugin_runtime::desktopText("extensions.noUpdateSource");
    else if (language && !advertisesOnlineUpdates(*item))
        autoUpdateHint = plugin_runtime::desktopText("extensions.authorizeLanguageUpdates");
    autoUpdate_->setToolTip(autoUpdateHint);
    autoUpdate_->setAccessibleDescription(autoUpdateHint);
    const auto addAction = [this, &caption](ElaMenu* menu, Action action) {
        auto entry = menu->addAction(isRemovalAction(action) ? removalCaption(action) : caption(action));
        const auto instance = instancePages_.constFind(instanceKey_);
        entry->setEnabled(offers(action) && (action != Action::Configure ||
            (instance != instancePages_.cend() && instance->instance.configuration)));
        connect(entry, &QAction::triggered, this, [this, action] { dispatch(action); });
    };
    if (item) {
        if (workspaceReference || (missingRemoval(item) == MissingRemoval::Package && packageAction_ == Action::Install)) {
            contextAction_ = Action::Uninstall;
        } else if (packageAction_ != Action::Restart) {
            if (offers(Action::Restart)) contextAction_ = Action::Restart;
            else if (offers(Action::UseDesktop)) contextAction_ = Action::UseDesktop;
            else if (!offers(activation) && offers(Action::AddInstance)) contextAction_ = Action::AddInstance;
        }

        for (const auto action : {Action::Enable, Action::Disable}) addAction(menu_, action);
        for (const auto action : {Action::Uninstall, Action::UninstallAndRemoveWorkspaceConfig, Action::UninstallAndDeleteData})
            if (allowsRemoval(action)) addAction(packageMenu_, action);
        if (!packageMenu_->isEmpty() && offers(Action::Install)) packageMenu_->addSeparator();
        if (offers(Action::Install)) addAction(packageMenu_, Action::Install);
        for (const auto action : {Action::Recreate, Action::Recover, Action::Restart, Action::UseDesktop,
                                  Action::Configure, Action::AddInstance, Action::ShowLogs})
            if (offers(action)) addAction(menu_, action);
        const auto& module = item_->moduleId.isEmpty() ? item_->id : item_->moduleId;
        const auto copyId = item_->legacyReference ? item_->pluginId : module;
        if (!copyId.isEmpty()) {
            if (!menu_->isEmpty()) menu_->addSeparator();
            auto copy = menu_->addAction(item_->legacyReference ? plugin_runtime::desktopText("extensions.copyPluginID") : plugin_runtime::desktopText("extensions.copyModuleID"));
            connect(copy, &QAction::triggered, this, [copyId] { QApplication::clipboard()->setText(copyId); });
        }
    }
    const auto unavailable = plugin_runtime::desktopText("extensions.thisActionIsUnavailableForTheSelected");
    const auto showAvailability = [&unavailable](QWidget* control, bool enabled, const QString& description) {
        control->setEnabled(enabled);
        control->setToolTip(enabled ? description : unavailable);
        control->setAccessibleDescription(control->toolTip());
    };
    primary_->syncChecked(enabled);
    packageControl_->sync(packageAction_, update, !packageActionsBusy(packageAction_) && offers(packageAction_));
    package_->setAccessibleName(package_->text());
    showAvailability(primary_, canManage && offers(activation), caption(activation));
    showAvailability(package_, package_->isEnabled(), extensionPackageDescription(packageAction_, update));
    showAvailability(packageOptions_, canManage && hasEnabledActions(packageMenu_), packageOptions_->accessibleName());
    showAvailability(more_, canManage && hasEnabledActions(menu_), more_->accessibleName());

    contextButton_->setVisible(contextAction_.has_value() && !review);
    contextButton_->setEnabled(canManage);
    if (contextAction_) {
        if (*contextAction_ == Action::Uninstall) secondaryButton(contextButton_);
        else primaryButton(contextButton_);
        contextButton_->setText(caption(*contextAction_));
        contextButton_->setAccessibleName(contextButton_->text());
    }
    const auto confirmation = removal_ ? removalCaption(removal_->action) : preview ? installCaption(*preview) : QString{};
    confirm_->setText(confirmation);
    confirm_->setAccessibleName(confirmation);
    confirm_->setMinimumWidth(confirm_->fontMetrics().horizontalAdvance(confirmation) + 24);
    const bool confirming = review && !companion_ && !retry_;
    confirm_->setVisible(confirming);
    confirm_->setEnabled(confirming && ready);
    const bool close = !item && !review && !reading_;
    cancel_->setText(desktopText(close ? "extensions.close" : "extensions.cancel"));
    cancel_->setAccessibleName(cancel_->text());
    cancel_->setVisible(!companion_ && (close || review || reading_ || (operation && installingPackage_ != item->id)));
    cancel_->setEnabled(!companion_ && !applying_);
    cancel_->setDefault(removal_.has_value());
}
void ExtensionDialog::choosePackage(const QString& expectedId, bool catalogInstall)
{
    if (packageActionsBusy(Action::Install)) return;
    // Callers may pass item_->id. A native chooser can re-enter the event loop and change the selection.
    const auto target = expectedId;
    const auto legacyPlugin = item_ && item_->legacyReference && item_->id == target ? item_->pluginId : QString{};
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    pickingPackage_ = true;
    const auto path = QFileDialog::getOpenFileName(window_->isVisible() ? window_ : window_->parentWidget(),
        productText("extensions.selectAnPluginRuntimeExtensionPackage"), {},
        productText("extensions.extensionPackages", QStringLiteral("*.pluginpkg")));
    if (!self) return;
    pickingPackage_ = false;
    queueAutomaticUpdates();
    if (ticket == presentation_ && !path.isEmpty()) previewFile(path, target, legacyPlugin, catalogInstall);
}
void ExtensionDialog::previewFile(const QString& path, const QString& expectedId, const QString& legacyPlugin,
                                  bool catalogInstall)
{
    if (expectedId.isEmpty()) item_.reset();
    if (!item_) {
        auto& source = source_.emplace();
        source.origin = desktopText("extensions.localPackage");
        if (const auto* entry = catalogEntry(expectedId)) source.item = entry->item;
        else source.item.name = QFileInfo(path).fileName();
    }
    if (!startReading(desktopText("extensions.readingPackage"))) return;
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    const auto host = controls_;
    host->preview(path).thenOn(scheduler_, [self, ticket, path, expectedId, legacyPlugin, catalogInstall]
                               (const Result<ExtensionPreview>& result) {
        if (!self || self->presentation_ != ticket) return;
        if (catalogInstall && result.hasValue() && !matchesCatalogInstall(expectedId, result.value())) {
            self->completePreview(ticket, Result<ExtensionPreview>::failure(makeError(ErrorCode::ConfigConflict,
                desktopText("extensions.catalogMismatch").toStdString())), expectedId, {}, [self, expectedId] {
                if (self) self->choosePackage(expectedId, true);
            });
            return;
        }
        self->completePreview(ticket, result, expectedId, legacyPlugin, [self, path, expectedId, legacyPlugin, catalogInstall] {
            if (self) self->previewFile(path, expectedId, legacyPlugin, catalogInstall);
        });
    });
}

void ExtensionDialog::chooseGitHub()
{
    if (!controls_->findGitHub || !controls_->previewGitHub || !controls_->installReviewed ||
        packageActionsBusy(Action::Install))
        return;
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    QPointer<ElaDialog> picker(createWorkbenchDialog(window_->isVisible() ? window_ : window_->parentWidget()));
    picker->setObjectName("PluginRuntimeGitHubPackagePicker");
    picker->setWindowTitle(plugin_runtime::desktopText("workbench.installExtensionFromGitHub"));
    auto field = createWorkbenchLineEdit(picker);
    field->setObjectName("PluginRuntimeGitHubPackageUrl");
    field->setAccessibleName(plugin_runtime::desktopText("extensions.githubPackageUrl"));
    field->setPlaceholderText(QStringLiteral("https://github.com/owner/repository"));
    pickingPackage_ = true;
    const bool accepted = acceptOnlineInput(*picker, field, plugin_runtime::desktopText("extensions.githubPackageUrl"));
    if (!self) return;
    pickingPackage_ = false;
    queueAutomaticUpdates();
    if (!picker) return;
    const auto url = field->text().trimmed();
    picker->deleteLater();
    if (self && ticket == presentation_ && accepted && !url.isEmpty()) findGitHub(url);
}

void ExtensionDialog::findGitHub(const QString& url, const QString& catalogId)
{
    resetPresentation();
    source_ = ExtensionSource::github(url, catalogId);
    afterPaint_ = [this, url] { readGitHub(url); };
    if (startReading(desktopText("extensions.findingGitHubRelease"))) window_->update();
}

void ExtensionDialog::readGitHub(const QString& url)
{
    const auto catalogId = source_->catalogInstall ? source_->item.id : QString{};
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    const auto host = controls_;
    host->findGitHub(url).thenOn(scheduler_, [self, ticket, url, catalogId](const Result<std::vector<ExtensionRelease>>& result) {
        if (!self || ticket != self->presentation_) return;
        self->reading_ = false;
        self->cancelReading();
        if (!result.hasValue() || result.value().empty()) {
            const auto error = result.hasValue()
                ? makeError(ErrorCode::InvalidArgument, plugin_runtime::desktopText("extensions.noGitHubPackages").toStdString())
                : result.error();
            if (result.hasValue() && !catalogId.isEmpty()) {
                // 空结果表示本次发布没有兼容包。只帮用户打开文件选择器，不绕过身份核对。
                self->showFailure(error, [self, catalogId] {
                    if (self) self->choosePackage(catalogId, true);
                }, desktopText("extensions.installLocalCatalog"));
            } else {
                self->showFailure(error, [self, url, catalogId] { if (self) self->findGitHub(url, catalogId); });
            }
            return;
        }
        const auto& releases = result.value();
        if (!catalogId.isEmpty()) {
            const auto* source = catalogEntry(catalogId);
            const auto selected = source ? catalogRelease(*source, releases) : std::nullopt;
            if (!selected) {
                self->showFailure(makeError(ErrorCode::ConfigConflict, desktopText("extensions.catalogMismatch").toStdString()),
                    [self, url, catalogId] { if (self) self->findGitHub(url, catalogId); });
                return;
            }
            self->offerDownload(*selected);
            return;
        }
        if (releases.size() == 1) {
            self->offerDownload(releases.front());
            return;
        }
        QPointer<ElaDialog> picker(createWorkbenchDialog(self->window_));
        picker->setObjectName("PluginRuntimeGitHubAssetPicker");
        picker->setWindowTitle(plugin_runtime::desktopText("extensions.selectGitHubPackage"));
        auto assets = new ElaComboBox(picker);
        assets->setObjectName("PluginRuntimeGitHubPackageAssets");
        assets->setAccessibleName(plugin_runtime::desktopText("extensions.selectGitHubPackage"));
        assets->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        for (const auto& release : releases) assets->addItem(release.name);
        self->pickingPackage_ = true;
        const bool accepted = acceptOnlineInput(*picker, assets, plugin_runtime::desktopText("extensions.selectGitHubPackage"));
        if (!self) return;
        self->pickingPackage_ = false;
        self->queueAutomaticUpdates();
        if (!picker) return;
        const auto index = assets->currentIndex();
        picker->deleteLater();
        if (!self || ticket != self->presentation_) return;
        if (accepted && index >= 0 && static_cast<std::size_t>(index) < releases.size())
            self->offerDownload(releases[static_cast<std::size_t>(index)]);
        else
            self->window_->reject();
    });
}

void ExtensionDialog::offerDownload(const ExtensionRelease& release)
{
    source_->select(release);
    clearFeedback();
    render();
}

bool ExtensionDialog::startReading(const QString& message)
{
    const auto ticket = ++presentation_;
    cancelReading();
    companion_.reset();
    showDownloadProgress(0, 0);
    retryLabel_.clear();
    preview_.reset();
    repeatPreview_ = {};
    removal_.reset();
    retry_ = {};
    tabs_->setCurrentIndex(0);
    body_->resetScroll();
    facts_->verticalScrollBar()->setValue(0);
    features_->verticalScrollBar()->setValue(0);
    changelog_->verticalScrollBar()->setValue(0);
    reading_ = true;
    message_ = message;
    QPointer<ExtensionDialog> self(this);
    render();
    if (!self || ticket != presentation_) return false;
    showWindow();
    return self && ticket == presentation_;
}

void ExtensionDialog::cancelReading()
{
    if (cancelled_) cancelled_->store(true);
    cancelled_.reset();
}

bool ExtensionDialog::packageActionsBusy(Action action) const
{
    return groupReview_ || reading_ || applying_ || pickingPackage_ || preview_ || removal_ ||
        (action != Action::Update && hasPackageUpdates());
}

bool ExtensionDialog::canOfferAutomaticUpdates(const ExtensionItem* item) const
{
    if (!item || item->id.isEmpty() || item->packageHash.isEmpty() || item->missing || !controls_->availableUpdate ||
        !controls_->previewGitHub || !controls_->installReviewed) return false;
    // Language packs can store a preference before their update source is approved.
    return item->kind == ExtensionKind::Language || automaticUpdates_.contains(item->id) || advertisesOnlineUpdates(*item);
}

std::optional<ExtensionRelease> ExtensionDialog::availablePackageUpdate(const ExtensionItem& installed) const
{
    const auto host = controls_;
    if (!extensionOffers(&installed, Action::Update) || installed.packageHash.isEmpty() ||
        !host->availableUpdate || !host->previewGitHub || !host->installReviewed)
        return std::nullopt;
    const auto release = host->availableUpdate(installed.id);
    if (!release || release->moduleId != installed.id || release->version != installed.update->version ||
        release->sha256.isEmpty() || release->repository.isEmpty() || release->repositoryId <= 0)
        return std::nullopt;
    return release;
}

void ExtensionDialog::setAutomaticUpdates(bool enabled)
{
    if (!autoUpdate_->isEnabled() || !item_ || !canOfferAutomaticUpdates(&*item_)) return;
    const auto id = item_->id;
    if (enabled) automaticUpdates_.insert(id);
    else automaticUpdates_.remove(id);
    if (!updateStateFile_.isEmpty()) {
        QSettings state(updateStateFile_, QSettings::IniFormat);
        state.beginGroup(automaticUpdatesGroup);
        if (enabled) state.setValue(id, true);
        else state.remove(id);
        state.sync();
    }
    if (enabled) queueAutomaticUpdates();
}

void ExtensionDialog::queueAutomaticUpdates()
{
    if (automaticUpdates_.isEmpty() || automaticUpdatesQueued_) return;
    automaticUpdatesQueued_ = true;
    // A host observer may run during a mutation. Begin work after its inventory notification returns.
    QTimer::singleShot(0, this, &ExtensionDialog::runAutomaticUpdates);
}

void ExtensionDialog::runAutomaticUpdates()
{
    automaticUpdatesQueued_ = false;
    if (source_ || packageActionsBusy(Action::Update) || automaticUpdates_.isEmpty()) return;
    const auto host = controls_;
    const QPointer<ExtensionDialog> self(this);
    const auto result = host->list();
    if (!self || !result.hasValue()) return;
    for (const auto& item : result.value()) {
        if (packageActionsBusy(Action::Update)) return;
        if (!automaticUpdates_.contains(item.id) || item.missing || item.pending || packageOperations_.contains(item.id))
            continue;
        const auto release = availablePackageUpdate(item);
        if (!self || packageActionsBusy(Action::Update)) return;
        if (release && automaticUpdates_.contains(item.id) && attemptedUpdates_.value(item.id) != release->sha256) {
            startPackageUpdate(item, *release, true);
            if (!self) return;
        }
    }
}

const ExtensionDialog::PackageOperation* ExtensionDialog::selectedUpdate() const
{
    if (!item_) return nullptr;
    const auto operation = packageOperations_.constFind(item_->id);
    return operation == packageOperations_.cend() ? nullptr : &*operation;
}

ExtensionDialog::PackageOperation* ExtensionDialog::findPackageUpdate(const QString& id,
    const std::shared_ptr<std::atomic_bool>& cancelled)
{
    const auto operation = packageOperations_.find(id);
    return operation == packageOperations_.end() || operation->cancelled != cancelled || cancelled->load()
        ? nullptr : &*operation;
}

void ExtensionDialog::notifyPackageProgress()
{
    QMetaObject::invokeMethod(this, [this] { changed_(); }, Qt::QueuedConnection);
}

void ExtensionDialog::showDownloadProgress(qint64 received, qint64 total)
{
    downloadProgress_->setMaximum(total > 0 ? 100 : 0);
    if (total <= 0) {
        if (reading_) status_->setText(message_);
    } else {
        const auto percent = downloadPercent(received, total);
        downloadProgress_->setValue(percent);
        status_->setText(message_ + QStringLiteral(" · %1%").arg(percent));
    }
}

void ExtensionDialog::previewGitHub(ExtensionRelease candidate, bool catalogInstall)
{
    if (!source_ && !item_) {
        source_ = ExtensionSource::github(candidate.repository, catalogInstall ? candidate.moduleId : QString{});
        source_->select(candidate);
    }
    if (!startReading(desktopText("extensions.downloadingPackage"))) return;
    const auto ticket = presentation_;
    const auto cancelled = cancelled_ = std::make_shared<std::atomic_bool>(false);
    QPointer<ExtensionDialog> self(this);
    showDownloadProgress(0, candidate.bytes);
    const auto host = controls_;
    host->previewGitHub(candidate, [cancelled] { return cancelled->load(); },
        [self, ticket, cancelled](qint64 received, qint64 total) {
            if (self && self->presentation_ == ticket && !cancelled->load()) self->showDownloadProgress(received, total);
        }).thenOn(scheduler_, [self, ticket, candidate, catalogInstall](const Result<ExtensionPreview>& result) {
            if (!self || ticket != self->presentation_) return;
            const auto retry = [self, candidate, catalogInstall] {
                if (self) self->previewGitHub(candidate, catalogInstall);
            };
            // 发现入口只授权当前缺失的登记项，不能在下载期间变成别的插件或已有包的覆盖操作。
            if (catalogInstall && result.hasValue() && (!matchesCatalogInstall(candidate.moduleId, result.value()) ||
                !matchesUpdate(result.value(), candidate, {}, {}))) {
                self->completePreview(ticket, Result<ExtensionPreview>::failure(makeError(ErrorCode::ConfigConflict,
                    desktopText("extensions.catalogMismatch").toStdString())), candidate.moduleId, {}, retry);
                return;
            }
            self->completePreview(ticket, result, candidate.moduleId, {}, retry);
        });
}

void ExtensionDialog::startPackageUpdate(const ExtensionItem& installed, const ExtensionRelease& release, bool automatic)
{
    const auto target = installed.id;
    if (packageOperations_.contains(target)) return;
    const auto installedVersion = installed.version;
    const auto installedHash = installed.packageHash;
    attemptedUpdates_.insert(target, release.sha256);
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    packageOperations_.insert(target, PackageOperation{{release.version, 0, release.bytes, true}, cancelled, {}});
    notifyPackageProgress();
    QPointer<ExtensionDialog> self(this);
    if (item_ && item_->id == target) {
        clearFeedback();
        render();
    } else if (window_->isVisible()) {
        renderActions();
    }
    if (!self || cancelled->load()) return;

    const auto host = controls_;
    const auto scheduler = scheduler_;
    host->previewGitHub(release, [cancelled] { return cancelled->load(); },
        [self, target, cancelled](qint64 received, qint64 total) {
            auto* update = self ? self->findPackageUpdate(target, cancelled) : nullptr;
            if (!update || update->review || self->installingPackage_ == target ||
                (update->progress.received == received && update->progress.total == total)) return;
            update->progress.received = received;
            update->progress.total = total;
            self->notifyPackageProgress();
            if (self->item_ && self->item_->id == target)
                self->packageControl_->sync(Action::Update, update->progress, false);
        }).thenOn(scheduler, [self, target, installedVersion, installedHash, release, cancelled, automatic]
                           (const Result<ExtensionPreview>& result) {
            auto* update = self ? self->findPackageUpdate(target, cancelled) : nullptr;
            if (!update) return;
            if (!result.hasValue()) {
                self->finishPackageUpdate(target, Result<void>::failure(result.error()));
                return;
            }
            const auto& selection = result.value();
            if (selection.item.id != target) {
                self->finishPackageUpdate(target, Result<void>::failure(makeError(ErrorCode::InvalidArgument,
                    plugin_runtime::desktopText("extensions.theSelectedPackageHasADifferentExtension").toStdString())));
                return;
            }
            if (!matchesUpdate(selection, release, installedVersion, installedHash)) {
                self->finishPackageUpdate(target, Result<void>::failure(makeError(ErrorCode::ConfigConflict,
                    plugin_runtime::desktopText("extensions.updateUnavailable").toStdString())));
                return;
            }
            if ((!automatic && selection.item.pending) || !selection.companions.empty() ||
                !selection.impactFingerprint.isEmpty()) {
                // 自动更新偏好不能授权额外安装包或替换当前会话中的实例。
                self->packageOperations_.remove(target);
                self->notifyPackageProgress();
                if (self->window_->isVisible() && self->item_ && self->item_->id == target &&
                    !self->reading_ && !self->applying_ && !self->preview_ && !self->removal_) {
                    self->completePreview(self->presentation_, result, target, {}, [self, release] {
                        if (self) self->previewGitHub(release, false);
                    });
                } else if (self->window_->isVisible()) self->renderActions();
                return;
            }
            update->review = selection;
            update->progress.total = std::max(qint64{1}, update->progress.total);
            update->progress.received = update->progress.total;
            self->notifyPackageProgress();
            if (self->item_ && self->item_->id == target && self->window_->isVisible()) self->render();
            if (self) self->installNextPackage();
        });
}

void ExtensionDialog::installNextPackage()
{
    if (!installingPackage_.isEmpty()) return;
    const auto ready = std::find_if(packageOperations_.begin(), packageOperations_.end(),
        [](const auto& operation) { return operation.review.has_value(); });
    if (ready == packageOperations_.end()) return;
    const auto target = ready.key();
    const auto cancelled = ready->cancelled;
    auto selection = std::move(*ready->review);
    ready->review.reset();
    installingPackage_ = target;
    const auto host = controls_;
    const auto scheduler = scheduler_;
    const QPointer<ExtensionDialog> self(this);
    // Downloads are independent. The reviewed catalog mutations may reconcile one shared workspace revision.
    const auto install = host->installReviewed(selection);
    install.thenOn(scheduler, [self, target, cancelled, lease = std::move(selection.download)](const Result<void>& applied) {
        (void)lease;
        if (self && self->findPackageUpdate(target, cancelled)) self->finishPackageUpdate(target, applied);
    });
    if (self && self->item_ && self->item_->id == target && self->window_->isVisible()) self->renderActions();
}

void ExtensionDialog::finishPackageUpdate(const QString& id, const Result<void>& result)
{
    const auto operation = packageOperations_.find(id);
    if (operation == packageOperations_.end()) return;
    const auto version = operation->progress.version;
    packageOperations_.erase(operation);
    if (installingPackage_ == id) installingPackage_.clear();
    if (result.hasValue()) rememberUpdatedChangelog(id, version);
    notifyPackageProgress();
    queueAutomaticUpdates();
    QMetaObject::invokeMethod(this, &ExtensionDialog::installNextPackage, Qt::QueuedConnection);
    if (!window_->isVisible() || !item_) return;
    if (item_->id != id) {
        renderActions();
        return;
    }
    message_.clear();
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    reloadItem(id, result.hasValue());
    if (self && ticket == presentation_ && !result.hasValue()) {
        std::function<void()> retry;
        if (offers(Action::Update)) retry = [this] { dispatch(Action::Update); };
        showFailure(result.error(), std::move(retry));
    }
}

void ExtensionDialog::rememberUpdatedChangelog(const QString& id, const QString& version)
{
    updatedChangelogs_.insert(id, version);
    if (!updateStateFile_.isEmpty()) {
        QSettings state(updateStateFile_, QSettings::IniFormat);
        auto entries = readUpdatedChangelogs(state);
        entries.insert(id, version);
        writeUpdatedChangelogs(state, entries);
    }
}

void ExtensionDialog::acknowledgeShownChangelog()
{
    if (!window_->isVisible() || tabs_->currentWidget() != changelog_ || !changelog_->isVisible() ||
        reading_ || applying_ || preview_ || removal_ || !item_ || item_->pending || item_->missing ||
        item_->changelog.isEmpty() || !updatedChangelogs_.contains(item_->id) ||
        updatedChangelogs_.value(item_->id) != item_->version) return;
    discardUpdatedChangelogs({{item_->id, item_->version}});
    notifyPackageProgress();
}

void ExtensionDialog::discardUpdatedChangelogs(const QMap<QString, QString>& entries)
{
    for (auto entry = entries.cbegin(); entry != entries.cend(); ++entry) updatedChangelogs_.remove(entry.key());
    if (updateStateFile_.isEmpty()) return;
    QSettings state(updateStateFile_, QSettings::IniFormat);
    auto saved = readUpdatedChangelogs(state);
    const auto count = saved.size();
    for (auto entry = entries.cbegin(); entry != entries.cend(); ++entry)
        if (saved.value(entry.key()) == entry.value()) saved.remove(entry.key());
    if (saved.size() != count) writeUpdatedChangelogs(state, saved);
}

QMap<QString, QString> ExtensionDialog::newApplications() const
{
    QMap<QString, QString> packages;
    if (!preview_ || !preview_->installedHash.isEmpty() || !preview_->installedVersion.isEmpty()) return packages;
    packages.insert(preview_->item.id, preview_->sha256);
    for (const auto& member : preview_->companions) {
        if (member.selected && !member.reuse && member.installedHash.isEmpty() && member.installedVersion.isEmpty() &&
            !member.sha256.isEmpty()) packages.insert(member.item.id, member.sha256);
    }
    return packages;
}

void ExtensionDialog::showCompanion(std::optional<std::size_t> index)
{
    if (!preview_ || applying_ || retry_ || index == companion_) return;
    if (index && *index >= preview_->companions.size()) return;
    const auto previous = std::exchange(companion_, index);
    const auto ticket = presentation_;
    const QPointer<ExtensionDialog> self(this);
    render();
    if (!self || ticket != presentation_) return;
    body_->resetScroll();
    facts_->verticalScrollBar()->setValue(0);
    features_->verticalScrollBar()->setValue(0);
    changelog_->verticalScrollBar()->setValue(0);
    if (companion_) {
        back_->setFocus(Qt::ShortcutFocusReason);
    } else {
        tabs_->setCurrentWidget(reviewPage_);
        const auto buttons = companions_->findChildren<QToolButton*>("PluginRuntimeExtensionCompanionDetails");
        if (auto* button = buttons.value(int(*previous))) button->setFocus(Qt::ShortcutFocusReason);
    }
}

void ExtensionDialog::showCompanions()
{
    delete std::exchange(companions_, nullptr);
    if (!preview_ || preview_->companions.empty()) return;
    auto* page = new QWidget(reviewPage_->widget());
    companions_ = page;
    page->setObjectName("PluginRuntimeExtensionCompanions");
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(2, 2, 18, 4);
    layout->setSpacing(4);
    auto heading = label(page, 14, "PluginRuntimeExtensionCompanionTitle");
    heading->setIsBold(true);
    heading->setText(plugin_runtime::desktopText("extensions.installTogether"));
    auto* title = new QHBoxLayout;
    heading->setWordWrap(false);
    title->addWidget(heading, 1);
    if (organizeInstalled && newApplications().size() >= 2) {
        organize_ = createWorkbenchCheckBox(desktopText("extensions.organizeInstalled"), page);
        organize_->setObjectName("PluginRuntimeOrganizeCompanions");
        organize_->setToolTip(desktopText("extensions.organizeInstalledHint"));
        organize_->setChecked(false);
        title->addWidget(organize_);
    }
    layout->addLayout(title);
    for (std::size_t i = 0; i < preview_->companions.size(); ++i) {
        const auto& row = preview_->companions[i];
        const bool available = !row.sha256.isEmpty();
        const auto status = companionStatus(row);
        const auto name = ((row.item.name.isEmpty() ? row.item.id : row.item.name) + ' ' + row.item.version).trimmed();
        auto icon = new ElaToolButton(page);
        icon->setObjectName("PluginRuntimeExtensionCompanionDetails");
        icon->setProperty("PluginRuntimeExtensionId", row.item.id);
        icon->setFixedSize(46, 46);
        icon->setIsTransparent(true);
        icon->setIconSize(QSize(38, 38));
        icon->setIcon(QIcon(packageIcon(row.item, 38, page->devicePixelRatioF())));
        icon->setFocusPolicy(Qt::StrongFocus);
        icon->setCursor(Qt::PointingHandCursor);
        icon->setAccessibleName(desktopText("extensions.companionDetails").arg(name));
        icon->setToolTip(icon->accessibleName().toHtmlEscaped());
        connect(icon, &QToolButton::clicked, this, [this, i] { showCompanion(i); });
        auto option = createWorkbenchCheckBox(status, page);
        option->setObjectName("PluginRuntimeExtensionCompanion");
        option->setProperty("PluginRuntimeExtensionId", row.item.id);
        option->setChecked(row.selected);
        option->setEnabled(row.optional && available);
        option->setAccessibleName(name + " · " + status);
        option->setToolTip(row.item.id + '\n' + row.sourceRepository + '\n' + row.sha256);
        connect(option, &QCheckBox::toggled, this, [this, i](bool checked) {
            if (preview_ && i < preview_->companions.size()) {
                auto& entry = preview_->companions[i];
                if (entry.optional && !entry.sha256.isEmpty()) entry.selected = checked;
                if (organize_) {
                    organize_->setEnabled(newApplications().size() >= 2);
                    if (!organize_->isEnabled()) organize_->setChecked(false);
                }
            }
        });
        auto* details = extensionFactValue(page);
        details->setObjectName("PluginRuntimeExtensionCompanionSource");
        details->setPlainText(row.sourceRepository.isEmpty() ? name : name + '\n' + row.sourceRepository);
        details->setToolTip(option->toolTip());
        auto line = new QHBoxLayout;
        line->setSpacing(10);
        line->addWidget(icon);
        line->addWidget(details, 1);
        line->addWidget(option);
        layout->addLayout(line);
    }
    auto* reviewLayout = static_cast<QVBoxLayout*>(reviewPage_->widget()->layout());
    reviewLayout->insertWidget(0, page);
}

void ExtensionDialog::completePreview(quint64 ticket, const Result<ExtensionPreview>& result,
                                      const QString& expectedId, const QString& legacyPlugin, std::function<void()> retry)
{
    if (ticket != presentation_) return;
    reading_ = false;
    cancelReading();
    if (!result.hasValue()) {
        showFailure(result.error(), std::move(retry));
        return;
    }
    const auto& preview = result.value();
    const bool legacyMatch = !legacyPlugin.isEmpty() && preview.item.kind == ExtensionKind::Business &&
                             preview.item.pluginId == legacyPlugin;
    if (!expectedId.isEmpty() && preview.item.id != expectedId && !legacyMatch) {
        retry = [this, expectedId] { choosePackage(expectedId); };
        showFailure(makeError(ErrorCode::InvalidArgument, plugin_runtime::desktopText("extensions.theSelectedPackageHasADifferentExtension").toStdString()),
                    std::move(retry));
        return;
    }
    if (!preview.impactFingerprint.isEmpty()) {
        // 普通 apply 接口无法携带已确认的范围，不能回退为仅提交归档摘要。
        if (!controls_->installReviewed) {
            showFailure(makeError(ErrorCode::InvalidArgument,
                desktopText("extensions.thisActionIsUnavailableForTheSelected").toStdString()), {});
            return;
        }
        tabs_->setCurrentIndex(0);
    }
    source_.reset();
    preview_ = preview;
    repeatPreview_ = std::move(retry);
    showCompanions();
    message_.clear();
    QPointer<ExtensionDialog> self(this);
    render();
    if (self && ticket == presentation_) confirm_->setFocus();
}
void ExtensionDialog::showFailure(const ErrorInfo& error, std::function<void()> retry, QString retryLabel)
{
    message_ = QString::fromStdString(error.message);
    retry_ = std::move(retry);
    retryLabel_ = std::move(retryLabel);
    render();
}
void ExtensionDialog::clearFeedback()
{
    message_.clear();
    retry_ = {};
    retryLabel_.clear();
    status_->hide();
    retryButton_->hide();
    logButton_->hide();
}
void ExtensionDialog::presentWorkspaceAction(Action action, const QString& plugin, const QString& path)
{
    auto target = plugin;
    auto instance = path;
    const auto ticket = presentation_;
    QPointer<ExtensionDialog> self(this);
    const auto present = present_;
    const bool showWorkbench = action == Action::ShowLogs;
    clearFeedback();
    if (showWorkbench) window_->hide();
    auto result = present(action, target, instance);
    if (!self || ticket != presentation_) return;
    if (result.hasValue()) {
        if (showWorkbench) resetPresentation();
    } else {
        showFailure(result.error(), [this, action, target, instance] { presentWorkspaceAction(action, target, instance); });
        if (self && ticket == presentation_) showWindow();
    }
}
void ExtensionDialog::dispatch(Action action)
{
    if (packageActionsBusy(action) || !offers(action)) return;
    switch (action) {
    case Action::Install:
        clearFeedback();
        choosePackage(item_->id);
        return;
    case Action::Update: {
        if (selectedUpdate()) return;
        const auto id = item_->id;
        const auto ticket = presentation_;
        const QPointer<ExtensionDialog> self(this);
        if (retry_) {
            // Preserve failure feedback during background refreshes, then re-read on retry.
            clearFeedback();
            reloadItem(id);
            if (!self || ticket != presentation_ || packageActionsBusy(action) || !offers(action)) return;
        }
        const auto installed = *item_;
        const auto candidate = availablePackageUpdate(installed);
        if (!self || ticket != presentation_ || packageActionsBusy(action) || selectedUpdate()) return;
        if (candidate) {
            startPackageUpdate(installed, *candidate, false);
            return;
        }
        showFailure(makeError(ErrorCode::ConfigConflict, plugin_runtime::desktopText("extensions.updateUnavailable").toStdString()), {});
        return;
    }
    case Action::Uninstall:
    case Action::UninstallAndRemoveWorkspaceConfig:
    case Action::UninstallAndDeleteData: {
        if (!allowsRemoval(action)) return;
        clearFeedback();
        removal_ = RemovalReview{item_->id, item_->packageHash, action};
        const QPointer<ExtensionDialog> self(this);
        const auto ticket = presentation_;
        render();
        if (self && ticket == presentation_) cancel_->setFocus();
        return;
    }
    case Action::Configure:
        openInstanceAction(action, instanceKey_);
        return;
    case Action::AddInstance:
    case Action::ShowLogs:
        presentWorkspaceAction(action, item_->pluginId, {});
        return;
    case Action::Enable:
    case Action::Disable:
    case Action::Recreate:
    case Action::Recover:
        submit(action, item_->id, {}, item_->packageHash);
        return;
    default: submit(action, item_->id, {}, {}); return;
    }
}
void ExtensionDialog::submit(Action action, const QString& id, const QString& path, const QString& digest)
{
    if (applying_ || reading_) return;
    const auto target = id, archive = path, reviewed = digest;
    const auto* preview = action == Action::Install && preview_ ? &*preview_ : nullptr;
    const auto install = preview ? std::optional{*preview} : std::nullopt;
    const auto repeat = install ? repeatPreview_ : std::function<void()>{};
    const auto lease = install ? install->download : std::shared_ptr<void>{};
    const auto folder = install && organize_ && organize_->isChecked() ? newApplications() : QMap<QString, QString>{};
    const bool clearingWorkspaceSettings = action == Action::UninstallAndRemoveWorkspaceConfig;
    const bool deletingPluginData = action == Action::UninstallAndDeleteData;
    const bool removingPackage = isRemovalAction(action);
    const bool removingActiveLanguage = action == Action::Uninstall && item_ &&
        item_->kind == ExtensionKind::Language && item_->current;
    const bool removingWorkspaceReference = action == Action::Uninstall &&
        extensionRemovesWorkspaceReference(item_ ? &*item_ : nullptr);
    const auto ticket = presentation_;
    retry_ = {};
    applying_ = true;
    message_ = plugin_runtime::desktopText("extensions.applyingChanges");
    QPointer<ExtensionDialog> self(this);
    const auto host = controls_;
    const auto scheduler = scheduler_;
    render();
    if (!self) return;
    const auto task = install && host->installReviewed ? host->installReviewed(*install) :
                                                        host->apply(action, target, archive, reviewed);
    task.thenOn(scheduler,
        [self, ticket, action, target, archive, reviewed, repeat, lease, folder,
         clearingWorkspaceSettings, deletingPluginData, removingPackage, removingActiveLanguage,
         removingWorkspaceReference](const Result<void>& result) {
            (void)lease;
            if (!self) return;
            // 事务恢复和外部变更都可能改变目录。统一按宿主快照刷新。
            const auto changed = self->changed_;
            changed();
            if (!self) return;
            self->applying_ = false;
            if (ticket != self->presentation_) {
                if (!self->window_->isVisible()) return;
                if (!self->reading_ && !self->preview_ && !self->removal_ && self->item_)
                    self->reloadItem(self->item_->id);
                else self->render();
                return;
            }
            if (!result.hasValue()) {
                const bool workspaceAction = action == Action::Enable || action == Action::Disable ||
                                             action == Action::Recreate || action == Action::Recover;
                if ((removingPackage || workspaceAction) && result.error().code == ErrorCode::ConfigConflict) {
                    self->removal_.reset();
                    self->message_ = QString::fromStdString(result.error().message);
                    self->reloadItem(target);
                    if (self && ticket == self->presentation_ && !self->window_->isVisible()) self->showWindow();
                    return;
                }
                if (action == Action::Install) {
                    self->showFailure(result.error(), repeat);
                    return;
                }
                if (self->removal_)
                    self->showFailure(result.error(), {});
                else
                    self->showFailure(result.error(), [self, action, target, archive, reviewed] {
                        if (self) self->submit(action, target, archive, reviewed);
                    });
                if (self && ticket == self->presentation_ && !self->window_->isVisible()) self->showWindow();
                return;
            }
            self->preview_.reset();
            self->repeatPreview_ = {};
            self->removal_.reset();
            self->message_ = removingWorkspaceReference ? plugin_runtime::desktopText("extensions.workspaceReferenceRemoved")
                : removingActiveLanguage ? productText("extensions.languageRemovedRestart")
                : deletingPluginData ? plugin_runtime::desktopText("extensions.extensionUninstalledAndPluginDataDeleted")
                : clearingWorkspaceSettings ? plugin_runtime::desktopText("extensions.extensionUninstalledAndWorkspaceSettingsCleared")
                : removingPackage ? plugin_runtime::desktopText("extensions.extensionUninstalled")
                                  : QString{};
            self->reloadItem(target, !removingPackage && !removingWorkspaceReference);
            if (self && ticket == self->presentation_ && folder.size() >= 2 && self->organizeInstalled)
                self->organizeInstalled(folder);
        });
}
}
