/** @file workbench.cpp
 * @brief 用真实 Qt/Ela 验证窗口历史、搜索、页签及设置与贡献生命周期的协作。
 */
#include <plugin_runtime/kernel.hpp>
#include "ela_shell_p.hpp"
#include "workbench_status_p.hpp"

#include <ElaApplication.h>
#include <ElaFlowLayout.h>
#include <ElaMenu.h>
#include <ElaMenuBar.h>
#include <ElaNavigationBar.h>
#include <ElaPopularCard.h>
#include <ElaScrollPageArea.h>
#include <ElaSuggestBox.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>
#include <ElaWindow.h>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDialog>
#include <QEventLoop>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyleOption>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace plugin_runtime;
using namespace plugin_runtime::ui;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x))                                                                                                      \
            throw std::runtime_error(std::string(#x) + " at " + std::to_string(__LINE__));                             \
    } while (false)

/** @brief 以真实 Qt 循环等待状态变化，超时只作为故障保护。 */
void until(const std::function<bool()>& done, const char* expectation = nullptr)
{
    QEventLoop loop;
    QTimer poll, deadline;
    deadline.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (done())
            loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start(5);
    deadline.start(5000);
    if (!done())
        loop.exec();
    if (expectation && !done()) throw std::runtime_error(expectation);
    CHECK(done());
}

/** @brief 等待真实事件循环中的任务，超时必须失败。 */
template <class T> void wait(const Task<T>& task)
{
    QEventLoop loop;
    QTimer poll, deadline;
    deadline.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (task.isReady())
            loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start(1);
    deadline.start(5000);
    if (!task.isReady())
        loop.exec();
    CHECK(task.isReady() && task.tryResult()->hasValue());
}
/** @brief 每个窗口使用独立外壳，测试不依赖 Ela 全局路由历史。 */
struct Scene {
    std::shared_ptr<qt::QtScheduler> scheduler = std::make_shared<qt::QtScheduler>();
    std::shared_ptr<Kernel> kernel = std::make_shared<Kernel>(scheduler);
    ElaShell shell{scheduler};
    QPointer<ElaWindow> window;
    std::optional<PageHandle> first, second;
    std::optional<Instance> instance;
    /** @brief 以独立窗口内的 key 注册两个页面。 */
    Scene()
    {
        auto runtime =
            kernel
                ->registerPlugin("workbench",
                                 [&](Context context) {
                                     first = shell.pages()
                                                 ->add(context, {"first", "Alpha", "Example",
                                                                 [] {
                                                                     auto editor = std::make_unique<QLineEdit>();
                                                                     editor->setObjectName("WorkbenchPluginEditor");
                                                                     return editor;
                                                                 }})
                                                 .value();
                                     second = shell.pages()
                                                  ->add(context, {"second", "Beta", "Example",
                                                                  [] { return std::make_unique<QWidget>(); }})
                                                  .value();
                                     return second->ready();
                                 })
                .value();
        instance = kernel->mount(runtime).value();
        wait(instance->ready());
        shell.show().value();
        for (auto widget : QApplication::topLevelWidgets()) {
            auto candidate = qobject_cast<ElaWindow*>(widget);
            if (candidate && !candidate->property("WorkbenchTestClaimed").toBool()) {
                window = candidate;
                candidate->setProperty("WorkbenchTestClaimed", true);
                break;
            }
        }
        CHECK(window);
    }
    /** @brief 精确查找宿主入口，避免误用原生私有控件。 */
    template <class T> T* find(const char* name) const
    {
        auto found = window->findChild<T*>(QString::fromLatin1(name));
        CHECK(found);
        return found;
    }
    /** @brief 菜单触发走真实的工作台控制块。 */
    void action(const char* name) { find<QAction>(name)->trigger(); }
    /** @brief 检查生命周期屏障成功，而不仅检查窗口消失。 */
    void close()
    {
        auto task = kernel->close();
        wait(task);
        CHECK(task.tryResult()->value().quiescent);
        wait(shell.close());
        CHECK(!window);
        CHECK(scheduler->snapshot().value().callbackErrors == 0);
        scheduler->close().value();
    }
};

/** @brief 分支截断、相同页面去重、菜单与工具按钮状态一致。 */
void history()
{
    Scene scene;
    auto back = scene.find<QToolButton>("PluginRuntimeNavigateBack");
    auto forward = scene.find<QToolButton>("PluginRuntimeNavigateForward");
    CHECK(!back->isEnabled() && !forward->isEnabled());
    scene.first->navigate().value();
    scene.second->navigate().value();
    back->click();
    CHECK(scene.first->snapshot().value().current && forward->isEnabled());
    scene.first->navigate().value();
    scene.action("PluginRuntimeMenuForward");
    CHECK(scene.second->snapshot().value().current);
    scene.action("PluginRuntimeMenuBack");
    CHECK(scene.first->snapshot().value().current);
    scene.shell.showManagement().value();
    CHECK(forward->isEnabled() && scene.first->snapshot().value().current);
    scene.action("PluginRuntimeOpenAbout");
    CHECK(forward->isEnabled() && scene.find<QAction>("PluginRuntimeMenuForward")->isEnabled());
    CHECK(scene.first->snapshot().value().current);
    scene.find<QDialog>("PluginRuntimeAboutDialog")->reject();
    scene.action("PluginRuntimeMenuForward");
    CHECK(scene.second->snapshot().value().current);
    back->click();
    CHECK(scene.first->snapshot().value().current);
    scene.close();
}

/** @brief 关闭视图保留 QWidget，左侧/服务重新导航恢复同一页签。 */
void tabs()
{
    Scene scene;
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    CHECK(tabs->count() == 1);
    scene.first->navigate().value();
    const auto count = tabs->count();
    QPointer<QLineEdit> editor = scene.find<QLineEdit>("WorkbenchPluginEditor");
    editor->setText("unsaved plugin state");
    scene.action("PluginRuntimeCloseView");
    CHECK(tabs->count() == count - 1 && scene.first->snapshot().value().widgetAlive);
    scene.first->navigate().value();
    CHECK(tabs->count() == count && scene.first->snapshot().value().current);
    CHECK(editor && scene.find<QLineEdit>("WorkbenchPluginEditor") == editor &&
          editor->text() == "unsaved plugin state");
    scene.action("PluginRuntimeOpenHome");
    scene.action("PluginRuntimeCloseView");
    CHECK(tabs->count() == count - 1);
    scene.close();
}

/** @brief 同一快速打开浮层接受鼠标及键盘，撤页后立即失效，取消时恢复原焦点。 */
void search()
{
    Scene scene;
    auto button = scene.find<QToolButton>("PluginRuntimeCommandCenterButton");
    auto overlay = scene.find<QWidget>("PluginRuntimeCommandPanel");
    auto edit = scene.find<QLineEdit>("PluginRuntimeCommandFilter");
    auto pages = scene.find<QListView>("PluginRuntimeQuickPageList");
    auto commands = scene.find<QListView>("PluginRuntimeCommandList");
    auto editor = scene.find<QLineEdit>("WorkbenchPluginEditor");
    CHECK(QTest::qWaitForWindowExposed(scene.window));
    scene.window->activateWindow();
    CHECK(QTest::qWaitForWindowActive(scene.window));
    auto window = scene.window->windowHandle();

    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(overlay->parentWidget() == scene.window && overlay->isVisible());
    CHECK(edit->hasFocus() && pages->isVisible() && !commands->isVisible());
    QTest::keyClicks(edit, "Alpha");
    CHECK(pages->model()->rowCount() == 1);
    CHECK(pages->model()->index(0, 0).data(Qt::UserRole).toString() == editor->property("ElaPageKey").toString());
    QTest::keyClick(edit, Qt::Key_Return);
    CHECK(scene.first->snapshot().value().current && !overlay->isVisible());

    until([&] { return editor->isVisible(); });
    editor->setFocus();
    until([&] { return QGuiApplication::focusWindow() == window && editor->hasFocus(); });
    QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    until([&] { return overlay->isVisible() && commands->isVisible() && edit->hasFocus(); });
    CHECK(!pages->isVisible() && edit->text() == ">");
    QTest::keyClick(edit, Qt::Key_Backspace);
    CHECK(pages->isVisible() && !commands->isVisible());
    QTest::keyClicks(edit, ">PluginRuntimeOpenOutput");
    CHECK(commands->isVisible() && commands->model()->rowCount() == 1);
    QTest::keyClick(edit, Qt::Key_Escape);
    until([&] { return !overlay->isVisible() && editor->hasFocus(); });

    QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
    until([&] { return pages->isVisible() && edit->hasFocus(); });
    CHECK(edit->text().isEmpty());
    QTest::keyClicks(edit, "Beta");
    CHECK(pages->model()->rowCount() == 1);
    QTest::keyClick(edit, Qt::Key_Return);
    CHECK(scene.second->snapshot().value().current && !overlay->isVisible());

    QTest::mouseClick(button, Qt::LeftButton);
    QTest::keyClicks(edit, "Alpha");
    CHECK(pages->model()->rowCount() == 1);
    wait(scene.first->close());
    until([&] { return pages->model()->rowCount() == 0; });
    CHECK(!scene.first->navigate().hasValue());
    QTest::keyClick(edit, Qt::Key_Return);
    CHECK(scene.second->snapshot().value().current);
    QTest::keyClick(edit, Qt::Key_Escape);
    CHECK(!overlay->isVisible());
    scene.find<QToolButton>("PluginRuntimeNavigateBack")->click();
    CHECK(!scene.first->snapshot().value().current);
    scene.close();
}

/** @brief 检查缩窄和长标题下，状态正文与右侧入口仍各自在可用区域内。 */
void statusBarLayout()
{
    Scene scene;
    auto* bar = static_cast<plugin_runtime::ui::detail::WorkbenchStatusBar*>(scene.find<QStatusBar>("PluginRuntimeStatusBar"));
    auto* summary = scene.find<QLabel>("PluginRuntimeNotification");
    auto* location = scene.find<QToolButton>("PluginRuntimeCurrentPage");
    auto* bell = scene.find<QToolButton>("PluginRuntimeShowNotifications");
    const auto title = QStringLiteral("包含多段内容的较长插件页面标题 ").repeated(12).trimmed();
    const auto message = QStringLiteral("需要处理的工作区提示。").repeated(24);
    CHECK(summary->text().isEmpty());
    CHECK(!bar->findChild<QToolButton*>("PluginRuntimeStatusWorkspace"));
    bar->setPage(title);
    summary->setText(message);
    CHECK(!bar->isSizeGripEnabled());
    const QDir evidence(qEnvironmentVariable("PLUGIN_RUNTIME_STATUS_EVIDENCE"));
    for (auto theme : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(theme);
        for (const auto width : {700, 1180}) {
            scene.window->resize(width, 620);
            QCoreApplication::processEvents();
            const auto rect = [bar](const QWidget* widget) {
                return QRect(widget->mapTo(bar, QPoint{}), widget->size());
            };
            const auto left = rect(summary);
            const auto center = rect(location);
            const auto right = rect(bell);
            CHECK(summary->isVisible() && location->isVisible() && bell->isVisible());
            CHECK(bar->rect().contains(left) && bar->rect().contains(center) && bar->rect().contains(right));
            CHECK(left.right() < center.left() && right.left() > center.right());
            CHECK(qAbs(left.center().y() - right.center().y()) <= 1);
            CHECK(qAbs(center.center().y() - right.center().y()) <= 1);
            CHECK(summary->text() == message && location->text() == title && location->toolTip().contains(title));
            CHECK(location->width() <= 190 && location->fontMetrics().horizontalAdvance(title) > location->width());
            CHECK(!bell->accessibleName().isEmpty() && bell->focusPolicy() != Qt::NoFocus);
            if (qEnvironmentVariableIsSet("PLUGIN_RUNTIME_STATUS_EVIDENCE")) {
                CHECK(evidence.mkpath("."));
                const auto name = QString("status-%1-%2-%3.png")
                    .arg(theme == ElaThemeType::Dark ? "dark" : "light")
                    .arg(width).arg(qRound(bar->devicePixelRatioF() * 100));
                CHECK(scene.window->grab().save(evidence.filePath(name)));
            }
        }
    }
    auto errors = scene.find<QToolButton>("PluginRuntimeStatusErrors");
    auto warnings = scene.find<QToolButton>("PluginRuntimeStatusWarnings");
    bar->showFeedback(QStringLiteral("已更新工作区"), 50);
    CHECK(!summary->isVisible() && errors->isVisible() && warnings->isVisible() &&
          location->isVisible() && bell->isVisible());
    CHECK(scene.find<QLabel>("PluginRuntimeStatusFeedback")->isVisible());
    until([&] { return summary->isVisible(); });

    location->click();
    CHECK(scene.find<QWidget>("PluginRuntimeCommandPanel")->isVisible());
    QTest::keyClick(scene.find<QLineEdit>("PluginRuntimeCommandFilter"), Qt::Key_Escape);

    int selected = -1;
    std::vector<plugin_runtime::ui::detail::StatusBarEntry> entries;
    for (int index = 0; index < 12; ++index) {
        const auto name = QString("Contribution %1 with a long name").arg(index);
        const auto icon = index == 11 ? ElaIconType::CircleInfo : ElaIconType::None;
        entries.push_back({QString::number(index), name, {}, icon, index < 6, true,
                           [&, index] { selected = index; }});
    }
    bar->setPluginEntries(std::move(entries));
    scene.window->resize(700, 620);
    auto overflow = scene.find<QToolButton>("PluginRuntimeStatusOverflow");
    until([&] { return overflow->isVisible(); });
    overflow->click();
    auto menu = overflow->findChild<ElaMenu*>();
    CHECK(menu && !menu->actions().isEmpty());
    auto action = menu->actions().back();
    CHECK(action->text() == "Contribution 11 with a long name");
    CHECK(action->property("ElaIconType").toChar() == QChar(ElaIconType::CircleInfo));
    action->trigger();
    CHECK(selected == 11);
    menu->hide();
    bar->setPluginEntries({});
    CHECK(!overflow->isVisible());
    scene.close();
}

/** @brief 窄窗口菜单使用原子菜单和助记键，入口只绘制省略号。 */
void compactMenu()
{
    Scene scene;
    auto bar = scene.find<ElaMenuBar>("PluginRuntimeMenuBar");
    auto appBar = scene.find<QWidget>("ElaAppBar");
    auto button = scene.find<QToolButton>("PluginRuntimeMenuOverflow");
    auto popup = scene.find<ElaMenu>("PluginRuntimeMenuOverflowPopup");
    scene.window->resize(560, 700);
    until([&] { return button->isVisible() && !bar->isVisible(); });
    const auto actions = popup->actions();
    const auto originals = bar->actions();
    CHECK(button->menu() == popup && actions.size() == 4 && actions.size() == originals.size());
    CHECK(std::equal(actions.cbegin(), actions.cend(), originals.cbegin()));
    const auto fileAction = actions.front();
    auto fileMenu = fileAction->menu();
    CHECK(fileMenu && fileAction->text() == QStringLiteral("&File"));

    const auto withMenu = button->grab().toImage();
    button->setMenu(nullptr);
    const auto withoutMenu = button->grab().toImage();
    button->setMenu(popup);
    CHECK(!withMenu.isNull() && withMenu == withoutMenu);

    const auto captionRight = [&](const QString& text) {
        QStyleOptionMenuItem option;
        option.initFrom(popup);
        option.rect = QRect(0, 0, 260, popup->getMenuItemHeight());
        option.state = QStyle::State_Enabled;
        option.menuItemType = QStyleOptionMenuItem::SubMenu;
        option.font = popup->font();
        option.text = text;
        QImage image(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setFont(popup->font());
        popup->style()->drawControl(QStyle::CE_MenuItem, &option, &painter, popup);
        painter.end();
        // Measure the caption independently of the submenu arrow and mnemonic underline.
        for (int x = image.width() / 2; x >= 0; --x)
            for (int y = 0; y < image.height(); ++y)
                if (qAlpha(image.pixel(x, y))) return x;
        return -1;
    };
    const int plainCaption = captionRight(QStringLiteral("File"));
    CHECK(plainCaption >= 0 && captionRight(fileAction->text()) == plainCaption);

    const auto screenshot = [](QWidget* widget, const QString& part) {
        return widget->grab().save(QCoreApplication::applicationDirPath() + "/compact-menu-" + part + "-" +
                                   QString::number(qRound(widget->devicePixelRatioF() * 100)) + ".png");
    };
    bool opened = false, captured = false, submenuOpened = false;
    QTimer::singleShot(450, popup, [&] {
        opened = QApplication::activePopupWidget() == popup;
        if (!opened) return;
        captured = screenshot(appBar, QStringLiteral("button")) && screenshot(popup, QStringLiteral("popup"));
        QTest::keyClick(popup, Qt::Key_F);
    });
    QTimer::singleShot(850, popup, [&] {
        submenuOpened = fileMenu->isVisible() && QApplication::activePopupWidget() == fileMenu;
        if (submenuOpened) QTest::keyClick(fileMenu, Qt::Key_Escape);
        if (popup->isVisible()) QTest::keyClick(popup, Qt::Key_Escape);
        if (popup->isVisible()) popup->hide();
    });
    QTest::mouseClick(button, Qt::LeftButton);
    until([&] { return opened && captured && submenuOpened && !popup->isVisible() && !fileMenu->isVisible(); });
    scene.window->resize(1200, 800);
    until([&] { return bar->isVisible() && !button->isVisible(); });
    CHECK(bar->actions().front() == fileAction);
    scene.close();
}

/** @brief 逐项点击标题菜单，核对弹窗所在屏幕、水平位置与关闭后的导航状态。 */
void checkMenuAnchors(Scene& scene, ElaMenuBar* menuBar, const QScreen* target)
{
    const auto headers = menuBar->actions();
    CHECK(headers.size() == 4);
    until([&] {
        return menuBar->isVisible() && menuBar->rect().contains(menuBar->actionGeometry(headers.last()));
    });
    const auto initialPage = scene.window->getCurrentNavigationPageKey();
    for (auto* header : headers) {
        auto* popup = qobject_cast<ElaMenu*>(header->menu());
        CHECK(popup);
        const auto anchor = menuBar->actionGeometry(header);
        QTest::mouseClick(menuBar, Qt::LeftButton, {}, anchor.center());
        until([&] { return QApplication::activePopupWidget() == popup && popup->isVisible(); });
        // Qt 会将越过工作区右边缘的菜单向左收回。跨屏时以点击所在的屏幕为准。
        const auto* screen = QGuiApplication::screenAt(menuBar->mapToGlobal(anchor.center()));
        CHECK(screen && screen == target && popup->screen() == screen);
        const auto available = screen->availableGeometry();
        const auto frame = popup->frameGeometry();
        CHECK(frame.width() > 0 && frame.width() <= available.width());
        const int anchorLeft = menuBar->mapToGlobal(anchor.topLeft()).x();
        const int expectedLeft = qBound(available.left(), anchorLeft, available.right() - frame.width() + 1);
        CHECK(qAbs(frame.left() - expectedLeft) <= 12);
        QTest::keyClick(popup, Qt::Key_Escape);
        until([&] { return !popup->isVisible(); });
        CHECK(scene.window->getCurrentNavigationPageKey() == initialPage);
    }
}

/** @brief 在本机可用屏幕间双向移动同一窗口，记录实际切换并在恢复后复查输入。 */
void menuScreens()
{
    CHECK(QGuiApplication::platformName() == "windows");
    const auto screens = QGuiApplication::screens();
    CHECK(!screens.isEmpty());
    QPointer<QScreen> notified;
    Scene scene;
    auto* menuBar = scene.find<ElaMenuBar>("PluginRuntimeMenuBar");
    QPointer<QWindow> window = scene.window->windowHandle();
    CHECK(window);
    QObject::connect(window, &QWindow::screenChanged, window, [&notified](QScreen* screen) { notified = screen; });
    int transitions = 0;
    const auto visit = [&](int index) {
        const auto current = QGuiApplication::screens();
        CHECK(std::equal(current.cbegin(), current.cend(), screens.cbegin(), screens.cend()));
        QPointer<QScreen> target = screens.at(index);
        const auto bounds = target->availableGeometry();
        CHECK(window);
        const int from = screens.indexOf(window->screen());
        CHECK(from >= 0);
        notified.clear();
        scene.window->resize(1200, qMin(800, bounds.height()));
        scene.window->move(bounds.left() + qMax(0, (bounds.width() - scene.window->width()) / 2), bounds.top());
        until([&] { return window && target && window->screen() == target && (from == index || notified == target); },
              "workbench did not switch to the requested screen");
        if (from != index) ++transitions;
        scene.window->showMinimized();
        until([&] { return scene.window->isMinimized(); });
        scene.window->showNormal();
        CHECK(QTest::qWaitForWindowExposed(scene.window));
        CHECK(!scene.window->isMinimized() && window && target && window->screen() == target);
        checkMenuAnchors(scene, menuBar, target);
        CHECK(window && target);
        std::cout << "WIN-06 from=" << from << " to=" << index << " logicalDpi=" << target->logicalDotsPerInch()
                  << " dpr=" << window->devicePixelRatio() << " menus=4" << std::endl;
    };
    visit(0);
    for (int i = 0; i < screens.size() - 1; ++i) {
        if (i > 0) visit(i);
        for (int j = i + 1; j < screens.size(); ++j) {
            visit(j);
            visit(i);
        }
    }
    scene.close();
    std::cout << "WIN-06 screens=" << screens.size() << " transitions=" << transitions << std::endl;
}

/** @brief 设置与菜单使用真实主题、显隐和输出，关闭后动作不再执行。 */
void menus()
{
    Scene scene;
    CHECK(!scene.window->findChild<QWidget*>("PluginRuntimeResourceExplorer"));
    CHECK(!scene.window->findChild<QWidget*>("WorkbenchHostSidebar"));
    auto menuBar = scene.find<ElaMenuBar>("PluginRuntimeMenuBar");
    scene.window->resize(1200, 800);
    CHECK(QTest::qWaitForWindowExposed(scene.window));
    auto navigationButton = scene.find<QToolButton>("PluginRuntimeTitleNavigation");
    auto panelButton = scene.find<QToolButton>("PluginRuntimeTogglePanel");
    auto navigationAction = scene.find<QAction>("PluginRuntimeViewNavigation");
    auto panelAction = scene.find<QAction>("PluginRuntimeViewPanel");
    auto layoutControls = scene.find<QWidget>("PluginRuntimeTitleLayoutControls");
    CHECK(layoutControls->isAncestorOf(navigationButton) && layoutControls->isAncestorOf(panelButton));
    const auto initialPage = scene.window->getCurrentNavigationPageKey();
    checkMenuAnchors(scene, menuBar, scene.window->screen());
    const auto headers = menuBar->actions();
    auto activityFooter = scene.find<QWidget>("PluginRuntimeActivityFooter");
    auto manageButton = scene.find<QToolButton>("PluginRuntimeActivityManage");
    auto manageMenu = scene.find<ElaMenu>("PluginRuntimeActivityManageMenu");
    auto settingsAction = scene.find<QAction>("PluginRuntimeOpenSettings");
    const auto footerButtons = activityFooter->findChildren<QToolButton*>();
    CHECK(footerButtons.size() == 1 && footerButtons.front() == manageButton);
    auto activityView = scene.find<QTreeView>("ElaNavigationView");
    const auto homeRow = activityView->visualRect(activityView->model()->index(0, 0));
    CHECK(homeRow.isValid() && manageButton->height() == homeRow.height());
    CHECK(qAbs(manageButton->width() - homeRow.width()) <= 2);
    CHECK(qAbs(manageButton->mapToGlobal(manageButton->rect().center()).x() -
               activityView->viewport()->mapToGlobal(homeRow.topLeft() + QPoint(19, 0)).x()) <= 1);
    CHECK(3 * manageButton->iconSize().width() / 4 == eApp->getFontPixelSize() + 4);
    CHECK(manageMenu->actions().contains(settingsAction));
    CHECK(!manageMenu->actions().contains(scene.find<QAction>("PluginRuntimeOpenAbout")));
    CHECK(headers.last()->menu()->actions().contains(scene.find<QAction>("PluginRuntimeOpenAbout")));
    QTest::mouseClick(manageButton, Qt::LeftButton, {}, QPoint(1, manageButton->rect().center().y()));
    until([&] { return QApplication::activePopupWidget() == manageMenu; }, "mouse did not open Manage menu");
    CHECK(scene.window->getCurrentNavigationPageKey() == initialPage);
    QTest::keyClick(manageMenu, Qt::Key_Escape);
    until([&] { return !manageMenu->isVisible(); }, "Escape did not dismiss Manage menu");
    CHECK(scene.window->getCurrentNavigationPageKey() == initialPage);
    scene.window->activateWindow();
    until([&] { return scene.window->isActiveWindow(); }, "closing Manage popup did not restore the workbench");
    manageButton->setFocus(Qt::TabFocusReason);
    until([&] { return manageButton->hasFocus(); }, "Manage button could not be focused");
    QTest::keyClick(manageButton, Qt::Key_Return);
    until([&] { return QApplication::activePopupWidget() == manageMenu; }, "Enter did not open Manage menu");
    manageMenu->setActiveAction(settingsAction);
    QTest::keyClick(manageMenu, Qt::Key_Return);
    until([&] { return scene.find<QWidget>("PluginRuntimeSettingsPage")->isVisible() && !manageMenu->isVisible(); },
          "Settings command did not navigate from Manage menu");
    auto settingsSearch = scene.find<QLineEdit>("PluginRuntimeSettingsSearch");
    settingsSearch->setText("invalid query");
    scene.action("PluginRuntimeOpenKeyboardShortcuts");
    CHECK(settingsSearch->text().isEmpty());
    auto settingsNav = scene.find<QListView>("PluginRuntimeSettingsNavigation");
    CHECK(settingsNav->currentIndex().data().toString() == QStringLiteral("Keyboard Shortcuts"));
    scene.action("PluginRuntimeOpenAppearance");
    CHECK(settingsNav->currentIndex().data().toString() == QStringLiteral("Appearance"));
    QTest::mouseClick(navigationButton, Qt::LeftButton);
    CHECK(scene.window->getNavigationBarDisplayMode() == ElaNavigationType::Maximal);
    CHECK(navigationAction->isChecked() && navigationButton->accessibleName().contains(QStringLiteral("Collapse")));
    scene.window->activateWindow();
    until([&] { return scene.window->isActiveWindow(); });
    QTest::keyClick(scene.window->windowHandle(), Qt::Key_B, Qt::ControlModifier);
    CHECK(scene.window->getNavigationBarDisplayMode() == ElaNavigationType::Compact);
    CHECK(!navigationAction->isChecked() && navigationButton->accessibleName().contains(QStringLiteral("Expand")));
    auto theme = scene.find<QComboBox>("PluginRuntimeSettingsTheme");
    theme->setCurrentIndex(1);
    CHECK(eTheme->getThemeMode() == ElaThemeType::Dark);
    scene.action("PluginRuntimeToggleTheme");
    CHECK(theme->currentIndex() == 0);
    auto panel = scene.find<QTabWidget>("WorkbenchHostPanel");
    CHECK(panel->isHidden() && !panelAction->isChecked());
    QTest::keyClick(scene.window->windowHandle(), Qt::Key_J, Qt::ControlModifier);
    CHECK(!panel->isHidden() && panelAction->isChecked() && panelButton->accessibleName().contains(QStringLiteral("Hide")));
    scene.action("PluginRuntimeViewPanel");
    CHECK(panel->isHidden() && !panelAction->isChecked() && panelButton->accessibleName().contains(QStringLiteral("Show")));
    QTest::keyClick(scene.window->windowHandle(), Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(!panel->isHidden() && panelAction->isChecked() && panel->currentWidget() == scene.find<QWidget>("PluginRuntimeProblemsPanel"));
    CHECK(scene.find<QLineEdit>("PluginRuntimeProblemsFilter")->hasFocus());
    QTest::mouseClick(panelButton, Qt::LeftButton);
    CHECK(panel->isHidden() && !panelAction->isChecked());
    QTest::keyClick(scene.window->windowHandle(), Qt::Key_J, Qt::ControlModifier);
    CHECK(!panel->isHidden() && panel->currentWidget() == scene.find<QWidget>("PluginRuntimeProblemsPanel"));
    scene.action("PluginRuntimeViewPanel");
    scene.action("PluginRuntimeOpenCommands");
    CHECK(panel->isHidden() && scene.find<QWidget>("PluginRuntimeCommandPanel")->isVisible());
    CHECK(panel->count()==2 && panel->tabText(0)==QStringLiteral("Output"));
    const auto settingsJson = scene.find<QAction>("PluginRuntimeOpenUserSettingsJson");
    CHECK(settingsJson->text() == QStringLiteral("Open User Settings (JSON)"));
    auto commandFilter = scene.find<QLineEdit>("PluginRuntimeCommandFilter");
    commandFilter->setText(settingsJson->text());
    auto commands = scene.find<QListView>("PluginRuntimeCommandList")->model();
    CHECK(commands->rowCount() == 1 && commands->index(0, 0).data().toString().startsWith(settingsJson->text()));
    QTest::keyClick(commandFilter, Qt::Key_Escape);
    QTest::keyClick(scene.window->windowHandle(), Qt::Key_U, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(!panel->isHidden() && panelAction->isChecked() && panel->currentIndex()==0);
    auto output = scene.find<QPlainTextEdit>("WorkbenchHostOutput");
    scene.shell.writeOutput("<literal output>").value();
    scene.action("PluginRuntimeCopyOutput");
    CHECK(QApplication::clipboard()->text() == output->toPlainText());
    scene.action("PluginRuntimeClearOutput");
    CHECK(output->toPlainText().isEmpty());
    scene.action("PluginRuntimeOpenAbout");
    auto about = scene.find<QDialog>("PluginRuntimeAboutDialog");
    CHECK(about->isVisible() && about->isWindow() && about->parentWidget() == scene.window);
    CHECK(about->findChild<QTabWidget*>("PluginRuntimeAboutTabs")->count() == 2);
    scene.action("PluginRuntimeOpenAbout");
    CHECK(scene.window->findChildren<QDialog*>("PluginRuntimeAboutDialog").size() == 1);
    auto closing = scene.shell.close();
    CHECK(!scene.find<QAction>("PluginRuntimeOpenSettings")->isEnabled());
    wait(closing);
    scene.close();
}

/** @brief 一个窗口的回退不能执行另一个窗口的页面或旧全局命令。 */
void isolation()
{
    Scene first, second;
    first.first->navigate().value();
    second.second->navigate().value();
    first.second->navigate().value();
    first.find<QToolButton>("PluginRuntimeNavigateBack")->click();
    CHECK(first.first->snapshot().value().current && second.second->snapshot().value().current);
    first.close();
    second.find<QToolButton>("PluginRuntimeNavigateBack")->click();
    CHECK(!second.second->snapshot().value().current);
    second.close();
}

/** @brief 切页信号重入其他页面后，历史与页签应反映最终堆栈而非最初请求。 */
void navigationReentry()
{
    Scene scene;
    auto editor = scene.find<QLineEdit>("WorkbenchPluginEditor");
    auto stack = qobject_cast<QStackedWidget*>(editor->parentWidget());
    CHECK(stack);
    bool redirected = false;
    QObject::connect(stack, &QStackedWidget::currentChanged, scene.window, [&](int) {
        if (!redirected && stack->currentWidget() == editor) {
            redirected = true;
            scene.second->navigate().value();
        }
    });
    scene.first->navigate().value();
    CHECK(redirected && scene.second->snapshot().value().current);
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    CHECK(tabs->tabText(tabs->currentIndex()) == "Beta");
    scene.find<QToolButton>("PluginRuntimeNavigateBack")->click();
    CHECK(!scene.first->snapshot().value().current && !scene.second->snapshot().value().current);
    scene.close();
}

/** @brief 建议点击可同步删除搜索框；正在运行的弹层动画也随所有者销毁。 */
void suggestionReentry()
{
    auto parent = std::make_unique<QWidget>();
    QPointer<ElaSuggestBox> search = new ElaSuggestBox(parent.get());
    search->addSuggestion("Alpha");
    parent->show();
    auto edit = search->findChild<QLineEdit*>();
    CHECK(edit);
    search->setSearchText("Alpha");
    QObject::connect(search, &ElaSuggestBox::suggestionClicked, parent.get(),
                     [&](const ElaSuggestBox::SuggestData& data) {
                         CHECK(data.getSuggestText() == "Alpha");
                         delete search.data();
                         CHECK(data.getSuggestText() == "Alpha");
                     });
    QMetaObject::invokeMethod(edit, "returnPressed", Qt::DirectConnection);
    CHECK(!search);
    QTest::qWait(350);
}

/** @brief 关闭最后一个页面后显示空工作区标志，撤销插件仍保留空工作区。 */
void emptyWorkspace()
{
    const auto mark = [](QRgb left) {
        QImage image(160, 80, QImage::Format_RGB32);
        image.fill(Qt::white);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width() / 2; ++x) image.setPixel(x, y, left);
        return QIcon(QPixmap::fromImage(image));
    };
    QApplication::setWindowIcon(mark(qRgb(0, 255, 0)));
    qApp->setProperty("workbench.brand.light", mark(qRgb(255, 0, 0)));
    qApp->setProperty("workbench.brand.dark", mark(qRgb(0, 0, 255)));
    Scene scene;
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    auto empty = scene.find<QWidget>("ElaEmptyWorkbench");
    CHECK(!empty->isVisible());
    scene.action("PluginRuntimeCloseView");
    CHECK(tabs->count() == 0);
    CHECK(empty->isVisible() && empty->focusPolicy() == Qt::NoFocus);
    for (auto theme : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(theme);
        QImage logo(empty->size(), QImage::Format_ARGB32_Premultiplied);
        logo.fill(Qt::transparent);
        empty->render(&logo, {}, {}, QWidget::RenderFlags{});
        QRect ink;
        for (int y = 0; y < logo.height(); ++y)
            for (int x = 0; x < logo.width(); ++x)
                if (qAlpha(logo.pixel(x, y))) ink |= QRect(x, y, 1, 1);
        CHECK(ink.width() > 40 && qAbs(ink.width() - 2 * ink.height()) <= 1);
        CHECK((ink.center() - logo.rect().center()).manhattanLength() <= 3);
        const auto left = logo.pixelColor(ink.left() + ink.width() / 4, ink.center().y());
        const auto right = logo.pixelColor(ink.right() - ink.width() / 4, ink.center().y());
        CHECK(left.alpha() > 0 && left.alpha() < 64 && right.alpha() == left.alpha());
        CHECK(left.red() == (theme == ElaThemeType::Light ? 255 : 0));
        CHECK(left.blue() == (theme == ElaThemeType::Dark ? 255 : 0));
        CHECK(left.green() == 0 && right.red() == 255 && right.green() == 255 && right.blue() == 255);
    }
    CHECK(scene.window->grab().save(QCoreApplication::applicationDirPath() + "/ela-empty-workbench.png"));
    CHECK(!scene.first->snapshot().value().current && scene.first->snapshot().value().widgetAlive);
    scene.find<QToolButton>("PluginRuntimeNavigateBack")->click();
    CHECK(tabs->count() == 1 && !empty->isVisible());
    for (auto action : {"PluginRuntimeOpenPlugins", "PluginRuntimeOpenSettings", "PluginRuntimeOpenAbout"})
        scene.action(action);
    CHECK(tabs->count() == 2);
    scene.find<QDialog>("PluginRuntimeAboutDialog")->reject();
    while (tabs->count() > 0) {
        const auto before = tabs->count();
        scene.action("PluginRuntimeCloseView");
        CHECK(tabs->count() == before - 1);
    }
    CHECK(empty->isVisible());
    wait(scene.instance->stop());
    CHECK(tabs->count() == 0);
    scene.action("PluginRuntimeOpenHome");
    CHECK(tabs->count() == 1 && !empty->isVisible());
    scene.close();
}

/** @brief 分组单击直接打开最近子页，右键选择其他子页，默认页撤销后安全回落。 */
void directActivation()
{
    Scene scene;
    auto view = scene.find<QTreeView>("ElaNavigationView");
    const auto group = view->model()->index(1, 0);
    CHECK(group.isValid());
    QTest::qWait(50);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->visualRect(group).center());
    CHECK(scene.first->snapshot().value().current && !QApplication::activePopupWidget());
    QMetaObject::invokeMethod(view, "customContextMenuRequested", Qt::DirectConnection,
                              Q_ARG(QPoint, view->visualRect(group).center()));
    auto menu = qobject_cast<ElaMenu*>(QApplication::activePopupWidget());
    CHECK(menu && menu->actions().size() == 2);
    menu->actions().back()->trigger();
    menu->hide();
    CHECK(scene.second->snapshot().value().current);
    scene.action("PluginRuntimeCloseView");
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->visualRect(group).center());
    CHECK(scene.second->snapshot().value().current);
    wait(scene.second->close());
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->visualRect(group).center());
    CHECK(scene.first->snapshot().value().current && !QApplication::activePopupWidget());
    scene.close();
}

