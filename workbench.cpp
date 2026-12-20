/** @file workbench.cpp
 * @brief 以 Ela 原生控件实现 VS Code 分区中的命令中心、菜单、设置与有界稳定键导航。
 */
#include "workbench_p.hpp"
#include "workbench_styled_controls_p.hpp"
#include "about_dialog_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "workbench_status_p.hpp"
#include "workbench_titlebar_p.hpp"
#include "workbench_updates_p.hpp"
#include "panel_p.hpp"

#include "appearance_p.hpp"
#include "focus_appearance_p.hpp"
#include "home_p.hpp"
#include "preferences_p.hpp"
#include "settings_page_p.hpp"
#include "extension_dialog_p.hpp"
#include <ElaApplication.h>
#include <ElaPushButton.h>
#include <ElaComboBox.h>
#include <ElaMenu.h>
#include <ElaNavigationBar.h>
#include <ElaSpinBox.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>
#include <ElaToolButton.h>
#include <ElaWindow.h>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDebug>
#include <QEvent>
#include <QHBoxLayout>
#include <QHash>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPropertyAnimation>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace plugin_runtime::ui::detail {
namespace {
void bindToolTipTheme(ElaWindow* window)
{
    const auto name = [](ElaThemeType::ThemeMode mode) {
        return mode == ElaThemeType::Dark ? QStringLiteral("dark") : QStringLiteral("light");
    };
    // Qt keeps the widget passed to showText() as a logical stylesheet parent on Windows.
    // Install both rules once so changing themes doesn't repolish the workbench's content.
    auto style = window->styleSheet();
    for (const auto mode : {ElaThemeType::Light, ElaThemeType::Dark}) {
        style += QStringLiteral("[PluginRuntimeToolTipTheme=\"%1\"] QToolTip{background-color:%2;color:%3;"
                                "border:1px solid %4;border-radius:4px;}")
            .arg(name(mode), eTheme->getThemeColor(mode, ElaThemeType::PopupBase).name(),
                 eTheme->getThemeColor(mode, ElaThemeType::BasicText).name(),
                 eTheme->getThemeColor(mode, ElaThemeType::PopupBorder).name());
    }
    window->setProperty("PluginRuntimeToolTipTheme", name(eTheme->getThemeMode()));
    window->setStyleSheet(style);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, window, [window, name](ElaThemeType::ThemeMode mode) {
        window->setProperty("PluginRuntimeToolTipTheme", name(mode));
        if (!QToolTip::isVisible()) return;
        for (auto* top : QApplication::topLevelWidgets()) {
            if (!top->isVisible() || top->windowType() != Qt::ToolTip ||
                top->objectName() != QLatin1String("qtooltip_label")) continue;
            // Qt 5.15 stores the logical stylesheet parent separately for desktop-owned tips.
            for (auto* source = top->property("_q_stylesheet_parent").value<QWidget*>();
                 source; source = source->parentWidget()) {
                if (source == window) {
                    top->setStyleSheet(top->styleSheet());
                    break;
                }
            }
        }
    });
}

// QTabWidget calculates the corner position from sizeHint(), including while
// secondary actions are hidden. Keep its size and hit targets in agreement.
class PanelTools final : public QWidget {
public:
    using QWidget::QWidget;
    QSize sizeHint() const override { return QSize(92,32); }
    QSize minimumSizeHint() const override { return sizeHint(); }
};

class ManageButton final : public ElaToolButton {
public:
    using ElaToolButton::ElaToolButton;
protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            event->accept();
            if (!event->isAutoRepeat()) click();
            return;
        }
        ElaToolButton::keyPressEvent(event);
    }
};

void installManageButton(ElaNavigationBar* navigation, ElaMenu* menu)
{
    auto footer = new QWidget(navigation);
    footer->setObjectName("PluginRuntimeActivityFooter");
    auto layout = new QHBoxLayout(footer);
    layout->setContentsMargins(0, 3, 0, 3);
    auto button = new ManageButton(footer);
    button->setObjectName("PluginRuntimeActivityManage");
    button->setAccessibleName(plugin_runtime::desktopText("workbench.manage"));
    button->setToolTip(button->accessibleName());
    button->setElaIcon(ElaIconType::GearComplex);
    // Match ElaNavigationStyle's icon column, row height and corner radius.
    button->setFixedSize(40, 38);
    button->setBorderRadius(5);
    const auto matchNavigationIcon = [button] {
        // Navigation uses the application font plus 4 px. ElaToolButton paints the glyph at 75% of its icon size.
        const int glyphSize = eApp->getFontPixelSize() + 4;
        const int iconSize = (4 * glyphSize + 2) / 3;
        button->setIconSize(QSize(iconSize, iconSize));
    };
    matchNavigationIcon();
    QObject::connect(eApp, &ElaApplication::pFontPixelSizeChanged, button, matchNavigationIcon);
    button->setFocusPolicy(Qt::StrongFocus);
    layout->addWidget(button, 0, Qt::AlignLeft);
    menu->setMenuItemHeight(27);
    QObject::connect(button, &QToolButton::clicked, menu, [button, menu] {
        menu->popup(button->mapToGlobal(QPoint(button->width(), button->height() - menu->sizeHint().height())));
    });
    QObject::connect(menu, &QMenu::aboutToShow, button, [button] { button->setIsSelected(true); button->update(); });
    QObject::connect(menu, &QMenu::aboutToHide, button, [button] { button->setIsSelected(false); button->update(); });
    navigation->setFooterWidget(footer);
}

/** @brief 面板也可由输出、问题定位和设置打开，菜单跟随其实际状态。 */
class PanelActionVisibility final : public QObject {
public:
    PanelActionVisibility(QWidget* panel, QAction* action) : QObject(action), action_(action)
    {
        action->setChecked(!panel->isHidden());
        panel->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide)
            action_->setChecked(!static_cast<QWidget*>(watched)->isHidden());
        return false;
    }

private:
    QAction* action_;
};

class ExtensionRefreshAppearance final : public QObject {
public:
    ExtensionRefreshAppearance(ElaToolButton* button, QAction* action, ElaWindow* window)
        : QObject(button), button_(button), action_(action), window_(window)
    {
        button_->setAccessibleName(action->text());
        button_->setToolTip(action->text());
        // Qt 绑定时立即检查动态属性，因此先建立初值。
        button_->setProperty("ElaIconRotate", 0);
        rotation_.setTargetObject(button_);
        rotation_.setPropertyName("ElaIconRotate");
        rotation_.setStartValue(0);
        rotation_.setEndValue(360);
        rotation_.setDuration(850);
        rotation_.setLoopCount(-1);
        connect(&rotation_, &QVariantAnimation::valueChanged, this, [this] { button_->update(); });
        connect(action, &QAction::changed, this, &ExtensionRefreshAppearance::sync);
        connect(action, &QObject::destroyed, this, &ExtensionRefreshAppearance::close);
        connect(button_, &QToolButton::clicked, action, &QAction::trigger);
        button_->installEventFilter(this);
        window_->installEventFilter(this);
        sync();
        button_->show();
    }

