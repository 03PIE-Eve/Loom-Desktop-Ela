/** @file pages.cpp
 * @brief 在 Ela 原生导航外壳中托管动态页面，按撤销贡献、完整删除和闭包释放的顺序清理。
 */
#include "contribution_backend_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "fixed_tabs_p.hpp"
#include "management_p.hpp"
#include "output_p.hpp"
#include "appearance_p.hpp"
#include "home_p.hpp"
#include "extension_dialog_p.hpp"
#include "extension_features_p.hpp"
#include "panel_p.hpp"
#include "preferences_p.hpp"
#include "desktop_language_p.hpp"
#include "desktop_archive.hpp"
#include "services_p.hpp"
#include "status_contributions_p.hpp"
#include "workbench_p.hpp"
#include "workbench_dividers_p.hpp"
#include "workbench_status_p.hpp"
#include "workbench_dialog_p.hpp"
#include <ElaActionCommander.h>
#include <ElaAppBar.h>
#include <ElaApplication.h>
#include <ElaDialog.h>
#include <ElaIcon.h>
#include <ElaListView.h>
#include <ElaNavigationBar.h>
#include <QPlainTextEdit>
#include <ElaTabBar.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <ElaWindow.h>
#include <private/ElaWindowPrivate.h>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QEvent>
#include <QDynamicPropertyChangeEvent>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>
#include <QDir>
#include <QFileInfo>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <atomic>
#include <plugin_runtime/qt/object.hpp>
#include "ela_shell_p.hpp"
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace plugin_runtime::ui::detail {
class EmptyWorkbench final : public QWidget {
public:
    EmptyWorkbench()
    {
        setObjectName("ElaEmptyWorkbench");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        const auto refresh = [this] {
            logo_ = themedProductIcon().pixmap(256, 256);
            update();
        };
        connect(eTheme, &ElaTheme::themeModeChanged, this, refresh);
        refresh();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const int side = std::min({width() / 3, height() / 3, 224});
        if (logo_.isNull() || side == 0) return;
        QRect mark(QPoint{}, logo_.size().scaled(side, side, Qt::KeepAspectRatio));
        mark.moveCenter(rect().center());
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setOpacity(.16);
        painter.drawPixmap(mark, logo_);
    }

private:
    QPixmap logo_;
};

/** @brief 工作台页面标签只切换宿主页面，不允许拖出独立窗口。 */
class HostPageTabs final : public ElaTabBar {
public:
    /** @brief 页签保持插入顺序，页面销毁由 effect 管理。 */
    explicit HostPageTabs(QWidget* parent) : ElaTabBar(parent)
    {
        setMovable(false);
        setProperty("ElaUseThemedTabFocus", true);
        setTabsClosable(false);
        setAcceptDrops(false);
        setExpanding(false);
        setTabSize(QSize(160, 36));
        setFixedHeight(getTabSize().height());
        applyTheme(eTheme->getThemeMode());
        QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                         [this](ElaThemeType::ThemeMode mode) { applyTheme(mode); });
    }
private:
    /** @brief 仅对调原有背景：当前页签透明，其余页签使用原选中叠层。 */
    void applyTheme(ElaThemeType::ThemeMode mode)
    {
        setStyleSheet(QStringLiteral(
            "QTabBar::tab{background:%1;color:%2;border:0;border-radius:6px;"
            "padding-left:13px;padding-right:8px;}"
            "QTabBar::tab:!selected:hover{background:%3;}"
            "QTabBar::tab:selected{background:transparent;}")
            .arg(eTheme->getThemeColor(mode, ElaThemeType::BasicSelectedAlpha).name(QColor::HexArgb),
                 eTheme->getThemeColor(mode, ElaThemeType::BasicText).name(),
                 eTheme->getThemeColor(mode, ElaThemeType::BasicSelectedHoverAlpha).name(QColor::HexArgb)));
    }
protected:
    /** @brief 禁止第三方拖出逻辑，保留普通悬停效果。 */
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (event->buttons() == Qt::NoButton) ElaTabBar::mouseMoveEvent(event);
    }
    /** @brief 保留原有短选中标记，不给透明页签添加整条边框。 */
    void paintEvent(QPaintEvent* event) override
    {
        ElaTabBar::paintEvent(event);
        if (currentIndex() < 0) return;
        const auto current = tabRect(currentIndex());
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal));
        painter.drawRoundedRect(QRectF(current.left() + 7, current.top() + 7, 3, current.height() - 14), 2, 2);
    }
};
using Key = std::tuple<InstanceId, Epoch, std::string>;
struct ShellControl;
/** @brief 每个贡献保留独立工厂与 effect，不把 Qt parent 当作清理完成证明。 */
struct PageControl : PageEndpoint, std::enable_shared_from_this<PageControl> {
    Task<void> readyPage() override;
    Result<void> navigatePage() override;
    Task<CleanupReport> closePage() override;
    Result<PageSnapshot> inspectPage() override;
    std::weak_ptr<ShellControl> shell;
    ContextIdentity owner;
    PageSpec spec;
    std::function<Result<void>()> guard;
    std::function<bool()> visible;
    std::shared_ptr<ScheduledJob> observation;
    std::atomic<bool> deliveryBlocked{false};
    QPointer<QWidget> widget;
    QPointer<ElaDialog> dialog;
    std::unique_ptr<QObject> detached;
    std::optional<qt::QObjectResource> resource;
    std::optional<EffectToken> effect;
    QString navigationKey;
    bool navigation = false;
    bool embedded = false;
    bool revoked = false;
    bool retiring = false;
    bool watched = false;
    Promise<void> closed;
    /** @brief 贡献 id 在整个释放窗口中保留，防止旧页未销毁时复用键。 */
    Key key() const { return {owner.instance, owner.epoch, spec.id}; }
    /** @brief 分类也按实例/epoch 命名，不删除其他实例的同名分类。 */
    Key group() const { return {owner.instance, owner.epoch, spec.category}; }
    /** @brief 在完整资源确认之后释放工厂；宿主记录另等 effect 完整关闭。 */
    void finish();
    /** @brief 已开始的撤销只观察同一 Task，清理失败保留账目及闭包。 */
    Task<void> retire();
    /** @brief 返回不暴露 Ela key、QObject 或闭包的诊断。 */
    PageSnapshot snapshot() const;
    /** @brief 只读宿主和原发布来源，不执行插件谓词或业务准入。 */
    bool presentable() const;
    /** @brief 原发布通知只刷新已准备节点和工作台投影，不重新登记。 */
    void refreshPresentation();
};
/** @brief 一个实例代次的分类仅包含它自己的页面。 */
struct Group {
    QString nodeKey;
    std::size_t pages = 0;
    QString target;
};
/** @brief 原生关闭事件必须先交宿主异步停止流程，不直接退出事件循环。 */
class HostWindow final : public ElaWindow {
public:
    /** @brief 窗口持有控制块，facade 丢弃不导致跨线程销毁。 */
    explicit HostWindow(std::shared_ptr<ShellControl> state) : state_(std::move(state)) {}
    /** @brief 清理入口只在析构前使用，窗口消失后禁止再访问 Ela。 */
    ~HostWindow() override;
protected:
    bool event(QEvent* event) override;
    /** @brief 忽略同步关闭，交给宿主等待 Kernel 和页面清理。 */
    void closeEvent(QCloseEvent* event) override;
private:
    std::shared_ptr<ShellControl> state_;
};
/** @brief 全部 UI 账目只由应用线程修改，关闭失败不能强制删除窗口。 */
struct ShellControl : PagesEndpoint, std::enable_shared_from_this<ShellControl> {
    Result<PageHandle> addPage(const Context& owner, PageSpec spec) override;
    Result<PageHandle> preparePage(const Context& owner, PageSpec spec, bool embedded);
    Result<std::vector<PageSnapshot>> pageSnapshots() override;
    Result<void> attachLayout(const Context& owner, desktop::Window selected);
    void presentLayout();
    std::shared_ptr<qt::QtScheduler> scheduler;
    std::shared_ptr<ServicesControl> services;
    std::shared_ptr<StatusContributions> statusContributions;
    std::shared_ptr<OutputControl> output;
    std::shared_ptr<DesktopArchive> archive;
    std::shared_ptr<ManagementControl> management;
    QPointer<HostWindow> window;
    QPointer<QWidget> layoutWindow;
    QPointer<QWidget> layoutSlot;
    std::optional<ContextIdentity> layoutOwner;
    std::optional<Task<ActiveReport>> layoutActivation;
    std::function<bool()> layoutPresentable;
    std::shared_ptr<ScheduledJob> layoutObservation;
    bool layoutAttached = false;
    std::optional<qt::QObjectResource> windowResource;
    QPointer<ElaNavigationBar> navigation;
    QPointer<QTreeView> navigationView;
    QPointer<HostPageTabs> tabs;
    QPointer<QStackedWidget> stack;
    QPointer<HomePage> safePage;
    QPointer<QWidget> managementPage;
    std::shared_ptr<WorkbenchControl> workbench;
    QString safeKey;
    std::shared_ptr<ExtensionControls> extensions;
    std::shared_ptr<void> extensionSubscription;
    QPointer<ExtensionDialog> extensionDialog;
    QString extensionChangelogStateFile;
    std::optional<std::uint64_t> extensionRevision;
    bool readingExtensions = false;
    QString managementKey;
    QString settingsKey;
    QString aboutActionKey;
    std::map<QString, std::weak_ptr<PageControl>> rows;
    std::map<Key, std::shared_ptr<PageControl>> pages;
    std::map<Key, Group> groups;
    std::function<void()> closeHandler;
    std::function<Result<void>()> configurationHandler;
    std::function<Result<void>()> modulesHandler;
    bool open = true;
    bool closing = false;
    bool starting = false;
    bool windowClosing = false;
    bool failed = false;
    bool closeRequested = false;
    bool servicesClosed = false;
    bool statusContributionsClosed = false;
    bool rememberPluginSelection = true;
    bool managementClosed = false;
    std::size_t navigationAccesses = 0;
    std::size_t waiting = 0;
    Promise<void> closed;
    /** @brief 管理页切换可能同步重入关闭，完整导航栈返回前不得销毁窗口。 */
    struct NavigationAccess {
        ShellControl& owner;
        /** @brief 调用方须在导航期间保留外壳控制块。 */
        explicit NavigationAccess(ShellControl& control) : owner(control) { ++owner.navigationAccesses; }
        /** @brief 最后一个导航栈返回后重新检查窗口关闭条件。 */
        ~NavigationAccess() { --owner.navigationAccesses; owner.checkClosed(); }
    };
    /** Read the user catalog on explicit refresh or workspace revision change, outside the card polling loop. */
    void refreshExtensions()
    {
        if (!open || !extensions || !extensionDialog || readingExtensions)
            return;
        NavigationAccess access(*this);
        QScopedValueRollback<bool> reading(readingExtensions, true);
        refreshWorkbenchUpdates(workbench);
        const auto items = extensions->list();
        if (!open || !extensionDialog) return;
        if (!items.hasValue()) {
            if (items.error().code == ErrorCode::DependencyMissing) {
                setWorkbenchHomeExtensions(workbench, {}, false, {}, {}, {}, {});
                if (open && extensionDialog) extensionDialog->managerOffline();
            }
            (void)appendOutput(output, {}, "platform", items.error().message, OutputLevel::Error);
            return;
        }
        const auto dialog = extensionDialog;
        FolderActions folders;
        folders.updates = [dialog](const QStringList& ids) {
            if (dialog) return dialog->reviewUpdates(ids);
            return Result<void>::failure(makeError(ErrorCode::ContextClosing,
                plugin_runtime::desktopText("extensions.workspaceClosed").toStdString()));
        };
        if (dialog->suites.review && dialog->suites.apply) {
            folders.manage = [dialog](const QStringList& ids, QAction* layout) {
                if (dialog) return dialog->manageSuite(ids, layout);
                return Result<void>::failure(makeError(ErrorCode::ContextClosing,
                    plugin_runtime::desktopText("extensions.workspaceClosed").toStdString()));
            };
        }
        auto cardInventory = items.value();
        auto unreadChangelogs = dialog->projectCardUpdates(cardInventory);
        setWorkbenchHomeExtensions(workbench, std::move(cardInventory), !dialog->hasPackageUpdates(), std::move(unreadChangelogs),
            [dialog](const QString& id, const QString& instance) {
                if (dialog) dialog->openItem(id, instance);
            },
            [dialog](const QString& id, ExtensionAction action) {
                if (dialog) return dialog->requestAction(id, action);
                return Result<void>::failure(makeError(ErrorCode::ContextClosing,
                    plugin_runtime::desktopText("extensions.workspaceClosed").toStdString()));
            }, std::move(folders));
        if (open && dialog) dialog->syncInventory(items.value());
    }
    /** @brief 原生导航和页签共享稳定 key，反向同步选择不再次派发导航。 */
    void syncSelection(const QString& key)
    {
        if (!open || !stack || !stack->currentWidget() || stack->currentWidget()->property("ElaPageKey").toString() != key) return;
        auto found = rows.find(key);
        if (found != rows.end())
            if (auto page = found->second.lock(); !page || !page->presentable())
                return;
        if (rememberPluginSelection && found != rows.end()) {
            if (auto page = found->second.lock(); page && !page->spec.category.empty()) {
                auto group = groups.find(page->group());
                if (group != groups.end()) {
                    group->second.target = key;
                    navigation->setExpanderNavigationTarget(group->second.nodeKey, key);
                }
            }
        }
        selectWorkbenchPage(workbench, key);
    }
    /** @brief 关闭最后一个视图后只显示空画布，页面对象仍由各自 effect 保留。 */
    void selectEmpty()
    {
        if (!open || !window) return;
        NavigationAccess access(*this);
        window->showEmptyWorkbench();
        if (open && stack->currentWidget()->objectName() == "ElaEmptyWorkbench") selectWorkbenchEmpty(workbench);
    }
    /** @brief 菜单、搜索与历史只接收当前外壳的键，插件页继续校验代次。 */
    Result<void> selectKey(const QString& key, bool rememberPlugin = true)
    {
        if (!open || !window) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
        QScopedValueRollback<bool> remember(rememberPluginSelection, rememberPlugin);
        auto found = rows.find(key);
        if (found != rows.end()) {
            auto page = found->second.lock();
            if (page) return navigate(page);
        }
        if (key == managementKey)
            return selectManagement();
        if (key.isEmpty() || (key != safeKey && key != settingsKey))
            return Result<void>::failure(makeError(ErrorCode::StaleContext, "page is no longer registered"));
        NavigationAccess access(*this);
        navigation->navigation(key, false);
        if (!open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closed during navigation"));
        syncSelection(key);
        return Result<void>::success();
    }
    /** @brief 永久管理页的程序入口和导航信号共用关闭屏障，重入关门后不再改变选择。 */
    Result<void> selectManagement()
    {
        if (!open || !window) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
        NavigationAccess access(*this);
        return showManagementDialog(management);
    }
    /** @brief 鼠标导航与 PageHandle 使用同一业务门禁，禁止旧代通过界面重新进入。 */
    Result<void> navigate(std::shared_ptr<PageControl> page)
    {
        if (!page->presentable() || (!page->navigation && !page->dialog && !page->embedded) || !page->widget)
            return Result<void>::failure(makeError(ErrorCode::ContextClosing, "page retiring"));
        auto allowed = page->guard();
        if (!allowed.hasValue()) return allowed;
        NavigationAccess access(*this);
        if (page->embedded) {
            const auto selected = selectKey(safeKey);
            if (!selected.hasValue()) return selected;
            page->refreshPresentation();
            if (safePage && page->presentable() && safePage->reveal(page->widget))
                return Result<void>::success();
            return Result<void>::failure(makeError(ErrorCode::ContextClosing, "start view no longer available"));
        }
        if (page->dialog) {
            page->dialog->show();
            if (open && page->dialog) {
                page->dialog->raise();
                page->dialog->activateWindow();
            }
            return open ? Result<void>::success()
                        : Result<void>::failure(
                              makeError(ErrorCode::ContextClosing, "shell closed during dialog navigation"));
        }
        navigation->navigation(page->navigationKey, false);
        syncSelection(page->navigationKey);
        if (!open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closed during navigation"));
        if (stack->currentWidget() == page->widget) {
            const auto index = navigation->getNavigationNodeIndex(page->navigationKey);
            if (index.isValid())
                navigationView->setCurrentIndex(index);
        }
        return Result<void>::success();
    }
    /** @brief 将窗口关闭请求隔离在 Qt 边界；宿主可通过 close() 重试/读取结果。 */
    void requestClose()
    {
        if (closing || closeRequested || !closeHandler) return;
        closeRequested = true;
        try { auto handler = closeHandler; handler(); }
        catch (...) { closeRequested = false; }
    }
    /** @brief 页面及命令 effect 全部成功后才销毁窗口与安全页。 */
    void checkClosed()
    {
        if (!closing || starting || failed || windowClosing || !servicesClosed || !statusContributionsClosed ||
            !managementClosed || navigationAccesses != 0 || waiting != 0 || !pages.empty()) return;
        windowClosing = true;
        // Child dialogs are independent native windows. Hide them while the owner's
        // style, focus chain and QWidget internals are still fully alive.
        if (window) {
            QVector<QPointer<QDialog>> dialogs;
            for (auto dialog : window->findChildren<QDialog*>()) dialogs.append(dialog);
            for (const auto& dialog : dialogs)
                if (dialog && dialog->isVisible()) dialog->hide();
            if (window) window->hide();
        }
        closeHandler = {};
        configurationHandler = {};
        modulesHandler = {};
        auto self = shared_from_this();
        plugin_runtime::detail::TaskAccess::observe(windowResource->close(), [self](Task<void>::Snapshot result) {
            if (result->hasValue()) self->closed.resolve();
            else self->closed.reject(result->error());
        });
    }
    /** @brief setup 尚在调用工厂时 effect 可能未返回；赋值后再补发关闭请求。 */
    void closePage(const std::shared_ptr<PageControl>& page)
    {
        if (!closing || page->watched || !page->effect) return;
        page->watched = true;
        ++waiting;
        auto self = shared_from_this();
        plugin_runtime::detail::TaskAccess::observe(page->effect->close(), [self](Task<CleanupReport>::Snapshot result) {
            --self->waiting;
            if (!result->hasValue() || !result->value().quiescent) {
                self->failed = true;
                auto error = makeError(ErrorCode::CleanupFailed, "page effect did not quiesce");
                if (result->hasValue()) error.causes = result->value().errors;
                else error.causes.push_back(result->error());
                self->closed.reject(std::move(error));
            }
            self->checkClosed();
        });
    }
    /** @brief 先统一关门，再使用记录副本请求关闭，容忍同步完成和回调重入。 */
    Task<void> close()
    {
        if (closing) return closed.task();
        open = false;
        closing = true;
        extensionSubscription.reset();
        starting = true;
        // 呈现已关门；先结算原发布事实及通知镜像，再关闭输出，过程不触控件。
        settleUiValues(services);
        auto self = shared_from_this();
        // 工作台关闭会同步发出 QAction/模型信号，须在此前关服务入口。
        plugin_runtime::detail::TaskAccess::observe(closeStatusContributions(statusContributions), [self](Task<void>::Snapshot result) {
            if (result->hasValue()) self->statusContributionsClosed = true;
            else {
                self->failed = true;
                self->closed.reject(result->error());
            }
            self->checkClosed();
        });
        plugin_runtime::detail::TaskAccess::observe(closeUiServices(services), [self](Task<void>::Snapshot result) {
            if (result->hasValue())
                self->servicesClosed = true;
            else {
                self->failed = true;
                self->closed.reject(result->error());
            }
            self->checkClosed();
        });
        closeOutput(output);
        closeWorkbench(workbench);
        plugin_runtime::detail::TaskAccess::observe(closeManagement(management), [self](Task<void>::Snapshot result) {
            if (result->hasValue())
                self->managementClosed = true;
            else {
                self->failed = true;
                self->closed.reject(result->error());
            }
            self->checkClosed();
        });
        std::vector<std::shared_ptr<PageControl>> pending;
        for (const auto& item : pages) pending.push_back(item.second);
        for (const auto& page : pending) closePage(page);
        starting = false;
        checkClosed();
        return closed.task();
    }
};
/** Qt's deletion barrier owns this stable object, even while the workbench is embedded in another window. */
class WindowOwner final : public QObject {
public:
    WindowOwner(HostWindow* window, std::shared_ptr<QTranslator> translator)
        : window_(window), translator_(std::move(translator)) {}
    ~WindowOwner() override { delete window_.data(); }
private:
    QPointer<HostWindow> window_;
    std::shared_ptr<QTranslator> translator_;
};

class DesktopCloseFilter final : public QObject {
public:
    DesktopCloseFilter(QWidget* root, std::weak_ptr<ShellControl> shell) : QObject(root), shell_(std::move(shell))
    { root->installEventFilter(this); }
protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() != QEvent::Close) return false;
        event->ignore();
        if (auto shell = shell_.lock()) shell->requestClose();
        return true;
    }
private:
    std::weak_ptr<ShellControl> shell_;
};
/** @brief 输入事件在到达插件 QWidget 前重查 epoch；程序信号仍须由插件遵循 Context 契约。 */
class InputGate final : public QObject {
public:
    /** @brief 守卫属于外壳，应用退出前随窗口销毁。 */
    InputGate(QObject* parent, std::weak_ptr<ShellControl> state) : QObject(parent), state_(std::move(state)) {}
protected:
    /** @brief 停用的可见旧页也不能在异步清理窗口内继续接收用户输入。 */
    bool eventFilter(QObject* receiver, QEvent* event) override
    {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::InputMethod:
        case QEvent::Wheel:
        case QEvent::Shortcut:
        case QEvent::ShortcutOverride:
        case QEvent::ContextMenu:
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
            break;
        default:
            return false;
        }
        auto state = state_.lock();
        QWidget* widget = nullptr;
        // QShortcut 等输入接收者本身不是 QWidget，但仍归属于页面对象树。
        for (auto object = receiver; object && !widget; object = object->parent())
            widget = qobject_cast<QWidget*>(object);
        if (!state || !widget) return false;
        for (const auto& item : state->pages) {
            const auto& page = item.second;
            if (page->widget && (page->widget == widget || page->widget->isAncestorOf(widget)))
                return !page->presentable() || !page->guard || !page->guard().hasValue() ||
                       (page->embedded && !page->widget->isVisible());
        }
        return false;
    }
