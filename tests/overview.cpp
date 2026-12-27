/** @file overview.cpp
 * @brief 检查概览的扩展入口、折叠动作和会话视图重挂。
 */
#include "home_p.hpp"
#include "extension_apps_p.hpp"
#include "app_actions.hpp"

#include <ElaApplication.h>
#include <ElaTheme.h>
#include <ElaToolButton.h>
#include <QApplication>
#include <QAction>
#include <QContextMenuEvent>
#include <ElaDialog.h>
#include <QJsonArray>
#include <QJsonObject>
#include <QMenu>
#include <QLayout>
#include <QLineEdit>
#include <QLabel>
#include <QLinearGradient>
#include <QPushButton>
#include <QTest>
#include <QToolButton>

namespace {
using namespace plugin_runtime::ui;
using namespace plugin_runtime::ui::detail;

/** @brief 每个用例创建真实的首页，替身只提供扩展值快照和详情回调。 */
class OverviewTests final : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { eApp->init(); }

    /** @brief 对照同一行的窗口边缘，检查页头、滚动区和会话没有另铺底色。 */
    void windowSurface()
    {
        QWidget host;
        host.resize(1000, 600);
        host.setAutoFillBackground(true);
        host.setProperty("PluginRuntimeReducedMotion", true);
        HomePage home;
        home.setParent(&host);
        home.setGeometry(20, 0, 960, 600);
        QWidget view;
        home.attach(&view, [] { return true; });
        host.show();
        auto* drawer = home.findChild<QToolButton*>("PluginRuntimeStartPageDrawer");
        auto* banner = home.findChild<QWidget*>("PluginRuntimeHomeBanner");
        QVERIFY(drawer && drawer->isVisible() && banner);
        QTRY_VERIFY(banner->property("PluginRuntimeStartRenderer").isValid());
        const auto original = eTheme->getThemeMode();
        for (const auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            QLinearGradient material(0, 0, 0, host.height());
            material.setColorAt(0, mode == ElaThemeType::Dark ? QColor("#344056") : QColor("#dde6f4"));
            material.setColorAt(1, mode == ElaThemeType::Dark ? QColor("#163c92") : QColor("#fdebd7"));
            auto colors = host.palette();
            colors.setBrush(QPalette::Window, material);
            host.setPalette(colors);
            for (const bool conversation : {false, true}) {
                QCOMPARE(view.isVisible(), conversation);
                const auto image = host.grab().toImage();
                QVERIFY(!image.isNull());
                for (const int y : {image.height() / 10, image.height() * 9 / 10})
                    QCOMPARE(image.pixelColor(image.width() * 9 / 10, y), image.pixelColor(image.width() / 100, y));
                drawer->click();
            }
        }
        home.detach(&view);
        eTheme->setThemeMode(original);
    }

    /** @brief 先显示带样式的宿主，再挂载初始主题不同的会话，检查子控件实际颜色。 */
    void lateTheme()
    {
        class View final : public QWidget {
        public:
            QLabel label{this};
            View()
            {
                label.setObjectName("ProbeLabel");
                setStyleSheet("QLabel#ProbeLabel { color: #242930; }");
            }
            void changeEvent(QEvent* event) override
            {
                QWidget::changeEvent(event);
                if (event->type() != QEvent::PaletteChange || !parentWidget()) return;
                const bool dark = parentWidget()->palette().color(QPalette::Window).lightness() < 128;
                const auto css = dark ? "QLabel#ProbeLabel { color: #e9e9eb; }" : "QLabel#ProbeLabel { color: #242930; }";
                if (styleSheet() != css) setStyleSheet(css);
            }
        };
        const auto mode = eTheme->getThemeMode();
        eTheme->setThemeMode(ElaThemeType::Dark);
        HomePage home;
        home.setProperty("PluginRuntimeReducedMotion", true);
        home.setStyleSheet("QToolTip { background-color: #202020; }");
        home.resize(820, 560);
        home.show();
        View view;
        home.attach(&view, [] { return true; });
        QVERIFY(home.reveal(&view));
        const auto color = [&] { return view.label.palette().color(QPalette::WindowText); };
        QTRY_COMPARE(color(), QColor("#e9e9eb"));
        eTheme->setThemeMode(ElaThemeType::Light);
        QTRY_COMPARE(color(), QColor("#242930"));
        eTheme->setThemeMode(ElaThemeType::Dark);
        QTRY_COMPARE(color(), QColor("#e9e9eb"));
        home.detach(&view);
        eTheme->setThemeMode(mode);
    }