    void close()
    {
        action_.clear();
        sync();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if ((watched == button_ && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) ||
            (watched == window_ && event->type() == QEvent::DynamicPropertyChange &&
             static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "PluginRuntimeReducedMotion"))
            updateRotation();
        return false;
    }

private:
    void sync()
    {
        button_->setEnabled(action_ && action_->isEnabled());
        updateRotation();
    }

    void updateRotation()
    {
        const bool checking = action_ && !action_->isEnabled();
        if (checking && button_->isVisible() && window_ && !window_->property("PluginRuntimeReducedMotion").toBool()) {
            if (rotation_.state() != QAbstractAnimation::Running) rotation_.start();
            return;
        }
        rotation_.stop();
        button_->setProperty("ElaIconRotate", 0);
        button_->update();
    }

    ElaToolButton* button_;
    QPointer<QAction> action_;
    QPointer<ElaWindow> window_;
    QPropertyAnimation rotation_;
};
} // namespace

/** @brief 搜索及历史只保存宿主 key/文本，不保留插件 QWidget 或页面工厂。 */
struct WorkbenchControl : std::enable_shared_from_this<WorkbenchControl> {
    struct Entry {
        QString key, title, category, plugin;
        std::function<bool()> presentation;
        bool presentable() const { return !presentation || presentation(); }
    };
    /** @brief 单次重放标记只消费对应目标，嵌套的其他导航仍可形成新分支。 */
    struct Replay {
        QString key;
        std::size_t index;
    };
    QPointer<ElaWindow> window;
    QPointer<QTabBar> tabs;
    QPointer<QTabWidget> panel;
    QPointer<QPlainTextEdit> output;
    std::shared_ptr<OutputControl> logs;
    QPointer<QWidget> quickAccess;
    QPointer<QToolButton> quickOpen;
    QPointer<QAction> backAction, forwardAction;
    QPointer<QAction> addPluginAction, configurationFileAction, modulesAction;
    QPointer<ElaMenuBar> menuBar;
    QPointer<ElaMenu> fileMenu, viewMenu, helpMenu, manageMenu;
    QPointer<WorkbenchUpdates> updates;
    QPointer<WorkbenchGitHubAccount> gitHubAccount;
    QPointer<ExtensionRefreshAppearance> extensionRefresh;
    QPointer<QWidget> settings;
    QPointer<AboutDialog> about;
    QPointer<WorkbenchStatusBar> status;
    QPointer<QTimer> homeTimer;
    QPointer<WorkbenchPreferences> preferences;
    QPointer<ElaMenu> tabContextMenu;
    std::uint64_t tabMenuGeneration = 0;
    std::uint64_t nextTabVersion = 0;
    QHash<QString, std::uint64_t> tabVersions;
    /** @brief 每次重开页签都有新代次，旧菜单不能操作重开的同名视图。 */
    struct TabReference {
        QString key;
        std::uint64_t version;
    };
    std::vector<QPointer<QAction>> actions;
    std::vector<Entry> entries;
    std::vector<QString> history;
    std::size_t cursor = 0;
    std::optional<Replay> replay;
    QString homeKey, managementKey, current;
    WorkbenchActions callbacks;
    bool open = true;
    bool refreshingHome = false;
    /** @brief 拷贝访问桥后再调用，允许操作过程中重入关闭并清空原回调。 */
    void withWindowAccess(const std::function<void()>& operation)
    {
        if (!open || !callbacks.withWindowAccess)
            return;
        auto access = callbacks.withWindowAccess;
        access(operation);
    }
    /** @brief 已关闭或已撤销的键都不能再通过搜索/历史进入。 */
    bool contains(const QString& key) const
    {
        return std::any_of(entries.begin(), entries.end(),
                           [&](const Entry& item) { return item.key == key && item.presentable(); });
    }
    std::vector<QuickAccessPage> pageChoices() const
    {
        std::vector<QuickAccessPage> pages;
        QSet<QString> included;
        const auto add = [&](const Entry& page) {
            if (!included.contains(page.key) && page.presentable()) {
                included.insert(page.key);
                pages.push_back({page.key, page.title, page.category});
            }
        };
        const auto addKey = [&](const QString& key) {
            const auto found = std::find_if(entries.begin(), entries.end(),
                [&](const Entry& page) { return page.key == key; });
            if (found != entries.end()) add(*found);
        };
        addKey(current);
        for (auto recent = history.rbegin(); recent != history.rend(); ++recent) addKey(*recent);
        for (const auto& page : entries) add(page);
        return pages;
    }
    /** @brief 不在回调返回后借用其闭包，允许 Shell 关闭时清空动作。 */
    void navigate(const QString& key, bool rememberPlugin = true)
    {
        if (!open)
            return;
        if (key.isEmpty()) {
            if (callbacks.empty) {
                auto empty = callbacks.empty;
                empty();
            }
            return;
        }
        if (!contains(key) || !callbacks.navigate)
            return;
        auto callback = callbacks.navigate;
        callback(key, rememberPlugin);
    }
    /** @brief 历史保留稳定 key，跳过已经不允许呈现的记录。 */
    std::optional<std::size_t> historyTarget(int direction) const
    {
        if (history.empty() || (direction > 0 && current.isEmpty()))
            return {};
        auto at = static_cast<std::ptrdiff_t>(cursor);
        if (direction > 0 || !current.isEmpty())
            at += direction;
        while (at >= 0 && static_cast<std::size_t>(at) < history.size()) {
            if (contains(history[static_cast<std::size_t>(at)]))
                return static_cast<std::size_t>(at);
            at += direction;
        }
        return {};
    }
    /** @brief UI 状态由同一个可进入历史目标决定，未激活按钮不会接受快捷键。 */
    void updateHistory()
    {
        const bool canBack = open && historyTarget(-1).has_value();
        const bool canForward = open && historyTarget(1).has_value();
        if (backAction)
            backAction->setEnabled(canBack);
        if (forwardAction)
            forwardAction->setEnabled(canForward);
    }
    /** @brief 稳定键重放不经过全局 Ela 撤销域，因此不同窗口的历史互不影响。 */
    void traverse(int direction)
    {
        if (!open)
            return;
        const auto target = historyTarget(direction);
        if (!target)
            return;
        const auto index = *target;
        const auto key = history[index];
        replay = Replay{key, index};
        navigate(key);
        if (replay && replay->key == key)
            replay.reset();
    }
    /** @brief 只记录有效页面；空画布不是页面，回退可恢复最近关闭的视图。 */
    void record(const QString& key)
    {
        current = key;
        if (replay && replay->key == key && replay->index < history.size() && history[replay->index] == key) {
            cursor = replay->index;
            replay.reset();
        } else if (history.empty() || history[cursor] != key) {
            if (!history.empty())
                history.resize(cursor + 1);
            history.push_back(key);
            if (history.size() > 128)
                history.erase(history.begin());
            cursor = history.size() - 1;
        }
        updateHistory();
        if (quickAccess) refreshQuickAccessPages(quickAccess);
    }
    /** @brief 卡片动态合并管理快照与尚未绑定 Kernel 的贡献，每个插件实例显示一张。 */
    void refreshHome()
    {
        if (!open || refreshingHome)
            return;
        auto self = shared_from_this();
        withWindowAccess([self] {
            if (!self->open || self->refreshingHome)
                return;
            QScopedValueRollback<bool> refreshing(self->refreshingHome, true);
            self->refreshHomeWithinAccess();
        });
    }
    /** @brief 晚绑定直接刷新动作可用性，无需读取工作区配置或插件目录。 */
    void refreshHostActions()
    {
        const auto refresh = [this](QPointer<QAction> action, std::function<bool()> available) {
            if (!open || !action) return;
            const bool enabled = available && available();
            if (open && action) action->setEnabled(enabled);
        };
        refresh(configurationFileAction, callbacks.hasConfigurationFile);
        refresh(modulesAction, callbacks.hasModules);
    }
    /** @brief 仅在窗口访问屏障内合并快照并写入卡片；嵌套刷新由外层本次更新收敛。 */
    void refreshHomeWithinAccess()
    {
        if (!open || !window)
            return;
        auto page = dynamic_cast<HomePage*>(window->findChild<QWidget*>("PluginRuntimeWelcomePage"));
        if (!page)
            return;
        refreshHostActions();
        if (!open)
            return;
        // 配置回调可能关闭外壳或撤销页面；仅在它返回后读取当前页面目录。
        const auto readCatalogue = callbacks.plugins;
        auto catalogue = readCatalogue ? readCatalogue() : HomeCatalogue{};
        if (!open || !window)
            return;
        if (addPluginAction)
            addPluginAction->setEnabled(catalogue.canAddPlugin);
        if (!open || !window)
            return;
        auto& plugins = catalogue.plugins;
        QSet<QString> ids;
        for (const auto& plugin : plugins)
            ids.insert(plugin.id);
        for (const auto& entry : entries) {
            if (!catalogue.allowFallback || !entry.presentable() || entry.plugin.isEmpty() ||
                ids.contains(entry.plugin) || catalogue.hidden.contains(entry.plugin))
                continue;
            ids.insert(entry.plugin);
            HomePlugin value{entry.plugin, entry.title, plugin_runtime::desktopText("workbench.interfaceReady")};
            value.enabled = true;
            // A contributed page alone does not provide a lifecycle snapshot.
            value.canInspect = false;
            plugins.push_back(std::move(value));
        }
        page->setPlugins(plugins, callbacks.power, callbacks.withWindowAccess, callbacks.managePlugin);
    }
    /** @brief 关闭页签仅关闭视图；再次从左侧打开时复用原页面和业务状态。 */
    void closeTab(int index)
    {
        if (!open || !tabs || index < 0 || index >= tabs->count())
            return;
        const auto key = tabs->tabData(index).toString();
        if (key == current) {
            std::vector<QString> alternatives;
            for (int i = index - 1; i >= 0; --i)
                alternatives.push_back(tabs->tabData(i).toString());
            for (int i = index + 1; i < tabs->count(); ++i)
                alternatives.push_back(tabs->tabData(i).toString());
            for (const auto& candidate : alternatives) {
                navigate(candidate, false);
                if (!open)
                    return;
                if (current != key)
                    break;
            }
            if (current == key)
                navigate({});
            if (current == key)
                return;
        }
        if (!open || !tabs)
            return;
        QSignalBlocker blocked(tabs);
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->tabData(i).toString() == key) {
                tabs->removeTab(i);
                tabVersions.remove(key);
                break;
            }
    }
    /** @brief 按稳定键查找当前页签；菜单打开后行号可能因撤销而变化。 */
    int tabIndex(const QString& key) const
    {
        if (tabs)
            for (int index = 0; index < tabs->count(); ++index)
                if (tabs->tabData(index).toString() == key)
                    return index;
        return -1;
    }
    /** @brief 菜单只保存打开时的键快照，新插入或重新创建的页面不受旧菜单影响。 */
    void showTabMenu(int index, const QPoint& globalPosition)
    {
        if (!open || !tabs || index < 0 || index >= tabs->count())
            return;
        if (tabContextMenu)
            tabContextMenu->close();
        const auto generation = ++tabMenuGeneration;
        const auto anchorKey = tabs->tabData(index).toString();
        const TabReference anchor{anchorKey, tabVersions.value(anchorKey)};
        std::vector<TabReference> all, others, right;
        for (int row = 0; row < tabs->count(); ++row) {
            const auto key = tabs->tabData(row).toString();
            const TabReference reference{key, tabVersions.value(key)};
            all.push_back(reference);
            if (row != index)
                others.push_back(reference);
            if (row > index)
                right.push_back(reference);
        }
        auto menu = new ElaMenu(window);
        tabContextMenu = menu;
        menu->setObjectName("PluginRuntimeTabContextMenu");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const auto add = [&](const QString& text, const char* name, std::vector<TabReference> keys, bool keepAnchor) {
            auto item = menu->addAction(text);
            item->setObjectName(QString::fromLatin1(name));
            item->setEnabled(!keys.empty());
            std::weak_ptr<WorkbenchControl> weak = shared_from_this();
            QObject::connect(
                item, &QAction::triggered, window, [weak, anchor, keys = std::move(keys), keepAnchor, generation] {
                    if (auto self = weak.lock(); self && self->open && self->tabMenuGeneration == generation)
                        self->withWindowAccess([self, anchor, keys, keepAnchor] {
                            if (self->tabVersions.value(anchor.key) != anchor.version || self->tabIndex(anchor.key) < 0)
                                return;
                            if (keepAnchor) {
                                self->navigate(anchor.key, false);
                                if (!self->open || self->current != anchor.key)
                                    return;
                            }
                            for (auto it = keys.rbegin(); it != keys.rend() && self->open; ++it) {
                                if (self->tabVersions.value(it->key) != it->version)
                                    continue;
                                const auto row = self->tabIndex(it->key);
                                if (row >= 0)
                                    self->closeTab(row);
                            }
                        });
                });
        };
        add(plugin_runtime::desktopText("workbench.closeTab"), "PluginRuntimeTabClose", {anchor}, false);
        menu->addSeparator();
        add(plugin_runtime::desktopText("workbench.closeOtherTabs"), "PluginRuntimeTabCloseOthers", std::move(others), true);
        add(plugin_runtime::desktopText("workbench.closeTabsToTheRight"), "PluginRuntimeTabCloseRight", std::move(right), false);
        add(plugin_runtime::desktopText("workbench.closeAllTabs"), "PluginRuntimeTabCloseAll", std::move(all), false);
        menu->popup(globalPosition);
    }
    /** @brief 菜单命令和快捷键使用同一个开放门禁；根窗口自动销毁 QAction。 */
    QAction* action(ElaMenu* menu, const QString& text, const char* name, const QKeySequence& shortcut,
                    std::function<void(WorkbenchControl&)> callback)
    {
        auto item = menu->addAction(text);
        item->setObjectName(QString::fromLatin1(name));
        item->setShortcut(shortcut);
        if (!shortcut.isEmpty())
            window->addAction(item);
        actions.emplace_back(item);
        std::weak_ptr<WorkbenchControl> weak = shared_from_this();
        QObject::connect(item, &QAction::triggered, window, [weak, callback = std::move(callback)] {
            if (auto self = weak.lock(); self && self->open)
                self->withWindowAccess([self, callback] {
                    if (self->open)
                        callback(*self);
                });
        });
        return item;
    }
    /** @brief 设置页复用 Example 的下拉框、开关和分区卡片，各项均连接真实工作台状态。 */
    void createSettings()
    {
        std::weak_ptr<WorkbenchControl> weak = shared_from_this();
        settings = createSettingsPage(window, panel, preferences, [weak](const std::function<void()>& operation) {
            if (auto self = weak.lock()) self->withWindowAccess(operation);
        });
    }

};

