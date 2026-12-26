/** @file ui_optimization.cpp
 * @brief 真实 Ela 窗口验证偏好隔离/失败恢复、键盘开关和类型化状态呈现。
 */
#include "workbench_dialog_p.hpp"
#include "preferences_p.hpp"
#include "desktop_text.hpp"
#include <ElaComboBox.h>
#include <ElaAppBar.h>
#include <ElaDialog.h>
#include <ElaFocusAppearance.h>
#include <ElaLineEdit.h>
#include <ElaMenu.h>
#include <ElaMenuBar.h>
#include <ElaPlainTextEdit.h>
#include <ElaSpinBox.h>
#include <ElaTableView.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>
#include <ElaWindow.h>
#include <QAction>
#include <QJsonArray>
#include <QAccessible>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFontDatabase>
#include <QRawFont>
#include <QPainterPath>
#include <QIcon>
#include <QFileDialog>
#include <QImage>
#include <QImageWriter>
#include <QListView>
#include <QScreen>
#include <QGuiApplication>
#include <ElaApplication.h>
#include <QScrollArea>
#include <QScrollBar>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPointer>
#include <QProcess>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QSize>
#include <QSplitter>
#include <QStatusBar>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include "ela_shell_p.hpp"
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif

using namespace plugin_runtime;
using namespace plugin_runtime::ui;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x))                                                                                                      \
            throw std::runtime_error(std::string(#x) + " at " + std::to_string(__LINE__));                             \
    } while (false)
#ifdef Q_OS_WIN
#include "windows_ime.hpp"
#endif

/** @brief 超时为故障保护，等待条件来自任务和真实磁盘结果。 */
void until(const std::function<bool()>& condition)
{
    QEventLoop loop;
    QTimer poll, deadline;
    deadline.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (condition())
            loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start(5);
    deadline.start(5000);
    if (!condition())
        loop.exec();
    CHECK(condition());
}
/** @brief 写入测试专用路径，所有失败均为断言。 */
void write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly));
    CHECK(file.write(bytes) == bytes.size());
}

/** @brief 模拟外部编辑器原子存盘，不走工作台的字段合并和变更通知。 */
void replaceSettings(const QString& path, const QByteArray& bytes)
{
    CHECK(plugin_runtime::ui::detail::commitSettingsFile(path, bytes, [] { return true; }));
}
/** @brief 获取实际 JSON，不把文件存在当作偏好内容正确。 */
QJsonObject read(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
/** @brief 每个场景显式指定偏好路径，不访问本机用户设置。 */
struct Scene {
    std::shared_ptr<qt::QtScheduler> scheduler = std::make_shared<qt::QtScheduler>();
    std::shared_ptr<Kernel> kernel = std::make_shared<Kernel>(scheduler);
    ElaShell shell;
    QPointer<ElaWindow> window;
    /** @brief 只挂载外壳，偏好恢复不能创建业务实例。 */
    explicit Scene(const QString& path, bool attach = true, bool background = false, const QJsonObject& translations = {})
        : shell(plugin_runtime::ui::detail::createDesktopShell(scheduler, path.toUtf8().toStdString(), translations))
    {
        if (attach)
            shell.management()->attach(kernel).value();
        for (auto widget : QApplication::topLevelWidgets())
            if (auto root = qobject_cast<ElaWindow*>(widget);
                root && !root->property("PluginRuntimeOptimizationTestClaimed").toBool()) {
                window = root;
                window->setProperty("PluginRuntimeOptimizationTestClaimed", true);
                break;
            }
        CHECK(window && kernel->snapshot().value().instances.empty());
        if (background)
            window->setAttribute(Qt::WA_ShowWithoutActivating);
        shell.show().value();
    }
    /** @brief 使用宿主稳定名称查找实际 Ela 控件。 */
    template <class T> T* find(const char* name) const
    {
        auto value = window->findChild<T*>(QString::fromLatin1(name));
        CHECK(value);
        return value;
    }
    /** @brief 设置通过真实 QAction 导航进入。 */
    void settings() { find<QAction>("PluginRuntimeOpenSettings")->trigger(); }
    /** @brief 关闭必须经过 Kernel 和窗口的完整屏障，写盘不能改变实例账目。 */
    void close()
    {
        auto stopped = kernel->close();
        until([&] { return stopped.isReady(); });
        CHECK(stopped.tryResult()->hasValue() && stopped.tryResult()->value().quiescent);
        auto closed = shell.close();
        until([&] { return closed.isReady(); });
        CHECK(closed.tryResult()->hasValue() && !window);
        CHECK(scheduler->snapshot().value().callbackErrors == 0);
        scheduler->close().value();
    }
};

/** @brief 清除壁纸后核对选择器、菜单和窗口的实际显示状态。 */
void checkNoWallpaper(const Scene& scene)
{
    const auto picker = scene.find<QToolButton>("PluginRuntimeBackgroundPicker");
    const auto clearWallpaper = scene.find<QToolButton>("PluginRuntimeResetBackground");
    until([&] { return picker->isVisible(); });
    CHECK(picker->toolButtonStyle() == Qt::ToolButtonIconOnly && picker->text().isEmpty());
    CHECK(picker->property("ElaIconType").toChar() == QChar(ElaIconType::Image));
    CHECK(clearWallpaper->isHidden());
    CHECK(!scene.window->findChild<QWidget*>("PluginRuntimeSettingsMaterialHint"));
    CHECK(!scene.window->property("PluginRuntimeWallpaperVisible").toBool());
    CHECK(scene.find<QWidget>("WorkbenchHostWallpaper")->isHidden());
    CHECK(scene.window->getWindowPixmap(ElaThemeType::Light).isNull());
    CHECK(scene.window->getWindowPixmap(ElaThemeType::Dark).isNull());
}

/** @brief 验证外部编辑刷新、错误文件保护以及恢复写入后第三方字段的保留。 */
void userSettingsFile()
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto path = directory.filePath("settings.json");
    write(path, R"({"workbench.navigationWidth":250,"extensions.cardOrder":"oldest","vendor.option":true})");
    Scene scene(path);
    CHECK(scene.window->windowTitle() == "Loom");
    scene.settings();
    CHECK(scene.window->findChild<QWidget*>("PluginRuntimeSettingsOpenJson"));
    const auto width = scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth");
    CHECK(width->value() == 250);
    const auto oldest = scene.find<QAction>("PluginRuntimeSortOldest");
    const auto newest = scene.find<QAction>("PluginRuntimeSortNewest");
    const auto original = scene.find<QAction>("PluginRuntimeSortDefault");
    CHECK(oldest->isChecked() && !newest->isChecked());
    newest->trigger();
    until([&] { return read(path).value("extensions.cardOrder").toString() == "newest"; });
    CHECK(read(path).value("vendor.option").toBool());
    original->trigger();
    until([&] { return !read(path).contains("extensions.cardOrder"); });
    CHECK(original->isChecked());
    const auto apps = scene.find<QAction>("PluginRuntimeAppLayout");
    const QJsonObject folders{{QStringLiteral("Example"), QJsonArray{"one", "two"}}};
    apps->setData(folders);
    const auto order = scene.find<QAction>("PluginRuntimeAppOrder");
    const QStringList arranged{"two", "one"};
    order->setData(arranged);
    until([&] {
        const auto saved = read(path);
        return !saved.contains("extensions.layout") &&
               saved.value("extensions.appOrder").toArray() == QJsonArray::fromStringList(arranged) &&
               saved.value("extensions.folders").toObject() == folders;
    });
    CHECK(read(path).value("vendor.option").toBool());
    replaceSettings(path, R"({"workbench.navigationWidth":315,"workbench.theme":"dark","output.source":"configured/test-source","extensions.cardOrder":"oldest","vendor.option":true})");
    until([&] { return width->value() == 315 && eTheme->getThemeMode() == ElaThemeType::Dark; });
    CHECK(scene.find<QComboBox>("PluginRuntimeOutputTarget")->currentData().toString() == "configured/test-source");
    CHECK(oldest->isChecked() && !original->isChecked());
    CHECK(!apps->isCheckable() && apps->data().toJsonObject().isEmpty() && order->data().toStringList().isEmpty());

    auto configured = read(path);
    auto restore = configured;
    restore.insert("extensions.layout", "cards");
    restore.insert("extensions.appOrder", QJsonArray::fromStringList(arranged));
    restore.insert("extensions.folders", folders);
    replaceSettings(path, QJsonDocument(restore).toJson());
    until([&] { return !apps->isCheckable() && apps->data().toJsonObject() == folders &&
                       order->data().toStringList() == arranged; });
    configured.insert("workbench.wallpaper", directory.filePath("missing.png"));
    auto clearWallpaper = scene.find<QAbstractButton>("PluginRuntimeResetBackground");
    for (auto reset : {clearWallpaper, scene.find<QAbstractButton>("PluginRuntimeSettingsReset")}) {
        replaceSettings(path, QJsonDocument(configured).toJson());
        until([&] { return clearWallpaper->isVisible(); });
        CHECK(clearWallpaper->isEnabled());
        CHECK(scene.find<QToolButton>("PluginRuntimeBackgroundPicker")->property("ElaIconType").toChar() == QChar(ElaIconType::Image));
        CHECK(!scene.window->property("PluginRuntimeWallpaperVisible").toBool());
        reset->click();
        until([&] { return !read(path).contains("workbench.wallpaper"); });
        checkNoWallpaper(scene);
        CHECK(read(path).value("vendor.option").toBool());
    }

    const QByteArray invalidJson("{");
    replaceSettings(path, invalidJson);
    width->setValue(300);
    until([&] {
        return scene.find<ElaText>("PluginRuntimePreferencesStatus")->text().contains("invalid", Qt::CaseInsensitive);
    });
    {
        QFile disk(path);
        CHECK(disk.open(QIODevice::ReadOnly) && disk.readAll() == invalidJson);
    }
    replaceSettings(path, R"({"workbench.navigationWidth":275,"vendor.option":true})");
    until([&] {
        return eTheme->getThemeMode() == ElaThemeType::Light &&
               scene.find<QComboBox>("PluginRuntimeOutputTarget")->currentData().toString().isEmpty();
    });
    width->setValue(320);
    scene.close();
    CHECK(read(path).value("vendor.option").toBool());
    CHECK(read(path).value("workbench.navigationWidth").toInt() == 320);
}