/** @brief 未绑定扩展清单的页面贡献卡片保持只读，撤销时及时清理。 */
void homeCards()
{
    Scene scene;
    auto home = scene.find<QWidget>("PluginRuntimeWelcomePage");
    auto cards = home->findChildren<ElaScrollPageArea*>("PluginRuntimePluginCard");
    CHECK(cards.size() == 1);
    QPointer<ElaScrollPageArea> card = cards.front();
    CHECK(card->width() == 146 && card->height() == 78);
    QTest::mouseClick(card, Qt::LeftButton);
    CHECK(home->isVisible() && !scene.first->snapshot().value().current);
    scene.second->navigate().value();
    scene.action("PluginRuntimeOpenHome");
    QTest::mouseClick(card, Qt::LeftButton);
    CHECK(home->isVisible() && !scene.second->snapshot().value().current);
    scene.action("PluginRuntimeOpenHome");
    QEvent enter(QEvent::Enter);
    QCoreApplication::sendEvent(card, &enter);
    QTest::qWait(520);
    QPointer<QWidget> floater = home->findChild<QWidget*>("ElaPopularCardFloater");
    CHECK(!floater);
    wait(scene.instance->stop());
    QTest::qWait(350);
    CHECK(!card && !floater && home->findChildren<ElaScrollPageArea*>("PluginRuntimePluginCard").isEmpty());
    scene.close();
    auto parent = std::make_unique<QWidget>();
    QPointer<ElaPopularCard> reentrant = new ElaPopularCard(parent.get());
    QObject::connect(reentrant, &ElaPopularCard::popularCardClicked, parent.get(), [&] { delete reentrant.data(); });
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(10, 10), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(reentrant, &release);
    CHECK(!reentrant);
    reentrant = new ElaPopularCard(parent.get());
    QPointer<QWidget> reentrantFloater = parent->findChild<QWidget*>("ElaPopularCardFloater");
    CHECK(reentrantFloater);
    QObject::connect(reentrant, &ElaPopularCard::popularCardClicked, parent.get(), [&] { delete reentrant.data(); });
    QCoreApplication::sendEvent(reentrantFloater, &release);
    CHECK(!reentrant && !reentrantFloater);

    // A second card stays at the same position when its status grows or shrinks.
    QWidget grid;
    ElaFlowLayout flow(&grid, 0, 12, 12);
    flow.setIsAnimation(false);
    QLabel first("First", &grid), second("Ready", &grid);
    flow.addWidget(&first);
    flow.addWidget(&second);
    grid.resize(400, 200);
    grid.show();
    flow.setGeometry(grid.rect());
    const auto original = second.geometry();
    CHECK(original.x() > 0 && original.height() > 0);
    second.setText("First line\nSecond line");
    flow.invalidate();
    flow.setGeometry(grid.rect());
    CHECK(second.pos() == original.topLeft() && second.height() > original.height());
    second.setText("Ready");
    flow.invalidate();
    flow.setGeometry(grid.rect());
    CHECK(second.geometry() == original);
}