std::shared_ptr<WorkbenchControl> createWorkbench(ElaWindow* window, ElaNavigationBar* activityBar,
                                                  QTabBar* tabs, QTabWidget* panel,
                                                  QPlainTextEdit* output, QWidget* quickAccess,
                                                  const QString& homeKey, const QString& managementKey,
                                                  WorkbenchActions callbacks, const QString& preferencesFile,
                                                  std::shared_ptr<OutputControl> logs)
{
    auto self = std::make_shared<WorkbenchControl>();
    self->window = window;
    self->tabs = tabs;
    self->panel = panel;
    self->output = output;
    self->logs = std::move(logs);
    self->quickAccess = quickAccess;
    self->homeKey = homeKey;
    self->managementKey = managementKey;
    self->callbacks = std::move(callbacks);
    self->preferences = new WorkbenchPreferences(window, panel, preferencesFile);
    bindToolTipTheme(window);
    new WorkbenchFocusAppearance(window);
    std::weak_ptr<WorkbenchControl> weak = self;
    self->preferences->setFileGuard([weak](const std::function<void()>& operation) {
        if (auto state = weak.lock(); state && state->open)
            state->withWindowAccess(operation);
    });
    auto bar = createWorkbenchMenuBar(window);
    self->menuBar = bar;
    bar->setObjectName("PluginRuntimeMenuBar");
    bar->setFixedHeight(30);
    auto file = bar->addMenu(plugin_runtime::desktopText("workbench.file"));
    auto view = bar->addMenu(plugin_runtime::desktopText("workbench.view"));
    auto go = bar->addMenu(plugin_runtime::desktopText("workbench.go"));
    auto help = bar->addMenu(plugin_runtime::desktopText("workbench.help"));
    self->fileMenu = file;
    self->viewMenu = view;
    self->helpMenu = help;
    auto manage = new ElaMenu(window);
    manage->setObjectName("PluginRuntimeActivityManageMenu");
    self->manageMenu = manage;
    installManageButton(activityBar, manage);
    auto back = new ElaToolButton(window);
    back->setObjectName("PluginRuntimeNavigateBack");
    back->setElaIcon(ElaIconType::ArrowLeft);
    back->setToolTip(plugin_runtime::desktopText("workbench.goBackAlt"));
    back->setAccessibleName(plugin_runtime::desktopText("workbench.goBack"));
    auto forward = new ElaToolButton(window);
    forward->setObjectName("PluginRuntimeNavigateForward");
    forward->setElaIcon(ElaIconType::ArrowRight);
    forward->setToolTip(plugin_runtime::desktopText("workbench.goForwardAlt"));
    forward->setAccessibleName(plugin_runtime::desktopText("workbench.goForward"));
    auto quickOpen = new ElaToolButton(window);
    self->quickOpen = quickOpen;
    quickOpen->setObjectName("PluginRuntimeCommandCenterButton");
    quickOpen->setElaIcon(ElaIconType::MagnifyingGlass);
    quickOpen->setIsTransparent(false);
    quickOpen->setProperty("ElaTranslucentFill", true);
    quickOpen->setBorderRadius(5);
    quickOpen->setText(plugin_runtime::desktopText("workbench.quickOpen"));
    quickOpen->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    quickOpen->setAccessibleName(plugin_runtime::desktopText("workbench.quickOpen"));
    quickOpen->setToolTip(plugin_runtime::desktopText("workbench.searchPagesCtrlPShowCommandsCtrl"));
    auto navigation = new ElaToolButton(window);
    navigation->setObjectName("PluginRuntimeTitleNavigation");
    navigation->setElaIcon(ElaIconType::Sidebar);
    auto togglePanel = new ElaToolButton(window);
    togglePanel->setObjectName("PluginRuntimeTogglePanel");
    togglePanel->setElaIcon(ElaIconType::RectangleList);
    configureQuickAccessPages(quickAccess, [weak] {
        auto control = weak.lock();
        return control && control->open ? control->pageChoices() : std::vector<QuickAccessPage>{};
    }, [weak](const QString& key) {
        if (auto control = weak.lock())
            control->withWindowAccess([control, key] { control->navigate(key); });
    });
    tabs->setTabsClosable(true);
    tabs->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(tabs, &QWidget::customContextMenuRequested, window, [weak](const QPoint& position) {
        if (auto self = weak.lock(); self && self->open)
            self->withWindowAccess([self, position] {
                self->showTabMenu(self->tabs->tabAt(position), self->tabs->mapToGlobal(position));
            });
    });
    QObject::connect(tabs, &QTabBar::tabCloseRequested, window, [weak](int index) {
        if (auto control = weak.lock())
            control->closeTab(index);
    });
    self->action(file, plugin_runtime::desktopText("workbench.closeCurrentTab"), "PluginRuntimeCloseView", QKeySequence("Ctrl+W"),
                 [](WorkbenchControl& state) {
                     if (state.tabs)
                         state.closeTab(state.tabs->currentIndex());
                 });
    const auto openSettings = [](WorkbenchControl& state, const char* group = nullptr) {
        if (!state.settings) return;
        const auto key = state.settings->property("ElaPageKey").toString();
        state.navigate(key);
        if (group && state.open && state.current == key && state.settings)
            static_cast<SettingsPage*>(state.settings.data())->showGroup(group);
    };
    manage->addAction(self->action(file, plugin_runtime::desktopText("settings.title"), "PluginRuntimeOpenSettings", QKeySequence("Ctrl+,"),
                                   [openSettings](WorkbenchControl& state) { openSettings(state); }));
    manage->addAction(self->action(file, plugin_runtime::desktopText("settings.openJson"), "PluginRuntimeOpenUserSettingsJson", {},
                                   [](WorkbenchControl& state) {
                                       if (state.preferences) state.preferences->openFile();
                                   }));
    self->action(manage, plugin_runtime::desktopText("settings.keyboardShortcuts"), "PluginRuntimeOpenKeyboardShortcuts", {},
                 [openSettings](WorkbenchControl& state) { openSettings(state, "PluginRuntimeSettingsShortcutsSection"); });
    self->action(manage, plugin_runtime::desktopText("settings.appearance"), "PluginRuntimeOpenAppearance", {},
                 [openSettings](WorkbenchControl& state) { openSettings(state, "PluginRuntimeSettingsAppearanceSection"); });
    file->addSeparator();
    self->action(file, plugin_runtime::desktopText("workbench.closeWindow"), "PluginRuntimeCloseWindow", {}, [](WorkbenchControl& state) {
        if (state.window)
            state.window->close();
    });
    auto toggleNavigation = self->action(view, plugin_runtime::desktopText("workbench.togglePluginNavigation"), "PluginRuntimeViewNavigation", QKeySequence("Ctrl+B"),
                 [](WorkbenchControl& state) {
                     if (state.window)
                         state.window->setNavigationBarDisplayMode(state.window->getNavigationBarDisplayMode() ==
                                                                           ElaNavigationType::Maximal
                                                                       ? ElaNavigationType::Compact
                                                                       : ElaNavigationType::Maximal);
                 });
    auto toggleOutput = self->action(view, plugin_runtime::desktopText("workbench.toggleOutputAndProblems"), "PluginRuntimeViewPanel", QKeySequence("Ctrl+J"), [](WorkbenchControl& state) {
        toggleOutputPanel(state.logs);
    });
    toggleOutput->setCheckable(true);
    new PanelActionVisibility(panel, toggleOutput);
    toggleNavigation->setCheckable(true);
    const auto syncNavigation = [window, toggleNavigation] {
        toggleNavigation->setChecked(window->getNavigationBarDisplayMode() == ElaNavigationType::Maximal);
    };
    QObject::connect(window, &ElaWindow::pNavigationBarDisplayModeChanged, toggleNavigation, syncNavigation);
    syncNavigation();
    const auto bindLayoutButton = [](ElaToolButton* button, QAction* action,
                                     const QString& activate, const QString& deactivate) {
        QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
        const auto update = [button, action, activate, deactivate] {
            const auto caption = action->isChecked() ? deactivate : activate;
            button->setAccessibleName(caption);
            button->setToolTip(QStringLiteral("%1（%2）").arg(caption, action->shortcut().toString(QKeySequence::NativeText)));
            button->setIsSelected(action->isChecked());
            button->setEnabled(action->isEnabled());
        };
        QObject::connect(action, &QAction::changed, button, update);
        update();
    };
    bindLayoutButton(navigation, toggleNavigation, plugin_runtime::desktopText("workbench.expandPluginNavigation"), plugin_runtime::desktopText("workbench.collapsePluginNavigation"));
    bindLayoutButton(togglePanel, toggleOutput, plugin_runtime::desktopText("workbench.showOutputAndProblems"), plugin_runtime::desktopText("workbench.hideOutputAndProblems"));
    self->action(view, plugin_runtime::desktopText("workbench.showCommands"), "PluginRuntimeOpenCommands", QKeySequence("Ctrl+Shift+P"),
                 [](WorkbenchControl& state) {
                     showQuickAccess(state.quickAccess, state.quickOpen, QuickAccessMode::Commands);
                 });
    self->action(view, plugin_runtime::desktopText("workbench.output"), "PluginRuntimeOpenOutput", QKeySequence("Ctrl+Shift+U"), [](WorkbenchControl& state) {
        showOutput(state.logs, {}, {}, QApplication::focusWidget());
    });
    self->action(view, plugin_runtime::desktopText("panel.problems"), "PluginRuntimeOpenProblems", QKeySequence("Ctrl+Shift+M"), [](WorkbenchControl& state) {
        showProblems(state.logs, QApplication::focusWidget(), ProblemSeverity::All);
    });
    self->action(view, plugin_runtime::desktopText("workbench.showPreviousRunLog"), "PluginRuntimePreviousOutput", {}, [](WorkbenchControl& state) {
        showPreviousOutput(state.logs, QApplication::focusWidget());
    });
    self->action(view, plugin_runtime::desktopText("workbench.openLogFolder"), "PluginRuntimeOpenLogDirectory", {}, [](WorkbenchControl& state) {
        openOutputDirectory(state.logs);
    });
    self->action(view, plugin_runtime::desktopText("workbench.clearOutput"), "PluginRuntimeClearOutput", {}, [](WorkbenchControl& state) {
        if (state.logs)
            clearOutput(state.logs);
        else if (state.output)
            state.output->clear();
    });
    self->action(view, plugin_runtime::desktopText("workbench.copyAllOutput"), "PluginRuntimeCopyOutput", {}, [](WorkbenchControl& state) {
        if (state.logs)
            QApplication::clipboard()->setText(currentOutputText(state.logs));
        else if (state.output)
            QApplication::clipboard()->setText(state.output->toPlainText());
    });
    view->addSeparator();
    auto stayTop = self->action(view, plugin_runtime::desktopText("workbench.alwaysOnTop"), "PluginRuntimeStayTop", {}, [](WorkbenchControl& state) {
        state.window->setIsStayTop(!state.window->getIsStayTop());
    });
    stayTop->setCheckable(true);
    stayTop->setChecked(window->getIsStayTop());
    QObject::connect(window, &ElaWindow::pIsStayTopChanged, stayTop,
                     [window, stayTop] { stayTop->setChecked(window->getIsStayTop()); });
    self->action(view, plugin_runtime::desktopText("workbench.toggleLightAndDarkTheme"), "PluginRuntimeToggleTheme", {}, [](WorkbenchControl& state) {
        if (state.preferences) state.preferences->setDarkTheme(!state.preferences->darkTheme());
    });
    self->action(view, plugin_runtime::desktopText("workbench.refreshPluginStatus"), "PluginRuntimeRefreshPlugins", QKeySequence("F5"),
                 [](WorkbenchControl& state) {
                     if (state.callbacks.refresh) {
                         auto refresh = state.callbacks.refresh;
                         refresh();
                     }
                 });
    self->backAction = self->action(go, plugin_runtime::desktopText("workbench.goBack"), "PluginRuntimeMenuBack", QKeySequence("Alt+Left"),
                                    [](WorkbenchControl& state) { state.traverse(-1); });
    self->forwardAction = self->action(go, plugin_runtime::desktopText("workbench.goForward"), "PluginRuntimeMenuForward", QKeySequence("Alt+Right"),
                                       [](WorkbenchControl& state) { state.traverse(1); });
    auto openPages = self->action(go, plugin_runtime::desktopText("workbench.searchPages"), "PluginRuntimeQuickOpen", QKeySequence("Ctrl+P"),
                 [](WorkbenchControl& state) {
                      showQuickAccess(state.quickAccess, state.quickOpen, QuickAccessMode::Pages);
                 });
    QObject::connect(quickOpen, &QToolButton::clicked, openPages, &QAction::trigger);
    const auto bindHistory = [](QToolButton* button, QAction* action) {
        QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
        QObject::connect(action, &QAction::changed, button, [button, action] {
            button->setEnabled(action->isEnabled());
        });
    };
    bindHistory(back, self->backAction);
    bindHistory(forward, self->forwardAction);
    installWorkbenchTitlebar(window, bar, back, forward, quickOpen, navigation, togglePanel);
    self->action(go, plugin_runtime::desktopText("workbench.managePlugins"), "PluginRuntimeOpenPlugins", {},
                 [](WorkbenchControl& state) {
                     if (state.callbacks.navigate)
                         state.callbacks.navigate(state.managementKey, false);
                 })
        ->setVisible(false);
    const auto platformAction = [self, file](const QString& text, const char* name, bool add) {
        auto action = self->action(file, text, name, {}, [add](WorkbenchControl& state) {
            const auto callback = add ? state.callbacks.addPlugin : state.callbacks.configurationFile;
            if (!callback)
                return;
            auto result = callback();
            if (!result.hasValue() && state.open && state.logs)
                (void)appendOutput(state.logs, {}, "platform", result.error().message, OutputLevel::Error);
        });
        action->setEnabled(false);
        action->setToolTip(add ? plugin_runtime::desktopText("workbench.addAnInstanceOfARegisteredPlugin")
                               : plugin_runtime::desktopText("workbench.openTheWorkspaceConfigurationEditorProvidedBy"));
        if (add)
            self->addPluginAction = action;
        else
            self->configurationFileAction = action;
    };
    file->addSeparator();
    platformAction(plugin_runtime::desktopText("home.addPluginInstance"), "PluginRuntimeAddPlugin", true);
    platformAction(plugin_runtime::desktopText("workbench.workspaceConfiguration"), "PluginRuntimeConfigurationFile", false);
    self->modulesAction =
        self->action(file, plugin_runtime::desktopText("workbench.manageModules"), "PluginRuntimeOpenModules", {}, [](WorkbenchControl& state) {
            const auto callback = state.callbacks.modules;
            if (!callback)
                return;
            const auto result = callback();
            if (!result.hasValue() && state.open && state.logs)
                (void)appendOutput(state.logs, {}, "platform", result.error().message, OutputLevel::Error);
        });
    self->modulesAction->setEnabled(false);
    self->modulesAction->setToolTip(plugin_runtime::desktopText("workbench.openTheModuleManagerProvidedByThe"));
    self->action(go, plugin_runtime::desktopText("workbench.start"), "PluginRuntimeOpenHome", {},
                 [](WorkbenchControl& state) { state.navigate(state.homeKey); });
    auto notifications =
        self->action(go, plugin_runtime::desktopText("workbench.notificationHistory"), "PluginRuntimeOpenNotifications", {}, [](WorkbenchControl& state) {
            if (!state.open || !state.callbacks.showNotifications)
                return;
            const auto show = state.callbacks.showNotifications;
            const auto result = show();
            if (!result.hasValue() && state.open && state.logs)
                (void)appendOutput(state.logs, {}, "platform", result.error().message, OutputLevel::Error);
        });
    self->action(help, productText("workbench.about"), "PluginRuntimeOpenAbout", {}, [](WorkbenchControl& state) {
        if (!state.about) state.about = new AboutDialog(state.window);
        state.about->bindUpdates(state.updates);
        if (state.open && state.about) state.about->show();
    });
    self->createSettings();
    self->gitHubAccount = new WorkbenchGitHubAccount(window);
    if (auto button = window->findChild<QAbstractButton*>("PluginRuntimeWelcomePlugins")) {
        auto action = self->addPluginAction.data();
        if (action) {
            QObject::connect(button, &QAbstractButton::clicked, action, &QAction::trigger);
            const auto sync = [button, action] {
                button->setEnabled(action->isEnabled());
                button->setToolTip(action->toolTip());
            };
            QObject::connect(action, &QAction::changed, button, sync);
            sync();
        }
    }
    auto panelTools = new PanelTools(panel);
    panelTools->setObjectName("PluginRuntimePanelTools");
    auto toolsLayout = new QHBoxLayout(panelTools);
    toolsLayout->setContentsMargins(0, 0, 4, 0);
    toolsLayout->setSpacing(2);
    toolsLayout->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    for (const auto& entry : {std::make_pair("PluginRuntimeCopyPanelOutput", "PluginRuntimeCopyOutput"),
                              std::make_pair("PluginRuntimeClearPanelOutput", "PluginRuntimeClearOutput")}) {
        auto button = new ElaToolButton(panelTools);
        const bool copy = QString::fromLatin1(entry.first) == "PluginRuntimeCopyPanelOutput";
        button->setObjectName(QString::fromLatin1(entry.first));
        button->setElaIcon(copy ? ElaIconType::Copy : ElaIconType::TrashCan);
        button->setFixedSize(28, 28);
        button->setAccessibleName(copy ? plugin_runtime::desktopText("workbench.copyOutputForThisTarget") : plugin_runtime::desktopText("workbench.clearOutputForThisTarget"));
        button->setToolTip(button->accessibleName());
        toolsLayout->addWidget(button);
        auto action = window->findChild<QAction*>(QString::fromLatin1(entry.second));
        QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
        const auto sync = [weak, button](int) {
            if (auto self = weak.lock(); self && self->open && self->panel)
                self->withWindowAccess([self, button] {
                    button->setVisible(self->panel->currentWidget() == self->output && self->output && self->output->width()>=1080);
                    button->setEnabled(self->open && self->output);
                });
        };
        QObject::connect(panel, &QTabWidget::currentChanged, button, sync);
        sync(panel->currentIndex());
    }
    auto corner = new ElaToolButton(panelTools);
    corner->setObjectName("PluginRuntimeHidePanel");
    corner->setElaIcon(ElaIconType::Xmark);
    corner->setToolTip(plugin_runtime::desktopText("workbench.hidePanelCtrlJ"));
    corner->setAccessibleName(plugin_runtime::desktopText("workbench.hideBottomPanel"));
    corner->setFixedSize(28, 28);
    toolsLayout->addWidget(corner);
    panelTools->setFixedSize(panelTools->sizeHint());
    panel->setCornerWidget(panelTools, Qt::TopRightCorner);
    QObject::connect(corner, &QToolButton::clicked, toggleOutput, &QAction::trigger);
    self->status = static_cast<WorkbenchStatusBar*>(window->statusBar());
    self->status->bindActions(openPages, [weak](ProblemSeverity severity) {
        if (auto state = weak.lock(); state && state->open)
            showProblems(state->logs, QApplication::focusWidget(), severity);
    });
    QObject::connect(self->status->bell(), &QToolButton::clicked, notifications, &QAction::trigger);
    auto timer = new QTimer(window);
    self->homeTimer = timer;
    timer->setInterval(500);
    QObject::connect(timer, &QTimer::timeout, window, [weak] {
        if (auto control = weak.lock())
            control->refreshHome();
    });
    timer->start();
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, window, [weak] {
        if (auto control = weak.lock())
            control->refreshHome();
    });
    self->updateHistory();
    return self;
}