private:
    std::weak_ptr<ShellControl> state_;
};
/** @brief QWidget 删除后 QPointer 自行失效，原生窗口不再承担页面导航入口。 */
HostWindow::~HostWindow()
{
    state_->open = false;
    state_->window = nullptr;
    // Native child dialogs can still send style/focus events to their transient
    // parent from QDialog's destructor, including dialogs never shown.
    const auto dialogs = findChildren<ElaDialog*>(QString(), Qt::FindDirectChildrenOnly);
    for (auto dialog : dialogs) delete dialog;
    // Qt 5 在接收者销毁后仍可能把失效连接留在长驻发送者上。仅断开本窗口的订阅。
#ifdef Q_OS_WIN
    if (auto* bar = findChild<ElaAppBar*>("ElaAppBar", Qt::FindDirectChildrenOnly)) {
        for (auto* screen : QApplication::screens())
            QObject::disconnect(screen, &QScreen::logicalDotsPerInchChanged, bar, nullptr);
        QObject::disconnect(qApp, &QApplication::primaryScreenChanged, bar, nullptr);
    }
#endif
    QObject::disconnect(eApp, &ElaApplication::windowSurfaceChanged, this, nullptr);
    // 导航状态由当前 ElaWindow 的私有对象接收，仅撤回这一条订阅。
    if (d_ptr)
        QObject::disconnect(ElaActionCommander::getInstance(), &ElaActionCommander::commanderStateChanged,
                            d_ptr.data(), &ElaWindowPrivate::onNavigationRouterStateChanged);
    QObject::disconnect(eTheme, &ElaTheme::themeModeChanged, this, nullptr);
}
/** @brief Qt close 只触发宿主请求，不将隐藏窗口当成异步退出完成。 */
void HostWindow::closeEvent(QCloseEvent* event) { event->ignore(); state_->requestClose(); }
bool HostWindow::event(QEvent* event)
{
    if (event->type() == QEvent::DynamicPropertyChange && state_ && state_->services &&
        static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "PluginRuntimeDoNotDisturb")
        setNotificationMuted(state_->services, property("PluginRuntimeDoNotDisturb").toBool());
    return ElaWindow::event(event);
}
/** @brief 读取当前导航仅在窗口与贡献都存在时进行，安全页始终在窗口最后删除。 */
PageSnapshot PageControl::snapshot() const
{
    auto state = shell.lock();
    const bool presented = presentable();
    const bool current =
        !presented ? false
        : embedded ? widget && widget->isVisible()
        : dialog   ? dialog->isVisible()
                   : state && state->window && state->stack && navigation && state->stack->currentWidget() == widget;
    return {owner, spec.id, navigation && presented, !widget.isNull(), current, revoked || retiring};
}
bool PageControl::presentable() const
{
    const auto state = shell.lock();
    return state && state->open && state->window && !revoked && !retiring && !deliveryBlocked.load() && visible &&
           visible();
}
void PageControl::refreshPresentation()
{
    const auto state = shell.lock();
    if (!state || !state->open || !state->window || !widget || retiring)
        return;
    ShellControl::NavigationAccess access(*state);
    if (embedded) {
        if (state->safePage && presentable()) {
            detached.release(); // The home widget takes Qt parent ownership until retirement.
            const std::weak_ptr<PageControl> weak = shared_from_this();
            state->safePage->attach(widget, [weak] {
                const auto page = weak.lock();
                return page && page->presentable() && page->guard && page->guard().hasValue();
            });
            observation.reset();
        }
        return;
    }
    state->window->refreshNavigationPresentation();
    if (state->open && state->window)
        refreshWorkbenchPresentation(state->workbench);
    if (presentable())
        observation.reset();
}
/** @brief 插件工厂析构可能重入；先维持 retiring 和保留 id，再释放捕获。 */
void PageControl::finish()
{
    observation.reset();
    visible = {};
    spec.factory = {};
    guard = {};
    closed.resolve();
}
/** @brief 撤销宿主导航后解除 Qt parent；此后由 QObjectResource 唯一负责删除。 */
Task<void> PageControl::retire()
{
    if (retiring) return closed.task();
    revoked = true;
    retiring = true;
    observation.reset();
    auto state = shell.lock();
    std::weak_ptr<PageControl> weak = shared_from_this();
    // 保留贡献记录直到 effect 的完整关闭报告到达，避免外壳提前结束等待。
    plugin_runtime::detail::TaskAccess::observe(effect->close(), [weak](Task<CleanupReport>::Snapshot result) {
        if (!result->hasValue() || !result->value().quiescent) return;
        if (auto page = weak.lock()) if (auto owner = page->shell.lock()) {
            owner->pages.erase(page->key());
            owner->checkClosed();
        }
    });
    if (!state || !state->window) {
        closed.reject(makeError(ErrorCode::CleanupFailed, "Ela window disappeared before page cleanup"));
        return closed.task();
    }
    if (embedded && state->safePage)
        state->safePage->detach(widget);
    if (navigation && !widget) {
        closed.reject(makeError(ErrorCode::CleanupFailed, "page destroyed outside contribution cleanup"));
        return closed.task();
    }
    if (navigation) {
        if (!state->open && state->stack->currentWidget() == widget) state->window->showEmptyWorkbench();
        state->rows.erase(navigationKey);
        removeWorkbenchPage(state->workbench, navigationKey);
        {
            QSignalBlocker blocked(state->tabs);
            for (int i = 0; i < state->tabs->count(); ++i) if (state->tabs->tabData(i).toString() == navigationKey) { state->tabs->removeTab(i); break; }
        }
        state->window->removeNavigationNode(navigationKey);
        auto category = state->groups.find(group());
        if (category != state->groups.end() && category->second.target == navigationKey) {
            category->second.target.clear();
            for (const auto& entry : state->pages) {
                const auto& candidate = entry.second;
                if (candidate.get() == this || candidate->group() != group() || candidate->revoked || candidate->retiring || !candidate->navigation) continue;
                category->second.target = candidate->navigationKey; break;
            }
            state->navigation->setExpanderNavigationTarget(category->second.nodeKey, category->second.target);
        }
        navigationKey.clear();
        navigation = false;
        if (!spec.category.empty()) --state->groups.at(group()).pages;
    }
    auto category = state->groups.find(group());
    if (!spec.category.empty() && category != state->groups.end() && category->second.pages == 0) {
        state->window->removeNavigationNode(category->second.nodeKey);
        state->groups.erase(category);
    }
    if (!widget) { finish(); return closed.task(); }
    auto container = dialog ? static_cast<QWidget*>(dialog.data()) : widget.data();
    container->hide();
    container->setParent(nullptr);
    if (!detached)
        detached.reset(container);
    try { resource.emplace(detached, state->scheduler); }
    catch (const std::exception& error) {
        closed.reject(makeError(ErrorCode::CleanupFailed, error.what()));
        return closed.task();
    }
    auto self = shared_from_this();
    plugin_runtime::detail::TaskAccess::observe(resource->close(), [self](Task<void>::Snapshot result) {
        if (!result->hasValue()) self->closed.reject(result->error());
        else self->finish();
    });
    return closed.task();
}