/** @brief 卡片迁移到新容器后，旧悬浮区域销毁不能留下悬空引用，且可重新设置区域。 */
void cardAreaLifetime()
{
    auto root = std::make_unique<QWidget>();
    auto oldArea = new QWidget(root.get());
    auto card = new ElaPopularCard(oldArea);
    card->setParent(root.get());
    delete oldArea;
    CHECK(!card->getCardFloatArea());
    card->setCardButtonText(QString::fromUtf8("打开"));
    CHECK(!card->grab().isNull());
    card->setCardFloatArea(root.get());
    CHECK(card->getCardFloatArea() == root.get());
    root->resize(600, 400);
    root->show();
    card->show();
    QEvent enter(QEvent::Enter);
    QCoreApplication::sendEvent(card, &enter);
    QTest::qWait(520);
    auto floater = root->findChild<QWidget*>("ElaPopularCardFloater");
    CHECK(floater && floater->isVisible());
}

QColor instanceLampColor(const ElaToggleSwitch* power)
{
    auto lamp = power->parentWidget()->findChild<QToolButton*>("PluginRuntimePluginInstanceLamp");
    CHECK(lamp);
    const auto image = lamp->icon().pixmap(lamp->iconSize()).toImage();
    CHECK(!image.isNull() && image.hasAlphaChannel());
    const auto color = image.pixelColor(image.rect().center());
    CHECK(color.alpha() == 255 && image.pixelColor(0, 0).alpha() == 0);
    return color;
}