std::vector<QAction*> workbenchCommands(const std::shared_ptr<WorkbenchControl>& control)
{
    return {control->actions.cbegin(), control->actions.cend()};
}

std::vector<QAction*> bindWorkbenchExtensions(const std::shared_ptr<WorkbenchControl>& control, ExtensionDialog* dialog,
    const std::shared_ptr<ExtensionControls>& extensions, std::shared_ptr<qt::QtScheduler> scheduler,
    const std::function<void()>& refresh, PlatformUpdateAccess platformUpdate, GitHubAccountAccess gitHubAccount)
{
    const QPointer<ExtensionDialog> guarded(dialog);
    auto open = control->action(control->viewMenu, plugin_runtime::desktopText("workbench.showExtensions"), "PluginRuntimeOpenExtensions", QKeySequence("Ctrl+Shift+X"),
        [refresh](WorkbenchControl& state) {
            state.navigate(state.homeKey);
            refresh();
            if (state.open && state.window) {
                if (auto home = dynamic_cast<HomePage*>(state.window->findChild<QWidget*>("PluginRuntimeWelcomePage")))
                    home->focusExtensions();
            }
        });
    control->manageMenu->addSeparator();
    control->manageMenu->addAction(open);
    auto install = control->action(control->fileMenu, plugin_runtime::desktopText("workbench.installExtensionFromFile"), "PluginRuntimeInstallExtension", {},
        [guarded](WorkbenchControl& state) {
            if (state.open && guarded) guarded->choosePackage();
        });
    std::vector<QAction*> commands{open, install};
    if (extensions->checkUpdates) {
        auto check = control->action(control->manageMenu, plugin_runtime::desktopText("workbench.checkForUpdates"),
            "PluginRuntimeCheckUpdates", {}, [extensions, scheduler, refresh](WorkbenchControl& state) {
                const QPointer<QAction> action(state.window->findChild<QAction*>("PluginRuntimeCheckUpdates"));
                if (!action || !action->isEnabled()) return;
                action->setEnabled(false);
                if (state.status) state.status->showFeedback(plugin_runtime::desktopText("workbench.checkingExtensionUpdates"), 4000);
                const auto weak = state.weak_from_this();
                extensions->checkUpdates().thenOn(scheduler, [weak, action, extensions, refresh](const Result<void>& result) {
                    const auto self = weak.lock();
                    if (!self || !self->open || !action) return;
                    action->setEnabled(true);
                    refresh();
                    if (!self->open || !self->status) return;
                    const auto failure = [](const ErrorInfo& error) {
                        return plugin_runtime::desktopText("workbench.extensionUpdateCheckFailed")
                            .arg(QString::fromStdString(error.message));
                    };
                    if (!result.hasValue()) {
                        self->status->showFeedback(failure(result.error()), 5000);
                        return;
                    }
                    const auto inventory = extensions->list();
                    if (!self->open || !self->status) return;
                    if (!inventory.hasValue()) {
                        self->status->showFeedback(failure(inventory.error()), 5000);
                        return;
                    }
                    const auto& items = inventory.value();
                    const auto available = std::count_if(items.cbegin(), items.cend(), [](const ExtensionItem& item) {
                        return !item.missing && !item.pending && item.update && !item.update->downloading;
                    });
                    self->status->showFeedback(available
                        ? plugin_runtime::desktopText("workbench.extensionUpdatesAvailable").arg(qlonglong(available))
                        : plugin_runtime::desktopText("workbench.noExtensionUpdatesAvailable"), 5000);
                });
            });
        if (auto button = control->window->findChild<ElaToolButton*>("PluginRuntimeHomeCheckUpdates"))
            control->extensionRefresh = new ExtensionRefreshAppearance(button, check, control->window);
        commands.push_back(check);
    }
    auto platformCheck = new QAction(control->window);
    platformCheck->setObjectName("PluginRuntimeCheckPlatformUpdates");
    auto platformReview = new QAction(productText("workbench.platformUpdate"), control->window);
    platformReview->setObjectName("PluginRuntimeInstallPlatformUpdate");
    const std::weak_ptr<WorkbenchControl> updateOwner = control;
    QObject::connect(platformCheck, &QAction::triggered, control->window, [updateOwner] {
        if (auto state = updateOwner.lock(); state && state->open && state->updates) state->updates->check();
    });
    QObject::connect(platformReview, &QAction::triggered, control->window, [updateOwner] {
        if (auto state = updateOwner.lock(); state && state->open && state->updates) state->updates->activate();
    });
    control->updates = new WorkbenchUpdates(control->window, std::move(scheduler), extensions,
                                            platformCheck, platformReview, std::move(platformUpdate));
    if (control->about) control->about->bindUpdates(control->updates);
    const auto bindInstallButton = [window = control->window](const char* name, QAction* action) {
        if (auto button = window->findChild<QToolButton*>(QString::fromLatin1(name))) {
            button->setEnabled(action->isEnabled());
            QObject::connect(action, &QAction::changed, button, [button, action] {
                button->setEnabled(action->isEnabled());
            });
            QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
        }
    };
    bindInstallButton("PluginRuntimeHomeInstallFromFile", install);
    ElaMenu* installMenu = nullptr;
    if (extensions->findGitHub && extensions->previewGitHub && extensions->installReviewed) {
        auto installOnline = control->action(control->fileMenu, plugin_runtime::desktopText("workbench.installExtensionFromGitHub"),
            "PluginRuntimeInstallExtensionFromGitHub", {}, [guarded](WorkbenchControl& state) {
                if (state.open && guarded) guarded->chooseGitHub();
            });
        bindInstallButton("PluginRuntimeHomeInstallFromGitHub", installOnline);
        installMenu = new ElaMenu(control->window);
        installMenu->setObjectName("PluginRuntimeExtensionInstallMenu");
        installMenu->addAction(install);
        installMenu->addAction(installOnline);
        commands.push_back(installOnline);
    }
    if (auto* page = dynamic_cast<HomePage*>(control->window->findChild<QWidget*>("PluginRuntimeWelcomePage")))
        dialog->organizeInstalled = [home = QPointer<HomePage>(page)](const QMap<QString, QString>& packages) {
            if (home) home->organizeInstalled(packages);
        };
    dialog->categorySelected = [show = QPointer<QAction>(open), window = control->window](const QString& category) {
        if (!show) return;
        show->trigger();
        if (window)
            if (auto home = dynamic_cast<HomePage*>(window->findChild<QWidget*>("PluginRuntimeWelcomePage")))
                home->focusExtensions(category);
    };
    if (auto button = control->window->findChild<QAbstractButton*>("PluginRuntimeHomeInstallExtension")) {
        if (installMenu) {
            QObject::connect(button, &QAbstractButton::clicked, installMenu, [button, installMenu] {
                installMenu->popup(button->mapToGlobal(QPoint(0, button->height())));
            });
        } else {
            QObject::connect(button, &QAbstractButton::clicked, install, &QAction::trigger);
        }
    }
    if (auto refreshAction = control->window->findChild<QAction*>("PluginRuntimeRefreshPlugins"))
        QObject::connect(refreshAction, &QAction::triggered, control->window, refresh);
    auto settings = static_cast<SettingsPage*>(control->settings.data());
    settings->addGroup("PluginRuntimeSettingsDesktopSection", plugin_runtime::desktopText("desktop.desktop"), QStringLiteral("desktop shell"));
    auto desktop = new ActionButton(plugin_runtime::desktopText("workbench.selectDesktop"), settings);
    desktop->setObjectName("PluginRuntimeSettingsChooseDesktop");
    settings->addRow(plugin_runtime::desktopText("workbench.desktopShellOnStartup"), desktop, plugin_runtime::desktopText("workbench.extensionShellDefaultSwitchDesktop"));
    auto menu = new ElaMenu(desktop);
    menu->setObjectName("PluginRuntimeSettingsDesktopMenu");
    desktop->setMenu(menu);
    QObject::connect(menu, &QMenu::aboutToShow, desktop, [menu = QPointer<ElaMenu>(menu), extensions, guarded] {
        const auto host = extensions;
        const auto picker = menu;
        const auto details = guarded;
        const auto items = host->list();
        if (!picker || !details) return;
        picker->clear();
        if (!items.hasValue()) {
            picker->addAction(QString::fromStdString(items.error().message))->setEnabled(false);
            return;
        }
        for (const auto& item : items.value()) {
            if (item.kind != ExtensionKind::Desktop) continue;
            auto action = picker->addAction(item.name);
            action->setData(item.id);
            action->setCheckable(true);
            action->setChecked(item.current);
            QObject::connect(action, &QAction::triggered, picker.data(), [details, id = item.id] {
                if (details) details->openItem(id);
            });
        }
    });
    if (gitHubAccount.status) {
        settings->addGroup("PluginRuntimeSettingsAccountsSection", plugin_runtime::desktopText("githubAccount.accounts"), QStringLiteral("accounts github"));
        auto account = new ActionButton(plugin_runtime::desktopText("githubAccount.manage"), settings);
        account->setObjectName("PluginRuntimeSettingsGitHubAccount");
        settings->addRow(plugin_runtime::desktopText("githubAccount.title"), account, plugin_runtime::desktopText("githubAccount.purpose"));
        control->gitHubAccount->bind(account, std::move(gitHubAccount));
    }
    settings->finish();
    return commands;
}