void desktopBrand()
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto icon = [](QColor color) {
        QPixmap image(192, 96);
        image.fill(color);
        return QIcon(image);
    };
    const auto system = icon(Qt::green);
    QApplication::setWindowIcon(system);
    QApplication::setApplicationVersion(QStringLiteral("8.3.1"));
    for (const auto& name : {QStringLiteral("Loom"), QStringLiteral("Sample %2")}) {
        const QString studio = name == QStringLiteral("Loom") ? QStringLiteral("03pie") : QStringLiteral("Other Studio");
        QApplication::setApplicationDisplayName(name);
        qApp->setProperty("workbench.brand.studio", studio);
        qApp->setProperty("workbench.brand.light", icon(Qt::black));
        qApp->setProperty("workbench.brand.dark", icon(Qt::white));
        Scene scene(directory.filePath("settings.json"));
        auto update = scene.find<QToolButton>("PluginRuntimePlatformUpdate");
        CHECK(scene.window->windowTitle() == name && update->accessibleName() == name);
        CHECK(scene.find<QWidget>("PluginRuntimeWelcomePage")->windowTitle().contains(name));
        scene.find<QAction>("PluginRuntimeOpenAbout")->trigger();
        auto about = scene.find<QDialog>("PluginRuntimeAboutDialog");
        CHECK(about->windowTitle() == QStringLiteral("About ") + name);
        CHECK(scene.find<QLabel>("PluginRuntimeAboutProduct")->text() == name + QStringLiteral(" by ") + studio);
        CHECK(scene.find<QLabel>("PluginRuntimeAboutVersion")->text() == QStringLiteral("Version 8.3.1"));
        auto logo = scene.find<QLabel>("PluginRuntimeAboutBrandIcon");
        for (auto mode : {ElaThemeType::Light, ElaThemeType::Dark}) {
            eTheme->setThemeMode(mode);
            const QColor expected(mode == ElaThemeType::Light ? Qt::black : Qt::white);
            CHECK(update->icon().availableSizes(QIcon::Disabled).contains(QSize(192, 96)));
            const auto buttonArt = update->icon().pixmap(16, 16, QIcon::Disabled).toImage();
            CHECK(!buttonArt.isNull() && buttonArt.pixelColor(buttonArt.rect().center()) == expected);
            auto menu = scene.find<ElaMenuBar>("PluginRuntimeMenuBar");
            for (int fontSize : {14, 16}) {
                auto font = menu->font();
                font.setPixelSize(fontSize);
                menu->setFont(font);
                const int captionHeight = menu->fontMetrics().capHeight();
                for (bool enabled : {false, true}) {
                    update->setEnabled(enabled);
                    const auto scale = update->devicePixelRatioF();
                    QImage rendered(update->size() * scale, QImage::Format_ARGB32_Premultiplied);
                    rendered.setDevicePixelRatio(scale);
                    rendered.fill(Qt::transparent);
                    update->render(&rendered, {}, {}, QWidget::RenderFlags{});
                    QRect ink;
                    for (int y = 0; y < rendered.height(); ++y)
                        for (int x = 0; x < rendered.width(); ++x)
                            if (rendered.pixelColor(x, y) == expected) ink |= QRect(x, y, 1, 1);
                    // The 2:1 mark stays centered and only slightly taller than the menu capitals.
                    CHECK(!ink.isEmpty() && qAbs(ink.width() - 2 * ink.height()) <= 2 * scale);
                    CHECK(ink.height() >= (captionHeight + 1) * scale &&
                          ink.height() <= (captionHeight + 3) * scale);
                    CHECK((ink.center() - rendered.rect().center()).manhattanLength() <= 2 * scale);
                }
            }
            update->setEnabled(false);
            const auto artwork = logo->pixmap(Qt::ReturnByValue);
            CHECK(qFuzzyCompare(artwork.devicePixelRatio(), logo->devicePixelRatioF()));
            CHECK(artwork.size() == QSize(96, 48) * logo->devicePixelRatioF());
            CHECK(artwork.toImage().pixelColor(12, 12) == expected);
            CHECK(scene.window->windowIcon().cacheKey() == system.cacheKey());
        }
        about->reject();
        scene.close();
    }

    QApplication::setWindowIcon({});
    QApplication::setApplicationVersion({});
    qApp->setProperty("workbench.brand.studio", {});
    qApp->setProperty("workbench.brand.light", {});
    qApp->setProperty("workbench.brand.dark", {});
    Scene textOnly(directory.filePath("text-only.json"));
    auto update = textOnly.find<QToolButton>("PluginRuntimePlatformUpdate");
    CHECK(update->isVisible() && !update->icon().isNull());
    CHECK(update->focusPolicy() == Qt::TabFocus && update->accessibleName() == QApplication::applicationDisplayName());
    textOnly.find<QAction>("PluginRuntimeOpenAbout")->trigger();
    CHECK(textOnly.find<QLabel>("PluginRuntimeAboutBrandIcon")->isHidden());
    CHECK(textOnly.find<QLabel>("PluginRuntimeAboutVersion")->isHidden());
    CHECK(textOnly.find<QLabel>("PluginRuntimeAboutProduct")->text() == QApplication::applicationDisplayName());
    textOnly.find<QDialog>("PluginRuntimeAboutDialog")->reject();
    const auto first = update->icon().pixmap(64, 64);
    CHECK(!first.isNull());
    textOnly.close();

    Scene remounted(directory.filePath("text-only.json"));
    auto button = remounted.find<QToolButton>("PluginRuntimePlatformUpdate");
    CHECK(button->icon().pixmap(64, 64).cacheKey() == first.cacheKey());
    QApplication::setWindowIcon(system);
    eTheme->setThemeMode(eTheme->getThemeMode() == ElaThemeType::Light ? ElaThemeType::Dark : ElaThemeType::Light);
    const auto replaced = button->icon().pixmap(16, 16, QIcon::Disabled).toImage();
    CHECK(!replaced.isNull() && replaced.pixelColor(replaced.rect().center()) == Qt::green);
    remounted.close();
    QApplication::setWindowIcon({});
}

void desktopLanguagePack()
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto settings = directory.filePath("settings.json");
    const QJsonObject french{
        {"org.pluginruntime.desktop", QJsonObject{{"workbench.title", "Plateforme %1"},
            {"settings.title", QString::fromUtf8("Paramètres")}, {"home.instancesRunning", "%1 instances"},
            {"ela.menu.copy", "Copier"}}},
        {"org.pluginruntime.desktop.logs", QJsonObject{{"logs.platform", "Journal de la plateforme"},
            {"workbench.about", QString::fromUtf8("À propos")}}},
        {"org.pluginruntime.workspace.extensions", QJsonObject{{"extensions.managedByInstallation", "Géré par la plateforme"}}}
    };
    {
        plugin_runtime::detail::DesktopMessageTranslator translator(french);
        CHECK(QCoreApplication::installTranslator(&translator));
        Scene first(settings, true, false, french);
        CHECK(first.window->windowTitle() == "Plateforme Loom");
        CHECK(QCoreApplication::translate("ElaLineEdit", "复制") == "Copier");
        first.settings();
        CHECK(first.find<QWidget>("PluginRuntimeSettingsPage")->windowTitle() == QString::fromUtf8("Paramètres"));
        first.find<QAction>("PluginRuntimeOpenAbout")->trigger();
        auto about = first.find<QDialog>("PluginRuntimeAboutDialog");
        CHECK(about->windowTitle() == "About Loom");
        about->reject();
        CHECK(QCoreApplication::translate("PluginRuntimeRuntimeLogs", "logs.platform") == "Journal de la plateforme");
        CHECK(QCoreApplication::translate("PluginRuntimeWorkspaceExtensions", "extensions.managedByInstallation") ==
              QString::fromUtf8("Géré par la plateforme"));
        CHECK(QCoreApplication::translate("PluginRuntimeDesktop", "logs.platform") == "logs.platform");
        CHECK(QCoreApplication::translate("PluginRuntimeDesktop", "home.instancesRunning") == "%1 instances · %2 running");

        Scene second(directory.filePath("secondary/settings.json"));
        CHECK(second.window->windowTitle() == "Plateforme Loom");
        first.close();
        CHECK(QCoreApplication::translate("PluginRuntimeDesktop", "settings.title") == QString::fromUtf8("Paramètres"));
        second.close();
    }
    Scene fallback(settings);
    CHECK(fallback.window->windowTitle() == "Loom" && !QFile::exists(settings));
    fallback.close();
}

/** @brief 多次打开/关闭真实窗口，偏好恢复不自动打开底部或创建插件。 */
void roundtrip()
{
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto path = dir.filePath("settings/ui.json");
    {
        Scene scene(path);
        CHECK(!QFile::exists(path));
        scene.settings();
        scene.find<ElaComboBox>("PluginRuntimeSettingsTheme")->setCurrentIndex(1);
        scene.find<ElaComboBox>("PluginRuntimeSettingsNavigationMode")->setCurrentIndex(1);
        scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->setValue(310);
        scene.find<ElaSpinBox>("PluginRuntimeSettingsPanelHeight")->setValue(230);
        scene.find<QAction>("PluginRuntimeViewPanel")->trigger();
        CHECK(!scene.find<QTabWidget>("WorkbenchHostPanel")->isHidden());
        scene.close(); // debounce 尚未完成也必须落盘。
    }
    auto saved = read(path);
    CHECK(saved.value("workbench.theme").toString() == "dark");
    CHECK(saved.value("workbench.navigationWidth").toInt() == 310 && saved.value("workbench.panelHeight").toInt() == 230);
    CHECK(saved.size() == 4); // 只保存界面值，不保存实例或页签。
    eTheme->setThemeMode(ElaThemeType::Light);
    {
        Scene scene(path);
        CHECK(eTheme->getThemeMode() == ElaThemeType::Dark);
        CHECK(scene.window->getNavigationBarWidth() == 310);
        CHECK(scene.window->getNavigationBarDisplayMode() == ElaNavigationType::Maximal);
        CHECK(scene.find<QTabWidget>("WorkbenchHostPanel")->isHidden());
        scene.settings();
        CHECK(scene.find<ElaSpinBox>("PluginRuntimeSettingsPanelHeight")->value() == 230);
        scene.find<QPushButton>("PluginRuntimeSettingsReset")->click();
        CHECK(scene.window->getNavigationBarWidth() == 240);
        CHECK(eTheme->getThemeMode() == ElaThemeType::Light);
        scene.close();
    }
    QFile resetFile(path);
    CHECK(resetFile.open(QIODevice::ReadOnly));
    const auto resetDocument = QJsonDocument::fromJson(resetFile.readAll());
    CHECK(resetFile.error() == QFile::NoError && resetDocument.isObject());
    CHECK(!resetDocument.object().contains("workbench.navigationWidth"));
    resetFile.close();

    // 用原有 v1 文件验证两个端点，再通过控件尝试越界写入。
    struct DimensionCase {
        QSize loaded, requested, persisted;
    };
    const DimensionCase cases[] = {{{180, 480}, {361, 119}, {360, 120}},
                                   {{360, 120}, {179, 481}, {180, 480}}};
    for (const auto& dimensions : cases) {
        saved["workbench.navigationWidth"] = dimensions.loaded.width();
        saved["workbench.panelHeight"] = dimensions.loaded.height();
        write(path, QJsonDocument(saved).toJson());
        Scene scene(path);
        scene.settings();
        auto* widthControl = scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth");
        auto* heightControl = scene.find<ElaSpinBox>("PluginRuntimeSettingsPanelHeight");
        CHECK(widthControl->value() == dimensions.loaded.width() && heightControl->value() == dimensions.loaded.height());
        CHECK(widthControl->minimum() == 180 && widthControl->maximum() == 360);
        CHECK(heightControl->minimum() == 120 && heightControl->maximum() == 480);
        widthControl->setValue(dimensions.requested.width());
        heightControl->setValue(dimensions.requested.height());
        scene.close();
        const auto clamped = read(path);
        CHECK(clamped.value("workbench.navigationWidth").toInt() == dimensions.persisted.width());
        CHECK(clamped.value("workbench.panelHeight").toInt() == dimensions.persisted.height());
    }
}