namespace {
const auto configurationInstancePrefix = QStringLiteral("configuration:");

Result<void> setInstancePower(ShellControl& shell, const QString& id, bool enabled, std::uint64_t revision)
{
    if (id.startsWith(configurationInstancePrefix))
        return setManagementConfigurationEnabled(shell.management,
            id.mid(configurationInstancePrefix.size()).toStdString(), enabled, revision);
    bool valid = false;
    const auto value = id.toULongLong(&valid);
    if (!valid || value == 0)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "invalid plugin instance"));
    return setManagementEnabled(shell.management, InstanceId(value), enabled);
}

QString runtimePluginId(const KernelSnapshot& kernel, RuntimeId id)
{
    const auto runtime = std::find_if(kernel.names.begin(), kernel.names.end(),
        [id](const auto& named) { return named.id == id; });
    return runtime == kernel.names.end() ? QString{} : QString::fromStdString(runtime->name);
}

HomePlugin runtimeHomeInstance(const InstanceSnapshot& row, const QString& title, const QString& plugin)
{
    const auto status = instanceStatus(row.state, row.failure.has_value());
    HomePlugin item{QString::number(row.instance.value()), title, status.text};
    item.status = status;
    item.actualInstance = row.instance;
    item.identity = plugin_runtime::desktopText("home.instance").arg(item.id);
    item.pluginId = plugin;
    item.running = row.state == InstanceState::Active;
    item.needsAttention = row.failure.has_value();
    item.enabled = item.running || row.state == InstanceState::Pending || row.state == InstanceState::Loading;
    return item;
}