void refreshWorkbenchUpdates(const std::shared_ptr<WorkbenchControl>& control)
{
    if (control && control->open && control->updates) control->updates->refresh();
}

void resumeWorkbenchUpdatesAfterCloseCancellation(const std::shared_ptr<WorkbenchControl>& control)
{
    if (control && control->open && control->updates) control->updates->resumeAfterCloseCancellation();
}

QWidget* workbenchSettings(const std::shared_ptr<WorkbenchControl>& control)
{
    return control->settings;
}
void registerWorkbenchPage(const std::shared_ptr<WorkbenchControl>& control, const QString& key, const QString& title,
                           const QString& category, const QString& plugin, std::function<bool()> presentation)
{
    if (!control || !control->open || key.isEmpty())
        return;
    if (std::any_of(control->entries.begin(), control->entries.end(),
                    [&](const WorkbenchControl::Entry& item) { return item.key == key; }))
        return;
    control->entries.push_back({key, title, category, plugin, std::move(presentation)});
    control->refreshHome();
    if (control->open && control->quickAccess)
        refreshQuickAccessPages(control->quickAccess);
}

void refreshWorkbenchPresentation(const std::shared_ptr<WorkbenchControl>& control)
{
    if (!control || !control->open)
        return;
    control->withWindowAccess([control] {
        if (!control->open)
            return;
        if (control->quickAccess)
            refreshQuickAccessPages(control->quickAccess);
        if (!control->open)
            return;
        control->refreshHomeWithinAccess();
        if (control->open)
            control->updateHistory();
    });
}