/** @brief 损坏/未知版本/越界/错误类型不进入恢复，也不在无操作时覆盖文件。 */
void invalid()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("ui.json");
    for (const auto& bytes :
         {QByteArray("invalid"), QByteArray("{\"workbench.theme\":\"unknown\"}"),
          QByteArray("{\"extensions.cardOrder\":\"future\"}"),
          QByteArray("{\"workbench.navigationWidth\":9999,\"workbench.panelHeight\":160}"),
          QByteArray("{\"workbench.navigationWidth\":179,\"workbench.panelHeight\":480}"),
          QByteArray("{\"workbench.navigationWidth\":361,\"workbench.panelHeight\":120}"),
          QByteArray("{\"workbench.navigationWidth\":180,\"workbench.panelHeight\":481}"),
          QByteArray("{\"workbench.navigationWidth\":360,\"workbench.panelHeight\":119}"),
          QByteArray(
              "{\"workbench.theme\":true,\"workbench.navigationWidth\":240,\"workbench.panelHeight\":160}")}) {
        write(path, bytes);
        Scene scene(path);
        scene.settings();
        CHECK(scene.find<ElaText>("PluginRuntimePreferencesStatus")->text().contains(QString::fromUtf8("Invalid")));
        CHECK(scene.window->getNavigationBarWidth() == 240);
        CHECK(scene.find<ElaSpinBox>("PluginRuntimeSettingsPanelHeight")->value() == 160);
        scene.close();
        QFile file(path);
        CHECK(file.open(QIODevice::ReadOnly) && file.readAll() == bytes);
    }
}

/** @brief 路径父项是真实文件，原子保存失败后仍能继续修改并在解除故障后保存。 */
void failure()
{
    QTemporaryDir dir;
    const auto parent = dir.filePath("blocked");
    write(parent, "keep");
    const auto path = parent + "/ui.json";
    Scene scene(path);
    scene.settings();
    scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->setValue(280);
    until(
        [&] { return scene.find<ElaText>("PluginRuntimePreferencesStatus")->text().contains(QString::fromUtf8("save")); });
    CHECK(scene.window->getNavigationBarWidth() == 280 && !QFile::exists(path));
    CHECK(QFile::remove(parent));
    scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->setValue(290);
    until([&] { return read(path).value("workbench.navigationWidth").toInt() == 290; });
    CHECK(scene.kernel->snapshot().value().instances.empty());
    scene.close();
}

#ifdef Q_OS_WIN
/** @brief 让原生句柄阻止一次或多次原子替换，验证解除后能保存且不会覆盖等待期间的外部编辑。 */
void transientSettingsLock()
{
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto path = dir.filePath("settings.json");
    const QByteArray original(R"({"version":1})");
    const QByteArray replacement(R"({"version":2})");
    const QByteArray external(R"({"version":3})");
    struct Occupancy {
        int releaseAt;
        bool changed;
    };
    for (const auto test : {Occupancy{2, false}, Occupancy{2, true}, Occupancy{4, false}, Occupancy{4, true}}) {
        write(path, original);
        const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(handle != INVALID_HANDLE_VALUE);
        std::unique_ptr<void, decltype(&CloseHandle)> reader(handle, &CloseHandle);
        int checks = 0;
        const auto saved = plugin_runtime::ui::detail::commitSettingsFile(path, replacement, [&] {
            if (++checks == test.releaseAt) {
                reader.reset();
                if (test.changed)
                    write(path, external);
            }
            QFile current(path);
            return current.open(QIODevice::ReadOnly) && current.readAll() == original;
        });
        CHECK(checks >= test.releaseAt && checks <= test.releaseAt + 1 && saved == !test.changed);
        QFile disk(path);
        CHECK(disk.open(QIODevice::ReadOnly) && disk.readAll() == (test.changed ? external : replacement));
    }
}

/** @brief Windows 原生句柄拒绝替换时旧偏好完整保留，解除后能恢复原子保存。 */
void locked()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("ui.json");
    const QByteArray original(
        "{\"workbench.navigationWidth\":240,\"workbench.panelHeight\":160}");
    write(path, original);
    const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(handle != INVALID_HANDLE_VALUE);
    Scene scene(path);
    scene.settings();
    scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->setValue(300);
    until(
        [&] { return scene.find<ElaText>("PluginRuntimePreferencesStatus")->text().contains(QString::fromUtf8("save")); });
    CHECK(read(path).value("workbench.navigationWidth").toInt() == 240);
    CHECK(CloseHandle(handle));
    scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->setValue(320);
    until([&] { return read(path).value("workbench.navigationWidth").toInt() == 320; });
    scene.close();
}
#endif

/** @brief 两个入口用不同文件，关闭会话模式也不创建默认文件。 */
void isolation()
{
    QTemporaryDir dir;
    const auto a = dir.filePath("a.json"), b = dir.filePath("b.json");
    {
        Scene scene(a);
        scene.window->setNavigationBarWidth(280);
        scene.close();
    }
    {
        Scene scene(b);
        CHECK(scene.window->getNavigationBarWidth() == 240);
        scene.window->setNavigationBarWidth(320);
        scene.close();
    }
    CHECK(read(a).value("workbench.navigationWidth").toInt() == 280 && read(b).value("workbench.navigationWidth").toInt() == 320);
    {
        Scene scene({});
        scene.window->setNavigationBarWidth(300);
        scene.close();
    }

    write(a, R"({"workbench.theme":"dark"})");
    write(b, "{}");
    Scene scene(a);
    scene.settings();
    const auto theme = scene.find<ElaComboBox>("PluginRuntimeSettingsTheme");
    CHECK(theme->currentIndex() == 1 && eTheme->getThemeMode() == ElaThemeType::Dark);
    auto otherScheduler = std::make_shared<qt::QtScheduler>();
    ElaShell other(otherScheduler, b.toUtf8().toStdString());
    other.show().value();
    CHECK(eTheme->getThemeMode() == ElaThemeType::Light && theme->currentIndex() == 1);
    scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->setValue(280);
    until([&] { return read(a).value("workbench.navigationWidth").toInt() == 280; });
    CHECK(read(a).value("workbench.theme").toString() == "dark" && !read(b).contains("workbench.theme"));

    scene.find<QAction>("PluginRuntimeToggleTheme")->trigger();
    until([&] { return !read(a).contains("workbench.theme"); });
    CHECK(theme->currentIndex() == 0 && !read(b).contains("workbench.theme"));
    const auto closed = other.close();
    until([&] { return closed.isReady(); });
    CHECK(closed.tryResult()->hasValue());
    otherScheduler->close().value();
    scene.close();
}

/** @brief Space/Enter 直接驱动 Ela 开关；禁用与自动重复不能产生额外操作。 */
void keyboard()
{
    Scene scene({});
    scene.settings();
    auto toggle = scene.find<ElaToggleSwitch>("PluginRuntimeSettingsPanel");
    auto panel = scene.find<QTabWidget>("WorkbenchHostPanel");
    CHECK(toggle->focusPolicy() == Qt::StrongFocus && !toggle->accessibleName().isEmpty());
    auto accessible = QAccessible::queryAccessibleInterface(toggle);
    CHECK(accessible && accessible->role() == QAccessible::CheckBox && accessible->state().checkable);
    CHECK(accessible->text(QAccessible::Name) == toggle->accessibleName());
    auto actions = accessible->actionInterface();
    CHECK(actions && actions->actionNames().contains(QAccessibleActionInterface::toggleAction()));
    toggle->setFocus(Qt::TabFocusReason);
    QTest::keyClick(toggle, Qt::Key_Space);
    until([&] { return !panel->isHidden(); });
    CHECK(accessible->state().checked);
    auto target = scene.find<QComboBox>("PluginRuntimeOutputTarget");
    auto source = QAccessible::queryAccessibleInterface(target);
    CHECK(source && source->role() == QAccessible::ComboBox && source->text(QAccessible::Name) == "Output Channel");
    CHECK(source->text(QAccessible::Value) == target->currentText());
    auto followButton = scene.find<QAbstractButton>("PluginRuntimeOutputFollow");
    auto follow = QAccessible::queryAccessibleInterface(followButton);
    CHECK(follow && follow->state().checkable && follow->state().checked == followButton->isChecked());
    CHECK(follow->text(QAccessible::Name) ==
          (followButton->isChecked() ? "Pause following latest records" : "Follow latest records"));
    followButton->setChecked(!followButton->isChecked());
    CHECK(follow->state().checked == followButton->isChecked());
    CHECK(follow->text(QAccessible::Name) ==
          (followButton->isChecked() ? "Pause following latest records" : "Follow latest records"));
    auto bell = QAccessible::queryAccessibleInterface(scene.find<QToolButton>("PluginRuntimeShowNotifications"));
    CHECK(bell && bell->role() == QAccessible::Button && bell->text(QAccessible::Name).contains(QStringLiteral("Notification Center")));
    QTest::keyClick(toggle, Qt::Key_Return);
    until([&] { return panel->isHidden(); });
    CHECK(!accessible->state().checked);
    QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, " ", true);
    QApplication::sendEvent(toggle, &repeat);
    CHECK(panel->isHidden());
    scene.window->activateWindow();
    until([&] { return scene.window->isActiveWindow(); });
    toggle->setFocus(Qt::TabFocusReason);
    CHECK(QApplication::focusWidget() == toggle);
    QTest::keyClick(toggle, Qt::Key_Tab);
    auto nextFocus = QApplication::focusWidget();
    CHECK(nextFocus && nextFocus != toggle && elaShowsKeyboardFocus(nextFocus));
    QTest::keyClick(nextFocus, Qt::Key_Backtab);
    CHECK(QApplication::focusWidget() == toggle && elaShowsKeyboardFocus(toggle));
    toggle->setEnabled(false);
    CHECK(accessible->state().disabled);
    actions->doAction(QAccessibleActionInterface::toggleAction());
    QTest::keyClick(toggle, Qt::Key_Space);
    CHECK(panel->isHidden());
    scene.close();
}

void pointerAndKeyboardFocus()
{
    auto* applicationStyle = QApplication::style();
    Scene scene({});
    auto* pages = scene.find<QTabBar>("PluginRuntimePageTabs");
    const auto verify = [](QTabBar* tabs) {
        CHECK(tabs->currentIndex() >= 0);
        const auto selected = tabs->currentIndex();
        const auto target = tabs->tabRect(selected).center();
        QTest::mouseMove(tabs, target);
        tabs->clearFocus();
        const auto before = tabs->grab().toImage();
        tabs->setFocus(Qt::OtherFocusReason);
        QTest::keyClick(tabs, Qt::Key_Right);
        tabs->setCurrentIndex(selected);
        CHECK(tabs->hasFocus() && elaShowsKeyboardFocus(tabs));
        const auto keyboard = tabs->grab().toImage();
        CHECK(keyboard != before);
        QTest::mouseClick(tabs, Qt::LeftButton, Qt::NoModifier, target);
        CHECK(tabs->hasFocus() && !elaShowsKeyboardFocus(tabs));
        CHECK(tabs->grab().toImage() == before);
        QTest::keyClick(tabs, Qt::Key_Right);
        CHECK(tabs->hasFocus() && elaShowsKeyboardFocus(tabs));
    };

    for (const auto mode : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(mode);
        scene.window->activateWindow();
        until([&] { return scene.window->isActiveWindow(); });
        verify(pages);

        scene.find<QAction>("PluginRuntimeOpenAbout")->trigger();
        auto* about = scene.find<QDialog>("PluginRuntimeAboutDialog");
        until([&] { return about->isActiveWindow(); });
        auto* tabs = about->findChild<QTabWidget*>("PluginRuntimeAboutTabs");
        CHECK(tabs && tabs->count() == 2);
        const auto before = tabs->currentIndex();
        verify(tabs->tabBar());
        CHECK(tabs->currentIndex() == 1 || before == 1);
        about->close();
    }
    CHECK(QApplication::style() == applicationStyle);
    scene.close();
}