/** @brief 左右开关刷新不发请求，停止/加载及失败重试不切换页签，连续点击只接受一次。 */
void homePower()
{
    Scene scene;
    scene.shell.management()->attach(scene.kernel).value();
    const auto original = scene.instance->snapshot().value().instance;
    auto home = scene.find<QWidget>("PluginRuntimeWelcomePage");
    QPointer<ElaToggleSwitch> button = scene.find<ElaToggleSwitch>("PluginRuntimePluginPower");
    until([&] { return button && button->isEnabled() && button->getIsToggled(); });
    const auto running = instanceLampColor(button);
    CHECK(running.green() > running.red() && running.green() > running.blue());
    // 同一输入窗口连续派发真实按下/释放，避免 QTest 内部 qWait 在点击间推进整个 remount。
    auto click = [](const QPointer<ElaToggleSwitch>& target) {
        CHECK(target && target->isEnabled());
        const QPointF point(target->rect().center());
        QMouseEvent press(QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &press);
        CHECK(target);
        QMouseEvent release(QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &release);
    };
    CHECK(scene.shell.diagnostics()->snapshot().value().operations.empty());
    click(button);
    click(button);
    CHECK(home->isVisible());
    until([&] { return button && button->isEnabled() && !button->getIsToggled(); });
    CHECK(scene.shell.diagnostics()->snapshot().value().operations.size() == 1);
    CHECK(scene.instance->snapshot().value().state == InstanceState::Disposed &&
          button->accessibleName() == QStringLiteral("Load Plugin"));
    const auto stopped = instanceLampColor(button);
    const auto stoppedChannels = {stopped.red(), stopped.green(), stopped.blue()};
    CHECK(std::max(stoppedChannels) - std::min(stoppedChannels) <= 4);
    click(button);
    until([&] {
        const auto data = scene.shell.diagnostics()->snapshot().value();
        return data.instances.size() == 1 && data.instances.front().instance.instance != original &&
               data.instances.front().instance.state == InstanceState::Active;
    });
    // 新身份重建卡片后旧按钮合法销毁，不能继续等待旧按钮的短暂禁用状态。
    until([&] { return !button; });
    until([&] {
        auto current = scene.find<ElaToggleSwitch>("PluginRuntimePluginPower");
        return current->isEnabled() && current->getIsToggled();
    });
    CHECK(scene.shell.diagnostics()->snapshot().value().operations.size() == 2);
    CHECK(home->isVisible() && scene.find<QTabBar>("PluginRuntimePageTabs")->count() == 1);
    int calls = 0;
    auto runtime =
        scene.kernel
            ->registerPlugin("recoverable",
                             [&](Context) {
                                 return ++calls == 1
                                            ? failedTask(makeError(ErrorCode::ActivationFailed, "first attempt"))
                                            : completedTask();
                             })
            .value();
    auto failed = scene.kernel->mount(runtime).value();
    wait(failed.operation().value().target);
    const auto id = QString::number(failed.snapshot().value().instance.value());
    QPointer<ElaToggleSwitch> retry;
    until([&] {
        for (auto card : home->findChildren<QWidget*>("PluginRuntimePluginCard"))
            if (card->property("PluginRuntimePluginId").toString() == id)
                retry = card->findChild<ElaToggleSwitch*>("PluginRuntimePluginPower");
        return retry && retry->isEnabled();
    });
    CHECK(retry->accessibleName() == QStringLiteral("Retry Loading"));
    const auto error = instanceLampColor(retry);
    CHECK(error.red() > error.green() && error.red() > error.blue());
    click(retry);
    until([&] { return failed.snapshot().value().state == InstanceState::Active; });
    CHECK(calls == 2 && home->isVisible());
    scene.close();
}