void setWorkbenchHomeExtensions(const std::shared_ptr<WorkbenchControl>& control, std::vector<ExtensionItem> inventory,
                                bool canRestart, QMap<QString, QString> unreadChangelogs,
                                std::function<void(const QString&, const QString&)> showDetails,
                                std::function<Result<void>(const QString&, ExtensionAction)> requestAction,
                                FolderActions folders)
{
    if (!control || !control->open) return;
    control->withWindowAccess([&] {
        if (auto page = dynamic_cast<HomePage*>(control->window->findChild<QWidget*>("PluginRuntimeWelcomePage"))) {
            page->setExtensions(std::move(inventory), canRestart, std::move(unreadChangelogs), std::move(showDetails),
                                std::move(requestAction), std::move(folders));
            control->refreshHome();
        }
    });
}

void refreshWorkbenchHostActions(const std::shared_ptr<WorkbenchControl>& control)
{
    if (!control || !control->open)
        return;
    control->withWindowAccess([control] { control->refreshHostActions(); });
}

void selectWorkbenchPage(const std::shared_ptr<WorkbenchControl>& control, const QString& key)
{
    if (!control || !control->open || !control->tabs || !control->contains(key))
        return;
    control->current = key;
    auto entry = std::find_if(control->entries.begin(), control->entries.end(),
                              [&](const WorkbenchControl::Entry& item) { return item.key == key; });
    const auto title = entry->title;
    {
        QSignalBlocker blocked(control->tabs);
        int index = 0;
        while (index < control->tabs->count() && control->tabs->tabData(index).toString() != key)
            ++index;
        if (index == control->tabs->count()) {
            index = control->tabs->addTab(title);
            control->tabs->setTabData(index, key);
            control->tabVersions.insert(key, ++control->nextTabVersion);
        }
        control->tabs->setCurrentIndex(index);
    }
    control->record(key);
    if (key == control->homeKey)
        control->refreshHome();
    if (control->status) control->status->setPage(title);
}

