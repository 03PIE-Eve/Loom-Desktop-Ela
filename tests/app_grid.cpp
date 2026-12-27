/** @file app_grid.cpp
 * @brief 在真实开始页上回放拖放、快捷菜单和跨子控件悬停。
 */
#include "app_actions.hpp"
#include "app_drag_p.hpp"
#include "app_tile_p.hpp"
#include "extension_catalog_p.hpp"
#include "focus_appearance_p.hpp"
#include "home_p.hpp"

#include <ElaApplication.h>
#include <ElaTheme.h>
#include <ElaDialog.h>
#include <ElaFocusAppearance.h>
#include <ElaLineEdit.h>
#include <ElaMenu.h>
#include <ElaPushButton.h>
#include <ElaToolButton.h>
#include <QDesktopServices>
#include <QJsonArray>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QScrollArea>
#include <QSignalSpy>
#include <QScreen>
#include <QTest>
#include <QToolButton>
#include <QUrl>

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

/** @brief 拦截实际系统打开请求，失败退出时也恢复默认处理，避免启动外部浏览器。 */
class RepositoryLinks final : public QObject {
    Q_OBJECT
public:
    RepositoryLinks() { QDesktopServices::setUrlHandler("https", this, "open"); }
    ~RepositoryLinks() override { QDesktopServices::unsetUrlHandler("https"); }
    QList<QUrl> urls;
public Q_SLOTS:
    void open(const QUrl& url) { urls.append(url); }
};

/** @brief 复用四个可排序的测试条目，记录所有可能改变插件的请求。 */
struct GridScene {
    HomePage home;
    std::vector<ExtensionItem> inventory;
    QAction* order = home.findChild<QAction*>("PluginRuntimeAppOrder");
    QAction* folders = home.findChild<QAction*>("PluginRuntimeAppLayout");
    QToolButton* category = home.findChild<QToolButton*>("PluginRuntimeHomeExtensionCategory");
    QWidget* preview = home.findChild<QWidget*>("PluginRuntimeAppDragPreview");
    int details = 0, requests = 0;