std::vector<HomePlugin> homeInstances(const HomeSnapshot& home)
{
    std::vector<HomePlugin> plugins;
    if (!home.diagnostics) return plugins;
    const auto& snapshot = *home.diagnostics;
    for (const auto& row : snapshot.instances) {
        if (home.hidden.count(row.instance.instance))
            continue;
        auto item = runtimeHomeInstance(row.instance, QString::fromStdString(row.name),
                                        runtimePluginId(snapshot.kernel, row.instance.runtime));
        item.canStop = row.canStop && !row.canRetry;
        item.canRetry = row.canRetry;
        item.canLoad = row.canLoad;
        item.busy = row.busy;
        plugins.push_back(std::move(item));
    }
    for (const auto& row : snapshot.kernel.instances) {
        if (!home.catalogInstances.count(row.instance)) continue;
        const auto plugin = runtimePluginId(snapshot.kernel, row.runtime);
        if (plugin.isEmpty()) continue;
        auto item = runtimeHomeInstance(row, plugin, plugin);
        item.catalogOnly = true;
        plugins.push_back(std::move(item));
    }
    if (snapshot.configuration) {
        const auto& source = *snapshot.configuration;
        for (const auto& row : source.entries) {
            const auto actualStatus = instanceStatus(row.state, row.error.has_value());
            auto status = actualStatus.text;
            if (snapshot.configurationError)
                status = plugin_runtime::desktopText("workbench.configurationStatusUnavailable");
            else if (!row.hasActual && row.error)
                status = plugin_runtime::desktopText("workbench.statusUnavailable");
            else if (!row.hasActual && !row.enabled)
                status = plugin_runtime::desktopText("management.disabled");
            else if (!row.hasActual && !row.effectiveEnabled)
                status = plugin_runtime::desktopText("management.parentDisabled");
            else if (!row.hasActual && row.waitingForParent)
                status = plugin_runtime::desktopText("workbench.waitingForParent");
            else if (!row.hasActual)
                status = plugin_runtime::desktopText("workbench.pending");
            const auto path = QString::fromStdString(row.path);
            auto name = QJsonDocument::fromJson(QByteArray::fromStdString(row.configuration))
                            .object().value(QStringLiteral("title")).toString().trimmed();
            if (name.isEmpty())
                name = path.section('/', -1);
            HomePlugin item{configurationInstancePrefix + path, name, status};
            item.pluginId = QString::fromStdString(row.plugin);
            if (row.hasActual) item.actualInstance = row.instance;
            item.running = row.hasActual && row.state == InstanceState::Active;
            item.needsAttention = row.error.has_value() || (row.hasActual && row.state == InstanceState::Failed);
            item.status = actualStatus;
            if (!row.hasActual)
                item.status.icon =
                    !row.enabled || !row.effectiveEnabled ? ElaIconType::CircleStop : ElaIconType::Hourglass;
            if (snapshot.configurationError || (!row.hasActual && row.error))
                item.status.icon = ElaIconType::TriangleExclamation;
            item.configuration = true;
            item.revision = source.revision;
            item.enabled = row.enabled;
            item.busy = row.busy;
            item.canStop = row.canSetEnabled && row.enabled;
            item.canLoad = row.canSetEnabled && !row.enabled;
            item.identity =
                QString::fromUtf8("%1 · %2 · %3")
                    .arg(QString::fromStdString(row.plugin), path)
                    .arg(row.instance.valid() ? plugin_runtime::desktopText("home.instance").arg(row.instance.value())
                                              : plugin_runtime::desktopText("workbench.noInstances"));
            plugins.push_back(std::move(item));
        }
    }
    return plugins;
}

ExtensionWorkspace extensionWorkspace(const ShellControl& shell, const DiagnosticsSnapshot& snapshot,
                                      const std::vector<HomePlugin>& instances, const QString& plugin)
{
    ExtensionWorkspace workspace;
    for (const auto& instance : instances)
        if (instance.pluginId == plugin)
            workspace.instances.push_back(instance);
    const auto pluginId = plugin.toStdString();
    const auto& kernel = snapshot.kernel;
    const auto runtime = std::find_if(kernel.names.begin(), kernel.names.end(),
        [&](const auto& named) { return named.name == pluginId; });
    std::map<std::pair<InstanceId, Epoch>, QString> owners;
    if (runtime != kernel.names.end())
        for (const auto& row : kernel.instances)
            if (row.runtime == runtime->id && row.state == InstanceState::Active)
                owners.emplace(std::make_pair(row.instance, row.epoch), plugin_runtime::desktopText("home.instance").arg(row.instance.value()));

    if (snapshot.configuration)
        for (const auto& entry : snapshot.configuration->entries) {
            if (entry.plugin != pluginId) continue;
            const auto path = QString::fromStdString(entry.path);
            if (!entry.hasActual) continue;
            const auto active = owners.find({entry.instance, entry.epoch});
            if (active != owners.end()) active->second = path;
        }

    for (const auto& page : snapshot.pages) {
        const auto owner = owners.find({page.owner.instance, page.owner.epoch});
        if (owner == owners.end() || page.retiring || !page.widgetAlive) continue;
        const auto found = shell.pages.find({page.owner.instance, page.owner.epoch, page.id});
        if (found == shell.pages.end()) continue;
        const auto& record = *found->second;
        const bool window = record.dialog && record.presentable();
        if (!page.navigationPresent && !window) continue;
        workspace.pages.push_back({QString::fromStdString(page.id), QString::fromStdString(record.spec.title),
                                   owner->second, window});
    }
    for (const auto& command : snapshot.commands) {
        const auto owner = owners.find({command.owner.instance, command.owner.epoch});
        if (owner != owners.end() && isPublishedCommand(shell.services, command))
            workspace.commands.push_back({QString::fromStdString(command.id), QString::fromStdString(command.title),
                                          owner->second});
    }
    return workspace;
}

const HomePlugin* findWorkspaceInstance(const ExtensionWorkspace& workspace, const QString& key)
{
    const auto found = std::find_if(workspace.instances.begin(), workspace.instances.end(),
        [&](const auto& row) { return row.id == key; });
    return found != workspace.instances.end() ? &*found : nullptr;
}

Result<void> unavailableWorkspaceInstance()
{
    return Result<void>::failure(makeError(ErrorCode::StaleContext,
        plugin_runtime::desktopText("workbench.thisWorkspaceInstanceIsUnavailableRefreshAnd").toStdString()));
}
} // namespace
} // namespace plugin_runtime::ui::detail