/** @brief 设置变更的主题信号重入关闭并泵送 Qt，窗口必须保留至设置调用返回。 */
void reentry()
{
    Scene scene({});
    scene.settings();
    bool entered = false, retained = false;
    std::optional<Task<void>> closing;
    auto callback = QObject::connect(eTheme, &ElaTheme::themeModeChanged, qApp, [&](ElaThemeType::ThemeMode) {
        if (entered)
            return;
        entered = true;
        closing.emplace(scene.shell.close());
        QEventLoop loop;
        QTimer::singleShot(40, &loop, &QEventLoop::quit);
        loop.exec();
        retained = scene.window && !closing->isReady();
    });
    scene.find<ElaComboBox>("PluginRuntimeSettingsTheme")->setCurrentIndex(1);
    CHECK(entered && retained && closing);
    QObject::disconnect(callback);
    until([&] { return closing->isReady(); });
    CHECK(closing->tryResult()->hasValue());
    scene.close();
}

/** @brief 真实失败/等待/运行状态都有 Ela 图标，主题和布局改变不启动业务。 */
void states()
{
    Scene scene({});
    CHECK(scene.find<ElaText>("PluginRuntimeHomeEmpty")->isVisible());
    const auto notice = std::string(300, 'x') + "\n" + std::string(300, 'y');
    auto live = scene.kernel
                    ->registerPlugin(
                        "运行插件",
                        [&](Context context) {
                            scene.shell.notifications()->post(context, {NotificationLevel::Info, notice, {}}).value();
                            return completedTask();
                        })
                    .value();
    auto bad =
        scene.kernel
            ->registerPlugin("失败插件",
                             [](Context) { return failedTask(makeError(ErrorCode::ActivationFailed, "expected")); })
            .value();
    auto missing = scene.kernel
                       ->registerPlugin("等待插件", [](Context) { return completedTask(); },
                                        {ServiceRequirement::of<int>({"missing"})})
                       .value();
    auto a = scene.kernel->mount(live).value();
    auto b = scene.kernel->mount(bad).value();
    auto c = scene.kernel->mount(missing).value();
    until([&] {
        return a.ready().isReady() && b.operation().value().target.isReady() && c.operation().value().target.isReady();
    });
    scene.shell.management()->refresh().value();
    auto table = scene.find<ElaTableView>("PluginRuntimeInstanceTable");
    CHECK(table->model()->rowCount() == 3);
    for (int row = 0; row < 3; ++row) {
        CHECK(!table->model()->index(row, 2).data(Qt::DecorationRole).value<QIcon>().isNull());
        CHECK(!table->model()->index(row, 2).data(Qt::AccessibleDescriptionRole).toString().isEmpty());
    }
    until([&] { return scene.window->findChildren<QWidget*>("PluginRuntimeAppIcon").size() == 3; });
    CHECK(!scene.find<ElaText>("PluginRuntimeHomeEmpty")->isVisible());
    const auto originalCards = scene.window->findChildren<QWidget*>("PluginRuntimeAppIcon");
    for (auto card : scene.window->findChildren<QWidget*>("PluginRuntimeAppIcon")) {
        CHECK(!card->accessibleDescription().isEmpty() && !card->toolTip().isEmpty());
        CHECK(card->font().family() == QApplication::font().family());
    }
    CHECK(QApplication::font().family() == "Microsoft YaHei");
    eTheme->setThemeMode(ElaThemeType::Dark);
    const auto refreshedCards = scene.window->findChildren<QWidget*>("PluginRuntimeAppIcon");
    CHECK(originalCards.size() == refreshedCards.size());
    for (int index = 0; index < originalCards.size(); ++index)
        CHECK(originalCards[index] == refreshedCards[index]);
    scene.window->resize(1000, 600);
    QCoreApplication::processEvents();
    scene.shell.management()->refresh().value();
    CHECK(scene.find<ElaText>("PluginRuntimeNotification")->height() <= 24);
    CHECK(scene.window->statusBar()->height() <= 40);
    scene.find<ElaComboBox>("PluginRuntimeOutputTarget")->setCurrentIndex(0);
    CHECK(
        scene.find<ElaPlainTextEdit>("WorkbenchHostOutput")->toPlainText().contains(QString::fromStdString(notice)));
    CHECK(scene.find<QTabWidget>("WorkbenchHostPanel")->isHidden());
    CHECK(a.snapshot().value().state == InstanceState::Active && b.snapshot().value().state == InstanceState::Failed);
    scene.close();
}

/** @brief 同一真实窗口保存各宿主页的明暗对照，可在 windows 或 offscreen 平台运行。 */
void showcase()
{
    Scene scene({});
    auto live =
        scene.kernel->registerPlugin("长名称插件：中文名称和状态需要完整可读", [](Context) { return completedTask(); })
            .value();
    auto instance = scene.kernel->mount(live).value();
    until([&] { return instance.ready().isReady(); });
    scene.shell.management()->refresh().value();
    until([&] { return scene.window->findChildren<QWidget*>("PluginRuntimeAppIcon").size() == 1; });
    for (auto theme : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(theme);
        for (const auto& action : {"PluginRuntimeOpenHome", "PluginRuntimeOpenPlugins", "PluginRuntimeOpenSettings", "PluginRuntimeOpenAbout"}) {
            scene.find<QAction>(action)->trigger();
            scene.window->resize(1200, 800);
            QTest::qWait(40);
            const auto path = QCoreApplication::applicationDirPath() + "/ui-special-" + QString::fromLatin1(action) +
                              (theme == ElaThemeType::Light ? "-light-" : "-dark-") +
                              QString::number(qRound(scene.window->devicePixelRatioF() * 100)) + ".png";
            if (QByteArray(action) == "PluginRuntimeOpenAbout") {
                const auto about = scene.find<QDialog>("PluginRuntimeAboutDialog");
                CHECK(about->grab().save(path));
                about->reject();
            } else {
                CHECK(scene.window->grab().save(path));
            }
        }
        for (const auto size : {QSize(560, 600), QSize(1000, 600), QSize(1880, 900)}) {
            scene.window->resize(size);
            QTest::qWait(20);
            const auto contained = [&](QWidget* widget) {
                return scene.window->rect().contains(QRect(widget->mapTo(scene.window, QPoint()), widget->size()));
            };
            auto menu = scene.find<ElaMenuBar>("PluginRuntimeMenuBar");
            auto overflow = scene.find<QToolButton>("PluginRuntimeMenuOverflow");
            auto appBar = scene.find<ElaAppBar>("ElaAppBar");
            const auto aligned = [appBar](QWidget* widget) {
                return qAbs(widget->mapTo(appBar, widget->rect().center()).y() - appBar->rect().center().y()) <= 1;
            };
            auto brand = scene.find<QToolButton>("PluginRuntimePlatformUpdate");
            CHECK(aligned(brand));
            auto activity = scene.find<QTreeView>("ElaNavigationView");
            const auto homeRow = activity->visualRect(activity->model()->index(0, 0));
            CHECK(homeRow.isValid());
            CHECK(qAbs(brand->mapToGlobal(brand->rect().center()).x() -
                       activity->viewport()->mapToGlobal(homeRow.topLeft() + QPoint(19, 0)).x()) <= 1);
            const auto artwork = brand->icon().pixmap(brand->iconSize()).toImage();
            CHECK(!artwork.isNull());
            int windowButtons = 0;
            for (const auto button : appBar->findChildren<QAbstractButton*>(QString(), Qt::FindDirectChildrenOnly)) {
                if (!button->isVisible()) continue;
                CHECK(aligned(button));
                ++windowButtons;
            }
            CHECK(windowButtons == 3);
            CHECK(menu->isVisible() != overflow->isVisible());
            if (menu->isVisible())
                CHECK(contained(menu) && aligned(menu) && menu->rect().contains(menu->actionGeometry(menu->actions().back())));
            else
                CHECK(contained(overflow) && aligned(overflow));
            auto center = scene.find<QToolButton>("PluginRuntimeCommandCenterButton");
            CHECK(center->isVisible() && contained(center) && aligned(center));
            for (const auto name : {"PluginRuntimeNavigateBack", "PluginRuntimeNavigateForward", "PluginRuntimeTitleNavigation", "PluginRuntimeTogglePanel"}) {
                auto button = scene.find<QToolButton>(name);
                if (button->isVisible())
                    CHECK(contained(button) && aligned(button));
            }
        }
        const auto capture = [&](const QString& name) {
            QTest::qWait(40);
            const auto path = QCoreApplication::applicationDirPath() + "/ui-structure-" + name +
                              (theme == ElaThemeType::Light ? "-light-" : "-dark-") +
                              QString::number(qRound(scene.window->devicePixelRatioF() * 100)) + ".png";
            CHECK(scene.window->grab().save(path));
        };
        scene.window->resize(1000, 600);
        scene.settings();
        auto search = scene.find<ElaLineEdit>("PluginRuntimeSettingsSearch");
        search->setText("layout");
        capture("settings-filter");
        CHECK(scene.find<QWidget>("PluginRuntimeSettingsLayoutSection")->isVisible());
        search->setText("no-such-setting");
        capture("settings-empty");
        CHECK(scene.find<QWidget>("PluginRuntimeSettingsSearchEmpty")->isVisible());
        search->clear();
        scene.find<QAction>("PluginRuntimeOpenOutput")->trigger();
        auto panel = scene.find<QTabWidget>("WorkbenchHostPanel");
        auto output = scene.find<ElaPlainTextEdit>("WorkbenchHostOutput");
        output->setPlainText(QString::fromUtf8("工作台输出\n通知不会自动展开此面板。\n复制与清空仅作用于当前输出。"));
        panel->setCurrentWidget(output);
        capture("output-tools");
        for (auto name : {"PluginRuntimeOutputMore", "PluginRuntimeHidePanel"}) {
            auto button = scene.find<QWidget>(name);
            CHECK(button->isVisible());
            CHECK(panel->rect().contains(QRect(button->mapTo(panel, QPoint()), button->size())));
        }
        scene.find<QToolButton>("PluginRuntimeHidePanel")->click();
        auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
        const auto point = tabs->tabRect(0).center();
        CHECK(
            QMetaObject::invokeMethod(tabs, "customContextMenuRequested", Qt::DirectConnection, Q_ARG(QPoint, point)));
        auto popup = qobject_cast<ElaMenu*>(QApplication::activePopupWidget());
        CHECK(popup);
        // ElaMenu 使用 400ms 展开动画，截图等待动画完成，避免将中间帧误判为裁切。
        QTest::qWait(450);
        const auto popupPath = QCoreApplication::applicationDirPath() + "/ui-structure-tab-menu-" +
                               (theme == ElaThemeType::Light ? "light-" : "dark-") +
                               QString::number(qRound(scene.window->devicePixelRatioF() * 100)) + ".png";
        CHECK(popup->grab().save(popupPath));
        popup->close();
    }
    scene.close();
}

/** @brief 对真实页签发出上下文请求，返回有界的原生 Ela 菜单。 */
ElaMenu* tabMenu(Scene& scene, int index)
{
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    QCoreApplication::processEvents();
    const auto point = tabs->tabRect(index).center();
    CHECK(QMetaObject::invokeMethod(tabs, "customContextMenuRequested", Qt::DirectConnection, Q_ARG(QPoint, point)));
    auto menu = qobject_cast<ElaMenu*>(QApplication::activePopupWidget());
    CHECK(menu && menu->objectName() == "PluginRuntimeTabContextMenu");
    return menu;
}
/** @brief 使用菜单的真实动作，关闭弹层不强制处理延迟销毁。 */
void tabAction(ElaMenu* menu, const char* name)
{
    QPointer<ElaMenu> guard(menu);
    auto action = menu->findChild<QAction*>(name);
    CHECK(action && action->isEnabled());
    action->trigger();
    if (guard)
        guard->close();
}