/** @brief 挂载在途时开关显示实际已加载状态，不能把 busy 的不可停止误作关闭。 */
void homePowerBusy()
{
    Scene scene;
    scene.shell.management()->attach(scene.kernel).value();
    Promise<void> gate;
    int calls = 0;
    auto runtime =
        scene.kernel
            ->registerPlugin("slow", [&, gate](Context) { return ++calls == 2 ? gate.task() : completedTask(); })
            .value();
    auto instance = scene.kernel->mount(runtime).value();
    wait(instance.ready());
    const auto original = instance.snapshot().value().instance;
    scene.shell.management()->stop(original).value();
    until([&] { return !scene.shell.diagnostics()->snapshot().value().operations.back().pending; });
    scene.shell.management()->load(original).value();
    until([&] { return scene.shell.diagnostics()->snapshot().value().operations.back().previousInstance == original; });
    const auto current = scene.shell.diagnostics()->snapshot().value().operations.back().instance;
    auto home = scene.find<QWidget>("PluginRuntimeWelcomePage");
    QPointer<ElaToggleSwitch> toggle;
    until([&] {
        for (auto card : home->findChildren<QWidget*>("PluginRuntimePluginCard"))
            if (card->property("PluginRuntimePluginId").toString() == QString::number(current.value()))
                toggle = card->findChild<ElaToggleSwitch*>("PluginRuntimePluginPower");
        return toggle && !toggle->isEnabled();
    });
    CHECK(scene.kernel->findInstance(current).value().snapshot().value().state == InstanceState::Loading);
    CHECK(toggle->getIsToggled());
    const auto loading = instanceLampColor(toggle);
    CHECK(loading.blue() > loading.red() && loading.blue() > loading.green());
    gate.resolve();
    until([&] { return toggle && toggle->isEnabled(); });
    CHECK(toggle->getIsToggled() && scene.shell.diagnostics()->snapshot().value().operations.size() == 2);
    scene.close();
}