namespace plugin_runtime::ui {
/** @brief owner 和 Context 门禁验证在预留 id 之前完成，工厂由 effect setup 捕获调用。 */
Result<PageHandle> detail::ShellControl::addPage(const Context& owner, PageSpec spec)
{
    return preparePage(owner, std::move(spec), false);
}

Result<PageHandle> detail::ShellControl::preparePage(const Context& owner, PageSpec spec, bool embedded)
{
    auto state = shared_from_this();
    if (!state->scheduler->isCurrentThread()) return Result<PageHandle>::failure(makeError(ErrorCode::WrongThread, "UI add requires owner thread"));
    auto identity = owner.identity();
    if (!identity.hasValue()) return Result<PageHandle>::failure(identity.error());
    auto guard = owner.eventGuard(state->scheduler);
    if (!guard.hasValue()) return Result<PageHandle>::failure(guard.error());
    if (!state->open || !state->window) return Result<PageHandle>::failure(makeError(ErrorCode::ContextClosing, "UI shell closing"));
    if (spec.id.empty() || spec.title.empty() || !spec.factory)
        return Result<PageHandle>::failure(makeError(ErrorCode::InvalidArgument, "page id, title and factory required"));
    if (embedded && std::any_of(pages.begin(), pages.end(), [](const auto& row) {
            return row.second->embedded;
        }))
        return Result<PageHandle>::failure(makeError(ErrorCode::ServiceConflict, "start page already occupied"));
    auto page = std::make_shared<detail::PageControl>();
    page->embedded = embedded;
    page->shell = state;
    page->owner = identity.value();
    page->spec = std::move(spec);
    page->guard = std::move(guard.value());
    if (state->pages.count(page->key())) return Result<PageHandle>::failure(makeError(ErrorCode::ServiceConflict, "duplicate page contribution"));
    const std::weak_ptr<detail::PageControl> weak = page;
    auto presentation = owner.presentation(state->scheduler, {[weak] {
                                                                  if (auto page = weak.lock())
                                                                      page->refreshPresentation();
                                                              },
                                                              [weak] {
                                                                  if (auto page = weak.lock())
                                                                      page->deliveryBlocked.store(true);
                                                              }});
    if (!presentation.hasValue())
        return Result<PageHandle>::failure(presentation.error());
    page->visible = std::move(presentation.value().visible);
    page->observation = std::move(presentation.value().observation);
    if (!state->open || !state->window)
        return Result<PageHandle>::failure(
            makeError(ErrorCode::ContextClosing, "shell closed during page registration"));
    auto current = page->guard();
    if (!current.hasValue())
        return Result<PageHandle>::failure(current.error());
    state->pages.emplace(page->key(), page);
    auto effect = owner.effect([page, state](EffectSetupContext setup) {
        auto cleanup = setup.addCleanup([page] { return page->retire(); });
        if (!cleanup.hasValue()) { page->finish(); state->pages.erase(page->key()); return failedTask(cleanup.error()); }
        auto widget = page->spec.factory();
        page->widget = widget.get();
        page->detached.reset(widget.release());
        if (!page->widget || page->widget->parent() || page->widget->thread() != QApplication::instance()->thread() ||
            page->widget->testAttribute(Qt::WA_DeleteOnClose))
            return failedTask(makeError(ErrorCode::InvalidArgument, "page factory requires unparented owner-thread QWidget without auto delete"));
        auto allowed = page->guard();
        if (!allowed.hasValue()) return failedTask(allowed.error());
        if (!state->open) return failedTask(makeError(ErrorCode::ContextClosing, "shell closed during page creation"));
        if (page->embedded) {
            // Keep held candidates invisible, out of navigation, and outside the focus chain.
            page->widget->hide();
            page->refreshPresentation();
            if (!state->open)
                return failedTask(makeError(ErrorCode::ContextClosing, "shell closed during start page preparation"));
            const auto current = page->guard();
            return current.hasValue() ? completedTask() : failedTask(current.error());
        }
        if (page->spec.presentation == PagePresentation::Dialog) {
            auto dialog = detail::createWorkbenchDialog(state->window);
            page->dialog = dialog;
            dialog->setObjectName("PluginRuntimeContributionDialog");
            dialog->setWindowTitle(QString::fromStdString(page->spec.title));
            dialog->setIsStayTop(false);
            dialog->resize(1100, 760);
            auto layout = new QVBoxLayout(dialog);
            layout->setContentsMargins(0, 36, 0, 0);
            layout->addWidget(page->widget);
            page->detached.release();
            if (!state->open)
                return failedTask(makeError(ErrorCode::ContextClosing, "shell closed during dialog preparation"));
            const auto current = page->guard();
            return current.hasValue() ? completedTask() : failedTask(current.error());
        }
        QString categoryKey;
        if (!page->spec.category.empty()) {
            auto group = state->groups.find(page->group());
            if (group == state->groups.end()) {
                const std::weak_ptr<detail::ShellControl> shell = state;
                auto added = state->window->addExpanderNode(QString::fromStdString(page->spec.title), categoryKey,
                                                            ElaIconType::PuzzlePiece, [shell, visible = page->visible] {
                                                                const auto host = shell.lock();
                                                                return host && host->open && visible();
                                                            });
                if (added != ElaNavigationType::Success) return failedTask(makeError(ErrorCode::InvalidArgument, "Ela category registration failed"));
                state->groups.emplace(page->group(), detail::Group{categoryKey, 0, {}});
                state->window->expandNavigationNode(categoryKey);
            } else {
                categoryKey = group->second.nodeKey;
            }
        }
        const auto title = QString::fromStdString(page->spec.title);
        const std::weak_ptr<detail::PageControl> weakPage = page;
        const auto presented = [weakPage] {
            const auto held = weakPage.lock();
            return held && held->presentable();
        };
        auto added =
            categoryKey.isEmpty()
                ? state->window->addPageNode(title, page->widget, ElaIconType::PuzzlePiece, presented)
                : state->window->addPageNode(title, page->widget, categoryKey, ElaIconType::PuzzlePiece, presented);
        if (added != ElaNavigationType::Success) return failedTask(makeError(ErrorCode::InvalidArgument, "Ela page registration failed"));
        page->navigationKey = page->widget->property("ElaPageKey").toString();
        state->rows.emplace(page->navigationKey, page);
        page->navigation = true;
        page->detached.release();
        if (!categoryKey.isEmpty()) {
            auto& group = state->groups.at(page->group());
            if (++group.pages == 1) {
                group.target = page->navigationKey;
                state->navigation->setExpanderNavigationTarget(categoryKey, page->navigationKey);
            }
        }
        detail::registerWorkbenchPage(state->workbench, page->navigationKey, title,
                                      QString::fromStdString(page->spec.category),
                                      QString::number(page->owner.instance.value()), presented);
        if (!state->open)
            return failedTask(makeError(ErrorCode::ContextClosing, "shell closed during navigation preparation"));
        const auto current = page->guard();
        return current.hasValue() ? completedTask() : failedTask(current.error());
    }, "ui.page:" + page->spec.id);
    if (!effect.hasValue()) { page->finish(); state->pages.erase(page->key()); return Result<PageHandle>::failure(effect.error()); }
    page->effect.emplace(effect.value());
    state->closePage(page);
    return Result<PageHandle>::success(PageHandle(page));
}
/** @brief 查询不创建新页面，不授予导航或清理权限。 */
Result<std::vector<PageSnapshot>> detail::ShellControl::pageSnapshots()
{
    auto state = shared_from_this();
    if (!state->scheduler->isCurrentThread()) return Result<std::vector<PageSnapshot>>::failure(makeError(ErrorCode::WrongThread, "UI snapshot requires owner thread"));
    std::vector<PageSnapshot> result;
    for (const auto& item : state->pages)
        if (!item.second->embedded) result.push_back(item.second->snapshot());
    return Result<std::vector<PageSnapshot>>::success(std::move(result));
}
/** @brief effect 的历史 ready 结果不授予当前业务能力。 */
Task<void> detail::PageControl::readyPage()
{
    return effect->ready();
}
/** @brief 同线程也重查 epoch，避免旧句柄在提供者恢复后重新导航。 */
Result<void> detail::PageControl::navigatePage()
{
    auto state = shell.lock();
    if (!state)
        return Result<void>::failure(makeError(ErrorCode::StaleContext, "page shell expired"));
    if (!state->scheduler->isCurrentThread()) return Result<void>::failure(makeError(ErrorCode::WrongThread, "navigation requires owner thread"));
    return state->navigate(shared_from_this());
}
/** @brief 清理不要求业务 guard 仍有效，停用后的 Context 资源也必须能完成撤销。 */
Task<CleanupReport> detail::PageControl::closePage()
{
    auto page = shared_from_this();
    if (auto state = page->shell.lock()) {
        if (!state->scheduler->isCurrentThread()) {
            Promise<CleanupReport> rejected;
            rejected.reject(makeError(ErrorCode::WrongThread, "page close requires owner thread"));
            return rejected.task();
        }
        // 清理仍异步排队；业务入口在返回关闭任务之前就应失效。
        page->revoked = true;
        if (page->embedded && state->safePage)
            state->safePage->detach(page->widget);
    }
    return page->effect->close();
}
/** @brief 已释放句柄仍保留 owner/id，但不保留页面与工厂。 */
Result<PageSnapshot> detail::PageControl::inspectPage()
{
    auto state = shell.lock();
    if (state && !state->scheduler->isCurrentThread()) return Result<PageSnapshot>::failure(makeError(ErrorCode::WrongThread, "page snapshot requires owner thread"));
    return Result<PageSnapshot>::success(snapshot());
}
namespace {
class StartHandle final : public StartPageHandleV1 {
public:
    explicit StartHandle(PageHandle page) : page_(std::move(page)) {}
    Task<void> ready() const override { return page_.ready(); }
    Result<void> reveal() const override { return page_.navigate(); }
    Task<CleanupReport> close() const override { return page_.close(); }
    Result<StartPageSnapshot> snapshot() const override
    {
        const auto result = page_.snapshot();
        if (!result.hasValue()) return Result<StartPageSnapshot>::failure(result.error());
        const auto& view = result.value();
        return Result<StartPageSnapshot>::success({view.owner, view.id, view.widgetAlive, view.current, view.retiring});
    }
private:
    PageHandle page_;
};

class StartService final : public StartPageServiceV1 {
public:
    explicit StartService(std::weak_ptr<detail::ShellControl> shell) : shell_(std::move(shell)) {}
    Result<std::shared_ptr<StartPageHandleV1>> add(const Context& owner, StartPageSpec spec) const override
    {
        using Response = Result<std::shared_ptr<StartPageHandleV1>>;
        auto shell = shell_.lock();
        if (!shell) return Response::failure(makeError(ErrorCode::ContextClosing, "start page expired"));
        auto page = shell->preparePage(owner, {spec.id, spec.id, {}, std::move(spec.factory)}, true);
        if (!page.hasValue()) return Response::failure(page.error());
        return Response::success(std::make_shared<StartHandle>(std::move(page.value())));
    }
private:
    std::weak_ptr<detail::ShellControl> shell_;
};
}

/** @brief 外壳资源在构造时即登记 QObject 屏障；第三方全局资源由固定进程生命周期持有。 */
ElaShell::ElaShell(std::shared_ptr<qt::QtScheduler> scheduler, std::string preferencesFile)
    : ElaShell(std::move(scheduler), std::move(preferencesFile), {})
{
}

ElaShell detail::createDesktopShell(std::shared_ptr<qt::QtScheduler> scheduler, std::string preferencesFile,
                                   const QJsonObject& translations)
{
    return ElaShell(std::move(scheduler), std::move(preferencesFile), translations);
}

ElaShell::ElaShell(std::shared_ptr<qt::QtScheduler> scheduler, std::string preferencesFile, const QJsonObject& translations)
{
    auto* application = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (!application || !scheduler || !scheduler->isCurrentThread() || !scheduler->isOpen())
        throw std::invalid_argument("ElaShell requires QApplication and open owner scheduler");
    const auto settingsFile = QString::fromStdString(preferencesFile);
    auto translator = detail::acquireDesktopTranslator(translations);
    // 字体和 Windows 库属于应用。设置全局字体可能同步派发事件，须先标记当前应用。
    static QPointer<QApplication> initialized;
    if (initialized != application) {
        initialized = application;
        try {
            eApp->init();
        } catch (...) {
            initialized.clear();
            throw;
        }
    }
    control_ = std::make_shared<detail::ShellControl>();
    control_->scheduler = std::move(scheduler);
    if (!settingsFile.isEmpty())
        control_->extensionChangelogStateFile = QFileInfo(settingsFile).dir().filePath("extension-updates.ini");
    auto window = std::make_unique<detail::HostWindow>(control_);
    control_->window = window.get();
    window->setWindowTitle(detail::productText("workbench.title"));
    window->setWindowIcon(QApplication::windowIcon());
    detail::bindWorkbenchWindowPalette(window.get());
    window->resize(1200, 800);
    window->setStackSwitchMode(ElaWindowType::None);
    window->setNavigationBarDisplayMode(ElaNavigationType::Compact);
    window->setIsAllowPageOpenInNewWindow(false);
    window->setIsDefaultClosed(false);
    window->setWindowButtonFlag(ElaAppBarType::RouteBackButtonHint, false);
    window->setWindowButtonFlag(ElaAppBarType::RouteForwardButtonHint, false);
    window->setIsNavigationBarEnable(true);
    window->setNavigationBarWidth(detail::navigationWidthPixels.initial);
    control_->navigation = window->findChild<ElaNavigationBar*>();
    control_->navigationView = window->findChild<QTreeView*>("ElaNavigationView");
    if (!control_->navigation || !control_->navigationView) throw std::runtime_error("pinned Ela navigation unavailable");
    control_->navigation->setIsRouteHistoryEnabled(false);
    auto safe = new detail::HomePage;
    window->addPageNode(plugin_runtime::desktopText("workbench.start"), safe, ElaIconType::House);
    control_->safePage = safe;
    control_->safeKey = safe->property("ElaPageKey").toString();
    control_->stack = qobject_cast<QStackedWidget*>(safe->parentWidget());
    if (!control_->stack) throw std::runtime_error("pinned Ela page stack unavailable");
    // Use Ela's existing empty slot without registering a page or navigation node.
    control_->stack->addWidget(new detail::EmptyWorkbench);
    control_->stack->parentWidget()->setProperty("ElaRoundPanelCorners", true);
    auto panel = new detail::FixedDiagnosticsTabs(nullptr);
    panel->setObjectName("WorkbenchHostPanel"); panel->setMinimumHeight(110);
    QListView* commandList = nullptr;
    auto commandPanel = detail::createCommandPanel(window.get(), commandList);
    auto output = detail::createOutputEditor(panel);
    output->setObjectName("WorkbenchHostOutput");
    output->setReadOnly(true);
    output->setFrameShape(QFrame::NoFrame);
    output->setStyleSheet("ElaPlainTextEdit{background-color:transparent;border:0;}");
    panel->addTab(output, plugin_runtime::desktopText("workbench.output"));
    auto header = new QWidget;
    auto headerLayout = new QHBoxLayout(header); headerLayout->setContentsMargins(0, 0, 0, 0);
    control_->tabs = new detail::HostPageTabs(header); control_->tabs->setObjectName("PluginRuntimePageTabs");
    headerLayout->setSpacing(8);
    headerLayout->addWidget(control_->tabs, 1);
    window->setCentralCustomWidget(header);
    detail::installWorkbenchPanes(window.get(), control_->navigation, panel);
    panel->hide();
    auto statusBar = new detail::WorkbenchStatusBar(window.get());
    window->setStatusBar(statusBar);
    control_->services = detail::createUiServices(control_->scheduler, commandList, statusBar->notificationText());
    std::weak_ptr<detail::ShellControl> outputWeak = control_;
    detail::WindowAccess outputAccess = [outputWeak](const std::function<void()>& action) {
        if (auto state = outputWeak.lock(); state && state->open) {
            detail::ShellControl::NavigationAccess access(*state);
            action();
        }
    };
    control_->output = detail::createOutput(control_->scheduler, output, outputAccess);
    control_->statusContributions = detail::createStatusContributions(control_->scheduler, control_->services,
        statusBar, outputAccess);
    statusBar_ = detail::statusBarService(control_->statusContributions);
    output_ = detail::ContributionServices::create<OutputService>(detail::outputEndpoint(control_->output));
    pages_ = detail::ContributionServices::create<UiPagesService>(control_);
    startPage_ = std::make_shared<StartService>(control_);
    commands_ = detail::ContributionServices::create<CommandService>(detail::commandsEndpoint(control_->services));
    notifications_ = detail::ContributionServices::create<NotificationService>(detail::notificationsEndpoint(control_->services));
    control_->management =
        detail::createManagement(window.get(), control_->scheduler, pages_, commands_, notifications_,
                                 [outputWeak](QWidget* origin) {
                                     if (auto shell = outputWeak.lock(); shell && shell->open)
                                         (void)detail::showNotificationCenter(shell->services, origin);
                                 });
    detail::setOutputSourceResolver(control_->output, [outputWeak](InstanceId id) {
        const auto shell = outputWeak.lock();
        return shell ? detail::outputPluginName(shell->management, id) : QString{};
    });
    detail::setOutputConfigurationResolver(control_->output, [outputWeak](ContextIdentity owner) {
        const auto shell = outputWeak.lock();
        return shell ? detail::outputConfigurationKey(shell->management, owner) : QString{};
    });
    control_->managementPage = detail::managementWidget(control_->management);
    control_->managementKey = "plugin_runtime:management";
    management_ = detail::ContributionServices::create<ManagementController>(control_->management);
    diagnostics_ = detail::ContributionServices::create<DiagnosticsService>(detail::diagnosticsEndpoint(control_->management));
    ElaActionCommander::getInstance()->setIsMessageDisplayEnable(false);
    std::weak_ptr<detail::ShellControl> weak = control_;
    control_->workbench = detail::createWorkbench(
        window.get(), control_->navigation, control_->tabs, panel, output, commandPanel, control_->safeKey, control_->managementKey,
        {[weak](const QString& key, bool remember) {
             auto state = weak.lock();
             return state ? state->selectKey(key, remember)
                          : Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell expired"));
         },
         [weak] {
             if (auto state = weak.lock(); state && state->open) {
                 detail::ShellControl::NavigationAccess access(*state);
                 detail::refreshManagement(state->management);
             }
         },
         [weak] {
             if (auto state = weak.lock())
                 state->selectEmpty();
         },
         [weak] {
             detail::HomeCatalogue catalogue;
             auto state = weak.lock();
             if (!state || !state->open)
                 return catalogue;
             const auto home = detail::managementHomeSnapshot(state->management);
             if (!state->open)
                 return catalogue;
             catalogue.allowFallback = home.allowContributions;
             for (const auto id : home.hidden)
                 catalogue.hidden.insert(QString::number(id.value()));
             auto instances = detail::homeInstances(home);
             if (auto dialog = state->extensionDialog) {
                 const auto plugin = dialog->visibleWorkspacePlugin();
                 if (!plugin.isEmpty())
                     dialog->refreshWorkspace(plugin, home.diagnostics
                         ? detail::extensionWorkspace(*state, *home.diagnostics, instances, plugin)
                         : detail::ExtensionWorkspace{});
             }
             if (!state->open || !home.diagnostics)
                 return catalogue;
             const auto& snapshot = *home.diagnostics;
             if (state->extensions && snapshot.configuration &&
                 state->extensionRevision != snapshot.configuration->revision) {
                 state->extensionRevision = snapshot.configuration->revision;
                 QTimer::singleShot(0, state->window, [weak] {
                     if (auto shell = weak.lock()) shell->refreshExtensions();
                 });
             }
             catalogue.canAddPlugin = !snapshot.kernel.closing && snapshot.configuration &&
                                      snapshot.configuration->open && snapshot.configuration->canEdit &&
                                      !snapshot.configuration->availablePlugins.empty();
             catalogue.plugins = std::move(instances);
             return catalogue;
         },
         [weak](const std::function<void()>& action) {
             if (auto state = weak.lock(); state && state->open) {
                 detail::ShellControl::NavigationAccess access(*state);
                 action();
             }
         },
         [weak](const QString& id, bool enabled, std::uint64_t revision) {
             auto state = weak.lock();
             if (!state || !state->open)
                 return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
             detail::ShellControl::NavigationAccess access(*state);
             return detail::setInstancePower(*state, id, enabled, revision);
         },
         [weak] {
             auto state = weak.lock();
             if (!state || !state->open)
                 return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
             detail::ShellControl::NavigationAccess access(*state);
             return detail::showNotificationCenter(state->services);
         },
         [weak](const QString& id, bool configuration) {
             auto state = weak.lock();
             if (!state || !state->open)
                 return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
             detail::ShellControl::NavigationAccess access(*state);
             return detail::showManagementDialog(state->management, id, configuration);
         },
         [weak] {
             auto state = weak.lock();
             if (!state || !state->open)
                 return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
             detail::ShellControl::NavigationAccess access(*state);
             return detail::showAddPluginDialog(state->management);
         },
         [weak] {
             auto state = weak.lock();
             if (!state || !state->open || !state->configurationHandler)
                 return Result<void>::failure(
                     makeError(ErrorCode::InvalidArgument, "configuration file editor unavailable"));
             detail::ShellControl::NavigationAccess access(*state);
             auto callback = state->configurationHandler;
             return callback();
         },
         [weak] {
             auto state = weak.lock();
             return state && state->open && static_cast<bool>(state->configurationHandler);
         },
         [weak] {
             auto state = weak.lock();
             if (!state || !state->open)
                 return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
             if (!state->modulesHandler)
                 return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "module management unavailable"));
             detail::ShellControl::NavigationAccess access(*state);
             try {
                 const auto callback = state->modulesHandler;
                 if (!state->open)
                     return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
                 const auto result = callback();
                 return state->open ? result
                                    : Result<void>::failure(
                                          makeError(ErrorCode::ContextClosing, "shell closed during module request"));
             } catch (const std::exception& error) {
                 return Result<void>::failure(makeError(ErrorCode::CallbackFailed, error.what()));
             } catch (...) {
                 return Result<void>::failure(makeError(ErrorCode::CallbackFailed, "module handler threw"));
             }
         },
         [weak] {
             const auto state = weak.lock();
             return state && state->open && static_cast<bool>(state->modulesHandler);
         }},
        settingsFile, control_->output);
    window->addFooterNode(plugin_runtime::desktopText("settings.title"), detail::workbenchSettings(control_->workbench), control_->settingsKey, 0, ElaIconType::GearComplex);
    window->addFooterNode(detail::productText("workbench.about"), control_->aboutActionKey, 0, ElaIconType::CircleInfo);
    for (const auto& entry : {std::make_pair(control_->safeKey, plugin_runtime::desktopText("workbench.start")),
                             std::make_pair(control_->settingsKey, plugin_runtime::desktopText("settings.title"))})
        detail::registerWorkbenchPage(control_->workbench, entry.first, entry.second);
    detail::selectWorkbenchPage(control_->workbench, control_->safeKey);
    detail::configureNotificationCenter(control_->services,window.get(),[weak](InstanceId id){
        if (auto state=weak.lock(); state && state->open) return detail::outputPluginName(state->management,id);
        return QString{};
    });
    detail::setNotificationMuted(control_->services,window->property("PluginRuntimeDoNotDisturb").toBool());
    detail::setAddedInstanceAction(control_->management, [weak, home = QPointer<detail::HomePage>(safe)](const QString& path) {
        auto state = weak.lock();
        if (!state || !state->open || !home)
            return;
        detail::ShellControl::NavigationAccess access(*state);
        if (!state->selectKey(state->safeKey).hasValue())
            return;
        detail::refreshWorkbenchPresentation(state->workbench);
        if (state->open && home) {
            state->window->activateWindow();
            if (state->open && home)
                home->focusInstance("configuration:" + path);
            if (state->open && state->window)
                static_cast<detail::WorkbenchStatusBar*>(state->window->statusBar())->showFeedback(
                    plugin_runtime::desktopText("workbench.addedToTheWorkspaceTargetUseConfigure").arg(path), 7000);
        }
    });
    detail::setManagementLogAction(control_->management,[weak](InstanceId instance,const std::string& path,QWidget* origin){
        if (auto state=weak.lock(); state && state->open)
            detail::showOutput(state->output,{},instance,origin,{},QString::fromStdString(path));
    });
    detail::configureCommandPanel(control_->services, commandPanel, detail::workbenchCommands(control_->workbench),
                                  control_->output, outputAccess);
    detail::installOutputTools(control_->output, panel);
    detail::installProblemsPanel(panel, diagnostics_, control_->output, outputAccess, [weak](InstanceId id, const QString& path) {
        auto state = weak.lock();
        if (!state || !state->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closed"));
        detail::ShellControl::NavigationAccess access(*state);
        if (!path.isEmpty()) return detail::showManagementDialog(state->management, "configuration:" + path, true);
        if (!id.valid()) return state->configurationHandler ? state->configurationHandler() : Result<void>::failure(makeError(ErrorCode::InvalidArgument, "configuration editor unavailable"));
        return detail::showManagementDialog(state->management, QString::number(id.value()));
    }, [status = QPointer<detail::WorkbenchStatusBar>(statusBar)](int errors, int warnings, bool available) {
        if (status) status->setProblems(errors, warnings, available);
    });
    (void)detail::appendOutput(control_->output, {}, "platform", plugin_runtime::desktopText("workbench.workbenchInitialized").toStdString());
    // ElaWindow 转发信号发生在堆栈切换之前；直接监听其后注册的原生信号，记录实际已切换页面。
    const QPointer<QAction> aboutAction(window->findChild<QAction*>("PluginRuntimeOpenAbout"));
    QObject::connect(control_->navigation.data(), &ElaNavigationBar::navigationNodeClicked, window.get(), [weak, aboutAction](ElaNavigationType::NavigationNodeType, const QString& key, bool) {
        if (auto state = weak.lock(); state && state->open) {
            detail::ShellControl::NavigationAccess access(*state);
            if (key == state->aboutActionKey) {
                if (aboutAction) aboutAction->trigger();
            } else {
                state->syncSelection(key);
            }
        }
    });
    QObject::connect(control_->tabs, &QTabBar::currentChanged, window.get(), [weak](int index) {
        if (auto state = weak.lock()) {
            if (!state->open || index < 0) return;
            detail::ShellControl::NavigationAccess access(*state);
            state->navigation->navigation(state->tabs->tabData(index).toString(), false);
        }
    });
    control_->navigation->setNavigationGuard([weak](const QString& key) {
        auto state = weak.lock();
        if (!state) return false;
        if (key == state->safeKey) return true;
        if (!state->open) return false;
        auto found = state->rows.find(key);
        if (found == state->rows.end()) return true;
        auto page = found->second.lock();
        return page && page->presentable() && page->guard && page->guard().hasValue();
    });
    // 固定版本只对鼠标发出导航信号；键盘 currentIndex 变化经同一原生入口派发。
    QObject::connect(control_->navigationView->selectionModel(), &QItemSelectionModel::currentChanged, window.get(), [weak](const QModelIndex& index, const QModelIndex&) {
        if (auto state = weak.lock()) {
            if (!state->open || !index.isValid()) return;
            detail::ShellControl::NavigationAccess access(*state);
            QMetaObject::invokeMethod(state->navigationView, "navigationClicked", Qt::DirectConnection, Q_ARG(QModelIndex, index));
        }
    });
    auto gate = new detail::InputGate(window.get(), weak);
    QCoreApplication::instance()->installEventFilter(gate);
    QObject::connect(window.get(), &ElaWindow::closeButtonClicked, window.get(), [weak] { if (auto state = weak.lock()) state->requestClose(); });
    std::unique_ptr<QObject> owned = std::make_unique<detail::WindowOwner>(window.get(), std::move(translator));
    window.release();
    control_->windowResource.emplace(owned, control_->scheduler);
}
/** @brief 只释放宿主句柄，Qt 对象继续由应用线程的守卫管理。 */
ElaShell::~ElaShell() = default;
Result<void> ElaShell::bindExtensions(std::shared_ptr<ExtensionControls> controls,
                                      std::function<Task<qint64>(QString)> repositoryStars,
                                      detail::PlatformUpdateAccess platformUpdate,
                                      detail::GitHubAccountAccess gitHubAccount, detail::SuiteAccess suites) const
{
    if (!control_->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "extension controls require owner thread"));
    if (!control_->open || !control_->window)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
    if (!controls || !controls->list || !controls->preview || !controls->apply || control_->extensions)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "invalid or duplicate extension binding"));
    std::weak_ptr<detail::ShellControl> weak = control_;
    const auto readWorkspace = [weak](const QString& plugin) {
        if (auto state = weak.lock(); state && state->open) {
            detail::ShellControl::NavigationAccess access(*state);
            const auto snapshot = detail::managementHomeSnapshot(state->management);
            if (state->open && snapshot.diagnostics)
                return detail::extensionWorkspace(*state, *snapshot.diagnostics, detail::homeInstances(snapshot), plugin);
        }
        return detail::ExtensionWorkspace{};
    };
    auto present = [weak, readWorkspace](ExtensionAction action, const QString& plugin, const QString& key) {
        auto state = weak.lock();
        if (!state || !state->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
        detail::ShellControl::NavigationAccess access(*state);
        if (action == ExtensionAction::AddInstance) return detail::showAddPluginDialog(state->management, plugin);
        if (action == ExtensionAction::ShowLogs && key.isEmpty()) {
            const auto source = plugin.isEmpty() ? QStringLiteral("platform") : QStringLiteral("plugin/") + plugin;
            detail::showOutput(state->output, {}, {}, QApplication::focusWidget(), {}, {}, 0, source);
            return Result<void>::success();
        }
        if (plugin.isEmpty() || key.isEmpty()) return detail::unavailableWorkspaceInstance();
        const auto workspace = readWorkspace(plugin);
        if (!state->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
        const auto* instance = detail::findWorkspaceInstance(workspace, key);
        if (!instance) return detail::unavailableWorkspaceInstance();
        if (action == ExtensionAction::Configure && !instance->catalogOnly)
            return detail::showManagementDialog(state->management, instance->id, instance->configuration);
        if (action == ExtensionAction::ShowLogs) {
            const auto path = instance->configuration ? key.mid(detail::configurationInstancePrefix.size()) : QString{};
            detail::showOutput(state->output, {}, instance->actualInstance, QApplication::focusWidget(), {}, path);
            return Result<void>::success();
        }
        return detail::unavailableWorkspaceInstance();
    };
    auto power = [weak, readWorkspace](const QString& plugin, const QString& key, bool enabled, std::uint64_t revision) {
        auto state = weak.lock();
        if (!state || !state->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
        detail::ShellControl::NavigationAccess access(*state);
        if (plugin.isEmpty() || key.isEmpty()) return detail::unavailableWorkspaceInstance();
        const auto workspace = readWorkspace(plugin);
        if (!state->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
        const auto* instance = detail::findWorkspaceInstance(workspace, key);
        if (!instance || instance->catalogOnly) return detail::unavailableWorkspaceInstance();
        return detail::setInstancePower(*state, key, enabled, revision);
    };
    detail::ShellControl::NavigationAccess access(*control_);
    const auto refresh = [weak] { if (auto state = weak.lock()) state->refreshExtensions(); };
    control_->extensions = controls;
    control_->extensionDialog = new detail::ExtensionDialog(control_->scheduler, controls, readWorkspace, present, power,
        refresh, control_->window, control_->extensionChangelogStateFile, std::move(repositoryStars));
    control_->extensionDialog->suites = std::move(suites);
    detail::registerPlatformCommands(control_->services,
        detail::bindWorkbenchExtensions(control_->workbench, control_->extensionDialog, controls, control_->scheduler,
                                        refresh, std::move(platformUpdate), std::move(gitHubAccount)));
    const auto update = [weak] {
        const auto state = weak.lock();
        if (!state || !state->open) return;
        detail::ShellControl::NavigationAccess projection(*state);
        if (state->extensions->outputSources) {
            const auto sources = state->extensions->outputSources();
            if (sources.hasValue()) {
                // Register provenance synchronously, before the service activates new instances.
                for (const auto& source : sources.value())
                    (void)detail::registerQtOutputRuntime(state->output, source.runtime, source.generation, source.moduleId,
                                                          source.moduleVersion, source.pluginId);
            }
        }
        state->refreshExtensions();
        if (state->open) (void)detail::refreshManagement(state->management);
    };
    if (controls->observe) {
        auto subscription = controls->observe(update);
        if (control_->open) control_->extensionSubscription = std::move(subscription);
    }
    update();
    return Result<void>::success();
}
/** @brief 共享服务 facade 不暴露 Ela 对象，也不形成服务/窗口所有权环。 */
std::shared_ptr<UiPagesService> ElaShell::pages() const { return pages_; }
std::shared_ptr<StartPageServiceV1> ElaShell::startPage() const { return startPage_; }
/** @brief 命令服务只借用宿主后端，不把第三方控件传给插件。 */
std::shared_ptr<CommandService> ElaShell::commands() const { return commands_; }
std::shared_ptr<StatusBarServiceV1> ElaShell::statusBar() const { return statusBar_; }
/** @brief 通知服务只接收值类型，宿主关闭后拒绝提交。 */
std::shared_ptr<NotificationService> ElaShell::notifications() const { return notifications_; }
std::shared_ptr<OutputService> ElaShell::output() const { return output_; }
Result<std::uint64_t> ElaShell::writeOutput(std::string text, OutputLevel level) const
{
    return detail::appendOutput(control_->output, {}, "platform", std::move(text), level);
}
Result<std::uint64_t> ElaShell::writeOutput(std::string text, OutputLevel level, OutputDiagnostic diagnostic) const
{
    return detail::appendOutput(control_->output, {}, "platform", std::move(text), level, true, {},
                                std::move(diagnostic));
}
Result<std::uint64_t> ElaShell::writeNativeOutput(const module::NativeLogEvent& event) const
{
    return detail::appendNativeOutput(control_->output, event);
}
Result<void> ElaShell::registerQtOutputRuntime(RuntimeId runtime, GenerationId generation,
                                               const std::string& moduleId, const std::string& moduleVersion,
                                               const std::string& pluginId) const
{
    return detail::registerQtOutputRuntime(control_->output, runtime, generation, moduleId, moduleVersion, pluginId);
}
Result<void> detail::attachDesktopArchive(ElaShell& shell, const std::shared_ptr<DesktopArchive>& archive)
{
    const auto state = shell.control_;
    if (!state->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "archive requires shell owner"));
    if (!state->open || state->archive || !archive)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "archive cannot be attached to this shell"));
    const auto attached = detail::setOutputArchive(state->output, archive);
    if (!attached.hasValue())
        return attached;
    state->archive = archive;
    detail::setNotificationArchive(state->services, archive);
    return Result<void>::success();
}
Result<void> ElaShell::detachArchive() const
{
    const auto state = control_;
    if (!state->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "archive requires shell owner"));
    if (!state->open)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
    if (!state->archive) return Result<void>::success();
    const auto detached = detail::detachOutputArchive(state->output);
    if (!detached.hasValue()) return detached;
    detail::setNotificationArchive(state->services, {});
    state->archive.reset();
    return Result<void>::success();
}

