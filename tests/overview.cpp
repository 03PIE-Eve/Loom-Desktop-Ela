/** @file overview.cpp
 * @brief 检查概览的扩展入口、折叠动作和会话视图重挂。
 */
#include "home_p.hpp"

#include <ElaApplication.h>
#include <ElaTheme.h>
#include <QApplication>
#include <QLineEdit>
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

    /** @brief 卡片保留键盘及鼠标入口，管理视图复用同一控件和分类状态。 */
    void extensions()
    {
        HomePage home;
        QWidget view;
        view.setProperty("PluginRuntimeStartPageOverview", true);
        home.setProperty("PluginRuntimeReducedMotion", true);
        home.resize(960, 580);
        ExtensionItem item;
        item.id = "example";
        item.name = "Overview Example";
        item.pluginId = item.id;
        item.enablement = ExtensionEnablement::Enabled;
        int opened = 0;
        home.setExtensions({item}, true, {}, [&](const QString& id, const QString& instance) {
            QCOMPARE(id, item.id);
            QVERIFY(instance.isEmpty());
            ++opened;
        }, {});
        const auto refresh = [&] {
            home.setPlugins({}, {}, [](const std::function<void()>& invoke) { invoke(); }, {});
        };
        refresh();
        home.show();
        auto* card = home.findChild<QWidget*>("PluginRuntimePluginCard");
        auto* search = home.findChild<QLineEdit*>("PluginRuntimeHomeExtensionSearch");
        auto* manage = home.findChild<QToolButton*>("PluginRuntimeOverviewManage");
        auto* back = home.findChild<QToolButton*>("PluginRuntimeHomeOverview");
        auto* available = home.findChild<QToolButton*>("PluginRuntimeOverviewAvailable");
        auto* installed = home.findChild<QToolButton*>("PluginRuntimeOverviewInstalled");
        auto* filter = home.findChild<QToolButton*>("PluginRuntimeOverviewSearch");
        QVERIFY(card && search && manage && back && available && installed && filter);
        QTRY_VERIFY(card->isVisible() && search->isVisible());
        const auto original = card->size();
        home.attach(&view, [] { return true; });
        QTRY_VERIFY(card->isVisible() && manage->isVisible() && installed->isChecked());
        QVERIFY(!search->isVisible() && !back->isVisible());
        QVERIFY(card->width() < original.width() && card->height() < original.height() / 2);
        QTest::mouseClick(card, Qt::LeftButton);
        QCOMPARE(opened, 1);
        home.activateWindow();
        card->setFocus(Qt::ShortcutFocusReason);
        QTRY_VERIFY(card->hasFocus());
        QTest::keyClick(card, Qt::Key_Return);
        QCOMPARE(opened, 2);
        for (auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            available->click();
            QVERIFY(!card->isVisible() && available->isChecked());
            installed->click();
            QVERIFY(card->isVisible() && installed->isChecked());
            manage->click();
            QVERIFY(search->isVisible() && back->isVisible());
            QCOMPARE(card->size(), original);
            back->click();
            QVERIFY(card->isVisible() && manage->isVisible());
        }
        filter->click();
        QTRY_VERIFY(search->hasFocus());
        search->setText("does-not-exist");
        QVERIFY(!card->isVisible());
        back->click();
        QVERIFY(card->isVisible() && search->text().isEmpty());
        refresh();
        QCOMPARE(home.findChild<QWidget*>("PluginRuntimePluginCard"), card);
        QVERIFY(card->height() < original.height() / 2);
        home.detach(&view);
        QCOMPARE(card->size(), original);
        QVERIFY(!manage->isVisible() && search->isVisible());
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