/** @brief 定时刷新卡片期间重入关闭，窗口必须保留到本轮控件写入返回。 */
void homeRefreshReentry()
{
    Scene scene;
    auto card = scene.find<ElaToggleSwitch>("PluginRuntimePluginPower");
    scene.shell.management()->attach(scene.kernel).value();
    bool entered = false, retained = false;
    std::optional<Task<void>> closing;
    /** @brief 观察刷新触发的启用变化，关闭可重入但不能提前销毁当前控件写入栈。 */
    struct EnabledProbe final : QObject {
        std::function<void()> callback;
        /** @brief 开关快照同步屏蔽 toggled，仅通过真实 Qt 状态事件触发重入探针。 */
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if (event->type() == QEvent::EnabledChange)
                callback();
            return QObject::eventFilter(watched, event);
        }
    } probe;
    probe.callback = [&] {
        if (entered)
            return;
        entered = true;
        closing = scene.shell.close();
        QEventLoop nested;
        QTimer::singleShot(60, &nested, &QEventLoop::quit);
        nested.exec();
        retained = scene.window && !closing->isReady();
    };
    card->installEventFilter(&probe);
    QTest::qWait(750);
    CHECK(entered && retained && closing);
    wait(*closing);
    scene.close();
}

/** @brief 相邻页已开始停止但仍有页签时，关闭当前页应选择有效页或空画布。 */
void tabFallback()
{
    Scene scene;
    scene.first->navigate().value();
    scene.second->navigate().value();
    scene.action("PluginRuntimeOpenHome");
    auto stopping = scene.instance->stop();
    scene.action("PluginRuntimeCloseView");
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    CHECK(tabs->count() == 0 || tabs->tabText(tabs->currentIndex()) != QStringLiteral("Start"));
    CHECK(scene.find<QWidget>("ElaEmptyWorkbench")->isVisible());
    wait(stopping);
    scene.close();
}