Result<void> ElaShell::showOutputEvent(std::uint64_t sequence,QWidget* origin) const
{
    if (!control_->scheduler->isCurrentThread()) return Result<void>::failure(makeError(ErrorCode::WrongThread,"output navigation requires shell owner"));
    if (!control_->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing,"shell closing"));
    detail::ShellControl::NavigationAccess access(*control_);
    detail::showOutput(control_->output,sequence,{},origin);
    return Result<void>::success();
}
/** @brief 普通插件不获得管理控制器，宿主自行决定何时绑定 Kernel。 */
std::shared_ptr<ManagementController> ElaShell::management() const { return management_; }
/** @brief 只读服务的快照不包含 Kernel、Instance 或 Qt 对象。 */
std::shared_ptr<DiagnosticsService> ElaShell::diagnostics() const { return diagnostics_; }
/** @brief 永久管理页不依赖任意插件贡献，缺服务或插件失败时仍可进入。 */
Result<void> ElaShell::showManagement() const
{
    auto control = control_;
    if (!control->scheduler->isCurrentThread()) return Result<void>::failure(makeError(ErrorCode::WrongThread, "management navigation requires owner thread"));
    return control->selectManagement();
}
/** @brief 显示窗口之前验证外壳门禁，关闭后不会重新打开已释放窗口。 */
Result<void> ElaShell::show() const
{
    if (!control_->scheduler->isCurrentThread()) return Result<void>::failure(makeError(ErrorCode::WrongThread, "shell show requires owner thread"));
    if (!control_->open || !control_->window) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
    auto* target = hasExternalLayout() ? static_cast<QWidget*>(control_->layoutWindow.data()) :
                                         static_cast<QWidget*>(control_->window.data());
    if (target->isMinimized()) target->showNormal();
    else target->show();
    target->raise();
    target->activateWindow();
    return Result<void>::success();
}