    /** @brief 核对图标正文、独立菜单操作和会话重挂共用同一个入口。 */
    void extensions()
    {
        HomePage home;
        QWidget view;
        home.setProperty("PluginRuntimeReducedMotion", true);
        home.resize(960, 580);
        ExtensionItem item;
        item.id = item.pluginId = "example";
        item.name = "Overview Example";
        item.enablement = ExtensionEnablement::Enabled;
        item.actions = {ExtensionAction::Disable, ExtensionAction::Uninstall};
        int opened = 0;
        std::vector<ExtensionAction> requests;
        const auto refresh = [&] {
            home.setExtensions({item}, true, {}, [&](const QString& id, const QString& instance) {
                QCOMPARE(id, item.id);
                QVERIFY(instance.isEmpty());
                ++opened;
            }, [&](const QString&, ExtensionAction action) {
                requests.push_back(action);
                return plugin_runtime::Result<void>::success();
            });
            home.setPlugins({}, {}, [](const std::function<void()>& invoke) { invoke(); }, {});
        };
        refresh();
        home.show();
        home.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&home));
        auto* card = home.findChild<QAbstractButton*>("PluginRuntimeAppIcon");
        auto* search = home.findChild<QLineEdit*>("PluginRuntimeHomeExtensionSearch");
        auto* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
        auto* filter = home.findChild<QToolButton*>("PluginRuntimeOverviewSearch");
        auto* settings = home.findChild<QToolButton*>("PluginRuntimeOverviewManage");
        QVERIFY(card && search && category && filter && settings);
        QVERIFY(!home.findChild<QWidget*>("PluginRuntimePluginCard"));
        QVERIFY(!card->findChild<QWidget*>("PluginRuntimePluginActivation"));
        QVERIFY(!card->findChild<QWidget*>("PluginRuntimePluginPackage"));
        QTRY_VERIFY(card->isVisible() && filter->isVisible() && !search->isVisible());
        const auto original = card->size();
        QCOMPARE(original.width(), 120);
        QCOMPARE(original.height(), 76 + 2 * card->fontMetrics().height());
        QVERIFY(!home.findChild<QWidget*>("PluginRuntimeHomeOverview"));
        QVERIFY(category->isCheckable() && !category->isChecked());
        QVERIFY(appAction(card, ExtensionAction::Disable));
        QVERIFY(appAction(card, ExtensionAction::Uninstall));
        QVERIFY(!appAction(card, ExtensionAction::Enable));
        QTest::mouseClick(card, Qt::LeftButton, {}, QPoint(14, 18));
        QCOMPARE(opened, 1);
        card->setFocus(Qt::ShortcutFocusReason);
        QTRY_VERIFY(card->hasFocus());
        QTest::keyClick(card, Qt::Key_Return);
        QCOMPARE(opened, 2);
        QVERIFY(triggerAppAction(card, ExtensionAction::Disable));
        QTRY_COMPARE(int(requests.size()), 1);
        QVERIFY(requests.back() == ExtensionAction::Disable);
        QVERIFY(triggerAppAction(card, ExtensionAction::Uninstall));
        QCOMPARE(int(requests.size()), 2);
        QVERIFY(requests.back() == ExtensionAction::Uninstall);
        QCOMPARE(opened, 2);
        home.attach(&view, [] { return true; });
        const auto theme = eTheme->getThemeMode();
        for (auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            QTest::mouseClick(category, Qt::LeftButton);
            QVERIFY(!card->isVisible() && category->isChecked());
            QVERIFY(home.findChild<QWidget*>("PluginRuntimeHomeInstallCard")->isVisible());
            QTest::keyClick(category, Qt::Key_Left);
            QVERIFY(card->isVisible() && !category->isChecked());
            filter->click();
            QTRY_VERIFY(search->hasFocus());
            search->setText("does-not-exist");
            QVERIFY(!card->isVisible());
            QTest::keyClick(search, Qt::Key_Escape);
            QVERIFY(card->isVisible() && search->text().isEmpty() && !search->isVisible());
            QVERIFY(filter->hasFocus() && !view.isVisible());
            QCOMPARE(card->size(), original);
            QVERIFY(appAction(card, ExtensionAction::Disable) && appAction(card, ExtensionAction::Uninstall));
        }
        eTheme->setThemeMode(theme);
        QTest::keyClick(filter, Qt::Key_Escape);
        QVERIFY(view.isVisible() && !category->isVisible());
        home.focusExtensions();
        QTRY_VERIFY(search->hasFocus() && !view.isVisible());
        refresh();
        home.detach(&view);
        QCOMPARE(home.findChild<QAbstractButton*>("PluginRuntimeAppIcon"), card);
        QCOMPARE(card->size(), original);
        QVERIFY(filter->isVisible() && search->isVisible() && card->isVisible());
    }

    /** @brief 放大镜在最前，展开和反向收起只移动搜索，添加与刷新始终在原位。 */
    void searchMotion()
    {
        // 与工作台一致，让首页作为子页面调整宽度，原生窗口由系统按屏幕可用区域布置。
        constexpr int wide = 1920;
        QWidget host;
        host.resize(wide, 660);
        HomePage home;
        home.setParent(&host);
        QWidget view;
        home.resize(host.size());
        ExtensionItem item;
        item.id = item.name = "demo";
        item.categories << "Editor";
        home.setExtensions({item}, true, {}, [](const QString&, const QString&) {}, {});
        auto* install = home.findChild<QToolButton*>("PluginRuntimeHomeInstallExtension");
        auto* refresh = home.findChild<QToolButton*>("PluginRuntimeHomeCheckUpdates");
        QVERIFY(install && refresh);
        // 工作台绑定检查更新命令时显示刷新按钮。
        refresh->show();
        home.setPlugins({}, {}, {}, {});
        home.attach(&view, [] { return true; });
        host.show();
        host.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&host));
        auto* search = home.findChild<QLineEdit*>("PluginRuntimeHomeExtensionSearch");
        auto* bar = home.findChild<QWidget*>("PluginRuntimeHomeSearchBar");
        auto* drawer = home.findChild<QToolButton*>("PluginRuntimeStartPageDrawer");
        auto* filter = home.findChild<QToolButton*>("PluginRuntimeOverviewSearch");
        auto* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
        auto* settings = home.findChild<QToolButton*>("PluginRuntimeOverviewManage");
        auto* card = home.findChild<QWidget*>("PluginRuntimeAppIcon");
        QVERIFY(search && bar && drawer && filter && category && settings && card);
        for (auto* button : {filter, install, refresh, settings}) {
            auto* icon = qobject_cast<ElaToolButton*>(button);
            QVERIFY(icon && icon->getIsTransparent() && icon->autoRaise());
            QCOMPARE(icon->toolButtonStyle(), Qt::ToolButtonIconOnly);
            QVERIFY(icon->text().isEmpty() && !icon->icon().isNull() && !icon->accessibleName().isEmpty());
            QCOMPARE(icon->size(), refresh->size());
            QCOMPARE(icon->iconSize(), refresh->iconSize());
        }
        QVERIFY(category->isCheckable() && !category->autoRaise());
        const auto bounds = [&home](QWidget* widget) { return QRect(widget->mapTo(&home, {}), widget->size()); };
        const auto toolsInOrder = [&] {
            int right = -1;
            for (auto* tool : {filter, install, refresh, category, settings}) {
                const auto area = bounds(tool);
                if (!tool->isVisible() || !home.rect().contains(area) || home.childAt(area.center()) != tool ||
                    area.left() <= right ||
                    area.intersects(bounds(drawer)) || (bar->isVisible() && area.intersects(bounds(bar))))
                    return false;
                right = area.right();
            }
            return true;
        };
        QVERIFY(!bar->isVisible() && toolsInOrder());
        const auto installArea = bounds(install);
        const auto refreshArea = bounds(refresh);
        filter->click();
        QTRY_VERIFY(bar->width() > 0);
        QVERIFY(toolsInOrder());
        QCOMPARE(bounds(install), installArea);
        QCOMPARE(bounds(refresh), refreshArea);
        filter->click();
        filter->click();
        QTRY_COMPARE(bar->width(), 216);
        QVERIFY(search->hasFocus() && toolsInOrder());
        QVERIFY(bounds(filter).right() < bounds(bar).left() && bounds(bar).right() < bounds(install).left());
        QVERIFY(bounds(bar).top() < bounds(filter).bottom());
        QCOMPARE(bounds(install), installArea);
        QCOMPARE(bounds(refresh), refreshArea);
        QTest::keyClick(search, Qt::Key_Tab);
        QVERIFY(install->hasFocus());
        QTest::keyClick(install, Qt::Key_Tab);
        QVERIFY(refresh->hasFocus());
        home.focusExtensions();
        search->setText("demo");
        for (const int width : {1440, 1280, 900, 580, 410, 320, 1024}) {
            home.resize(width, 580);
            QCOMPARE(home.width(), width);
            QTRY_VERIFY(home.rect().contains(bounds(bar)) && home.rect().contains(bounds(settings)));
            QVERIFY(toolsInOrder() && !bounds(bar).intersects(bounds(drawer)));
            QVERIFY(bar->width() <= 216);
            QVERIFY(bounds(bar).bottom() < bounds(card).top());
            QVERIFY(search->hasFocus() && card->isVisible());
        }
        home.resize(320, 580);
        QTRY_COMPARE(bar->width(), 216);
        QVERIFY(bounds(bar).top() > bounds(filter).bottom() && bounds(bar).bottom() < bounds(card).top());
        // 英文等宽字体会占用更多工具栏空间，在全高清宽度验证最大展开尺寸。
        home.resize(wide, 580);
        QTRY_COMPARE(bar->width(), 216);
        QVERIFY(bounds(filter).right() < bounds(bar).left() && search->hasFocus());
        category->click();
        QVERIFY(!card->isVisible() && toolsInOrder());
        QCOMPARE(bounds(install), installArea);
        QCOMPARE(bounds(refresh), refreshArea);
        home.focusExtensions("Editor");
        QCOMPARE(search->text(), QStringLiteral("category:Editor"));
        QVERIFY(!category->isChecked() && card->isVisible());
        filter->click();
        QTRY_VERIFY(!bar->isVisible() && search->text().isEmpty());
        QVERIFY(toolsInOrder());
        QCOMPARE(bounds(install), installArea);
        QCOMPARE(bounds(refresh), refreshArea);
        home.detach(&view);
    }

    /** @brief 方向只作用于有效安装时间，同值按目录顺序。刷新与筛选不重建卡片。 */
    void timeSort()
    {
        HomePage home;
        home.setProperty("PluginRuntimeReducedMotion", true);
        home.resize(1030, 580);
        std::vector<ExtensionItem> items;
        for (const QString& id : {QStringLiteral("system"), QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("latest")}) {
            ExtensionItem item;
            item.id = item.name = id;
            if (id != "system") item.installedAt = QDateTime::fromSecsSinceEpoch(id == "latest" ? 200 : 100);
            items.push_back(item);
        }
        const auto refresh = [&] {
            home.setExtensions(items, true, {}, [](const QString&, const QString&) {}, {});
            home.setPlugins({}, {}, {}, {});
        };
        refresh();
        home.show();
        auto* cards = home.findChild<QWidget*>("PluginRuntimeExtensionApps");
        auto* settings = home.findChild<QToolButton*>("PluginRuntimeOverviewManage");
        auto* menu = home.findChild<QMenu*>("PluginRuntimeExtensionSortMenu");
        auto* newest = home.findChild<QAction*>("PluginRuntimeSortNewest");
        auto* oldest = home.findChild<QAction*>("PluginRuntimeSortOldest");
        auto* reset = home.findChild<QAction*>("PluginRuntimeSortDefault");
        QVERIFY(cards && settings && menu && newest && oldest && reset);
        const auto order = [cards] {
            QStringList names;
            for (int i = 0; i < cards->layout()->count(); ++i) {
                auto* item = cards->layout()->itemAt(i)->widget();
                if (item->isVisible() && item->objectName() == "PluginRuntimeAppIcon") names << item->accessibleName();
            }
            return names.join(' ');
        };
        QTRY_COMPARE(order(), QStringLiteral("system b a latest"));
        const QPointer<QWidget> retained(cards->layout()->itemAt(0)->widget());
        settings->click();
        QTRY_VERIFY(menu->isVisible());
        QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(newest).center());
        QTRY_VERIFY(!menu->isVisible() && newest->isChecked());
        QCOMPARE(order(), QStringLiteral("latest b a system"));
        QTRY_VERIFY(cards->layout()->itemAt(0)->widget()->x() < retained->x());
        oldest->trigger();
        QCOMPARE(order(), QStringLiteral("b a latest system"));
        home.focusExtensions();
        auto* search = home.findChild<QLineEdit*>("PluginRuntimeHomeExtensionSearch");
        search->setText("a");
        QCOMPARE(order(), QStringLiteral("a latest"));
        items[2].installedAt = QDateTime::fromSecsSinceEpoch(300);
        refresh();
        QCOMPARE(order(), QStringLiteral("latest a"));
        search->clear();
        QCOMPARE(order(), QStringLiteral("b latest a system"));
        items.erase(items.begin() + 1);
        refresh();
        QCOMPARE(order(), QStringLiteral("latest a system"));
        reset->trigger();
        QCOMPARE(order(), QStringLiteral("system a latest"));
        QVERIFY(retained && retained == cards->layout()->itemAt(0)->widget());
    }

    /** @brief 在真实首页验证文件夹投影、搜索和逐个更新，整理动作不得写入插件。 */
    void appFolders()
    {
        HomePage home;
        home.resize(970, 600);
        home.setProperty("PluginRuntimeReducedMotion", true);
        ExtensionItem first, second, system;
        first.id = first.pluginId = "example.first";
        first.name = "One";
        first.version = "1.0.0";
        first.update = ExtensionUpdate{"1.1.0"};
        first.actions = {ExtensionAction::Disable, ExtensionAction::Uninstall};
        second.id = second.pluginId = "example.second";
        second.name = "Two";
        second.actions = {ExtensionAction::Enable};
        system.id = system.name = "system";
        system.builtin = true;
        std::vector<ExtensionItem> inventory{first, second, system};
        QString opened, updated;
        int calls = 0;
        const auto refresh = [&] {
            home.setExtensions(inventory, true, {}, [&](const QString& id, const QString&) { opened = id; },
                [&](const QString& id, ExtensionAction action) {
                    ++calls;
                    if (action == ExtensionAction::Update) updated = id;
                    return plugin_runtime::Result<void>::success();
                });
            home.setPlugins({}, {}, [](const auto& action) { action(); }, {});
        };
        refresh();
        home.show();
        auto* layout = home.findChild<QAction*>("PluginRuntimeAppLayout");
        auto* search = home.findChild<QLineEdit*>("PluginRuntimeHomeExtensionSearch");
        auto* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
        auto* apps = home.findChild<QWidget*>("PluginRuntimeExtensionApps");
        QVERIFY(layout && category && apps && search && !layout->isCheckable() && apps->isVisible());
        QVERIFY(!home.findChild<QMenu*>("PluginRuntimeExtensionSortMenu")->actions().contains(layout));
        const auto find = [&](const QString& name) -> QAbstractButton* {
            for (auto* tile : apps->findChildren<QAbstractButton*>())
                if (tile->isVisible() && tile->accessibleName() == name) return tile;
            return nullptr;
        };
        const auto menu = [&]() -> QMenu* {
            for (auto* popup : apps->findChildren<QMenu*>("PluginRuntimeAppActions"))
                if (popup->isVisible()) return popup;
            return nullptr;
        };
        const auto context = [](QAbstractButton* tile) {
            QContextMenuEvent event(QContextMenuEvent::Keyboard, tile->rect().center());
            QApplication::sendEvent(tile, &event);
        };
        QTRY_VERIFY(find(first.name) && find(second.name) && find(system.name));
        QTest::mousePress(find(system.name), Qt::LeftButton);
        QTRY_VERIFY(menu());
        QTest::mouseRelease(find(system.name), Qt::LeftButton);
        QVERIFY(opened.isEmpty());
        for (auto* action : menu()->actions()) QVERIFY(!action->property("PluginRuntimeExtensionAction").isValid());
        if (auto* active = menu()) active->close();
        context(find(first.name));
        QTRY_VERIFY(menu());
        auto* create = menu()->findChild<QAction*>("PluginRuntimeNewFolder");
        QVERIFY(create);
        create->trigger();
        if (auto* active = menu()) active->close();
        auto* name = home.findChild<ElaDialog*>("PluginRuntimeNameFolder");
        QVERIFY(name);
        auto* save = name->findChild<QPushButton*>("PluginRuntimeSaveFolder");
        auto* cancel = name->findChild<QPushButton*>("PluginRuntimeCancelFolder");
        auto* edit = name->findChild<QLineEdit*>("PluginRuntimeFolderNameEdit");
        QVERIFY(save && cancel && edit);
        QCOMPARE(save->text(), QStringLiteral("Save"));
        QCOMPARE(cancel->text(), QStringLiteral("Cancel"));
        edit->setText(QStringLiteral("组合"));
        save->click();
        QTRY_VERIFY(find(QStringLiteral("组合")) && find(first.name));
        QCOMPARE(layout->data().toJsonObject().value(QStringLiteral("组合")).toArray(), QJsonArray{first.id});
        context(find(second.name));
        QTRY_VERIFY(menu());
        auto* submenu = menu()->findChild<QMenu*>();
        QVERIFY(submenu);
        auto* move = submenu->actions().last();
        QCOMPARE(move->text(), QStringLiteral("组合"));
        move->trigger();
        if (auto* active = menu()) active->close();
        const QJsonObject folders{{QStringLiteral("组合"), QJsonArray{first.id, second.id}}};
        QCOMPARE(layout->data().toJsonObject(), folders);
        QCOMPARE(calls, 0);
        QTest::keyClick(find(QStringLiteral("组合")), Qt::Key_Space);
        QTRY_VERIFY(!find(first.name) && !find(second.name) && find(system.name));
        home.focusExtensions();
        search->setText(first.id);
        QTRY_VERIFY(find(first.name) && !find(second.name) && !find(QStringLiteral("组合")));
        QTest::keyClick(find(first.name), Qt::Key_Return);
        QCOMPARE(opened, first.id);
        search->setText(QStringLiteral("组合"));
        QTRY_VERIFY(find(first.name) && find(second.name) && !find(system.name));
        search->clear();
        QVERIFY(find(QStringLiteral("组合")));
        find(QStringLiteral("组合"))->click();
        QTRY_VERIFY(find(first.name) && find(second.name));
        QPointer<QAbstractButton> previous = find(first.name);
        refresh();
        QCOMPARE(previous.data(), find(first.name));
        auto* manage = home.findChild<QToolButton*>("PluginRuntimeManageFolder");
        QVERIFY(manage && manage->isVisible());
        const auto originalTheme = eTheme->getThemeMode();
        auto* caption = home.findChild<QLabel*>("PluginRuntimeFolderCaption");
        QVERIFY(caption && caption->text() == QStringLiteral("组合"));
        for (const auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            const auto color = eTheme->getThemeColor(mode, ElaThemeType::BasicText).rgb();
            QTRY_COMPARE(caption->palette().color(QPalette::WindowText).rgb(), color);
            QCOMPARE(manage->palette().color(QPalette::ButtonText).rgb(), color);
        }
        eTheme->setThemeMode(originalTheme);
        manage->click();
        QTRY_VERIFY(menu());
        for (auto* entry : menu()->actions())
            if (entry->property("PluginRuntimeExtensionId").toString() == first.id) entry->trigger();
        if (auto* active = menu()) active->close();
        QCOMPARE(calls, 1);
        QCOMPARE(updated, first.id);
        inventory.erase(inventory.begin());
        refresh();
        QTRY_VERIFY(!find(first.name) && find(second.name));
        inventory.push_back(first);
        refresh();
        QTRY_VERIFY(find(first.name));
        QCOMPARE(layout->data().toJsonObject(), folders);
        category->setChecked(true);
        QVERIFY(!apps->isVisible());
        category->setChecked(false);
        QTRY_VERIFY(find(QStringLiteral("组合")));
        context(find(QStringLiteral("组合")));
        QTRY_VERIFY(menu());
        auto* dissolve = menu()->findChild<QAction*>("PluginRuntimeDissolveFolder");
        QVERIFY(dissolve);
        dissolve->trigger();
        if (auto* active = menu()) active->close();
        QVERIFY(layout->data().toJsonObject().isEmpty());
        QTRY_VERIFY(find(first.name) && find(second.name));
        QCOMPARE(calls, 1);
        QVERIFY(apps->isVisible());
        QVERIFY(!home.findChild<QWidget*>("PluginRuntimePluginCards"));
    }

    /** @brief 联装后需核对安装结果和命名时的最新状态，不得覆盖既有整理。 */
    void folderReadback()
    {
        HomePage home;
        home.resize(930, 600);
        home.setProperty("PluginRuntimeReducedMotion", true);
        ExtensionItem first, second;
        first.name = first.id = "primary";
        first.packageHash = "primary-hash";
        second.name = second.id = "required";
        second.packageHash = "required-hash";
        const QMap<QString, QString> expected{{first.id, first.packageHash}, {second.id, second.packageHash}};
        const auto refresh = [&] {
            home.setExtensions({first, second}, true, {}, [](const QString&, const QString&) {}, {});
            home.setPlugins({}, {}, [](const auto& action) { action(); }, {});
        };
        const auto prompt = [&]() -> ElaDialog* {
            for (auto* dialog : home.findChildren<ElaDialog*>("PluginRuntimeNameFolder"))
                if (dialog->isVisible()) return dialog;
            return nullptr;
        };
        home.show();
        auto* layout = home.findChild<QAction*>("PluginRuntimeAppLayout");
        auto* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
        QVERIFY(layout && category);
        second.missing = true;
        refresh();
        home.organizeInstalled(expected);
        QVERIFY(!prompt());
        second.missing = false;
        refresh();
        const QJsonObject original{{"Old", QJsonArray{second.id}}};
        layout->setData(original);
        home.organizeInstalled(expected);
        QVERIFY(!prompt() && layout->data().toJsonObject() == original);
        layout->setData(QJsonObject{});
        category->setChecked(true);
        home.organizeInstalled(expected);
        QTRY_VERIFY(prompt());
        prompt()->reject();
        QVERIFY(!layout->isCheckable() && category->isChecked() && layout->data().toJsonObject().isEmpty());
        home.organizeInstalled(expected);
        QTRY_VERIFY(prompt());
        second.packageHash = "changed";
        refresh();
        prompt()->findChild<QLineEdit*>("PluginRuntimeFolderNameEdit")->setText("Obsolete");
        prompt()->accept();
        QVERIFY(!layout->isCheckable() && layout->data().toJsonObject().isEmpty());
        second.packageHash = expected[second.id];
        refresh();
        home.organizeInstalled(expected);
        QTRY_VERIFY(prompt());
        layout->setData(original);
        prompt()->findChild<QLineEdit*>("PluginRuntimeFolderNameEdit")->setText("Stale");
        prompt()->accept();
        QVERIFY(!layout->isCheckable() && layout->data().toJsonObject() == original);
        layout->setData(QJsonObject{});
        home.organizeInstalled(expected);
        QTRY_VERIFY(prompt());
        prompt()->findChild<QLineEdit*>("PluginRuntimeFolderNameEdit")->setText("New");
        prompt()->accept();
        QVERIFY(!layout->isCheckable() && !category->isChecked());
        QCOMPARE(layout->data().toJsonObject().value("New").toArray(), QJsonArray({first.id, second.id}));
        QTRY_VERIFY(home.findChild<QWidget*>("PluginRuntimeAppFolder") &&
                    home.findChild<QWidget*>("PluginRuntimeAppFolder")->isVisible());
    }

    /** @brief 文件夹只允许唯一归属，不能用损坏的外部偏好重排应用。 */
    void folderSettings()
    {
        QVERIFY(validAppOrder(QJsonValue::Undefined));
        QVERIFY(validAppOrder(QJsonArray{"b", "a"}));
        QVERIFY(!validAppOrder(QJsonArray{"b", "b"}));
        QVERIFY(!validAppOrder(QJsonArray{42}));
        QVERIFY(!validAppOrder(QJsonArray{""}));
        QVERIFY(!validAppOrder(QJsonObject{}));
        QVERIFY(validExtensionFolders(QJsonValue::Undefined));
        QVERIFY(validExtensionFolders(QJsonObject{}));
        QVERIFY(validExtensionFolders(QJsonObject{{"a", QJsonArray{"x"}}, {"b", QJsonArray{"y"}}}));
        QVERIFY(!validExtensionFolders(QJsonArray{}));
        QVERIFY(!validExtensionFolders(QJsonObject{{"", QJsonArray{"x"}}}));
        QVERIFY(!validExtensionFolders(QJsonObject{{"a\nb", QJsonArray{"x"}}}));
        QVERIFY(!validExtensionFolders(QJsonObject{{"a", QJsonArray{}}}));
        QVERIFY(!validExtensionFolders(QJsonObject{{"a", QJsonArray{false}}}));
        QVERIFY(!validExtensionFolders(QJsonObject{{"a", QJsonArray{"x", "x"}}}));
        QVERIFY(!validExtensionFolders(QJsonObject{{"a", QJsonArray{"x"}}, {"b", QJsonArray{"x"}}}));
    }

    /** @brief 核对引用移除、卸载损坏安装和补装分别使用对应的界面与权限。 */
    void missingReferences()
    {
        HomePage home;
        home.setProperty("PluginRuntimeReducedMotion", true);
        home.resize(960, 580);
        ExtensionItem first;
        first.id = first.name = "org.loom.ai.session";
        first.pluginId = "loom.ai.session";
        first.missing = true;
        first.instances = 1;
        first.actions = {ExtensionAction::Install, ExtensionAction::ShowLogs, ExtensionAction::Uninstall};
        auto second = first;
        second.id = second.name = "org.loom.ai.ui";
        second.pluginId = "loom.ai.ui";
        QStringList requests;
        const auto refresh = [&] {
            home.setExtensions({first, second}, true, {}, [](const QString&, const QString&) {},
                [&](const QString& id, ExtensionAction action) {
                    requests.append(id + (action == ExtensionAction::Uninstall ? "/remove" :
                                          action == ExtensionAction::Install ? "/install" : "/other"));
                    return plugin_runtime::Result<void>::success();
                });
            home.setPlugins({}, {}, [](const std::function<void()>& invoke) { invoke(); }, {});
        };
        refresh();
        home.show();
        const auto card = [&](const QString& id) -> QWidget* {
            for (auto* item : home.findChildren<QWidget*>("PluginRuntimePluginCard"))
                if (item->isEnabled() && item->property("PluginRuntimeExtensionId").toString() == id) return item;
            return nullptr;
        };
        auto* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
        QVERIFY(category && !category->isChecked() && !card(first.id)->isVisible());
        category->click();
        for (const auto& id : {first.id, second.id}) {
            QTRY_VERIFY(card(id) && card(id)->isVisible());
            auto* title = card(id)->findChild<QLabel*>("PluginRuntimePluginTitle");
            QVERIFY(title && title->text().endsWith(id.right(2)));
            QCOMPARE(title->accessibleName(), id);
            QVERIFY(card(id)->toolTip().contains(id));
            auto* remove = card(id)->findChild<QPushButton*>("PluginRuntimePluginRemove");
            auto* install = card(id)->findChild<QPushButton*>("PluginRuntimePluginPackage");
            auto* toggle = card(id)->findChild<QWidget*>("PluginRuntimePluginActivation");
            QVERIFY(remove && install && !toggle);
            QCOMPARE(card(id)->size(), QSize(146, 78));
            QCOMPARE(card(id)->size(), home.findChild<QWidget*>("PluginRuntimeHomeInstallCard")->size());
            QTRY_VERIFY(remove->isVisible() && install->isVisible());
            QVERIFY(remove->isEnabled() && !remove->isDefault() && !remove->autoDefault() && install->isEnabled());
            QCOMPARE(remove->text(), QStringLiteral("Remove"));
            QCOMPARE(install->text(), QStringLiteral("Install"));
            QVERIFY(remove->accessibleName().contains("Remove Workspace Reference"));
            const QRect left(remove->mapTo(card(id), {}), remove->size());
            const QRect right(install->mapTo(card(id), {}), install->size());
            QVERIFY(card(id)->rect().contains(left) && card(id)->rect().contains(right) && !left.intersects(right));
            QTest::mouseClick(remove, Qt::LeftButton);
            QTest::mouseClick(install, Qt::LeftButton);
        }
        QCOMPARE(requests, QStringList({first.id + "/remove", first.id + "/install",
                                        second.id + "/remove", second.id + "/install"}));
        const auto app = [&]() -> QWidget* {
            for (auto* item : home.findChildren<QWidget*>("PluginRuntimeAppIcon"))
                if (item->isVisible() && item->property("PluginRuntimeExtensionId").toString() == first.id) return item;
            return nullptr;
        };
        QPointer<QWidget> original = card(first.id);
        first.version = "0.14.0";
        first.packageHash = "reviewed";
        refresh();
        QVERIFY(!original || (!original->isVisible() && !original->isEnabled()));
        category->click();
        QTRY_VERIFY(app());
        auto* uninstall = appAction(app(), ExtensionAction::Uninstall);
        QVERIFY(uninstall);
        QCOMPARE(uninstall->text(), QStringLiteral("Uninstall"));
        QVERIFY(appAction(app(), ExtensionAction::Install));
        first.packageHash.clear();
        first.version.clear();
        for (int i = 0; i < 3; ++i) {
            first.pending = i == 0;
            first.builtin = i == 1;
            first.missing = i != 2;
            if (i == 2) first.actions = {ExtensionAction::Install};
            refresh();
            QVERIFY(app() && !appAction(app(), ExtensionAction::Uninstall));
        }
        first.missing = true;
        category->click();
        refresh();
        QTRY_VERIFY(card(first.id));
        auto* remove = card(first.id)->findChild<QPushButton*>("PluginRuntimePluginRemove");
        QVERIFY(remove && !remove->isVisible() && !remove->isEnabled());
        remove->click();
        QCOMPARE(requests.size(), 4);
    }

    /** @brief 反向点击不断帧，减少动效、卸载及不支持页脚的视图都能正确归位。 */
    void drawer()
    {
        HomePage home;
        QWidget view;
        QWidget legacy;
        home.resize(960, 580);
        view.setProperty("PluginRuntimeStartPageFooter", 24);
        home.attach(&view, [] { return true; });
        home.show();
        auto* handle = home.findChild<QToolButton*>("PluginRuntimeStartPageDrawer");
        auto* list = home.findChild<QWidget*>("PluginRuntimeStartPagePlugins");
        QVERIFY(handle && list && handle->isVisible());
        const int top = handle->y();
        handle->click();
        QVERIFY(view.isVisible() && !list->isVisible());
        QCOMPARE(view.geometry(), home.rect());
        QTRY_VERIFY(handle->y() > top);
        const int during = handle->y();
        handle->click();
        QCOMPARE(handle->y(), during);
        QTRY_COMPARE(handle->y(), top);
        handle->click();
        home.setProperty("PluginRuntimeReducedMotion", true);
        QTRY_COMPARE(handle->geometry().bottom(), home.rect().bottom());
        handle->click();
        QCOMPARE(handle->y(), top);
        QTest::keyClick(&home, Qt::Key_Escape);
        QVERIFY(view.isVisible() && !list->isVisible());
        home.resize(440, 530);
        QCOMPARE(view.geometry(), home.rect());
        QCOMPARE(handle->geometry().bottom(), home.rect().bottom());
        home.setProperty("PluginRuntimeReducedMotion", false);
        handle->click();
        home.detach(&view);
        QVERIFY(!view.isVisible() && !handle->isVisible() && list->isVisible());
        home.attach(&legacy, [] { return true; });
        home.setProperty("PluginRuntimeReducedMotion", true);
        QVERIFY(home.reveal(&legacy));
        QCOMPARE(legacy.height() + handle->height(), home.height());
        home.detach(&legacy);
    }
};
}

QTEST_MAIN(OverviewTests)
#include "overview.moc"