std::pair<Instance, PageHandle> mountTabFixture(Scene& scene)
{
    auto handle = std::make_shared<std::optional<PageHandle>>();
    const auto pages = scene.shell.pages();
    auto runtime = scene.kernel->registerPlugin("tab-fixture", [handle, pages](Context context) {
        handle->emplace(pages->add(context, {"fixture", "Fixture Page", {}, [] { return std::make_unique<QWidget>(); }}).value());
        return handle->value().ready();
    }).value();
    auto instance = scene.kernel->mount(runtime).value();
    const auto ready = instance.ready();
    until([&] { return ready.isReady(); });
    CHECK(ready.tryResult()->hasValue() && handle->has_value());
    return {instance, handle->value()};
}

/** @brief 批量关闭仅关闭视图，保留页面内容、稳定身份和空画布语义。 */
void tabContext()
{
    Scene scene({});
    auto [instance, page] = mountTabFixture(scene);
    scene.settings();
    page.navigate().value();
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    CHECK(tabs->count() == 3);
    auto settings = scene.find<QWidget>("PluginRuntimeSettingsPage");
    auto width = scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth");
    width->setValue(280);
    tabAction(tabMenu(scene, 1), "PluginRuntimeTabCloseRight");
    CHECK(tabs->count() == 2 && settings->isVisible());
    page.navigate().value();
    tabAction(tabMenu(scene, 1), "PluginRuntimeTabCloseOthers");
    CHECK(tabs->count() == 1 && settings->isVisible() && width->value() == 280);
    tabAction(tabMenu(scene, 0), "PluginRuntimeTabCloseAll");
    CHECK(tabs->count() == 0 && scene.find<QWidget>("ElaEmptyWorkbench")->isVisible());
    scene.settings();
    CHECK(scene.find<QWidget>("PluginRuntimeSettingsPage") == settings && width->value() == 280);
    const auto stopped = instance.stop();
    until([&] { return stopped.isReady(); });
    CHECK(stopped.tryResult()->hasValue() && scene.kernel->snapshot().value().instances.empty());
    scene.close();
}
/** @brief 打开菜单后的新页不被旧快照关闭；锚点撤销及新菜单使旧操作失效。 */
void tabSnapshot()
{
    Scene scene({});
    const auto page = mountTabFixture(scene).second;
    scene.settings();
    auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
    auto menu = tabMenu(scene, 1);
    page.navigate().value();
    tabAction(menu, "PluginRuntimeTabCloseAll");
    CHECK(tabs->count() == 1 && tabs->tabText(0) == QStringLiteral("Fixture Page"));
    scene.settings();
    menu = tabMenu(scene, 1);
    scene.find<QAction>("PluginRuntimeCloseView")->trigger();
    tabAction(menu, "PluginRuntimeTabCloseOthers");
    CHECK(tabs->count() == 1);
    scene.settings();
    QPointer<QAction> stale(tabMenu(scene, 0)->findChild<QAction*>("PluginRuntimeTabCloseAll"));
    menu = tabMenu(scene, 1);
    if (stale)
        stale->trigger();
    CHECK(tabs->count() == 2);
    menu->close();
    menu = tabMenu(scene, 0);
    scene.find<QAction>("PluginRuntimeCloseView")->trigger();
    scene.settings();
    tabAction(menu, "PluginRuntimeTabCloseAll");
    CHECK(tabs->count() == 1 && tabs->tabText(0) == QString::fromUtf8("Settings"));
    menu = tabMenu(scene, 0);
    scene.find<QAction>("PluginRuntimeCloseView")->trigger();
    scene.settings();
    tabAction(menu, "PluginRuntimeTabCloseAll");
    CHECK(tabs->count() == 1);
    scene.close();
}
/** @brief 原生页切换的 Hide 回调重入关闭，菜单操作不能提前删除窗口。 */
void tabReentry()
{
    Scene scene({});
    scene.settings();
    bool entered = false, retained = false;
    std::optional<Task<void>> closing;
    struct Probe : QObject {
        std::function<void()> callback;
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() == QEvent::Hide)
                callback();
            return false;
        }
    } probe;
    probe.callback = [&] {
        if (entered)
            return;
        entered = true;
        closing.emplace(scene.shell.close());
        QEventLoop nested;
        QTimer::singleShot(40, &nested, &QEventLoop::quit);
        nested.exec();
        retained = scene.window && !closing->isReady();
    };
    scene.find<QWidget>("PluginRuntimeSettingsPage")->installEventFilter(&probe);
    tabAction(tabMenu(scene, 1), "PluginRuntimeTabCloseAll");
    CHECK(entered && retained && closing);
    until([&] { return closing->isReady(); });
    scene.close();
}
/** @brief 工具只在输出页出现；复制/清空与菜单共用动作，隐藏面板保持内容。 */
void panelTools()
{
    Scene scene({});
    scene.window->resize(1380,800);
    auto panel = scene.find<QTabWidget>("WorkbenchHostPanel");
    auto output = scene.find<ElaPlainTextEdit>("WorkbenchHostOutput");
    auto copy = scene.find<QToolButton>("PluginRuntimeCopyPanelOutput");
    auto clear = scene.find<QToolButton>("PluginRuntimeClearPanelOutput");
    CHECK(panel->isHidden() && !copy->isVisible() && !clear->isVisible());
    scene.find<QAction>("PluginRuntimeOpenCommands")->trigger();
    CHECK(panel->isHidden() && !copy->isVisible());
    CHECK(scene.find<QWidget>("PluginRuntimeCommandPanel")->isVisible());
    QTest::keyClick(scene.find<QLineEdit>("PluginRuntimeCommandFilter"),Qt::Key_Escape);
    scene.find<QAction>("PluginRuntimeOpenOutput")->trigger();
    panel->setCurrentWidget(output);
    CHECK(!copy->isHidden() && !clear->isHidden());
    scene.shell.writeOutput("line one\nline two").value();
    copy->click();
    CHECK(QApplication::clipboard()->text() == output->toPlainText());
    clear->click();
    CHECK(output->toPlainText().isEmpty());
    scene.shell.writeOutput("kept output").value();
    const auto kept = output->toPlainText();
    scene.find<QToolButton>("PluginRuntimeHidePanel")->click();
    CHECK(panel->isHidden() && output->toPlainText() == kept);
    scene.close();
}
/** @brief 检索只改变显示，保留设置值；Ctrl+F/Escape 可恢复，不产生偏好写入。 */
void settingsSearch()
{
    QTemporaryDir directory;
    const auto path = directory.filePath("preferences.json");
    Scene scene(path);
    scene.settings();
    auto search = scene.find<ElaLineEdit>("PluginRuntimeSettingsSearch");
    auto appearance = scene.find<QWidget>("PluginRuntimeSettingsAppearanceSection");
    auto layout = scene.find<QWidget>("PluginRuntimeSettingsLayoutSection");
    auto shortcuts = scene.find<QWidget>("PluginRuntimeSettingsShortcutsSection");
    const auto width = scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->value();
    search->setText("theme");
    CHECK(!appearance->isHidden() && layout->isHidden() && shortcuts->isHidden());
    search->setText(QString::fromUtf8("width"));
    CHECK(appearance->isHidden() && !layout->isHidden());
    search->setText("no-such-setting");
    CHECK(scene.find<ElaText>("PluginRuntimeSettingsSearchEmpty")->isVisible());
    CHECK(QTest::qWaitForWindowExposed(scene.window));
    scene.window->raise();
    scene.window->activateWindow();
    CHECK(QTest::qWaitForWindowActive(scene.window));
    QCoreApplication::processEvents();
    search->setFocus();
    until([&] { return QApplication::activeWindow() == scene.window && QApplication::focusWidget() == search; });
    QTest::keyClick(search, Qt::Key_Escape);
    CHECK(search->text().isEmpty() && !appearance->isHidden() && !layout->isHidden() && !shortcuts->isHidden());
    scene.find<ElaComboBox>("PluginRuntimeSettingsTheme")->setFocus();
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_F, Qt::ControlModifier);
    CHECK(QApplication::focusWidget() == search);
    CHECK(scene.find<ElaSpinBox>("PluginRuntimeSettingsNavigationWidth")->value() == width);
    scene.close();
    CHECK(!QFile::exists(path));
}
void captureSettingWindow(ElaWindow* window, const QString& name, bool includeDesktopMaterial = false)
{
    if (!qEnvironmentVariableIsSet("PLUGIN_RUNTIME_SETTINGS_EVIDENCE")) return;
    const QDir evidence(qEnvironmentVariable("PLUGIN_RUNTIME_SETTINGS_EVIDENCE"));
    CHECK(QApplication::platformName()=="windows" && evidence.mkpath("."));
    window->raise();
    if (includeDesktopMaterial) {
        window->activateWindow();
        CHECK(QTest::qWaitForWindowActive(window));
    }
    QTest::qWait(100);
    auto screen=QGuiApplication::screenAt(window->frameGeometry().center());
    CHECK(screen);
    const auto position = window->mapToGlobal(QPoint{}) - screen->geometry().topLeft();
    const auto screenshot = includeDesktopMaterial
        ? screen->grabWindow(0, position.x(), position.y(), window->width(), window->height())
        : screen->grabWindow(window->winId());
    CHECK(screenshot.save(evidence.filePath(name)));
}
void settingsNavigation()
{
    Scene scene({});
    auto page = scene.find<QWidget>("PluginRuntimeSettingsPage");
    auto nav = scene.find<QListView>("PluginRuntimeSettingsNavigation");
    auto content = page->findChild<QScrollArea*>();
    auto search = scene.find<ElaLineEdit>("PluginRuntimeSettingsSearch");
    CHECK(content && nav->model()->rowCount() == 5);
    CHECK(QTest::qWaitForWindowExposed(scene.window));
    scene.window->raise();
    scene.window->activateWindow();
    CHECK(QTest::qWaitForWindowActive(scene.window));
    CHECK(!page->isVisible());
    QTest::keyClick(scene.window, Qt::Key_Comma, Qt::ControlModifier);
    until([&] { return page->isVisible(); });
    captureSettingWindow(scene.window, "navigation-wide.png");
    CHECK(nav->accessibleName() == QString::fromUtf8("Settings Navigation"));
    nav->setFocus(Qt::TabFocusReason);
    QTest::keyClick(nav, Qt::Key_Down);
    CHECK(nav->currentIndex().row() == 1);
    QTest::keyClick(nav, Qt::Key_Return);
    CHECK(page->findChild<QWidget*>("PluginRuntimeSettingsLayoutSection")->isAncestorOf(QApplication::focusWidget()));
    const auto last = nav->model()->index(4, 0);
    QTest::mouseClick(nav->viewport(), Qt::LeftButton, {}, nav->visualRect(last).center());
    until([&]{ return content->verticalScrollBar()->value() > 0 && nav->currentIndex() == last; });
    content->verticalScrollBar()->setValue(0);
    CHECK(nav->currentIndex().row() == 0);
    search->setText(QString::fromUtf8("panel height"));
    CHECK(!nav->isRowHidden(1) && nav->isRowHidden(0) && nav->isRowHidden(4));
    search->setFocus();
    until([&] { return QApplication::focusWidget()==search; });
    QTest::keyClick(search, Qt::Key_Return);
    CHECK(scene.find<ElaSpinBox>("PluginRuntimeSettingsPanelHeight")->hasFocus() ||
          scene.find<ElaSpinBox>("PluginRuntimeSettingsPanelHeight")->isAncestorOf(QApplication::focusWidget()));
    search->clear();
    scene.window->resize(700, 640);
    until([&]{ return nav->flow() == QListView::LeftToRight; });
    nav->setCurrentIndex(nav->model()->index(2,0));
    nav->setFocus(Qt::TabFocusReason);
    QTest::keyClick(nav, Qt::Key_Right);
    QTest::keyClick(nav, Qt::Key_Space);
    CHECK(nav->currentIndex().row() == 3 && !nav->isRowHidden(3));
    captureSettingWindow(scene.window, "navigation-narrow.png");
    CHECK(page->findChild<QWidget*>("PluginRuntimeSettingsDeveloperSection")->isAncestorOf(QApplication::focusWidget()));
    scene.close();
}
#ifdef Q_OS_WIN
bool acrylicAllowed(ElaWindow& window);
void verifyAcrylicSurface(ElaWindow& window);
void verifyAcrylicFirstFrame(ElaWindow& window);
void verifyNativeSurface(ElaWindow& window, ElaApplicationType::WindowDisplayMode mode, int backdrop);
void verifyElaMicaLifecycle(ElaWindow& window);