void selectWorkbenchEmpty(const std::shared_ptr<WorkbenchControl>& control)
{
    if (!control || !control->open)
        return;
    control->current.clear();
    control->updateHistory();
    if (control->quickAccess)
        refreshQuickAccessPages(control->quickAccess);
    if (control->status) control->status->setPage(plugin_runtime::desktopText("workbench.noPageOpen"));
}

void removeWorkbenchPage(const std::shared_ptr<WorkbenchControl>& control, const QString& key)
{
    if (!control)
        return;
    auto entry = std::find_if(control->entries.begin(), control->entries.end(),
                              [&](const WorkbenchControl::Entry& item) { return item.key == key; });
    if (entry == control->entries.end())
        return;
    if (control->open && control->tabs) {
        for (int i = 0; i < control->tabs->count(); ++i)
            if (control->tabs->tabData(i).toString() == key) {
                control->closeTab(i);
                break;
            }
    }
    entry = std::find_if(control->entries.begin(), control->entries.end(),
                         [&](const WorkbenchControl::Entry& item) { return item.key == key; });
    if (entry != control->entries.end())
        control->entries.erase(entry);
    const auto oldCursor = control->cursor;
    std::size_t before = 0;
    for (std::size_t i = 0; i < control->history.size(); ++i)
        if (i < oldCursor && control->history[i] == key)
            ++before;
    control->history.erase(std::remove(control->history.begin(), control->history.end(), key), control->history.end());
    control->cursor = control->history.empty() ? 0 : std::min(oldCursor - before, control->history.size() - 1);
    control->replay.reset();
    if (!control->open)
        return;
    if (control->quickAccess)
        refreshQuickAccessPages(control->quickAccess);
    if (control->current == key)
        control->navigate({});
    control->refreshHome();
    control->updateHistory();
}