/** @brief 文本规范化及模型复位回调重入查询时，回车必须使用当前输入的结果。 */
void searchNormalization()
{
    auto parent = std::make_unique<QWidget>();
    auto search = new ElaSuggestBox(parent.get());
    auto edit = search->findChild<QLineEdit*>();
    CHECK(edit);
    search->addSuggestion("Alpha");
    search->addSuggestion("Beta");
    parent->show();
    QString selected;
    QObject::connect(search, &ElaSuggestBox::suggestionClicked, parent.get(),
                     [&](const ElaSuggestBox::SuggestData& data) { selected = data.getSuggestText(); });
    auto normalizer = QObject::connect(edit, &QLineEdit::textChanged, parent.get(), [&](const QString& text) {
        if (text == "Alpha")
            search->setSearchText("Beta");
    });
    search->setSearchText("Alpha");
    QMetaObject::invokeMethod(edit, "returnPressed", Qt::DirectConnection);
    CHECK(search->getSearchText() == "Beta" && selected == "Beta");
    QObject::disconnect(normalizer);
    auto list = parent->findChild<QListView*>();
    CHECK(list);
    CHECK(list->model()->rowCount(list->model()->index(0, 0)) == 0);
    bool redirected = false;
    QObject::connect(list->model(), &QAbstractItemModel::modelAboutToBeReset, parent.get(), [&] {
        if (!redirected) {
            redirected = true;
            search->setSearchText("Beta");
        }
    });
    search->setSearchText("Alpha");
    QMetaObject::invokeMethod(edit, "returnPressed", Qt::DirectConnection);
    CHECK(redirected && search->getSearchText() == "Beta" && selected == "Beta");
}

/** @brief 检查卡片内的每个控件都能完整显示，不能用压缩文字高度来迁就固定卡片高度。 */
void checkCardLayout(QLayout* layout, QWidget* card)
{
    for (int i = 0; i < layout->count(); ++i) {
        auto item = layout->itemAt(i);
        if (auto child = item->layout())
            checkCardLayout(child, card);
        if (auto widget = item->widget()) {
            const auto required = std::max(widget->minimumSizeHint().height(), widget->heightForWidth(widget->width()));
            CHECK(widget->height() >= required);
            CHECK(card->rect().contains(QRect(widget->mapTo(card, QPoint()), widget->size())));
        }
    }
}

/** @brief 嵌入其他桌面时隐藏原顶栏，命令浮层从工作区顶部展开，卸载后恢复顶栏。 */
void embeddedTitlebar(Scene& scene)
{
    auto quickOpen = scene.find<QToolButton>("PluginRuntimeCommandCenterButton");
    auto overlay = scene.find<QWidget>("PluginRuntimeCommandPanel");
    auto search = scene.find<QLineEdit>("PluginRuntimeCommandFilter");
    const int originalHeight = scene.window->getAppBarHeight();
    CHECK(originalHeight > 0 && quickOpen->isVisible());

    std::optional<Context> layoutOwner;
    const auto attach = [&scene, &layoutOwner](const Context& owner) {
        auto root = std::make_unique<QWidget>();
        root->resize(900, 700);
        auto layout = new QVBoxLayout(root.get());
        auto workspace = new QWidget(root.get());
        layout->addWidget(workspace);
        new QVBoxLayout(workspace);
        scene.shell.attachLayout(owner, {std::move(root), workspace}).value();
        layoutOwner = owner;
    };
    auto runtime = scene.kernel->registerPlugin("workbench.embedded", [&attach](Context owner) {
        attach(owner);
        return completedTask();
    }).value();
    auto group = scene.kernel->holdPublication().value();
    auto instance = scene.kernel->mountHeld(group, runtime).value();
    wait(instance.ready());
    CHECK(!scene.shell.hasExternalLayout() && quickOpen->isVisible());
    group.commit().value();
    CHECK(QTest::qWaitFor([&] { return scene.shell.hasExternalLayout(); }));
    CHECK(scene.shell.hasExternalLayout() && scene.shell.isVisible() && scene.window->getAppBarHeight() == 0);
    for (auto id : {"PluginRuntimeTitleMenuControls", "PluginRuntimeCommandCenter", "PluginRuntimeTitleLayoutControls"})
        CHECK(!scene.find<QWidget>(id)->isVisibleTo(scene.window));

    scene.shell.invokeLayoutAction(*layoutOwner, plugin_runtime::desktop::Action::Commands).value();
    CHECK(overlay->isVisible() && search->text() == QStringLiteral(">"));
    CHECK(overlay->y() == scene.window->contentsRect().top());
    QTest::keyClick(search, Qt::Key_Escape);
    CHECK(!overlay->isVisible());

    wait(instance.stop());
    CHECK(!scene.shell.hasExternalLayout() && scene.window->getAppBarHeight() == originalHeight);
    CHECK(quickOpen->isVisible());

    Promise<void> pendingActivation;
    layoutOwner.reset();
    auto failing = scene.kernel->registerPlugin("workbench.layout-failure", [&](Context owner) {
        attach(owner);
        return pendingActivation.task();
    }).value();
    auto loading = scene.kernel->mount(failing).value();
    CHECK(QTest::qWaitFor([&] { return layoutOwner.has_value(); }));
    CHECK(!loading.ready().isReady() && !scene.shell.hasExternalLayout());
    CHECK(scene.shell.isVisible() && quickOpen->isVisible());
    pendingActivation.reject(makeError(ErrorCode::ActivationFailed, "layout did not finish activation"));
    CHECK(QTest::qWaitFor([&] { return loading.ready().isReady(); }));
    CHECK(!loading.ready().tryResult()->hasValue());
    wait(loading.stop());
    CHECK(!scene.shell.hasExternalLayout() && scene.shell.isVisible() && quickOpen->isVisible());
}

/** @brief 覆盖欢迎和设置页及独立关于窗口的明暗主题和尺寸。 */
void pageLayout()
{
    Scene scene;
    bool scrolled = false;
    for (bool dark : {false, true}) {
        eTheme->setThemeMode(dark ? ElaThemeType::Dark : ElaThemeType::Light);
        for (const auto& entry : {std::make_pair("PluginRuntimeOpenHome", "PluginRuntimeWelcomePage"),
                                  std::make_pair("PluginRuntimeOpenSettings", "PluginRuntimeSettingsPage")}) {
            scene.action(entry.first);
            auto page = scene.find<QWidget>(entry.second);
            for (auto size : {QSize(1200, 800), QSize(1000, 520), QSize(1880, 900)}) {
                scene.window->resize(size);
                QTest::qWait(30);
                if (size == QSize(1200, 800)) {
                    const auto path = QCoreApplication::applicationDirPath() + "/" + QString::fromLatin1(entry.second) +
                                      (dark ? "-dark-" : "-light-") +
                                      QString::number(qRound(scene.window->devicePixelRatioF() * 100)) + ".png";
                    CHECK(scene.window->grab().save(path));
                }
                const auto cards = page->findChildren<ElaScrollPageArea*>();
                CHECK(!cards.isEmpty() || page->objectName() == "PluginRuntimeWelcomePage");
                for (auto card : cards) {
                    CHECK(card->layout());
                    checkCardLayout(card->layout(), card);
                }
                auto scroll = page->findChild<QScrollArea*>();
                CHECK(scroll && scroll->widget());
                scrolled = scrolled || scroll->verticalScrollBar()->maximum() > 0;
                if (scroll->widget()->height() > scroll->viewport()->height())
                    CHECK(scroll->verticalScrollBar()->maximum() > 0);
            }
        }
        scene.window->resize(1000, 520);
        const auto current = scene.window->getCurrentNavigationPageKey();
        const auto count = scene.find<QTabBar>("PluginRuntimePageTabs")->count();
        scene.action("PluginRuntimeOpenAbout");
        const auto about = scene.find<QDialog>("PluginRuntimeAboutDialog");
        QTest::qWait(30);
        CHECK(about->isVisible() && about->isWindow() && !about->isMaximized() && scene.window->width() > about->width());
        CHECK(scene.window->getCurrentNavigationPageKey() == current && scene.find<QTabBar>("PluginRuntimePageTabs")->count() == count);
        const auto path = QCoreApplication::applicationDirPath() + "/PluginRuntimeAboutDialog" +
                          (dark ? "-dark-" : "-light-") + QString::number(qRound(about->devicePixelRatioF() * 100)) + ".png";
        CHECK(about->grab().save(path));
        about->reject();
    }
    CHECK(scrolled);
    embeddedTitlebar(scene);
    scene.close();
}