    /** @brief 使用工作台实际的无动画布局。 */
    GridScene()
    {
        new WorkbenchFocusAppearance(&home);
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
    ElaDialog* prompt()
    {
        for (auto* dialog : home.findChildren<ElaDialog*>("PluginRuntimeNameFolder"))
            if (dialog->isVisible()) return dialog;
        return nullptr;
    }
    /** @brief 按下源图标，以真实的左键状态移动到屏幕目标。 */
    void drag(QWidget* from, const QPoint& global)
    {
        QTest::mousePress(from, Qt::LeftButton);
        slide(from, global);
    }
    /** @brief 同一手势连续通过多个目标时不重复按下。 */
    void slide(QWidget* from, const QPoint& global)
    {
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
        auto* save = scene.prompt()->findChild<ElaPushButton*>("PluginRuntimeSaveFolder");
        auto* edit = scene.prompt()->findChild<ElaLineEdit*>("PluginRuntimeFolderNameEdit");
        QVERIFY(save && edit);
        edit->setText("  ");
        QVERIFY(!save->isEnabled());
        edit->setText("Tools");
        QVERIFY(save->isEnabled());
        QTest::keyClick(edit, Qt::Key_Return);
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

    /** @brief 真实渲染让位过程，动画中的命中位置和保存位置互相独立。 */
    void animatedReorder()
    {
        GridScene scene;
        scene.home.setProperty("PluginRuntimeReducedMotion", false);
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        QVERIFY(a && b && c && d && scene.preview);
        QSignalSpy writes(scene.order, &QAction::changed);
        const auto slot = b->geometry();
        const auto left = a->mapToGlobal({8, 38});
        const auto center = c->mapToGlobal({60, 38});
        auto* grid = a->parentWidget();
        const auto initial = grid->grab(slot).toImage();
        scene.drag(d, left);
        QVERIFY(scene.preview->isVisible() && scene.preview->testAttribute(Qt::WA_TransparentForMouseEvents));
        QVERIFY(d->inMotion() && a->inMotion() && b->inMotion());
        QTRY_VERIFY(grid->grab(slot).toImage() != initial);
        QCOMPARE(b->geometry(), slot);
        scene.slide(d, center);
        scene.slide(d, left);
        QTest::qWait(235);
        QCOMPARE(b->geometry(), slot);
        QVERIFY(a->drop == AppTile::Drop::Before && c->drop == AppTile::Drop::None);
        QVERIFY(!scene.prompt() && scene.folders->data().toJsonObject().isEmpty());
        QCOMPARE(writes.count(), 0);
        scene.release(d, left);
        QCOMPARE(writes.count(), 1);
        QCOMPARE(scene.order->data().toStringList().join(QString{}), QStringLiteral("dabc"));
        QTRY_VERIFY(!scene.preview->isVisible() && !d->inMotion() && !b->inMotion());
        QTRY_VERIFY(d->x() < a->x() && a->x() < b->x());
        // 第二次拖动跨行，再次按下时第一段回弹尚未结束。
        scene.home.resize(350, 680);
        QTRY_VERIFY(d->y() < c->y());
        scene.drag(d, c->mapToGlobal({110, 38}));
        QTest::keyClick(d, Qt::Key_Escape);
        scene.release(d, center);
        scene.drag(d, b->mapToGlobal({110, 38}));
        QVERIFY(scene.preview->isVisible());
        scene.home.setProperty("PluginRuntimeReducedMotion", true);
        QTest::keyClick(d, Qt::Key_Escape);
        scene.release(d, center);
        QVERIFY(!scene.preview->isVisible() && !a->inMotion() && !d->inMotion());
        QCOMPARE(writes.count(), 1);
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 让位结束后继续拖过下一格，已离开原位的图标和标题仍只绘制一次。 */
    void retargetAfterPause()
    {
        GridScene scene;
        scene.home.setProperty("PluginRuntimeReducedMotion", false);
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        auto* drag = static_cast<AppDrag*>(scene.preview);
        QVERIFY(b && c && d && drag);
        const auto second = b->geometry();
        const auto third = c->geometry();
        const auto fourth = d->geometry();
        const auto cell = [grid = b->parentWidget()](const QRect& slot) {
            return grid->grab(slot.adjusted(6, 4, -6, -4)).toImage();
        };
        const auto logs = cell(third);
        const auto workspace = cell(fourth);
        QSignalSpy writes(scene.order, &QAction::changed);
        scene.drag(b, c->mapToGlobal({108, 38}));
        QTest::qWait(240);
        QCOMPARE(cell(second), logs);
        const auto right = d->mapToGlobal({106, 38});
        scene.slide(b, right);
        QCOMPARE(cell(second), logs);
        QVERIFY(c->inMotion());
        QTRY_COMPARE(cell(third), workspace);
        QCOMPARE(cell(second), logs);
        QCOMPARE(drag->gap(), b->artworkRect().translated(fourth.topLeft()));
        QCOMPARE(writes.count(), 0);
        scene.release(b, right);
        QTRY_VERIFY(!drag->isVisible());
        QCOMPARE(scene.order->data().toStringList().join(QString{}), QStringLiteral("acdb"));
        QCOMPARE(cell(second), logs);
        QCOMPARE(cell(third), workspace);

        scene.drag(b, d->mapToGlobal({8, 38}));
        QTest::qWait(240);
        QCOMPARE(cell(fourth), workspace);
        const auto left = c->mapToGlobal({8, 38});
        scene.slide(b, left);
        QVERIFY(d->inMotion());
        QTRY_COMPARE(cell(third), logs);
        QCOMPARE(cell(fourth), workspace);
        QTest::keyClick(b, Qt::Key_Escape);
        scene.release(b, left);
        QTRY_VERIFY(!drag->isVisible());
        QCOMPARE(cell(second), logs);
        QCOMPARE(cell(third), workspace);
        QCOMPARE(writes.count(), 1);
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 组内移出、移入和普通排序复用整格让位，并在松手后落入同一位置。 */
    void folderTransfer()
    {
        GridScene scene;
        scene.home.setProperty("PluginRuntimeReducedMotion", false);
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        auto* drag = static_cast<AppDrag*>(scene.preview);
        QVERIFY(a && b && c && d && drag);
        scene.folders->setData(QJsonObject{{"Tools", QJsonArray{"a", "b"}}});
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder);
        folder->click();
        QTRY_VERIFY(a->isVisible() && b->isVisible() && c->x() < d->x());
        const auto icon = [](AppTile* item) { return item->artworkRect().translated(item->pos()); };
        const auto target = icon(c);
        const auto behind = icon(d);
        const auto left = c->mapToGlobal({8, 38});
        auto* grid = c->parentWidget();
        const auto crop = [grid](const QRect& area) {
            return grid->grab(area.adjusted(8, 8, -8, -8)).toImage();
        };
        const auto expected = crop(target);
        QSignalSpy sets(scene.folders, &QAction::changed);
        QSignalSpy orders(scene.order, &QAction::changed);
        scene.drag(a, left);
        QCOMPARE(drag->gap(), target);
        QVERIFY(c->inMotion() && d->inMotion() && b->inMotion());
        QTRY_COMPARE(crop(behind), expected);
        QCOMPARE(icon(c), target);
        QCOMPARE(sets.count(), 0);
        QCOMPARE(orders.count(), 0);
        QTest::keyClick(a, Qt::Key_Escape);
        scene.release(a, left);
        QTRY_VERIFY(!drag->isVisible() && drag->gap().isEmpty());
        QVERIFY(a->isVisible() && b->isVisible());
        QCOMPARE(sets.count(), 0);
        QCOMPARE(orders.count(), 0);
        scene.drop(a, c, 8);
        QTRY_VERIFY(!drag->isVisible());
        QCOMPARE(icon(a), target);
        QCOMPARE(icon(c), behind);
        QCOMPARE(scene.folders->data().toJsonObject().value("Tools").toArray(), QJsonArray({"b"}));
        QCOMPARE(scene.order->data().toStringList().join(QString{}), QStringLiteral("bacd"));
        QCOMPARE(sets.count(), 1);
        QCOMPARE(orders.count(), 1);
        folder->click();
        QTRY_VERIFY(b->isVisible());
        const auto firstMember = b->artworkRect().translated(folder->x(), b->y());
        QVERIFY(b->x() > folder->x());
        const auto in = b->mapToGlobal({8, 38});
        scene.drag(a, in);
        QCOMPARE(drag->gap(), firstMember);
        QVERIFY(b->inMotion() && c->inMotion());
        scene.release(a, in);
        QTRY_VERIFY(!drag->isVisible());
        QCOMPARE(icon(a), firstMember);
        QVERIFY(a->x() < b->x());
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 单个成员居中，增减成员和缩放视口时标题、落点与实际占用列同步。 */
    void folderWidth()
    {
        GridScene scene;
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        auto* drag = static_cast<AppDrag*>(scene.preview);
        auto* caption = scene.home.findChild<QLabel*>("PluginRuntimeFolderCaption");
        auto* menu = scene.home.findChild<QToolButton*>("PluginRuntimeManageFolder");
        auto* close = scene.home.findChild<QToolButton*>("PluginRuntimeCollapseFolder");
        QVERIFY(a && b && c && d && drag && caption && menu && close);
        auto* heading = caption->parentWidget();
        auto* grid = a->parentWidget();
        const auto desktop = d->geometry();
        scene.folders->setData(QJsonObject{{"Tools", QJsonArray{"a"}}});
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder);
        folder->click();
        QTRY_VERIFY(a->isVisible() && heading->geometry().right() == b->geometry().right());
        QCOMPARE(heading->geometry().center().x(), a->geometry().center().x());
        QCOMPARE(d->geometry(), desktop);
        QCOMPARE(menu->toolButtonStyle(), Qt::ToolButtonIconOnly);
        QVERIFY(menu->text().isEmpty() && !menu->icon().isNull());
        QCOMPARE(menu->toolTip(), QStringLiteral("Manage"));
        QCOMPARE(menu->accessibleName(), menu->toolTip());
        QTRY_VERIFY(caption->width() >= caption->fontMetrics().horizontalAdvance(caption->text()));
        QVERIFY(caption->geometry().right() < menu->x() && menu->geometry().right() < close->x());
        QVERIFY(heading->rect().contains(close->geometry()));
        const auto outside = grid->mapToGlobal({c->x() + 8, a->y() + 38});
        scene.drag(a, outside);
        QVERIFY(d->drop == AppTile::Drop::After);
        QTest::keyClick(a, Qt::Key_Escape);
        scene.release(a, outside);
        const auto edge = grid->mapToGlobal({heading->geometry().right() - 8, a->y() + 38});
        scene.drag(b, edge);
        const auto reserved = drag->gap();
        QCOMPARE(reserved, a->artworkRect().translated(b->x(), a->y()));
        QVERIFY(a->inMotion());
        const auto left = grid->mapToGlobal({heading->x() + 8, a->y() + 38});
        scene.slide(b, left);
        QCOMPARE(drag->gap(), a->artworkRect().translated(heading->x(), a->y()));
        QTest::keyClick(b, Qt::Key_Escape);
        scene.release(b, left);
        QCOMPARE(heading->geometry().center().x(), a->geometry().center().x());
        QVERIFY(scene.order->data().toStringList().isEmpty());
        scene.drag(b, edge);
        scene.release(b, edge);
        QTRY_COMPARE(heading->geometry().right(), b->geometry().right());
        QCOMPARE(b->artworkRect().translated(b->pos()), reserved);
        QVERIFY(menu->size() == close->size() && heading->rect().contains(close->geometry()));
        scene.drag(c, b->mapToGlobal({110, 38}));
        const auto third = drag->gap();
        scene.slide(c, outside);
        QCOMPARE(drag->gap(), third);
        scene.release(c, outside);
        QTRY_COMPARE(heading->geometry().right(), c->geometry().right());
        QCOMPARE(c->artworkRect().translated(c->pos()), third);
        scene.home.resize(350, 850);
        QTRY_VERIFY(a->y() < c->y() && a->y() == b->y());
        QCOMPARE(heading->geometry().right(), b->geometry().right());
        scene.home.resize(222, 850);
        QTRY_COMPARE(heading->width(), a->width());
        QCOMPARE(menu->toolButtonStyle(), Qt::ToolButtonIconOnly);
        QVERIFY(heading->rect().contains(close->geometry()));
        scene.home.resize(1100, 850);
        QTRY_COMPARE(heading->geometry().right(), c->geometry().right());
        QCOMPARE(menu->toolButtonStyle(), Qt::ToolButtonIconOnly);
        QCOMPARE(menu->size(), close->size());
        QVERIFY(a->y() == c->y() && heading->width() < grid->width() / 2);
        close->click();
        QTRY_VERIFY(!heading->isVisible() && !a->isVisible());
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 在中间、右边和末行展开，浮层跟随来源，桌面所有按钮保持原位。 */
    void anchoredFolder()
    {
        GridScene scene;
        scene.home.resize(720, 540);
        for (int i = 0; i < 32; ++i) {
            ExtensionItem item;
            item.name = item.id = item.pluginId = QString::number(i);
            scene.inventory.push_back(item);
        }
        scene.refresh();
        auto* scroll = scene.home.findChild<QScrollArea*>("PluginRuntimeStartPagePlugins");
        auto* panel = scene.home.findChild<QWidget*>("PluginRuntimeFolderPanel");
        auto* caption = scene.home.findChild<QLabel*>("PluginRuntimeFolderCaption");
        QVERIFY(panel && caption && scroll);
        auto* grid = panel->parentWidget();
        for (auto id : {"c", "0", "28"}) {
            const QString name = "Group " + QString(id);
            scene.folders->setData(QJsonObject{{name, QJsonArray{id, "30", "31"}}});
            QCoreApplication::processEvents();
            QAbstractButton* folder = nullptr;
            for (auto* button : scene.home.findChildren<QAbstractButton*>("PluginRuntimeAppFolder"))
                if (button->isVisible() && button->property("PluginRuntimeFolderName").toString() == name)
                    folder = button;
            QVERIFY(folder);
            scroll->ensureWidgetVisible(folder, 4, 4);
            QCoreApplication::processEvents();
            const auto oldScroll = scroll->verticalScrollBar()->value();
            QHash<QWidget*, QRect> slots;
            for (auto* button : grid->findChildren<QAbstractButton*>("PluginRuntimeAppIcon"))
                if (button->isVisible()) slots.insert(button, button->geometry());
            const auto anchor = folder->geometry();
            folder->click();
            QTRY_VERIFY(panel->isVisible() && caption->text() == name);
            QCOMPARE(folder->geometry(), anchor);
            QVERIFY(panel->x() >= 0 && panel->geometry().right() < grid->width());
            QVERIFY(panel->x() < anchor.center().x() && panel->geometry().right() > anchor.center().x());
            QVERIFY(!panel->geometry().intersects(anchor));
            const bool above = panel->geometry().bottom() < anchor.top();
            QCOMPARE(above, QString(id) == "28");
            QCOMPARE(scroll->verticalScrollBar()->value(), oldScroll);
            for (auto it = slots.cbegin(); it != slots.cend(); ++it)
                QCOMPARE(it.key()->geometry(), it.value());
            QTest::keyClick(folder, above ? Qt::Key_Up : Qt::Key_Down);
            auto* inside = QApplication::focusWidget();
            QVERIFY(inside && inside != folder && panel->geometry().contains(inside->geometry().center()));
            QTest::keyClick(inside, Qt::Key_Escape);
            QTRY_VERIFY(!panel->isVisible() && folder->hasFocus());
            folder->click();
            QTest::mouseClick(grid->parentWidget(), Qt::LeftButton, {}, {2, 2});
            QTRY_VERIFY(!panel->isVisible());
        }
        QCOMPARE(scene.details, 0);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 恰好排满一行时，出现滚动条也不能挤掉一列或将键盘焦点留在浮层下方。 */
    void folderViewport()
    {
        GridScene scene;
        scene.home.resize(392, 455);
        for (auto id : {"e", "f", "g"}) {
            ExtensionItem item;
            item.name = item.id = item.pluginId = id;
            scene.inventory.push_back(item);
        }
        scene.refresh();
        scene.folders->setData(QJsonObject{{"Tools", QJsonArray{"a", "b", "f", "g"}}});
        auto* scroll = scene.home.findChild<QScrollArea*>("PluginRuntimeStartPagePlugins");
        auto* panel = scene.home.findChild<QWidget*>("PluginRuntimeFolderPanel");
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        auto* d = tile(scene.home, "d");
        auto* e = tile(scene.home, "e");
        QVERIFY(scroll && panel && folder && d && e);
        QTRY_VERIFY(d->y() == folder->y() && e->y() > folder->y());
        const auto last = d->geometry(), covered = e->geometry();
        QTRY_COMPARE(scroll->verticalScrollBar()->maximum(), 0);
        folder->click();
        QTRY_VERIFY(panel->isVisible() && scroll->verticalScrollBar()->maximum() > 0);
        QCOMPARE(d->geometry(), last);
        QCOMPARE(e->geometry(), covered);
        QVERIFY(panel->geometry().intersects(covered));
        const auto* viewport = scroll->viewport();
        QTRY_VERIFY(viewport->rect().contains(QRect(panel->mapTo(viewport, {}), panel->size())));
        d->setFocus(Qt::TabFocusReason);
        QVERIFY(panel->isVisible());
        QTest::keyClick(d, Qt::Key_Right);
        QVERIFY(e->hasFocus() && !panel->isVisible());
        for (const auto reason : {Qt::TabFocusReason, Qt::BacktabFocusReason}) {
            folder->setFocus(Qt::ShortcutFocusReason);
            folder->click();
            QVERIFY(panel->isVisible());
            e->setFocus(reason);
            QVERIFY(e->hasFocus() && !panel->isVisible());
        }
        QCOMPARE(e->geometry(), covered);
        QCOMPARE(scene.details, 0);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 浮层展开或预留下一行不挤动桌面，拖出可命中原先被盖住的图标。 */
    void wrappedTransfer()
    {
        GridScene scene;
        scene.home.resize(350, 1080);
        ExtensionItem item;
        item.name = item.id = "e";
        scene.inventory.push_back(item);
        scene.refresh();
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        auto* e = static_cast<AppTile*>(tile(scene.home, "e"));
        auto* drag = static_cast<AppDrag*>(scene.preview);
        QVERIFY(a && b && c && d && e && drag);
        scene.folders->setData(QJsonObject{{"Tools", QJsonArray{"a", "b"}}});
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder);
        const auto first = d->geometry();
        const auto second = e->geometry();
        auto* panel = scene.home.findChild<QWidget*>("PluginRuntimeFolderPanel");
        auto* grid = a->parentWidget();
        folder->click();
        QTRY_VERIFY(panel && panel->isVisible() && a->isVisible() && a->y() == b->y());
        QCOMPARE(d->geometry(), first);
        QCOMPARE(e->geometry(), second);
        QVERIFY(panel->geometry().intersects(first) && panel->geometry().intersects(second));
        QCOMPARE(grid->childAt(a->geometry().center()), static_cast<QWidget*>(a));
        const auto outside = grid->mapToGlobal({grid->width() - 5, c->y() + 38});
        scene.drag(a, outside);
        QVERIFY(c->drop == AppTile::Drop::After && !panel->isVisible());
        // 工作台会在拖动期间刷新插件状态，已收起的成员不能盖住桌面落点。
        scene.refresh();
        QCoreApplication::processEvents();
        QVERIFY(!panel->isVisible() && !b->isVisible() && a->isVisible());
        QCOMPARE(drag->gap(), d->artworkRect().translated(first.topLeft()));
        const auto covered = e->mapToGlobal({8, 38});
        scene.slide(a, covered);
        QVERIFY(e->drop == AppTile::Drop::Before);
        QCOMPARE(drag->gap(), e->artworkRect().translated(second.topLeft()));
        QTest::keyClick(a, Qt::Key_Escape);
        scene.release(a, covered);
        QVERIFY(panel->isVisible() && a->isVisible() && b->isVisible());
        QVERIFY(scene.order->data().toStringList().isEmpty());
        const auto next = a->artworkRect().translated(a->pos() + QPoint(0, a->height() + 4));
        scene.drag(c, b->mapToGlobal({110, 38}));
        QCOMPARE(drag->gap(), next);
        QVERIFY(panel->geometry().contains(next));
        QCOMPARE(d->geometry(), first);
        QCOMPARE(e->geometry(), second);
        const auto where = grid->mapToGlobal(next.center());
        scene.slide(c, where);
        QCOMPARE(drag->gap(), next);
        scene.release(c, where);
        QCOMPARE(c->artworkRect().translated(c->pos()), next);
        const auto desktop = e->geometry();
        folder->click();
        QCOMPARE(e->geometry(), desktop);
        QCOMPARE(scene.folders->data().toJsonObject().value("Tools").toArray(), QJsonArray({"a", "b", "c"}));
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
    }

    /** @brief 只有一名成员的文件夹释放原槽位，不留下空组或多余的第二个空位。 */
    void emptyFolderDrop()
    {
        GridScene scene;
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        auto* drag = static_cast<AppDrag*>(scene.preview);
        QVERIFY(a && c && d && drag);
        scene.folders->setData(QJsonObject{{"One", QJsonArray{"a"}}});
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder);
        folder->click();
        QTRY_VERIFY(a->isVisible());
        const auto position = c->pos();
        const auto where = d->mapToGlobal({9, 38});
        scene.drag(a, where);
        QCOMPARE(drag->gap(), a->artworkRect().translated(position));
        scene.release(a, where);
        QCOMPARE(a->pos(), position);
        QVERIFY(scene.folders->data().toJsonObject().isEmpty() && drag->gap().isEmpty());
        QCOMPARE(scene.order->data().toStringList().join(QString{}), QStringLiteral("bcad"));
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 合并悬停只预览，取消命名、确认建组、拖入和切页的状态各自闭合。 */
    void animatedFolder()
    {
        GridScene scene;
        scene.home.setProperty("PluginRuntimeReducedMotion", false);
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        QVERIFY(a && b && c);
        const auto center = b->mapToGlobal({60, 38});
        QSignalSpy writes(scene.folders, &QAction::changed);
        scene.drag(a, center);
        QVERIFY(a->inMotion() && !b->inMotion());
        QTRY_VERIFY(b->inMotion());
        QTest::qWait(200);
        QCOMPARE(writes.count(), 0);
        scene.release(a, center);
        QTRY_VERIFY(scene.prompt() && scene.preview->isVisible());
        QTest::keyClick(scene.prompt(), Qt::Key_Escape);
        QTRY_VERIFY(!scene.prompt() && !scene.preview->isVisible() && !a->inMotion() && !b->inMotion());
        QCOMPARE(writes.count(), 0);
        scene.drop(a, b, 60);
        QTRY_VERIFY(scene.prompt());
        auto* edit = scene.prompt()->findChild<QLineEdit*>("PluginRuntimeFolderNameEdit");
        QVERIFY(edit);
        edit->setText("Tools");
        QTest::keyClick(edit, Qt::Key_Return);
        QTRY_VERIFY(!scene.preview->isVisible());
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder && folder->isChecked() && a->isVisible() && b->isVisible());
        QCOMPARE(writes.count(), 1);
        scene.drop(c, folder, 60);
        QTRY_VERIFY(!scene.preview->isVisible() && !c->inMotion() && c->y() == a->y());
        QCOMPARE(scene.folders->data().toJsonObject().value("Tools").toArray(), QJsonArray({"b", "a", "c"}));
        scene.drag(c, a->mapToGlobal({9, 38}));
        scene.category->click();
        scene.release(c, center);
        QVERIFY(!scene.preview->isVisible() && !c->inMotion());
        QCOMPARE(writes.count(), 2);
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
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

    /** @brief 向收起的文件夹快速投放，原成员随新行展开，宿主刷新时释放已移除的按钮。 */
    void expandDuringDrop()
    {
        GridScene scene;
        scene.home.setProperty("PluginRuntimeReducedMotion", false);
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = static_cast<AppTile*>(tile(scene.home, "b"));
        auto* c = static_cast<AppTile*>(tile(scene.home, "c"));
        auto* d = static_cast<AppTile*>(tile(scene.home, "d"));
        QVERIFY(a && b && c && d);
        scene.folders->setData(QJsonObject{{"Tools", QJsonArray{"a", "b"}}});
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder && folder->isVisible() && !folder->isChecked());
        QTRY_VERIFY(!a->isVisible() && !b->isVisible() && c->x() > folder->x());
        scene.drop(c, folder, 60);
        QVERIFY(folder->isChecked() && scene.preview->isVisible());
        QVERIFY(a->inMotion() && b->inMotion() && c->inMotion());
        QTRY_VERIFY(!scene.preview->isVisible());
        QVERIFY(!a->inMotion() && !b->inMotion() && !c->inMotion());
        QVERIFY(a->y() > folder->geometry().bottom() && a->y() == b->y() && b->y() == c->y());
        const auto group = scene.folders->data();
        const auto order = scene.order->data();
        QPointer<AppTile> removed(d);
        scene.drag(c, d->mapToGlobal({60, 38}));
        QTRY_VERIFY(d->inMotion());
        scene.inventory.pop_back();
        scene.refresh();
        QTRY_VERIFY(!removed && !scene.preview->isVisible() && !c->inMotion());
        scene.release(c, folder->mapToGlobal({60, 38}));
        QCOMPARE(scene.order->data(), order);
        QCOMPARE(scene.folders->data(), group);
        // 当整组从工作台快照里消失时，终止手势不能再访问旧文件夹。
        scene.drag(c, a->mapToGlobal({8, 38}));
        QVERIFY(scene.preview->isVisible());
        QPointer<AppTile> member(c);
        scene.inventory.clear();
        scene.refresh();
        QTRY_VERIFY(!member && !scene.preview->isVisible());
        QCOMPARE(scene.order->data(), order);
        QCOMPARE(scene.folders->data(), group);
        QVERIFY(!scene.prompt());
        QCOMPARE(scene.details, 0);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 在非首格建组时，封面留在合并位置，首格图标不会被动画覆盖。 */
    void folderOrigin()
    {
        GridScene scene;
        scene.home.setProperty("PluginRuntimeReducedMotion", false);
        auto* a = static_cast<AppTile*>(tile(scene.home, "a"));
        auto* b = tile(scene.home, "b");
        auto* d = tile(scene.home, "d");
        QVERIFY(a && b && d);
        const auto anchor = b->pos();
        const auto first = a->artworkRect().translated(a->pos()).adjusted(10, 10, -10, -10);
        auto* grid = a->parentWidget();
        const auto before = grid->grab(first).toImage();
        scene.drop(d, b, 60);
        QTRY_VERIFY(scene.prompt());
        scene.prompt()->accept();
        auto* folder = static_cast<AppTile*>(grid->findChild<QAbstractButton*>("PluginRuntimeAppFolder"));
        QVERIFY(folder && folder->isChecked() && scene.preview->isVisible());
        QCOMPARE(folder->pos(), anchor);
        QVERIFY(!folder->inMotion());
        QCOMPARE(grid->grab(first).toImage(), before);
        QTRY_VERIFY(!scene.preview->isVisible());
        QCOMPARE(folder->pos(), anchor);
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

    /** @brief 同一命名框切换主题，校验反馈不改变窗口宽度或默认按钮。 */
    void folderPrompt()
    {
        GridScene scene;
        auto* a = tile(scene.home, "a");
        auto* b = tile(scene.home, "b");
        QVERIFY(a && b);
        scene.folders->setData(QJsonObject{{"Folder", QJsonArray{"c"}}});
        scene.drop(a, b, 60);
        QTRY_VERIFY(scene.prompt());
        auto* prompt = scene.prompt();
        auto* edit = prompt->findChild<ElaLineEdit*>("PluginRuntimeFolderNameEdit");
        auto* label = prompt->findChild<QLabel*>("PluginRuntimeFolderNameHint");
        auto* save = prompt->findChild<ElaPushButton*>("PluginRuntimeSaveFolder");
        auto* cancel = prompt->findChild<ElaPushButton*>("PluginRuntimeCancelFolder");
        QVERIFY(edit && save && cancel && label);
        QCOMPARE(prompt->windowTitle(), QStringLiteral("New folder"));
        QVERIFY(prompt->getWindowButtonFlags() == ElaAppBarType::CloseButtonHint);
        QCOMPARE(prompt->geometry().intersected(prompt->screen()->availableGeometry()), prompt->geometry());
        QCOMPARE(edit->selectedText(), QStringLiteral("Folder 2"));
        QVERIFY(label->buddy() == edit && save->isDefault() && !cancel->isDefault());
        const auto size = prompt->size();
        const auto original = eTheme->getThemeMode();
        for (auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            const auto ink = eTheme->getThemeColor(mode, ElaThemeType::BasicText).rgb();
            QTRY_COMPARE(label->palette().color(QPalette::WindowText).rgb(), ink);
            QTRY_COMPARE(edit->palette().color(QPalette::Text).rgb(), ink);
            for (const auto& value : {QString("   "), QString("Folder"), QString(33, 'x')}) {
                edit->setText(value);
                QVERIFY(!save->isEnabled());
                QTest::keyClick(edit, Qt::Key_Return);
                QVERIFY(prompt->isVisible());
                QCOMPARE(prompt->size(), size);
                QVERIFY(label->heightForWidth(label->width()) <= label->height());
            }
            edit->setText(QString(32, 'x'));
            QVERIFY(save->isEnabled());
            QCOMPARE(prompt->size(), size);
        }
        eTheme->setThemeMode(original);
        cancel->click();
        QTRY_VERIFY(!scene.prompt());
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        auto* menu = appMenu(folder);
        QVERIFY(menu);
        auto* rename = menu->findChild<QAction*>("PluginRuntimeRenameFolder");
        QVERIFY(rename);
        menu->close();
        rename->trigger();
        QTRY_VERIFY(scene.prompt());
        QCOMPARE(scene.prompt()->windowTitle(), QStringLiteral("Rename folder"));
        edit = scene.prompt()->findChild<ElaLineEdit*>("PluginRuntimeFolderNameEdit");
        QVERIFY(edit && edit->selectedText() == "Folder");
        edit->setText(" Utilities ");
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(scene.folders->data().toJsonObject(), QJsonObject({{"Utilities", QJsonArray{"c"}}}));
    }

    /** @brief 逐一核对目录中每个仓库，打开链接不允许发起查包或安装。 */
    void catalogRepository()
    {
        GridScene scene;
        RepositoryLinks links;
        scene.category->setChecked(true);
        QVERIFY(!extensionCatalog().isEmpty());
        for (const auto& entry : extensionCatalog()) {
            auto* card = tile(scene.home, entry.item.id, "PluginRuntimeCatalogApp");
            QVERIFY(card);
            auto* link = card->findChild<QToolButton*>("PluginRuntimeCatalogRepository");
            QVERIFY(link && link->isVisible() && !link->icon().isNull());
            QVERIFY(link->toolTip().contains(entry.item.repository) && link->accessibleName().contains(entry.item.name));
            const auto expected = QUrl(entry.item.repository);
            QCOMPARE(expected.host(), QStringLiteral("github.com"));
            QTest::mouseClick(link, Qt::LeftButton);
            link->setFocus();
            QTest::keyClick(link, Qt::Key_Return);
            QTest::keyClick(link, Qt::Key_Space);
            QCOMPARE(links.urls, QList<QUrl>({expected, expected, expected}));
            links.urls.clear();
            scene.category->setChecked(false);
            link->click();
            QVERIFY(links.urls.isEmpty());
            scene.category->setChecked(true);
        }
        QCOMPARE(scene.details, 0);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 深色仓库图标、鼠标焦点、长名称、菜单信息行和反复销毁共用工作台控件。 */
    void popupAppearance()
    {
        GridScene scene;
        auto& home = scene.home;
        home.setProperty("PluginRuntimeReducedMotion", false);
        const auto old = eTheme->getThemeMode();
        scene.inventory.front().name = "A & B " + QString(250, 'M');
        scene.refresh();
        auto* a = tile(home, "a");
        QVERIFY(a);
        for (auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            scene.category->setChecked(false);
            QPointer<QMenu> app = appMenu(a);
            QVERIFY(app && qobject_cast<ElaMenu*>(app.data()) && app->width() < 450);
            auto* sub = app->findChild<ElaMenu*>("PluginRuntimeMoveToFolder");
            QVERIFY(sub && sub->actionGeometry(sub->actions().first()).height() == 30);
            app->close();
            QTRY_VERIFY(!app);
            scene.category->setChecked(true);
            auto* card = tile(home, extensionCatalog().front().item.id, "PluginRuntimeCatalogApp");
            QVERIFY(card);
            auto* repository = card->findChild<ElaToolButton*>("PluginRuntimeCatalogRepository");
            QVERIFY(repository && repository->getIsTransparent());
            QTest::mouseClick(card, Qt::RightButton, {}, {28, 12});
            QVERIFY(!elaShowsKeyboardFocus(card));
            QTest::mouseMove(repository, {12, 12});
            // 卡片与滚动区都是透明层，按用户看到的整页背景验证仓库图标周围的合成色。
            auto surface = home.grab(QRect(card->mapTo(&home, {}), card->size())).toImage();
            auto sample = surface.pixelColor(QPoint(12, 48) * surface.devicePixelRatio());
            if (mode == ElaThemeType::Dark) QVERIFY(sample.lightness() < 150);
            for (int i = 0; i < 3; ++i) {
                QTest::keyClick(card, Qt::Key_F10, Qt::ShiftModifier);
                QPointer<ElaMenu> popup = card->findChild<ElaMenu*>("PluginRuntimeCatalogActions");
                QVERIFY(popup && popup->isVisible() && popup->width() <= 330);
                QVERIFY(!popup->actions().first()->isEnabled());
                bool foundSource = false;
                for (auto* text : popup->findChildren<QLabel*>())
                    if (text->accessibleName() == extensionCatalog().front().item.repository)
                        foundSource = text->textFormat() == Qt::PlainText && text->isVisible();
                QVERIFY(foundSource);
                if (i == 0) {
                    // 标题必须随菜单内容一起显示，不能叠在滑动中的命令上。
                    const auto firstFrame = popup->grab().toImage();
                    QTest::qWait(80);
                    QCOMPARE(popup->grab().toImage(), firstFrame);
                }
                popup->close();
                QTRY_VERIFY(!popup);
            }
        }
        eTheme->setThemeMode(old);
        QCOMPARE(scene.requests, 0);
    }

    /** @brief 长文件夹菜单在可用高度内滚动，键盘可以到达同一列中的最后一个成员。 */
    void scrollFolderMenu()
    {
        GridScene scene;
        QJsonArray members;
        const int count = scene.home.screen()->availableGeometry().height() / 30 + 5;
        for (int i = 0; i < count; ++i) {
            ExtensionItem item;
            item.name = item.id = QStringLiteral("Extension %1").arg(i);
            members.append(item.id);
            scene.inventory.push_back(item);
        }
        scene.refresh();
        scene.folders->setData(QJsonObject{{"Group", members}});
        auto* folder = scene.home.findChild<QAbstractButton*>("PluginRuntimeAppFolder");
        QVERIFY(folder);
        auto* menu = appMenu(folder);
        QVERIFY(menu && menu->isVisible());
        const auto entries = menu->actions();
        QVERIFY(entries.size() > count);
        QCOMPARE(menu->style()->styleHint(QStyle::SH_Menu_Scrollable, nullptr, menu), 1);
        const auto left = menu->actionGeometry(entries.front()).left();
        QAction* lastMember = nullptr;
        for (auto* action : entries) {
            if (action->property("PluginRuntimeExtensionId").isNull()) continue;
            QCOMPARE(menu->actionGeometry(action).left(), left);
            lastMember = action;
        }
        QVERIFY(lastMember);
        for (int i = 0; i < entries.size() && menu->activeAction() != lastMember; ++i)
            QTest::keyClick(menu, Qt::Key_Down);
        QCOMPARE(menu->activeAction(), lastMember);
        QTRY_VERIFY(menu->rect().contains(menu->actionGeometry(lastMember).center()));
        QVERIFY(menu->actionGeometry(entries.first()).top() < 0);
        menu->close();
        QCOMPARE(scene.requests, 0);
        QCOMPARE(scene.details, 0);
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