void closeWorkbench(const std::shared_ptr<WorkbenchControl>& control)
{
    if (!control || !control->open)
        return;
    control->open = false;
    if (control->extensionRefresh) control->extensionRefresh->close();
    if (control->updates) control->updates->close();
    if (control->gitHubAccount) control->gitHubAccount->close();
    ++control->tabMenuGeneration;
    if (control->tabContextMenu)
        control->tabContextMenu->close();
    if (control->preferences && !control->preferences->close())
        qWarning().noquote() << plugin_runtime::desktopText("workbench.couldNotSaveUserSettingsWorkspaceConfiguration");
    control->callbacks = {};
    control->replay.reset();
    for (const auto& action : control->actions)
        if (action)
            action->setEnabled(false);
    if (control->menuBar)
        control->menuBar->setEnabled(false);
    if (control->status)
        control->status->setEnabled(false);
    if (control->quickAccess)
        dismissQuickAccess(control->quickAccess);
    if (control->quickOpen)
        control->quickOpen->setEnabled(false);
    if (control->homeTimer)
        control->homeTimer->stop();
    if (control->window)
        if (auto page = control->window->findChild<QWidget*>("PluginRuntimeWelcomePage"))
            page->setEnabled(false);
    if (control->settings)
        control->settings->setEnabled(false);
    if (control->about)
        control->about->close();
    control->updateHistory();
}
} // namespace plugin_runtime::ui::detail