Result<void> ElaShell::attachLayout(const Context& owner, desktop::Window selected) const
{
    return control_->attachLayout(owner, std::move(selected));
}

Result<void> detail::ShellControl::attachLayout(const Context& owner, desktop::Window selected)
{
    auto state = shared_from_this();
    if (!state->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "Desktop layout requires application thread."));
    const auto identity = owner.identity();
    if (!identity.hasValue()) return Result<void>::failure(identity.error());
    auto root = selected.root.get();
    auto slot = selected.workspace;
    if (!state->open || !state->window || state->layoutWindow || !root || root->parent() ||
        root->thread() != qApp->thread() || !root->isWindow() || root->isVisible() ||
        root->testAttribute(Qt::WA_DeleteOnClose) || !slot || !root->isAncestorOf(slot) ||
        !slot->layout() || slot->layout()->count())
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "Desktop requires an unused root and empty workspace layout."));
    auto resource = std::make_shared<std::optional<qt::QObjectResource>>();
    auto window = state->window;
    const auto flags = window->windowFlags();
    const auto barHeight = window->getAppBarHeight();
    auto activation = owner.awaitActive();
    if (const auto ready = activation.tryResult(); ready && !ready->hasValue())
        return Result<void>::failure(ready->error());
    auto presentation = owner.presentation(state->scheduler, {[weak = weak_from_this()] {
        if (auto shell = weak.lock()) shell->presentLayout();
    }, {}});
    if (!presentation.hasValue()) return Result<void>::failure(presentation.error());
    const auto cleanup = owner.afterCleanup([state, resource, window, flags, barHeight] {
        if (!*resource) return completedTask();
        const bool restoreWindow = state->layoutWindow && state->layoutWindow->isVisible() &&
                                   state->open && !state->closeRequested;
        if (state->layoutWindow) state->layoutWindow->hide();
        if (state->layoutAttached && window) {
            window->hide();
            window->setParent(nullptr, flags);
            window->setAppBarHeight(barHeight);
            if (restoreWindow) window->show();
        }
        state->layoutWindow.clear();
        state->layoutSlot.clear();
        state->layoutOwner.reset();
        state->layoutActivation.reset();
        state->layoutPresentable = {};
        state->layoutObservation.reset();
        state->layoutAttached = false;
        return (*resource)->close();
    }, "desktop.layout.release");
    if (!cleanup.hasValue()) return cleanup;
    std::unique_ptr<QObject> adopted(std::move(selected.root));
    resource->emplace(adopted, state->scheduler);
    state->layoutWindow = root;
    state->layoutSlot = slot;
    state->layoutOwner = identity.value();
    state->layoutActivation.emplace(std::move(activation));
    state->layoutPresentable = std::move(presentation.value().visible);
    state->layoutObservation = std::move(presentation.value().observation);
    state->layoutActivation->thenOn(state->scheduler, [weak = weak_from_this()](const Result<ActiveReport>& result) {
        if (result.hasValue())
            if (auto shell = weak.lock()) shell->presentLayout();
    });
    state->presentLayout();
    return Result<void>::success();
}