void verifyAcrylicDialog(ElaWindow& window)
{
    CHECK(!window.property("PluginRuntimeWallpaperVisible").toBool());
    auto* ownerWallpaper = window.findChild<QWidget*>("WorkbenchHostWallpaper", Qt::FindDirectChildrenOnly);
    CHECK(ownerWallpaper);
    std::unique_ptr<ElaDialog> dialog(plugin_runtime::ui::detail::createWorkbenchDialog(&window));
    dialog->setIsStayTop(false);
    dialog->resize(460, 280);
    dialog->moveToCenter();
    const auto show = [&] {
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
        CHECK(QTest::qWaitForWindowActive(dialog.get()));
    };
    const auto sample = [](QWidget& surface) {
        QImage pixels(surface.size(), QImage::Format_ARGB32_Premultiplied);
        pixels.fill(Qt::transparent);
        // Isolate app paint from the DWM backdrop, which depends on the desktop.
        surface.render(&pixels, {}, {}, QWidget::RenderFlags{});
        return pixels.copy(QRect(pixels.rect().center() - QPoint(20, 20), QSize(40, 40)));
    };
    for (const auto mode : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(mode);
        show();
        const auto first = sample(*dialog);
        const auto applied = eApp->getWindowDisplayMode(dialog.get()) == ElaApplicationType::Acrylic;
        const auto color = eTheme->getThemeColor(mode, ElaThemeType::WindowBase);
        auto base = first;
        base.fill(applied ? QColor(Qt::transparent) : color);
        CHECK(first == base);
        dialog->reject();
        CHECK(!dialog->isVisible());
        show();
        CHECK(first == sample(*dialog));

        const auto previous = window.getWindowPixmap(mode);
        const auto wasVisible = window.property("PluginRuntimeWallpaperVisible");
        QPixmap custom(80, 60);
        custom.fill(mode == ElaThemeType::Light ? QColor("#196430") : QColor("#009cfc"));
        window.setWindowPixmap(mode, custom);
        window.setProperty("PluginRuntimeWallpaperVisible", true);
        const auto wallpaper = sample(*dialog);
        CHECK(wallpaper != first);
        if (applied) CHECK(wallpaper == sample(*ownerWallpaper));
        custom.fill(mode == ElaThemeType::Light ? QColor("#009cfc") : QColor("#196430"));
        window.setWindowPixmap(mode, custom);
        CHECK(wallpaper != sample(*dialog));
        if (applied) CHECK(sample(*dialog) == sample(*ownerWallpaper));

        window.setWindowPixmap(mode, previous);
        window.setProperty("PluginRuntimeWallpaperVisible", wasVisible);
        CHECK(first == sample(*dialog));
        eApp->setWindowDisplayMode(ElaApplicationType::Normal);
        base.fill(color);
        const auto fallback = sample(*dialog);
        CHECK(eApp->getWindowDisplayMode(dialog.get()) == ElaApplicationType::Normal);
        CHECK(fallback == base);
        eApp->setWindowDisplayMode(ElaApplicationType::Acrylic);
        dialog->reject();
        verifyAcrylicSurface(window);
    }
}

void settingsDirectAcrylic()
{
    CHECK(QApplication::platformName() == "windows");
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto path = directory.filePath("appearance.json");
    {
        Scene scene(path);
        if (!acrylicAllowed(*scene.window)) {
            std::cout << "SKIP: desktop currently requires solid surfaces\n";
            scene.close();
            return;
        }
        scene.settings();
        auto material = scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial");
        CHECK(material->currentIndex() == ElaApplicationType::Normal);
        checkNoWallpaper(scene);
        captureSettingWindow(scene.window, "acrylic-standard.png", true);
        material->setCurrentIndex(ElaApplicationType::Acrylic);
        verifyAcrylicSurface(*scene.window);
        checkNoWallpaper(scene);
        captureSettingWindow(scene.window, "acrylic-direct.png", true);
        verifyAcrylicDialog(*scene.window);
        verifyAcrylicFirstFrame(*scene.window);
        material->setCurrentIndex(ElaApplicationType::Mica);
        verifyNativeSurface(*scene.window, ElaApplicationType::Mica, 2); // DWMSBT_MAINWINDOW
        material->setCurrentIndex(ElaApplicationType::MicaAlt);
        verifyNativeSurface(*scene.window, ElaApplicationType::MicaAlt, 4); // DWMSBT_TABBEDWINDOW
        material->setCurrentIndex(ElaApplicationType::Acrylic);
        verifyAcrylicSurface(*scene.window);
        material->setCurrentIndex(ElaApplicationType::Normal);
        material->setCurrentIndex(ElaApplicationType::Acrylic);
        verifyAcrylicSurface(*scene.window);
        scene.close();
    }
    CHECK(read(path).value("workbench.windowMaterial").toString() == "acrylic");
    eApp->setWindowDisplayMode(ElaApplicationType::Normal);
    Scene restored(path);
    restored.settings();
    CHECK(restored.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->currentIndex() == ElaApplicationType::Acrylic);
    verifyAcrylicSurface(*restored.window);
    checkNoWallpaper(restored);
    captureSettingWindow(restored.window, "acrylic-restored.png", true);
    restored.close();
}