/** @brief 调整两种分隔线，确保导航折叠保留展开宽度。 */
void dividers()
{
    Scene scene;
    scene.window->resize(1200, 800);
    CHECK(QTest::qWaitForWindowExposed(scene.window));
    auto* navigation = scene.window->findChild<ElaNavigationBar*>();
    CHECK(navigation);
    scene.window->setNavigationBarDisplayMode(ElaNavigationType::Compact);
    until([&] { return navigation->width() == 42; });

    // A settings change while expanding must become the active animation's target.
    scene.window->setNavigationBarWidth(220);
    scene.window->setNavigationBarDisplayMode(ElaNavigationType::Maximal);
    scene.window->setNavigationBarWidth(240);
    auto* grip = scene.find<QWidget>("PluginRuntimeNavigationResizeHandle");
    const auto* content = scene.find<QSplitter>("ElaWorkbenchContainer");
    int navigationRight = 0, gripCenter = 0, contentLeft = 0;
    try {
        until([&] {
            navigationRight = navigation->mapToGlobal(QPoint(navigation->width(), 0)).x();
            gripCenter = grip->mapToGlobal(grip->rect().center()).x();
            contentLeft = content->mapToGlobal(QPoint()).x();
            return navigation->width() == 240 && grip->isVisible() && grip->isEnabled() &&
                   gripCenter >= navigationRight - 1 && gripCenter <= contentLeft + 1;
        }, "navigation grip did not settle between the sidebar and content");
    } catch (...) {
        std::cerr << "navigation right=" << navigationRight << ", grip center=" << gripCenter
                  << ", content left=" << contentLeft << ", sidebar width=" << navigation->width() << '\n';
        throw;
    }
    CHECK(grip->cursor().shape() == Qt::SplitHCursor);

    const auto drag = [](QWidget* handle, const QPoint& displacement) {
        const auto origin = handle->mapToGlobal(handle->rect().center());
        const auto send = [handle](QEvent::Type type, const QPoint& global, Qt::MouseButton button,
                                   Qt::MouseButtons buttons) {
            QMouseEvent event(type, handle->mapFromGlobal(global), global, button, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(handle, &event);
        };
        send(QEvent::MouseButtonPress, origin, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove, origin + displacement / 2, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseMove, origin + displacement, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, origin + displacement, Qt::LeftButton, Qt::NoButton);
    };

    drag(grip, QPoint(55, 0));
    until([&] { return navigation->width() == 295; });
    CHECK(scene.window->getNavigationBarWidth() == 295);
    drag(grip, QPoint(250, 0));
    CHECK(scene.window->getNavigationBarWidth() == 360 && navigation->width() == 360);
    drag(grip, QPoint(-300, 0));
    CHECK(scene.window->getNavigationBarWidth() == 180 && navigation->width() == 180);
    drag(grip, QPoint(105, 0));
    CHECK(scene.window->getNavigationBarWidth() == 285 && navigation->width() == 285);

    scene.action("PluginRuntimeViewNavigation");
    CHECK(scene.window->getNavigationBarDisplayMode() == ElaNavigationType::Compact);
    until([&] { return navigation->width() < 180 && (!grip->isVisible() || !grip->isEnabled()); });
    CHECK(scene.window->getNavigationBarWidth() == 285);
    scene.action("PluginRuntimeViewNavigation");
    until([&] { return navigation->width() == 285 && grip->isVisible() && grip->isEnabled(); });

    scene.action("PluginRuntimeViewPanel");
    auto* splitter = scene.find<QSplitter>("ElaWorkbenchPanelSplitter");
    auto* bottomGrip = splitter->handle(1);
    auto* panel = scene.find<QTabWidget>("WorkbenchHostPanel");
    until([&] { return bottomGrip->isVisible() && panel->height() > 0; });
    CHECK(bottomGrip->cursor().shape() == Qt::SplitVCursor);
    const auto height = panel->height();
    drag(bottomGrip, QPoint(0, -35));
    until([&] { return panel->height() > height; });
    CHECK(scene.window->getNavigationBarWidth() == 285);
    const auto centerColor = [](const QImage& image) { return image.pixelColor(image.width() / 2, image.height() / 2); };
    const QPoint position = bottomGrip->rect().center();
    QHoverEvent leave(QEvent::HoverLeave, QPoint(-1, -1), position);
    QCoreApplication::sendEvent(bottomGrip, &leave);
    const auto idle = bottomGrip->grab().toImage();
    QHoverEvent hover(QEvent::HoverEnter, position, QPoint(-1, -1));
    QCoreApplication::sendEvent(bottomGrip, &hover);
    const auto active = bottomGrip->grab().toImage();
    CHECK(centerColor(active) == eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal));
    CHECK(centerColor(idle) != centerColor(active));
    const QPoint away(active.width() / 4, active.height() / 2);
    CHECK(idle.pixelColor(away) == active.pixelColor(away));
    QCoreApplication::sendEvent(bottomGrip, &leave);
    const auto screenshot = QCoreApplication::applicationDirPath() + "/workbench-dividers-" +
                            QString::number(qRound(scene.window->devicePixelRatioF() * 100)) + ".png";
    CHECK(scene.window->grab().save(screenshot));
    scene.close();
}

void extensionDetails();
void extensionChangelog();
void extensionFeatures();
void onlineExtensions();
void folderUpdates();
/** @brief 组合启停、保留和取消。 */
void folderLifecycle();
void extensionCatalogFlow();
void githubAccount();
void githubAccountSelection();
void parallelExtensionUpdates(bool manualRequests);
/** @brief 按场景隔离进程，测试真实 Qt/Ela 而非模拟布局。 */
int main(int argc, char** argv)
{
    try {
        QApplication app(argc, argv);
        app.setApplicationDisplayName(QStringLiteral("Loom"));
        app.setQuitOnLastWindowClosed(false);
        CHECK(argc == 2);
        const std::string name = argv[1];
#ifdef Q_OS_WIN
        // offscreen 不枚举系统字体，布局检查必须加载与演示相同的真实中文字体。
        if ((name == "layout" || name == "empty" || name == "extension_changelog" || name == "compact_menu" || name == "dividers") &&
            QApplication::platformName() == "offscreen")
            CHECK(QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/msyh.ttc") >= 0);
#endif
        if (name == "history")
            history();
        else if (name == "extensions")
            extensionDetails();
        else if (name == "extension_changelog")
            extensionChangelog();
        else if (name == "extension_features")
            extensionFeatures();
        else if (name == "online_extensions")
            onlineExtensions();
        else if (name == "extension_catalog")
            extensionCatalogFlow();
        else if (name == "folder_updates")
            folderUpdates();
        else if (name == "folder_lifecycle")
            folderLifecycle();
        else if (name == "github_account")
            githubAccount();
        else if (name == "github_account_selection")
            githubAccountSelection();
        else if (name == "parallel_extension_updates")
            parallelExtensionUpdates(false);
        else if (name == "manual_extension_updates")
            parallelExtensionUpdates(true);
        else if (name == "tabs")
            tabs();
        else if (name == "search")
            search();
        else if (name == "menus")
            menus();
        else if (name == "menu_screens")
            menuScreens();
        else if (name == "compact_menu")
            compactMenu();
        else if (name == "status")
            statusBarLayout();
        else if (name == "isolation")
            isolation();
        else if (name == "navigation_reentry")
            navigationReentry();
        else if (name == "suggestion_reentry")
            suggestionReentry();
        else if (name == "layout")
            pageLayout();
        else if (name == "dividers")
            dividers();
        else if (name == "empty")
            emptyWorkspace();
        else if (name == "activation")
            directActivation();
        else if (name == "cards")
            homeCards();
        else if (name == "power")
            homePower();
        else if (name == "power_busy")
            homePowerBusy();
        else if (name == "home_refresh_reentry")
            homeRefreshReentry();
        else if (name == "tab_fallback")
            tabFallback();
        else if (name == "search_normalization")
            searchNormalization();
        else if (name == "card_area_lifetime")
            cardAreaLifetime();
        else
            return EXIT_FAILURE;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