void detail::ShellControl::presentLayout()
{
    if (!open || layoutAttached || !window || !layoutWindow || !layoutSlot ||
        !layoutActivation || !layoutPresentable || !layoutPresentable()) return;
    const auto active = layoutActivation->tryResult();
    if (!active || !active->hasValue()) return;
    NavigationAccess access(*this);
    const bool wasVisible = window->isVisible();
    layoutAttached = true;
    new detail::DesktopCloseFilter(layoutWindow, weak_from_this());
    window->setAppBarHeight(0);
    window->setParent(layoutSlot, Qt::Widget);
    layoutSlot->layout()->addWidget(window);
    window->show();
    if (wasVisible && open) layoutWindow->show();
}

bool ElaShell::hasExternalLayout() const
{
    return control_->layoutWindow && control_->window && control_->layoutWindow->isAncestorOf(control_->window);
}

bool ElaShell::isVisible() const
{
    return control_->window && control_->window->isVisible() &&
           (!hasExternalLayout() || control_->layoutWindow->isVisible());
}

Result<void> ElaShell::invokeLayoutAction(const Context& owner, desktop::Action action) const
{
    if (!control_->scheduler->isCurrentThread() || !control_->open || !hasExternalLayout())
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "Desktop layout unavailable."));
    const auto identity = owner.identity();
    if (!identity.hasValue()) return Result<void>::failure(identity.error());
    if (!control_->layoutOwner || control_->layoutOwner->instance != identity.value().instance ||
        control_->layoutOwner->epoch != identity.value().epoch)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "Desktop action is reserved for the attached layout."));
    const char* name = nullptr;
    switch (action) {
    case desktop::Action::Home: name = "PluginRuntimeOpenHome"; break;
    case desktop::Action::Extensions: name = "PluginRuntimeOpenExtensions"; break;
    case desktop::Action::Settings: name = "PluginRuntimeOpenSettings"; break;
    case desktop::Action::Commands: name = "PluginRuntimeOpenCommands"; break;
    case desktop::Action::Output: name = "PluginRuntimeOpenOutput"; break;
    case desktop::Action::Notifications: name = "PluginRuntimeOpenNotifications"; break;
    }
    auto command = name ? control_->window->findChild<QAction*>(QString::fromLatin1(name)) : nullptr;
    if (!command || !command->isEnabled())
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "Desktop action unavailable."));
    command->trigger();
    return Result<void>::success();
}
/** @brief 该回调只属于宿主，不作为普通插件的任意命令执行入口。 */
Result<void> ElaShell::onCloseRequested(std::function<void()> callback) const
{
    if (!control_->scheduler->isCurrentThread()) return Result<void>::failure(makeError(ErrorCode::WrongThread, "shell close handler requires owner thread"));
    if (!control_->open) return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
    if (!callback) return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "empty close handler"));
    control_->closeHandler = std::move(callback);
    return Result<void>::success();
}
/** @brief 平台入口只有宿主可以配置，不把管理回调注册为插件服务。 */
Result<void> ElaShell::onConfigurationRequested(std::function<Result<void>()> callback) const
{
    const auto state = control_;
    if (!state->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "configuration handler requires owner thread"));
    if (!state->open)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
    if (!callback)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "empty configuration handler"));
    detail::ShellControl::NavigationAccess access(*state);
    auto previous = std::exchange(state->configurationHandler, std::move(callback));
    previous = {};
    if (state->open) detail::refreshWorkbenchHostActions(state->workbench);
    return state->open ? Result<void>::success()
                       : Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closed during configuration binding"));
}
/** @brief 仅宿主接入模块窗口；更新纯菜单状态，不读取目录或执行配置 provider。 */
Result<void> ElaShell::onModulesRequested(std::function<Result<void>()> callback) const
{
    const auto state = control_;
    if (!state->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "module handler requires owner thread"));
    if (!state->open)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closing"));
    if (!callback)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "empty module handler"));
    detail::ShellControl::NavigationAccess access(*state);
    auto previous = std::move(state->modulesHandler);
    state->modulesHandler = std::move(callback);
    previous = {};
    if (!state->open)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closed during module binding"));
    detail::refreshWorkbenchHostActions(state->workbench);
    return state->open
               ? Result<void>::success()
               : Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell closed during module binding"));
}
/** @brief 仅重置尚未进入销毁的关闭请求，允许保存冲突处理后再次正常退出。 */
Result<void> ElaShell::cancelCloseRequest() const
{
    auto control = control_;
    if (!control->scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "cancel close requires owner thread"));
    if (!control->open || control->closing)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "shell already closing"));
    control->closeRequested = false;
    detail::resumeWorkbenchUpdatesAfterCloseCancellation(control->workbench);
    return Result<void>::success();
}
/** @brief 关闭期间不停止 Qt 循环，等待贡献清理完成后才删除窗口树。 */
Task<void> ElaShell::close() const
{
    auto control = control_;
    if (!control->scheduler->isCurrentThread()) return failedTask(makeError(ErrorCode::WrongThread, "shell close requires owner thread"));
    return control->close();
}
} // namespace plugin_runtime::ui