void settingsNativeIme()
{
    Scene scene({});
    scene.settings();
    plugin_runtime::test::verifyNativePinyin(scene.find<QLineEdit>("PluginRuntimeSettingsSearch"));
    captureSettingWindow(scene.window, "settings-ime-commit.png");
    scene.find<QAction>("PluginRuntimeOpenCommands")->trigger();
    auto commandPanel = scene.find<QWidget>("PluginRuntimeCommandPanel");
    CHECK(commandPanel->isVisible());
    plugin_runtime::test::verifyNativePinyin(scene.find<QLineEdit>("PluginRuntimeCommandFilter"));
    CHECK(commandPanel->isVisible());
    scene.close();
}
void outputSourceSpeech()
{
    CHECK(QApplication::platformName() == "windows");
    Scene scene({});
    scene.shell.writeOutput("native accessibility source", OutputLevel::Info).value();
    scene.find<QAction>("PluginRuntimeOpenOutput")->trigger();
    const auto combo = scene.find<QComboBox>("PluginRuntimeOutputTarget");
    const int platform = combo->findText(QStringLiteral("Platform"));
    CHECK(platform >= 0);
    scene.window->raise();
    scene.window->activateWindow();
    CHECK(QTest::qWaitForWindowActive(scene.window));
    combo->setCurrentIndex(platform);
    combo->setFocus();
    QTest::qWait(1200);
    combo->showPopup();
    QTest::qWait(1500);
    combo->hidePopup();
    scene.close();
}
#endif
void auditElaThemeSurfaces(ElaWindow& workbench);
/** @brief 跨窗口验证壁纸、材质及重置后的设置，关闭后以实际落盘的同一份快照为准。 */
void settingsAppearance()
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir dir;
    const auto file = dir.filePath("ui.json");
    const bool webp = QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("webp"));
    const auto picture = dir.filePath(webp ? QStringLiteral("壁纸.webp") : QStringLiteral("壁纸.png"));
    QImage sample(64,32,QImage::Format_RGB32);
    for (int x=0; x<sample.width(); ++x)
        for (int y=0; y<sample.height(); ++y)
            sample.setPixelColor(x,y,QColor(35+3*x, 52+4*y, 225-2*x));
    {
        Scene scene(file);
        auto plugin = scene.kernel->registerPlugin("appearance.fixture", [](Context) { return completedTask(); }).value();
        auto instance = scene.kernel->mount(plugin).value();
        until([&] { return instance.ready().isReady(); });
        scene.shell.management()->refresh().value();
        scene.settings();
        checkNoWallpaper(scene);
        const auto picker = scene.find<QToolButton>("PluginRuntimeBackgroundPicker");
        const auto clearWallpaper = scene.find<QToolButton>("PluginRuntimeResetBackground");
        const auto thumbnailSize = picker->size();
        auto tabs = scene.find<QTabBar>("PluginRuntimePageTabs");
        auto centralPanel = tabs->parentWidget()->parentWidget();
        QImage surface(centralPanel->size(), QImage::Format_ARGB32_Premultiplied);
        surface.fill(Qt::transparent);
        centralPanel->render(&surface, {}, {}, QWidget::DrawWindowBackground);
        const int bottom = surface.height() - 2;
        CHECK(surface.pixelColor(2, bottom).alpha() == 0);
        CHECK(surface.pixelColor(surface.width() - 3, bottom).alpha() == 0);
        CHECK(surface.pixelColor(surface.width() / 2, bottom).alpha() > 0);
        QColor quickOpenFill, tileFill;
        const auto buttonColor = [&](QWidget* button, const QPixmap& image) {
            const auto point = button->mapTo(scene.window, QPoint(button->width() - 5, button->height() / 2));
            return image.toImage().pixelColor(point * image.devicePixelRatio());
        };
        for (const auto& path : {dir.filePath("a.png"), dir.filePath("b.jpg"), picture}) {
            const auto extension = QFileInfo(path).suffix();
            auto background = sample;
            if (path != picture && extension == "png") background.fill(QColor(55, 78, 240));
            if (extension == "jpg") background.fill(QColor(238, 75, 57));
            CHECK(background.save(path));
            picker->click();
            auto dialog = scene.window->findChild<QFileDialog*>();
            CHECK(dialog);
            QPointer<QFileDialog> lifetime(dialog);
            dialog->selectFile(path);
            CHECK(QMetaObject::invokeMethod(dialog, "accept"));
            until([&] { return !lifetime; });
            CHECK(!scene.window->getWindowPixmap(ElaThemeType::Light).isNull());
            CHECK(!picker->icon().isNull() && clearWallpaper->isVisible() && clearWallpaper->isEnabled());
            CHECK(!picker->property("ElaIconType").isValid() && picker->size() == thumbnailSize);
            CHECK(picker->text().isEmpty() && clearWallpaper->text().isEmpty());
            CHECK(clearWallpaper->property("ElaIconType").toChar() == QChar(ElaIconType::Xmark));
            CHECK(clearWallpaper->parentWidget() == picker->parentWidget());
            CHECK(clearWallpaper->geometry().topLeft() == picker->geometry().topLeft());
            CHECK(picker->parentWidget()->childAt(clearWallpaper->geometry().center()) == clearWallpaper);
            CHECK(picker->parentWidget()->childAt(picker->geometry().center()) == picker);
            if (scene.window->property("PluginRuntimeWallpaperVisible").toBool() && path != picture) {
                scene.find<QAction>("PluginRuntimeOpenHome")->trigger();
                auto quick = scene.find<QToolButton>("PluginRuntimeCommandCenterButton");
                // 图标边缘应透出同一张壁纸，正文和标题不铺独立的矩形背景。
                auto tile = scene.find<QAbstractButton>("PluginRuntimeAppIcon");
                until([&] { return quick->isVisible() && tile->isVisible(); });
                const auto image = scene.window->grab();
                const auto quickColor = buttonColor(quick, image);
                const auto tileColor = buttonColor(tile, image);
                if (extension == "png") {
                    quickOpenFill = quickColor;
                    tileFill = tileColor;
                } else {
                    CHECK(quickColor.red() > quickOpenFill.red() && quickColor.blue() < quickOpenFill.blue());
                    CHECK(tileColor.red() > tileFill.red() && tileColor.blue() < tileFill.blue());
                }
                scene.settings();
            }
        }
        auto effects = scene.find<ElaComboBox>("PluginRuntimeSettingsTransition");
        const auto settingsKey = scene.window->getCurrentNavigationPageKey();
        for(int mode : {0, 2, 3, 4, 1}) {
            effects->setCurrentIndex(mode);
            scene.find<QPushButton>("PluginRuntimeSettingsTransitionPreview")->click();
            scene.find<QAction>("PluginRuntimeOpenHome")->trigger();
            CHECK(scene.window->getCurrentNavigationPageKey()!=settingsKey);
            scene.settings();
            CHECK(scene.window->getCurrentNavigationPageKey()==settingsKey);
        }
        scene.find<ElaToggleSwitch>("PluginRuntimeSettingsUserCard")->setIsToggled(false);
        scene.find<ElaToggleSwitch>("PluginRuntimeSettingsDoNotDisturb")->setIsToggled(true);
        for (int theme : {0, 1}) {
            scene.find<ElaComboBox>("PluginRuntimeSettingsTheme")->setCurrentIndex(theme);
            for (int mode : {0, 1, 4, 3, 5, 2}) {
                scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->setCurrentIndex(mode);
                CHECK(scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->currentIndex()==mode);
                CHECK(!scene.window->getWindowPixmap(theme ? ElaThemeType::Dark : ElaThemeType::Light).isNull());
                const QDir evidence(qEnvironmentVariable("PLUGIN_RUNTIME_SETTINGS_EVIDENCE"));
                if (qEnvironmentVariableIsSet("PLUGIN_RUNTIME_SETTINGS_EVIDENCE")) {
                    CHECK(QApplication::platformName()=="windows" && evidence.mkpath("."));
                    scene.window->raise();
                    QTest::qWait(350);
                    auto screen = QGuiApplication::screenAt(scene.window->frameGeometry().center());
                    CHECK(screen);
                    const auto image = screen->grabWindow(scene.window->winId());
                    CHECK(!image.isNull() && image.save(evidence.filePath(QString("settings-%1-material-%2.png").arg(theme).arg(mode))));
                    std::cout << "theme=" << theme << " requestedMaterial=" << mode
                              << " appliedMaterial=" << static_cast<int>(eApp->getWindowDisplayMode())
                              << " systemAccepted=" << scene.window->property("PluginRuntimeRequestedMaterialAccepted").toBool()
                              << " nativeSize=" << image.width() << "x" << image.height()
                              << " dpr=" << image.devicePixelRatio() << std::endl;
                }
            }
        }
        CHECK(scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->currentIndex() == 2);
        scene.close();
    }
    const auto saved = read(file);
    CHECK(saved.value("workbench.wallpaper").toString() == picture && saved.value("workbench.windowMaterial").toString() == "mica");
    CHECK(saved.value("workbench.pageTransition").toString() == "popup" && saved.value("workbench.showUserCard").toBool(true)==false);
    {
        Scene scene(file);
        scene.settings();
        CHECK(!scene.find<ElaToggleSwitch>("PluginRuntimeSettingsUserCard")->getIsToggled());
        auto clearWallpaper = scene.find<QToolButton>("PluginRuntimeResetBackground");
        until([&] { return clearWallpaper->isVisible(); });
        CHECK(clearWallpaper->isEnabled() && !scene.find<QToolButton>("PluginRuntimeBackgroundPicker")->icon().isNull());
        CHECK(scene.find<ElaComboBox>("PluginRuntimeSettingsTransition")->currentIndex()==1);
        const auto applied = eApp->getWindowDisplayMode();
        QTest::mouseClick(clearWallpaper, Qt::LeftButton);
        checkNoWallpaper(scene);
        CHECK(!scene.window->findChild<QFileDialog*>());
        CHECK(eApp->getWindowDisplayMode() == applied);
        CHECK(scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->currentIndex()==2);
        scene.close();
    }
    const auto cleared = read(file);
    CHECK(!cleared.contains("workbench.wallpaper"));
    CHECK(cleared.value("workbench.windowMaterial").toString() == "mica");
    {
        Scene scene(file);
        scene.settings();
        checkNoWallpaper(scene);
        CHECK(scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->currentIndex()==2);
        scene.find<QPushButton>("PluginRuntimeSettingsReset")->click();
        CHECK(scene.find<ElaComboBox>("PluginRuntimeSettingsMaterial")->currentIndex()==0);
        CHECK(scene.find<ElaToggleSwitch>("PluginRuntimeSettingsUserCard")->getIsToggled());
        CHECK(scene.find<ElaToggleSwitch>("PluginRuntimeSettingsDoNotDisturb")->getIsToggled());
        scene.find<QPushButton>("PluginRuntimeSettingsOutput")->click();
        CHECK(!scene.find<QTabWidget>("WorkbenchHostPanel")->isHidden());
        scene.close();
    }
    CHECK(!read(file).contains("workbench.wallpaper") && read(file).value("notifications.doNotDisturb").toBool());
}
/** @brief 检索的可见性回调修改输入后收敛；重入关闭等待当前卡片遍历结束。 */
void settingsReentry()
{
    Scene scene({});
    scene.settings();
    auto search = scene.find<ElaLineEdit>("PluginRuntimeSettingsSearch");
    bool normalized = false, entered = false, retained = false;
    std::optional<Task<void>> closing;
    struct Probe : QObject {
        std::function<void()> callback;
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() == QEvent::Hide)
                callback();
            return false;
        }
    } normalize, close;
    normalize.callback = [&] {
        if (!normalized) {
            normalized = true;
            search->setText("layout");
        }
    };
    scene.find<QWidget>("PluginRuntimeSettingsLayoutSection")->installEventFilter(&normalize);
    search->setText("theme");
    until([&] { return !scene.find<QWidget>("PluginRuntimeSettingsLayoutSection")->isHidden(); });
    CHECK(normalized && scene.find<QWidget>("PluginRuntimeSettingsAppearanceSection")->isHidden());
    search->clear();
    close.callback = [&] {
        if (entered)
            return;
        entered = true;
        closing.emplace(scene.shell.close());
        QEventLoop nested;
        QTimer::singleShot(40, &nested, &QEventLoop::quit);
        nested.exec();
        retained = scene.window && !closing->isReady();
    };
    scene.find<QWidget>("PluginRuntimeSettingsAppearanceSection")->installEventFilter(&close);
    search->setText("layout");
    CHECK(entered && retained && closing);
    until([&] { return closing->isReady(); });
    scene.close();
}
/** @brief 通知只在显式点击时进入历史，无 Kernel 绑定时仍能显示纯值历史。 */
void notifications()
{
    Scene scene({}, false);
    auto bell = scene.find<QToolButton>("PluginRuntimeShowNotifications");
    auto center = scene.find<QWidget>("PluginRuntimeNotificationCenter");
    auto list = scene.find<QListView>("PluginRuntimeNotificationList");
    auto empty = scene.find<QLabel>("PluginRuntimeNotificationEmpty");
    until([&] { return scene.window->isActiveWindow(); });
    bell->click();
    CHECK(empty->isVisible() && !list->isVisible() && list->model()->rowCount() == 0);
    auto mute = scene.find<QToolButton>("PluginRuntimeNotificationMute");
    mute->click();
    CHECK(mute->isChecked() && scene.window->property("PluginRuntimeDoNotDisturb").toBool());
    CHECK(bell->toolTip().contains("Do Not Disturb on"));
    scene.window->setProperty("PluginRuntimeDoNotDisturb", false);
    CHECK(!mute->isChecked() && !bell->toolTip().contains("Do Not Disturb on"));
    bell->click();
    CHECK(!center->isVisible());
    bell->click();
    CHECK(center->isVisible());
    CHECK(!scene.find<QPushButton>("PluginRuntimeNotificationMarkRead")->isEnabled() &&
          !scene.find<QPushButton>("PluginRuntimeNotificationOpenLog")->isEnabled());
    until([&] { return scene.find<QPushButton>("PluginRuntimeNotificationClose")->hasFocus(); });
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    CHECK(!center->isVisible());
    scene.settings();
    auto search = scene.find<QLineEdit>("PluginRuntimeSettingsSearch");
    search->setText(QStringLiteral("theme"));
    search->setFocus();
    search->selectAll();
    const int pageCount = scene.find<QTabBar>("PluginRuntimePageTabs")->count();
    std::optional<Context> activeOwner;
    auto runtime =
        scene.kernel
            ->registerPlugin(
                "notifier",
                [&](Context context) {
                    activeOwner = context;
                    for (int i = 0; i < 10; ++i)
                        scene.shell.notifications()
                            ->post(context, {NotificationLevel::Warning, "literal <b>warning</b>", {}})
                            .value();
                    scene.shell.notifications()->post(context, {NotificationLevel::Error, "second error", {}}).value();
                    return completedTask();
                })
            .value();
    auto instance = scene.kernel->mount(runtime).value();
    until([&] { return instance.ready().isReady(); });
    CHECK(scene.find<QTabWidget>("WorkbenchHostPanel")->isHidden());
    CHECK(scene.find<QTabBar>("PluginRuntimePageTabs")->count() == pageCount);
    CHECK(search->hasFocus() && search->selectedText() == QStringLiteral("theme"));
    scene.find<QToolButton>("PluginRuntimeShowNotifications")->click();
    CHECK(center->isVisible() && !center->isWindow() && list->isVisible() && !empty->isVisible() &&
          list->model()->rowCount() == 2);
    for (auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
        eTheme->setThemeMode(mode);
        const auto view = list->viewport();
        const auto sample = view->mapTo(center, QPoint(view->width() / 2, view->height() - 10));
        const auto image = center->grab();
        const auto color = image.toImage().pixelColor(sample * image.devicePixelRatio());
        CHECK(mode == ElaThemeType::Dark ? color.lightness() < 100 : color.lightness() > 180);
    }
    const auto warning = list->model()->index(1, 0).data().toString();
    CHECK(warning.contains("literal <b>warning</b>") && warning.contains(QStringLiteral("×10")));
    CHECK(list->model()->index(0, 0).data().toString().contains(QStringLiteral("Error")));
    CHECK(scene.window->grab().save(QCoreApplication::applicationDirPath() + "/ui-special-notification-center.png"));
    CHECK(scene.find<QTabWidget>("WorkbenchHostPanel")->isHidden());
    auto markRead = center->findChild<QPushButton*>("PluginRuntimeNotificationMarkRead");
    CHECK(markRead && markRead->isEnabled());
    markRead->click();
    CHECK(!markRead->isEnabled() && !list->model()->index(0, 0).data().toString().contains(QStringLiteral("Unread")));
    QTest::keyClick(list, Qt::Key_Escape);
    CHECK(!center->isVisible() && search->hasFocus() && search->selectedText() == QStringLiteral("theme"));
    scene.find<ElaToggleSwitch>("PluginRuntimeSettingsDoNotDisturb")->setIsToggled(true);
    const auto bars = scene.window->findChildren<QWidget*>("ElaMessageBar").size();
    scene.shell.notifications()->post(*activeOwner, {NotificationLevel::Warning, "muted warning", {}}).value();
    const auto status = scene.find<QLabel>("PluginRuntimeNotification");
    CHECK(status->toolTip() == status->text() && status->text().contains("muted warning"));
    CHECK(scene.window->findChildren<QWidget*>("ElaMessageBar").size() == bars && !center->isVisible());
    scene.find<QToolButton>("PluginRuntimeShowNotifications")->click();
    CHECK(list->model()->index(0, 0).data().toString().contains("muted warning"));
    scene.find<QPushButton>("PluginRuntimeNotificationOpenLog")->click();
    CHECK(!center->isVisible() && scene.find<QTabWidget>("WorkbenchHostPanel")->isVisible());
    scene.close();
}

