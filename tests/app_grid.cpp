/** @file app_grid.cpp
 * @brief 在真实开始页上回放拖放、快捷菜单和跨子控件悬停。
 */
#include "app_actions.hpp"
#include "app_tile_p.hpp"
#include "extension_catalog_p.hpp"
#include "home_p.hpp"

#include <ElaApplication.h>
#include <ElaTheme.h>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QScrollArea>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>

namespace {
using namespace plugin_runtime::ui;
using namespace plugin_runtime::ui::detail;

/** @brief 通过稳定标识查找可见的图标，排除等待延迟删除的旧对象。 */
QAbstractButton* tile(QWidget& root, const QString& id, const char* type = "PluginRuntimeAppIcon")
{
    for (auto* button : root.findChildren<QAbstractButton*>(type))
        if (button->isVisible() && button->property("PluginRuntimeExtensionId").toString() == id) return button;
    return nullptr;
}

/** @brief 复用四个可排序的测试条目，记录所有可能改变插件的请求。 */
struct GridScene {
    HomePage home;
    std::vector<ExtensionItem> inventory;
    QAction* order = home.findChild<QAction*>("PluginRuntimeAppOrder");
    QAction* folders = home.findChild<QAction*>("PluginRuntimeAppLayout");
    QToolButton* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
    QLabel* preview = home.findChild<QLabel*>("PluginRuntimeAppDragPreview");
    int details = 0, requests = 0;

    /** @brief 使用工作台实际的无动画布局。 */
    GridScene()
    {
        home.setProperty("PluginRuntimeReducedMotion", true);
        home.resize(860, 680);
        for (const auto id : {"a", "b", "c", "d"}) {
            ExtensionItem item;
            item.id = item.pluginId = id;
            item.name = "App " + item.id;
            item.actions = {ExtensionAction::Disable, ExtensionAction::Uninstall};
            item.installedAt = QDateTime::fromSecsSinceEpoch(100 + qint64(inventory.size()));
            inventory.push_back(item);
        }
        refresh();
        home.show();
        home.activateWindow();
        QApplication::processEvents();
    }
    /** @brief 只刷新值快照，不模拟界面逻辑。 */
    void refresh()
    {
        home.setExtensions(inventory, true, {}, [this](const QString&, const QString&) { ++details; },
            [this](const QString&, ExtensionAction) {
                ++requests;
                return plugin_runtime::Result<void>::success();
            });
        home.setPlugins({}, {}, [](const auto& access) { access(); }, {});
    }
    /** @brief 返回当前正在使用的命名对话框。 */
    QInputDialog* prompt()
    {
        for (auto* dialog : home.findChildren<QInputDialog*>("PluginRuntimeNameFolder"))
            if (dialog->isVisible()) return dialog;
        return nullptr;
    }
    /** @brief 按下源图标，以真实的左键状态移动到屏幕目标。 */
    void drag(QWidget* from, const QPoint& global)
    {
        QTest::mousePress(from, Qt::LeftButton);
        QMouseEvent move(QEvent::MouseMove, from->mapFromGlobal(global), global,
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(from, &move);
    }
    /** @brief 释放事件仍发回捕获鼠标的源按钮。 */
    void release(QWidget* from, const QPoint& global)
    {
        QTest::mouseRelease(from, Qt::LeftButton, {}, from->mapFromGlobal(global));
        QApplication::processEvents();
    }
    /** @brief 用图标内的水平比例区分插入和合并。 */
    void drop(QWidget* from, QWidget* to, int x)
    {
        const auto where = to->mapToGlobal({x, 38});
        drag(from, where);
        release(from, where);
    }
};

/** @brief 交互测试同时在普通屏和 150% 缩放下执行。 */
class AppGridTests final : public QObject {
    Q_OBJECT
private Q_SLOTS:
    /** @brief 初始化 Ela 的主题和字体。 */
    void initTestCase() { eApp->init(); }

