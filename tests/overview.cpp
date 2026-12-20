/** @file overview.cpp
 * @brief 检查概览的扩展入口、折叠动作和会话视图重挂。
 */
#include "home_p.hpp"

#include <ElaApplication.h>
#include <ElaTheme.h>
#include <QApplication>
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
        view.setProperty("PluginRuntimeStartPageOverview", true);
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

    /** @brief 复用卡片时按管理器授权区分移除引用、卸载损坏安装和补装。 */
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
                if (item->property("PluginRuntimeExtensionId").toString() == id) return item;
            return nullptr;
        };
        for (const auto& id : {first.id, second.id}) {
            QTRY_VERIFY(card(id) && card(id)->isVisible());
            auto* remove = card(id)->findChild<QPushButton*>("PluginRuntimePluginRemove");
            auto* install = card(id)->findChild<QPushButton*>("PluginRuntimePluginPackage");
            auto* toggle = card(id)->findChild<QWidget*>("PluginRuntimePluginActivation");
            QVERIFY(remove && install && toggle);
            QTRY_VERIFY(remove->isVisible() && install->isVisible() && !toggle->isVisible());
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
        auto* original = card(first.id);
        auto* remove = original->findChild<QPushButton*>("PluginRuntimePluginRemove");
        auto* toggle = original->findChild<QWidget*>("PluginRuntimePluginActivation");
        first.version = "0.14.0";
        first.packageHash = "reviewed";
        refresh();
        QCOMPARE(card(first.id), original);
        QCOMPARE(remove->text(), QStringLiteral("Uninstall"));
        QVERIFY(remove->isVisible() && !toggle->isVisible());
        first.packageHash.clear();
        first.version.clear();
        for (int i = 0; i < 4; ++i) {
            first.pending = i == 0;
            first.builtin = i == 1;
            first.missing = i != 2;
            if (i == 3) first.actions = {ExtensionAction::Install};
            refresh();
            QCOMPARE(card(first.id), original);
            QVERIFY(!remove->isVisible() && !remove->isEnabled() && toggle->isVisible());
            remove->click();
        }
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