#ifdef Q_OS_WIN
bool systemAnimation()
{
    BOOL enabled = FALSE;
    CHECK(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0));
    return enabled != FALSE;
}
// Manual Windows run only. Both the guard and the parent harness restore the session value.
struct RestoreClientAnimation {
    bool original = systemAnimation();
    bool changed = false;
    static bool set(bool enabled)
    {
        return SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0,
                                     reinterpret_cast<void*>(static_cast<ULONG_PTR>(enabled)), 0) != FALSE;
    }
    void disable()
    {
        CHECK(original && set(false));
        changed = true;
        CHECK(!systemAnimation());
    }
    void restore()
    {
        CHECK(set(original) && systemAnimation() == original);
        changed = false;
    }
    ~RestoreClientAnimation()
    {
        if (changed) {
            BOOL restored = FALSE;
            if (!set(original) || !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &restored, 0) ||
                (restored != FALSE) != original)
                std::cerr << "Native cleanup could not confirm system animation recovery.\n";
        }
    }
};
void observeSystemSurfaces(ElaWindow& window, const QString& settingsPath, const QString& imagePath,
                           const QString& isolatedRestriction);
void settingsSystemSurfaces(const QString& isolatedRestriction = {})
{
    CHECK(QApplication::platformName() == "windows");
    QTemporaryDir temporary;
    CHECK(temporary.isValid());
    QImage pattern(144, 96, QImage::Format_RGB32);
    for (int y = 0; y < pattern.height(); ++y)
        for (int x = 0; x < pattern.width(); ++x)
            pattern.setPixel(x, y, ((x + y) / 32) % 2 ? qRgb(0, 74, 139) : qRgb(22, 174, 143));
    const auto imagePath = temporary.filePath("surface-test.png");
    CHECK(pattern.save(imagePath));
    const auto path = temporary.filePath("preferences.json");
    const QJsonObject values{{"workbench.windowMaterial", "mica"}, {"workbench.wallpaper", imagePath}};
    write(path, QJsonDocument(values).toJson());
    Scene scene(path, true, true);
    scene.settings();
    until([&] { return scene.find<QComboBox>("PluginRuntimeSettingsMaterial")->isVisible(); });
    observeSystemSurfaces(*scene.window, path, imagePath, isolatedRestriction);
    scene.close();
}
void settingsSystemAnimation()
{
    CHECK(QApplication::platformName() == "windows");
    RestoreClientAnimation system;
    CHECK(system.original);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto file = dir.filePath("preferences.json");
    Scene scene(file, true, true);
    scene.settings();
    auto transition = scene.find<QComboBox>("PluginRuntimeSettingsTransition");
    auto preview = scene.find<QPushButton>("PluginRuntimeSettingsTransitionPreview");
    const auto hwnd = reinterpret_cast<HWND>(scene.window->winId());
    const auto key = scene.window->getCurrentNavigationPageKey();
    transition->setCurrentIndex(static_cast<int>(ElaWindowType::Popup));
    until([&] { return read(file).value("workbench.pageTransition").toString() == "popup"; });

    std::optional<Context> owner;
    const auto definition = scene.kernel
                                ->registerPlugin("motion-test",
                                                 [&](Context ctx) {
                                                     owner = ctx;
                                                     return completedTask();
                                                 })
                                .value();
    auto instance = scene.kernel->mount(definition).value();
    until([&] { return instance.ready().isReady(); });
    const auto post = [&](const char* message) {
        scene.shell.notifications()->post(*owner, {NotificationLevel::Warning, message, {}}).value();
    };
    const auto barCount = [&] {
        int count = 0;
        for (const auto bar : scene.window->findChildren<QWidget*>("ElaMessageBar", Qt::FindDirectChildrenOnly))
            count += bar->isVisible();
        return count;
    };
    const auto playing = [&] {
        for (const auto animation : scene.window->findChildren<QPropertyAnimation*>())
            if (animation->propertyName() == "pPopupAnimationYOffset" &&
                animation->state() == QAbstractAnimation::Running)
                return true;
        return false;
    };
    const auto state = [&] {
        return QJsonObject{{"systemAnimation", systemAnimation()},
                           {"effectiveTransition", static_cast<int>(scene.window->getStackSwitchMode())},
                           {"selectedTransition", transition->currentIndex()},
                           {"savedTransition", read(file).value("workbench.pageTransition")},
                           {"previewEnabled", preview->isEnabled()},
                           {"previewPlaying", playing()},
                           {"settingsVisible", transition->isVisible()},
                           {"visibleNoticeBars", barCount()},
                           {"noticeCount", static_cast<int>(scene.shell.notifications()->snapshot().value().size())}};
    };
    const auto notifyWindow = [&] {
        DWORD_PTR result = 0;
        CHECK(SendMessageTimeoutW(hwnd, WM_SETTINGCHANGE, SPI_SETCLIENTAREAANIMATION, 0,
                                  SMTO_ABORTIFHUNG, 2000, &result));
    };
    post("before");
    CHECK(barCount() == 1 && preview->isEnabled());
    preview->click();
    CHECK(playing());
    const auto before = state();
    system.disable();
    notifyWindow();
    until([&] {
        return scene.window->getStackSwitchMode() == ElaWindowType::None && !playing() && transition->isVisible() &&
               !preview->isEnabled();
    });
    post("during");
    CHECK(barCount() == 0 && scene.find<QLabel>("PluginRuntimeNotification")->text().contains("during"));
    CHECK(scene.window->getCurrentNavigationPageKey() == key && transition->currentIndex() == ElaWindowType::Popup);
    const auto during = state();
    system.restore();
    notifyWindow();
    until([&] { return scene.window->getStackSwitchMode() == ElaWindowType::Popup && preview->isEnabled(); });
    post("after");
    CHECK(barCount() == 1 && scene.window->getCurrentNavigationPageKey() == key);
    const auto after = state();
    CHECK(after.value("noticeCount").toInt() == 3 &&
          during.value("savedTransition") == before.value("savedTransition") &&
          after.value("savedTransition") == before.value("savedTransition"));
    scene.close();
    const QJsonObject result{{"hwnd", QString::number(reinterpret_cast<quintptr>(hwnd))},
                             {"before", before},
                             {"during", during},
                             {"after", after}};
    std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << std::endl;
}
#endif
/** @brief 每个场景独立应用，字体来自同一 Ela 应用基线。 */
int main(int argc, char** argv)
{
    try {
        QApplication app(argc, argv);
        app.setApplicationDisplayName(QStringLiteral("Loom"));
        app.setQuitOnLastWindowClosed(false);
#ifdef Q_OS_WIN
        if (QApplication::platformName() == "offscreen")
            CHECK(QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/msyh.ttc") >= 0);
#endif
        CHECK(argc == 2);
        const std::string name = argv[1];
        if (name == "roundtrip")
            roundtrip();
        else if (name == "invalid")
            invalid();
        else if (name == "failure")
            failure();
        else if (name == "isolation")
            isolation();
        else if (name == "keyboard")
            keyboard();
        else if (name == "pointer_keyboard_focus")
            pointerAndKeyboardFocus();
        else if (name == "states")
            states();
        else if (name == "showcase")
            showcase();
        else if (name == "reentry")
            reentry();
        else if (name == "tab_context")
            tabContext();
        else if (name == "tab_snapshot")
            tabSnapshot();
        else if (name == "tab_reentry")
            tabReentry();
        else if (name == "panel_tools")
            panelTools();
        else if (name == "user_settings_file")
            userSettingsFile();
        else if (name == "desktop_brand")
            desktopBrand();
        else if (name == "desktop_language_pack")
            desktopLanguagePack();
        else if (name == "settings_search")
            settingsSearch();
        else if (name == "settings_reentry")
            settingsReentry();
        else if (name == "settings_navigation")
            settingsNavigation();
        else if (name == "settings_appearance")
            settingsAppearance();
        else if (name == "theme_surfaces") {
            Scene scene({}, true, true);
            const auto symbols = QRawFont::fromFont(QFont(QStringLiteral("ElaAwesome")));
            CHECK(symbols.isValid());
            CHECK(symbols.familyName() == QStringLiteral("ElaAwesome"));
            CHECK(symbols.supportsCharacter(uint(ElaIconType::MagnifyingGlass)));
            CHECK(symbols.supportsCharacter(uint(ElaIconType::GearComplex)));
            CHECK(symbols.supportsCharacter(uint(ElaIconType::MoonStars)));
            const auto maximizeGlyphs = symbols.glyphIndexesForString(QString(QChar(ElaIconType::Square)));
            CHECK(maximizeGlyphs.size() == 1 && maximizeGlyphs.front() != 0);
            const auto maximizeOutline = symbols.pathForGlyph(maximizeGlyphs.front());
            CHECK(!maximizeOutline.isEmpty());
            CHECK(!maximizeOutline.contains(maximizeOutline.boundingRect().center()));
            CHECK(!QImage(":/include/Image/DefaultAvatar.png").isNull());
            CHECK(!QImage(":/include/Image/noise.png").isNull());
            CHECK(!QImage(":/include/Image/MicaBase.png").isNull());
            scene.settings();
            auditElaThemeSurfaces(*scene.window);
            scene.close();
        }
#ifdef Q_OS_WIN
        else if (name == "settings_ela_mica_lifecycle") {
            Scene scene({});
            verifyElaMicaLifecycle(*scene.window);
            scene.close();
        } else if (name == "settings_direct_acrylic")
            settingsDirectAcrylic();
        else if (name == "settings_native_ime")
            settingsNativeIme();
        else if (name == "output_source_speech")
            outputSourceSpeech();
        else if (name == "settings_system_animation")
            settingsSystemAnimation();
        else if (name == "settings_system_surfaces")
            settingsSystemSurfaces();
        else if (name == "settings_policy_contrast")
            settingsSystemSurfaces(QStringLiteral("contrast"));
        else if (name == "settings_policy_transparency")
            settingsSystemSurfaces(QStringLiteral("transparency"));
        else if (name == "settings_private_hive_transparency")
            settingsSystemSurfaces(QStringLiteral("private-hive"));
#endif
        else if (name == "notifications")
            notifications();
#ifdef Q_OS_WIN
        else if (name == "locked")
            locked();
        else if (name == "transient_settings_lock")
            transientSettingsLock();
#endif
        else
            return EXIT_FAILURE;
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