    /** @brief 左右插入、建组、加入、文件夹排序和移出不改变插件。 */
    void dragDrop()
    {
        GridScene scene;
        auto& home = scene.home;
        auto* a = tile(home, "a");
        auto* b = tile(home, "b");
        auto* c = tile(home, "c");
        auto* d = tile(home, "d");
        QVERIFY(a && b && c && d && scene.order && scene.folders && scene.preview);
        QTRY_VERIFY(a->x() < b->x() && b->x() < c->x() && c->x() < d->x());
        const auto order = [&] { return scene.order->data().toStringList().join(QString{}); };
        const auto left = a->mapToGlobal({8, 38});
        scene.drag(d, left);
        QVERIFY(scene.preview->isVisible());
        QVERIFY(static_cast<AppTile*>(a)->drop == AppTile::Drop::Before);
        scene.release(d, left);
        QCOMPARE(order(), QStringLiteral("dabc"));
        QTRY_VERIFY(!scene.preview->isVisible() && d->x() < a->x());
        scene.drop(d, c, 110);
        QCOMPARE(order(), QStringLiteral("abcd"));
        QTRY_VERIFY(d->x() > c->x());
        scene.drop(a, c, 60);
        QTRY_VERIFY(scene.prompt());
        scene.prompt()->reject();
        QCOMPARE(order(), QStringLiteral("abcd"));
        QVERIFY(scene.folders->data().toJsonObject().isEmpty());
        scene.drop(a, c, 60);
        QTRY_VERIFY(scene.prompt());
        auto* box = scene.prompt()->findChild<QDialogButtonBox*>();
        QVERIFY(box && box->button(QDialogButtonBox::Ok));
        scene.prompt()->setTextValue("  ");
        QVERIFY(!box->button(QDialogButtonBox::Ok)->isEnabled());
        scene.prompt()->setTextValue("Tools");
        QVERIFY(box->button(QDialogButtonBox::Ok)->isEnabled());
        scene.prompt()->accept();
        const auto members = [&] { return scene.folders->data().toJsonObject().value("Tools").toArray(); };
        QCOMPARE(members(), QJsonArray({"c", "a"}));
        QCOMPARE(order(), QStringLiteral("bcad"));
        auto* folder = home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QTRY_VERIFY(folder && folder->isVisible() && folder->isChecked() && a->y() > folder->y());
        QTRY_VERIFY(b->x() < folder->x() && folder->x() < d->x() && c->x() < a->x());
        scene.drop(d, folder, 60);
        QCOMPARE(members(), QJsonArray({"c", "a", "d"}));
        QTRY_VERIFY(d->y() == a->y() && d->x() > a->x());
        scene.drop(d, c, 8);
        QCOMPARE(order(), QStringLiteral("bdca"));
        QTRY_VERIFY(d->x() < c->x());
        scene.drop(folder, b, 8);
        QCOMPARE(order(), QStringLiteral("dcab"));
        QTRY_VERIFY(folder->x() < b->x());
        scene.drop(d, b, 110);
        QCOMPARE(order(), QStringLiteral("cabd"));
        QCOMPARE(members(), QJsonArray({"c", "a"}));
        QTRY_VERIFY(d->isVisible() && !c->isVisible() && !a->isVisible());
        folder->click();
        QTRY_VERIFY(c->isVisible() && a->isVisible());
        for (auto* child : {c, a}) {
            auto* menu = appMenu(child);
            QVERIFY(menu);
            auto* remove = menu->findChild<QAction*>("PluginRuntimeMoveOut");
            QVERIFY(remove);
            menu->close();
            remove->trigger();
            if (child == c) folder->click();
        }
        QTRY_VERIFY(scene.folders->data().toJsonObject().isEmpty() && a->isVisible() && c->isVisible());
        QCOMPARE(scene.details, 0);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 取消、离开边界、失去目标和搜索均不得提交拖动，旧菜单也不能越权。 */
    void cancelAndRefresh()
    {
        GridScene scene;
        auto& home = scene.home;
        auto* a = tile(home, "a");
        auto* b = tile(home, "b");
        QVERIFY(a && b);
        const auto right = b->mapToGlobal({105, 38});
        scene.drag(a, right);
        QVERIFY(scene.preview->isVisible());
        QTest::keyClick(a, Qt::Key_Escape);
        QVERIFY(!scene.preview->isVisible());
        scene.release(a, right);
        scene.drag(a, right);
        scene.release(a, home.mapToGlobal({-10, -10}));
        scene.drag(a, right);
        scene.category->click();
        QVERIFY(!scene.preview->isVisible());
        scene.release(a, right);
        scene.category->click();
        home.focusExtensions();
        auto* search = home.findChild<QLineEdit*>("PluginRuntimeHomeExtensionSearch");
        search->setText("App");
        scene.drag(a, right);
        QVERIFY(!scene.preview->isVisible());
        scene.release(a, right);
        QTest::keyClick(a, Qt::Key_Right, Qt::ControlModifier);
        search->clear();
        scene.drag(a, right);
        scene.inventory.erase(scene.inventory.begin() + 1);
        scene.refresh();
        QVERIFY(!scene.preview->isVisible());
        scene.release(a, right);
        QVERIFY(scene.order->data().toStringList().isEmpty());
        QVERIFY(scene.folders->data().toJsonObject().isEmpty() && !scene.prompt());
        auto* stale = appAction(a, ExtensionAction::Uninstall);
        QVERIFY(stale);
        scene.inventory.front().actions.clear();
        scene.refresh();
        stale->trigger();
        QVERIFY(!appAction(a, ExtensionAction::Uninstall));
        QCOMPARE(scene.details, 0);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 键盘、排序选项和手动排列互相兼容，未安装项可恢复原位。 */
    void keyboard()
    {
        GridScene scene;
        auto& home = scene.home;
        auto* a = tile(home, "a");
        auto* b = tile(home, "b");
        auto* d = tile(home, "d");
        QVERIFY(a && b && d);
        auto* manual = home.findChild<QAction*>("PluginRuntimeSortDefault");
        auto* newest = home.findChild<QAction*>("PluginRuntimeSortNewest");
        auto* reset = home.findChild<QAction*>("PluginRuntimeResetAppOrder");
        QVERIFY(manual && newest && reset);
        a->setFocus(Qt::TabFocusReason);
        QTest::keyClick(a, Qt::Key_Right);
        QTRY_VERIFY(b->hasFocus());
        QTest::keyClick(b, Qt::Key_Left, Qt::ControlModifier);
        QTRY_VERIFY(b->x() < a->x() && b->hasFocus());
        QTest::keyClick(b, Qt::Key_F10, Qt::ShiftModifier);
        auto* menu = home.findChild<QMenu*>("PluginRuntimeAppActions");
        QVERIFY(menu && menu->isVisible());
        QVERIFY(!menu->findChild<QAction*>("PluginRuntimeAppEarlier")->isEnabled());
        auto* later = menu->findChild<QAction*>("PluginRuntimeAppLater");
        QVERIFY(later && later->isEnabled());
        menu->close();
        later->trigger();
        QTRY_VERIFY(a->x() < b->x());
        newest->trigger();
        QTRY_VERIFY(d->x() < b->x() && b->x() < a->x());
        QTest::keyClick(d, Qt::Key_Right, Qt::ControlModifier);
        const auto order = [&] { return scene.order->data().toStringList().join(QString{}); };
        QCOMPARE(order(), QStringLiteral("cdba"));
        QVERIFY(manual->isChecked());
        const auto previous = scene.inventory.back();
        scene.inventory.pop_back();
        scene.refresh();
        QTest::keyClick(b, Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(order(), QStringLiteral("cdab"));
        scene.inventory.push_back(previous);
        scene.refresh();
        QTRY_VERIFY(tile(home, "d") && tile(home, "d")->x() < a->x());
        reset->trigger();
        QVERIFY(manual->isChecked() && order().isEmpty());
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 文件夹展开和目录可见时反复收窄，旧列数不得撑出水平滚动条。 */
    void resizeGrid()
    {
        GridScene scene;
        auto& home = scene.home;
        for (int i = 0; i < 16; ++i) {
            ExtensionItem item;
            item.name = item.id = QString::number(i);
            scene.inventory.push_back(item);
        }
        scene.refresh();
        scene.folders->setData(QJsonObject{{"Tools", QJsonArray{"a", "b", "c", "d"}}});
        auto* folder = home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        auto* scroll = home.findChild<QScrollArea*>("PluginRuntimeStartPagePlugins");
        QVERIFY(folder && scroll);
        folder->click();
        auto* a = tile(home, "a");
        auto* d = tile(home, "d");
        QVERIFY(a && d);
        QTRY_COMPARE(a->y(), d->y());
        for (const bool catalog : {false, true}) {
            scene.category->setChecked(catalog);
            const auto object = catalog ? "PluginRuntimeCatalogApp" : "PluginRuntimeAppIcon";
            const auto fits = [&] {
                const int width = scroll->viewport()->width();
                for (auto* button : home.findChildren<QAbstractButton*>(object)) {
                    if (!button->isVisible()) continue;
                    const int left = button->mapTo(scroll->viewport(), {}).x();
                    if (left < 0 || left + button->width() > width) return false;
                }
                return scroll->horizontalScrollBar()->maximum() == 0;
            };
            for (const auto width : {410, 950, 350, 860}) {
                home.resize(width, 650);
                QTRY_VERIFY(fits());
                if (!catalog) QTRY_COMPARE(d->y() > a->y(), width <= 410);
            }
        }
    }

    /** @brief 鼠标右键、长按以及空白处菜单不能绕过导入和安装审阅。 */
    void menuActions()
    {
        GridScene scene;
        auto& home = scene.home;
        scene.inventory[0].actions = {ExtensionAction::AddInstance, ExtensionAction::ShowLogs};
        scene.refresh();
        auto* a = tile(home, "a");
        QVERIFY(a && appAction(a, ExtensionAction::ShowLogs) && appAction(a, ExtensionAction::AddInstance));
        QVERIFY(!appAction(a, ExtensionAction::Uninstall));
        scene.category->click();
        auto* settings = home.findChild<QToolButton*>("PluginRuntimeOverviewManage");
        auto* imports = home.findChild<QMenu*>("PluginRuntimeImportMenu");
        auto* file = home.findChild<QToolButton*>("PluginRuntimeHomeInstallFromFile");
        QVERIFY(settings && imports && file);
        file->setEnabled(true);
        QSignalSpy clicked(file, &QToolButton::clicked);
        settings->click();
        QTRY_VERIFY(imports->isVisible());
        QCOMPARE(imports->actions().size(), 2);
        QVERIFY(imports->actions().first()->isEnabled() && !imports->actions().last()->isEnabled());
        imports->close();
        imports->actions().first()->trigger();
        QCOMPARE(clicked.count(), 1);
        auto* entry = tile(home, extensionCatalog().front().item.id, "PluginRuntimeCatalogApp");
        QVERIFY(entry);
        QContextMenuEvent click(QContextMenuEvent::Mouse, {16, 18}, entry->mapToGlobal({16, 18}));
        QApplication::sendEvent(entry, &click);
        auto* popup = entry->findChild<QMenu*>("PluginRuntimeCatalogActions");
        QVERIFY(popup && popup->isVisible() && popup->actions().first()->text() == entry->accessibleName());
        QPointer<QMenu> previous = popup;
        popup->close();
        QTRY_VERIFY(!previous);
        QTest::mousePress(entry, Qt::LeftButton, {}, {16, 18});
        QTRY_VERIFY(entry->findChild<QMenu*>("PluginRuntimeCatalogActions"));
        QTest::mouseRelease(entry, Qt::LeftButton, {}, {16, 18});
        QCOMPARE(scene.requests, 0);
        entry->findChild<QMenu*>("PluginRuntimeCatalogActions")->close();
        QTest::mouseClick(entry, Qt::LeftButton, {}, {16, 18});
        QCOMPARE(scene.requests, 1);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 在离屏窗口中移动鼠标，逐像素核对标题、图标、操作区之间没有残留色块。 */
    void hover()
    {
        GridScene scene;
        auto& home = scene.home;
        auto* icon = tile(home, "a");
        auto* other = tile(home, "b");
        QVERIFY(icon && other);
        const auto over = [&](QWidget* item, int x, int y) {
            QTest::mouseMove(item, {x, y});
            QApplication::processEvents();
        };
        const auto pixel = [](const QImage& image, int x, int y) {
            return image.pixelColor(QPoint(x, y) * image.devicePixelRatio());
        };
        const auto previous = eTheme->getThemeMode();
        for (auto mode : {ElaThemeType::Light, ElaThemeType::Dark}) {
            eTheme->setThemeMode(mode);
            scene.category->setChecked(false);
            over(other, 60, 35);
            QTRY_VERIFY(!icon->underMouse() && other->underMouse());
            const auto idle = icon->grab().toImage();
            over(icon, 60, 35);
            QTRY_VERIFY(icon->underMouse() && !other->underMouse());
            const auto hot = icon->grab().toImage();
            QVERIFY(pixel(hot, 12, 36) != pixel(idle, 12, 36));
            QCOMPARE(pixel(hot, 0, 0), pixel(idle, 0, 0));
            over(icon, 60, 76);
            QCOMPARE(icon->grab().toImage(), hot);
            over(other, 60, 76);
            QCOMPARE(icon->grab().toImage(), idle);
            scene.category->setChecked(true);
            auto* card = tile(home, extensionCatalog().front().item.id, "PluginRuntimeCatalogApp");
            auto* add = home.findChild<QWidget*>("PluginRuntimeHomeInstallCard");
            QVERIFY(card && add);
            QTRY_VERIFY(card->x() > add->x() && card->size() == add->size());
            auto* title = card->findChild<QLabel*>("PluginRuntimePluginTitle");
            QVERIFY(title && title->testAttribute(Qt::WA_TransparentForMouseEvents));
            QCOMPARE(title->palette().color(QPalette::WindowText).rgb(),
                     eTheme->getThemeColor(mode, ElaThemeType::BasicText).rgb());
            over(add, 3, 3);
            QTRY_VERIFY(!card->underMouse());
            const auto base = card->grab().toImage();
            over(card, 17, 19);
            QTRY_VERIFY(card->underMouse());
            const auto highlight = card->grab().toImage();
            QCOMPARE(pixel(highlight, 40, 8), pixel(highlight, 40, 35));
            QVERIFY(pixel(highlight, 40, 35) != pixel(base, 40, 35));
            QCOMPARE(pixel(highlight, 0, 0), pixel(base, 0, 0));
            over(title, 8, 12);
            QCOMPARE(card->grab().toImage(), highlight);
            auto* install = card->findChild<QPushButton*>("PluginRuntimePluginPackage");
            QVERIFY(install && install->isEnabled());
            over(install, 8, 15);
            QVERIFY(card->underMouse() && install->underMouse());
            QCOMPARE(pixel(card->grab().toImage(), 40, 8), pixel(highlight, 40, 8));
            over(add, 3, 3);
            QTRY_VERIFY(!card->underMouse() && !install->underMouse());
            QCOMPARE(pixel(card->grab().toImage(), 40, 8), pixel(base, 40, 8));
        }
        eTheme->setThemeMode(previous);
        QCOMPARE(scene.requests, 0);
    }
};
} // namespace

QTEST_MAIN(AppGridTests)
#include "app_grid.moc"
