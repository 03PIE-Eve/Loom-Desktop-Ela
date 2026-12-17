/** @file configuration.cpp
 * @brief 真实 Qt、Kernel 和文件事务验证 Ela 配置页，不用控件状态冒充目标/保存成功。
 */
#include <ElaText.h>
#include <ElaTheme.h>
#include <QAbstractItemModel>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QEventLoop>
#include <QFile>
#include <QFontDatabase>
#include <QIcon>
#include <QImage>
#include <QPalette>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QtMath>
#include <QWidget>
#include <plugin_runtime/loader/kernel_driver.hpp>
#include <plugin_runtime/loader/qt_store.hpp>
#include <plugin_runtime/loader/qt_watcher.hpp>
#include "configuration_p.hpp"
#include "ela_shell_p.hpp"
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>
using namespace plugin_runtime;
using namespace plugin_runtime::loader;
using namespace plugin_runtime::ui;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x))                                                                                                      \
            throw std::runtime_error(std::string(#x) + " at " + std::to_string(__LINE__));                             \
    } while (false)
/** @brief 超时只诊断失败，完成条件来自真实任务/值状态。 */
void until(const std::function<bool()>& condition)
{
    if (condition())
        return;
    QEventLoop loop;
    QTimer poll, deadline;
    deadline.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (condition())
            loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start(0);
    deadline.start(5000);
    loop.exec();
    CHECK(condition());
}
/** @brief 任务终结后还需让其 owner 回执处理完成。 */
template <class T> void wait(const Task<T>& task)
{
    until([&] { return task.isReady(); });
    CHECK(task.tryResult()->hasValue());
}
/** @brief 只在真实驱动的同步预检窗口注入 owner 编辑重入，实际执行仍由 Kernel 完成。 */
struct ReentrantDriver final : IConfiguredReconcileDriver {
    std::shared_ptr<IConfiguredReconcileDriver> delegate;
    std::function<void()> onPreflight;
    /** @brief 会话与真实驱动使用同一目录，测试只在预检时引入编辑。 */
    std::shared_ptr<const ConfigurationDefinitions> configurationDefinitions() const override
    {
        return delegate->configurationDefinitions();
    }
    /** @brief 先完成一次性重入，再执行真实能力检查。 */
    Result<void> preflight(const ValidatedCandidate& target, const ReconcileIntent& intent) override
    {
        auto hook = std::exchange(onPreflight, {});
        if (hook)
            hook();
        return delegate->preflight(target, intent);
    }
    /** @brief 实际规划不替换为测试结果。 */
    Result<std::vector<EntryOperation>> plan(const ValidatedCandidate& target, const ReconcileIntent& intent) override
    {
        return delegate->plan(target, intent);
    }
    /** @brief 实际动作不替换为测试结果。 */
    Task<StepReport> apply(EntryOperation operation, std::shared_ptr<const ValidatedCandidate> target,
                           std::uint64_t revision) override
    {
        return delegate->apply(std::move(operation), std::move(target), revision);
    }
    /** @brief 快照仍来自真实资源。 */
    Result<std::vector<RunningEntry>> snapshot() const override { return delegate->snapshot(); }
    /** @brief 停止仍等待真实驱动。 */
    Task<CleanupReport> close() override { return delegate->close(); }
};
/** @brief 每个场景绑定临时真实文件，窗口生命周期独立于会话和运行资源。 */
struct Scene {
    QTemporaryDir directory;
    std::shared_ptr<qt::QtScheduler> scheduler = std::make_shared<qt::QtScheduler>();
    std::shared_ptr<Kernel> kernel = std::make_shared<Kernel>(scheduler);
    ElaShell shell{scheduler};
    std::shared_ptr<ConfigurationSession> session;
    std::shared_ptr<ReentrantDriver> driver = std::make_shared<ReentrantDriver>();
    std::shared_ptr<QtConfigurationIo> io;
    std::shared_ptr<QtConfigurationWatcher> watcher;
    QPointer<QWidget> page;
    int activations = 0;
    /** @brief 创建页面不自动接受原文。 */
    explicit Scene(bool watchDisk = false)
    {
        CHECK(directory.isValid());
        auto runtime = kernel
                           ->registerPlugin("demo",
                                            [&](Context) {
                                                ++activations;
                                                return completedTask();
                                            })
                           .value();
        auto definitions = ConfigurationDefinitions::create(
            {{{"demo", {}, [](const std::string&) { return Result<void>::success(); }}, runtime}}).value();
        driver->delegate = KernelReconcileDriver::configured(scheduler, kernel, definitions);
        std::shared_ptr<IConfigurationWriter> writer = std::make_shared<QtConfigurationWriter>(path());
        if (watchDisk) {
            io = std::make_shared<QtConfigurationIo>(scheduler, path());
            auto initialDisk = io->read();
            wait(initialDisk);
            watcher = std::make_shared<QtConfigurationWatcher>(scheduler, io, initialDisk.tryResult()->value());
            writer = io;
        }
        session = std::make_shared<ConfigurationSession>(scheduler, driver, writer, readConfigurationFile(path()).value());
        auto widget = createConfigurationPage(
            session, "formatVersion: 1\nplugins: [{id: r, plugin: demo, children: [{id: c, plugin: demo}]}]", watcher);
        page = widget.release();
        page->resize(1200, 800);
        page->show();
    }
    /** @brief 写入目的地固定，冲突不能切换为另一个文件。 */
    QString path() const { return directory.filePath("plugin_runtime.yaml"); }
    /** @brief 稳定 objectName 是宿主测试接口，不进入插件 SDK。 */
    template <class T> T* child(const char* name)
    {
        auto value = page->findChild<T*>(name);
        CHECK(value);
        return value;
    }
    /** @brief 使用实际点击入口触发预览/接受，等待真实运行结果。 */
    void apply()
    {
        child<QPushButton>("PluginRuntimeConfigPreview")->click();
        CHECK(child<QPushButton>("PluginRuntimeConfigApply")->isEnabled());
        child<QPushButton>("PluginRuntimeConfigApply")->click();
        until([&] {
            auto value = session->snapshot().value();
            return value.latestPlan.has_value();
        });
        CHECK(session->snapshot().value().latestPlan->outcome == PlanOutcome::Applied);
    }
    /** @brief 先关闭会话，再停止其他根和页面，最后关闭 scheduler。 */
    void close()
    {
        if (watcher)
            wait(watcher->close());
        wait(session->close());
        if (io)
            wait(io->close());
        auto core = kernel->close();
        wait(core);
        CHECK(core.tryResult()->value().quiescent);
        if (page) {
            page->deleteLater();
            until([&] { return !page; });
        }
        wait(shell.close());
        CHECK(scheduler->snapshot().value().callbackErrors == 0);
        scheduler->close().value();
    }
};
/** @brief 预览不挂载，应用才启动；配置开关改变目标并自动级联，不直接操作实例。 */
void workflow()
{
    Scene scene;
    scene.child<QPushButton>("PluginRuntimeConfigPreview")->click();
    CHECK(scene.activations == 0 && !QFile::exists(scene.path()));
    scene.apply();
    CHECK(scene.activations == 2 && scene.session->snapshot().value().store.dirty);
    auto table = scene.child<QTableView>("PluginRuntimeConfigEntries");
    until([&] { return table->model()->rowCount() == 2; });
    table->setCurrentIndex(table->model()->index(0, 0));
    table->selectRow(0);
    auto toggle = scene.child<QWidget>("PluginRuntimeConfigEnabled");
    CHECK(toggle->isEnabled());
    QTest::mouseClick(toggle, Qt::LeftButton);
    until([&] { return scene.session->snapshot().value().coordinator.desiredRevision == 2; });
    until([&] { return scene.session->snapshot().value().coordinator.running.empty(); });
    CHECK(scene.session->snapshot().value().coordinator.desired->source().structure().entries().at("r").disabled);
    CHECK(!QFile::exists(scene.path()));
    scene.child<QPushButton>("PluginRuntimeConfigSave")->click();
    until([&] { return !scene.session->snapshot().value().store.dirty; });
    CHECK(QFile::exists(scene.path()) && scene.session->snapshot().value().store.persistedRevision == 2);
    scene.close();
}
/** @brief 外部原文保留供审阅，只有显式采用基线并保存才覆盖。 */
void conflict(bool speechReview = false)
{
    Scene scene;
    std::vector<std::pair<std::string, OutputLevel>> records;
    std::uint64_t selected = 0;
    bindConfigurationFeedback(
        scene.page,
        [&](std::string text, OutputLevel level) {
            records.emplace_back(std::move(text), level);
            return records.size();
        },
        [&](std::uint64_t seq, QWidget*) { selected = seq; });
    scene.apply();
    QFile file(scene.path());
    CHECK(file.open(QIODevice::WriteOnly));
    file.write("external: true\n");
    file.close();
    scene.child<QPushButton>("PluginRuntimeConfigSave")->click();
    until([&] { return static_cast<bool>(scene.session->snapshot().value().store.external); });
    CHECK(scene.session->snapshot().value().store.dirty);
    until([&] { return scene.child<QPushButton>("PluginRuntimeConfigRebase")->isEnabled(); });
    CHECK(scene.child<QPlainTextEdit>("PluginRuntimeConfigDetails")->toPlainText().contains("external: true"));
    until([&] { return !records.empty() && records.back().second == OutputLevel::Error; });
    if (speechReview) {
        CHECK(QApplication::platformName() == "windows");
        scene.page->raise();
        scene.page->activateWindow();
        CHECK(QTest::qWaitForWindowActive(scene.page));
        const auto details = scene.child<QPlainTextEdit>("PluginRuntimeConfigDetails");
        details->setFocus();
        details->selectAll();
        QTest::qWait(1500);
        scene.child<QPushButton>("PluginRuntimeConfigOpenLog")->setFocus();
        QTest::qWait(1500);
        scene.child<QPushButton>("PluginRuntimeConfigRebase")->setFocus();
        QTest::qWait(1800);
    }
    scene.child<QPushButton>("PluginRuntimeConfigOpenLog")->click();
    CHECK(selected == records.size() && records.back().first.find("external: true") == std::string::npos);
    CHECK(scene.page->grab().save(QCoreApplication::applicationDirPath() + "/ui-special-configuration-conflict.png"));
    scene.child<QPushButton>("PluginRuntimeConfigRebase")->click();
    CHECK(!scene.session->snapshot().value().store.external && scene.activations == 2);
    until([&] { return scene.child<QPushButton>("PluginRuntimeConfigSave")->isEnabled(); });
    scene.child<QPushButton>("PluginRuntimeConfigSave")->click();
    until([&] { return !scene.session->snapshot().value().store.dirty; });
    CHECK(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll().toStdString() ==
          scene.session->snapshot().value().coordinator.desired->source().normalizedYaml());
    file.close();
    until([&] { return records.back().first.find("Configuration saved") != std::string::npos; });
    scene.close();
}
/** @brief 编辑失效候选，外部目标变化使旧候选 CAS 失效，刷新不覆盖编辑内容。 */
void stale()
{
    Scene scene;
    scene.apply();
    auto editor = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor");
    editor->setPlainText("invalid");
    scene.child<QPushButton>("PluginRuntimeConfigPreview")->click();
    CHECK(!scene.child<QPushButton>("PluginRuntimeConfigApply")->isEnabled() &&
          scene.session->snapshot().value().coordinator.desiredRevision == 1);
    scene.child<QPushButton>("PluginRuntimeConfigReset")->click();
    scene.child<QPushButton>("PluginRuntimeConfigPreview")->click();
    scene.session->setEnabled("r", false, 1).value();
    until([&] { return !scene.child<QPushButton>("PluginRuntimeConfigApply")->isEnabled(); });
    CHECK(editor->toPlainText().toStdString() !=
          scene.session->snapshot().value().coordinator.desired->source().normalizedYaml());
    scene.child<QPushButton>("PluginRuntimeConfigApply")->click();
    CHECK(scene.session->snapshot().value().coordinator.desiredRevision == 2);
    scene.close();
}
/** @brief 模型插入信号重入关闭及泵送 DeferredDelete，当前 UI 栈不得提前销毁。 */
void reentry()
{
    Scene scene;
    bool entered = false, survived = false;
    std::optional<Task<void>> closed;
    auto model = scene.child<QTableView>("PluginRuntimeConfigEntries")->model();
    QObject::connect(model, &QAbstractItemModel::rowsInserted, model, [&] {
        if (entered)
            return;
        entered = true;
        closed.emplace(scene.session->close());
        scene.page->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        survived = static_cast<bool>(scene.page);
    });
    scene.child<QPushButton>("PluginRuntimeConfigPreview")->click();
    scene.child<QPushButton>("PluginRuntimeConfigApply")->click();
    until([&] { return !scene.page; });
    CHECK(entered && survived);
    wait(*closed);
    CHECK(QFile::exists(scene.path()));
    scene.close();
}
/** @brief 明暗与缩放下保留可编辑区及真实表格，不依赖固定高度卡片。 */
void layout()
{
    Scene scene;
    scene.apply();
    until([&] {
        return scene.child<QTableView>("PluginRuntimeConfigEntries")->model()->index(0, 2).data().toString() ==
               QString::fromUtf8("Running");
    });
    for (auto theme : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(theme);
        for (auto size : {QSize(1200, 800), QSize(900, 600)}) {
            scene.page->resize(size);
            QCoreApplication::processEvents();
            auto editor = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor"),
                 details = scene.child<QPlainTextEdit>("PluginRuntimeConfigDetails");
            CHECK(editor->height() >= 100 && details->height() >= 80 && editor->width() >= 150);
            const auto pixels = scene.page->grab().toImage();
            const auto ratio = scene.page->devicePixelRatioF();
            const auto divider = scene.child<QSplitter>("PluginRuntimeConfigSplitter")->handle(1);
            const auto center = divider->mapTo(scene.page, divider->rect().center()) * ratio;
            CHECK(pixels.pixelColor(center) == eTheme->getThemeColor(theme, ElaThemeType::WindowBase));
            const auto left = divider->mapTo(scene.page, QPoint(0, 0)).x();
            const auto dividerColor = eTheme->getThemeColor(theme, ElaThemeType::BasicBorder);
            bool hasDivider = false;
            for (int x = qFloor(left * ratio); x < qCeil((left + divider->width()) * ratio); ++x)
                hasDivider |= pixels.pixelColor(x, center.y()) == dividerColor;
            CHECK(hasDivider);
            for (auto view : {editor, details}) {
                const auto point = view->viewport()->mapTo(scene.page, QPoint(20, view->viewport()->height() - 20));
                const auto background = pixels.pixelColor(qRound(point.x() * ratio), qRound(point.y() * ratio));
                CHECK(theme == ElaThemeType::Dark ? background.value() < 120 : background.value() > 160);
            }
            for (auto button : scene.page->findChildren<QPushButton*>())
                CHECK(scene.page->rect().contains(QRect(button->mapTo(scene.page, QPoint(0, 0)), button->size())));
        }
        scene.page->resize(1200, 800);
        QCoreApplication::processEvents();
        const auto suffix = theme == ElaThemeType::Light ? "light" : "dark";
        CHECK(scene.page->grab().save(QCoreApplication::applicationDirPath() + "/configuration-panel-" + suffix +
                                      ".png"));
        const auto text = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor")->toPlainText();
        for (int width : {759, 760, 1079, 1080}) {
            scene.page->resize(width, 720);
            QCoreApplication::processEvents();
            auto region = scene.child<QComboBox>("PluginRuntimeConfigRegion");
            CHECK(region->isVisible() == (scene.page->width() < 760));
            if (region->isVisible()) {
                for (int section : {1, 2, 0}) {
                    region->setCurrentIndex(section);
                    QCoreApplication::processEvents();
                    CHECK(scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor")->isVisible() == (section == 0));
                    CHECK(scene.child<QTableView>("PluginRuntimeConfigEntries")->isVisible() == (section == 1));
                    QWidget* shown =
                        section == 2   ? static_cast<QWidget*>(scene.child<QPlainTextEdit>("PluginRuntimeConfigDetails"))
                        : section == 1 ? static_cast<QWidget*>(scene.child<QTableView>("PluginRuntimeConfigEntries"))
                                       : scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor");
                    CHECK(shown->width() >= 180 && shown->height() >= 90);
                    const auto center = shown->rect().center();
                    CHECK(shown->visibleRegion().contains(center));
                    CHECK(scene.page->rect().contains(shown->mapTo(scene.page, center)));
                }
                CHECK(scene.page->grab().save(QCoreApplication::applicationDirPath() +
                                              "/ui-special-configuration-narrow-" + suffix + ".png"));
            }
            CHECK(scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor")->toPlainText() == text);
        }
    }
    QWidget owner;
    const QColor backdrop(36, 49, 69);
    auto palette = owner.palette();
    palette.setColor(QPalette::Window, backdrop);
    owner.setPalette(palette);
    owner.setAutoFillBackground(true);
    owner.resize(scene.page->size());
    scene.page->setParent(&owner);
    owner.show();
    scene.page->show();
    QCoreApplication::processEvents();
    const auto surfacePoint = scene.page->mapTo(&owner, QPoint(8, 8)) * owner.devicePixelRatioF();
    CHECK(owner.grab().toImage().pixelColor(surfacePoint) == backdrop);
    // 销毁带焦点的子页面，让 Qt 真实投递焦点退出事件。
    QPointer<QPlainTextEdit> focused = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor");
    owner.activateWindow();
    focused->setFocus();
    until([&] { return focused && focused->hasFocus(); });
    scene.close();
    CHECK(!focused);
}
/** @brief 保存冲突保留窗口后，宿主能恢复关闭按钮并再次收到关闭请求。 */
void closeRetry()
{
    auto scheduler = std::make_shared<qt::QtScheduler>();
    ElaShell shell(scheduler);
    int calls = 0;
    shell.onCloseRequested([&] { ++calls; }).value();
    shell.show().value();
    QWidget* window = nullptr;
    for (auto value : QApplication::topLevelWidgets())
        if (value->objectName() == "PluginRuntimeElaShell")
            window = value;
    if (!window)
        for (auto value : QApplication::topLevelWidgets())
            if (value->isVisible())
                window = value;
    CHECK(window);
    window->close();
    CHECK(calls == 1);
    window->close();
    CHECK(calls == 1);
    shell.cancelCloseRequest().value();
    window->close();
    CHECK(calls == 2);
    auto closed = shell.close();
    wait(closed);
    CHECK(!shell.cancelCloseRequest().hasValue());
    scheduler->close().value();
}
/** @brief 外部原文只提示，显式载入仍不应用/更改保存基线，之后保存照常冲突。 */
void diskChanges()
{
    Scene scene(true);
    scene.apply();
    auto editor = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor");
    editor->setPlainText("unapplied editor");
    QFile file(scene.path());
    CHECK(file.open(QIODevice::WriteOnly));
    file.write("external invalid yaml");
    file.close();
    auto load = scene.child<QPushButton>("PluginRuntimeConfigDiskLoad");
    until([&] { return load->isEnabled(); });
    CHECK(editor->toPlainText() == "unapplied editor" &&
          scene.session->snapshot().value().coordinator.desiredRevision == 1);
    load->click();
    CHECK(editor->toPlainText() == "external invalid yaml");
    CHECK(scene.session->snapshot().value().coordinator.desiredRevision == 1 &&
          !scene.child<QPushButton>("PluginRuntimeConfigApply")->isEnabled());
    auto save = scene.child<QPushButton>("PluginRuntimeConfigSave");
    auto rebase = scene.child<QPushButton>("PluginRuntimeConfigRebase");
    save->click();
    until([&] { return rebase->isEnabled() && save->isEnabled(); });
    CHECK(scene.session->snapshot().value().store.external);
    CHECK(scene.session->snapshot().value().store.external->text == "external invalid yaml");
    rebase->click();
    CHECK(!scene.session->snapshot().value().store.external && scene.session->snapshot().value().store.dirty);
    save->click();
    until([&] { return save->isEnabled(); });
    const auto store = scene.session->snapshot().value().store;
    if (store.lastError)
        throw std::runtime_error(store.lastError->phase + ": " + store.lastError->message);
    CHECK(!store.dirty && store.persistedRevision == 1);
    CHECK(editor->toPlainText() == "external invalid yaml");
    CHECK(scene.page->grab().save(QCoreApplication::applicationDirPath() + "/configuration-disk-change.png"));
    scene.close();
}
/** @brief 预览/接受/启停重入编辑均保留新文字，不错误启用旧候选或覆盖未应用内容。 */
void editorReentry()
{
    Scene scene;
    auto editor = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor");
    const auto original = editor->toPlainText();
    scene.driver->onPreflight = [&] { editor->setPlainText("edited during preview"); };
    scene.child<QPushButton>("PluginRuntimeConfigPreview")->click();
    CHECK(!scene.child<QPushButton>("PluginRuntimeConfigApply")->isEnabled());
    CHECK(editor->toPlainText() == "edited during preview");
    editor->setPlainText(original);
    scene.child<QPushButton>("PluginRuntimeConfigPreview")->click();
    scene.driver->onPreflight = [&] { editor->setPlainText("edited during apply"); };
    scene.child<QPushButton>("PluginRuntimeConfigApply")->click();
    until([&] { return scene.session->snapshot().value().latestPlan.has_value(); });
    auto table = scene.child<QTableView>("PluginRuntimeConfigEntries");
    until([&] { return table->model()->rowCount() == 2; });
    table->setCurrentIndex(table->model()->index(0, 0));
    table->selectRow(0);
    auto enabled = scene.child<QWidget>("PluginRuntimeConfigEnabled");
    CHECK(!enabled->isEnabled());
    CHECK(editor->toPlainText() == "edited during apply");
    CHECK(!canDetachConfiguration(scene.page));
    scene.child<QPushButton>("PluginRuntimeConfigReset")->click();
    CHECK(enabled->isEnabled());
    CHECK(canDetachConfiguration(scene.page));
    scene.driver->onPreflight = [&] { editor->setPlainText("edited during toggle"); };
    QTest::mouseClick(enabled, Qt::LeftButton);
    until([&] { return scene.session->snapshot().value().coordinator.desiredRevision == 2; });
    CHECK(editor->toPlainText() == "edited during toggle" && !enabled->isEnabled());
    scene.close();
}
/** @brief 编辑、真实运行和保存反馈必须分开，未应用文本不能被保存。 */
void feedback()
{
    Scene scene;
    auto edit = scene.child<ElaText>("PluginRuntimeConfigEditStatus");
    auto runtime = scene.child<ElaText>("PluginRuntimeConfigSummary");
    auto disk = scene.child<ElaText>("PluginRuntimeConfigSaveStatus");
    auto editor = scene.child<QPlainTextEdit>("PluginRuntimeConfigEditor");
    CHECK(editor->font().family() == QApplication::font().family());
    CHECK(runtime->text().contains(QString::fromUtf8("Not applied")));
    scene.apply();
    until([&] { return runtime->text().contains(QString::fromUtf8("Applied")); });
    CHECK(edit->text().contains(QString::fromUtf8("Applied")));
    CHECK(disk->text().contains(QString::fromUtf8("Unsaved")));
    const auto ink = [&] {
        auto table = scene.child<QTableView>("PluginRuntimeConfigEntries");
        const auto icon = table->model()->index(0, 2).data(Qt::DecorationRole).value<QIcon>();
        const auto image = icon.pixmap(14, 14).toImage();
        QColor strongest(0, 0, 0, 0);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() > strongest.alpha())
                    strongest = image.pixelColor(x, y);
        return strongest;
    };
    eTheme->setThemeMode(ElaThemeType::Dark);
    CHECK(ink().red() > 150);
    eTheme->setThemeMode(ElaThemeType::Light);
    CHECK(ink().red() < 100 && scene.activations == 2);
    editor->setPlainText("UNAPPLIED_DRAFT");
    until([&] { return edit->text().contains(QString::fromUtf8("Not applied")); });
    CHECK(runtime->text().contains(QString::fromUtf8("Applied")));
    scene.child<QPushButton>("PluginRuntimeConfigSave")->click();
    until([&] { return disk->text().contains(QString::fromUtf8("Saved")); });
    CHECK(editor->toPlainText() == "UNAPPLIED_DRAFT");
    QFile file(scene.path());
    CHECK(file.open(QIODevice::ReadOnly) && !file.readAll().contains("UNAPPLIED_DRAFT"));
    file.close();
    CHECK(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    CHECK(file.write("external: true\n") > 0);
    file.close();
    scene.child<QPushButton>("PluginRuntimeConfigSave")->click();
    until([&] { return disk->text().contains(QString::fromUtf8("conflict")); });
    CHECK(runtime->text().contains(QString::fromUtf8("Applied")) && editor->toPlainText() == "UNAPPLIED_DRAFT");
    scene.session->rebaseExternal(1).value();
    scene.close();
}
/** @brief 每项使用独立 QApplication，offscreen 下显式加载中文字体。 */
int main(int argc, char** argv)
{
    try {
        QApplication app(argc, argv);
        app.setQuitOnLastWindowClosed(false);
        CHECK(argc == 2);
#ifdef Q_OS_WIN
        if (QApplication::platformName() == "offscreen")
            QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/msyh.ttc");
#endif
        const std::string name = argv[1];
        if (name == "feedback")
            feedback();
        else if (name == "editor_reentry")
            editorReentry();
        else if (name == "disk_changes")
            diskChanges();
        else if (name == "workflow")
            workflow();
        else if (name == "conflict")
            conflict();
        else if (name == "conflict_speech")
            conflict(true);
        else if (name == "stale")
            stale();
        else if (name == "reentry")
            reentry();
        else if (name == "layout")
            layout();
        else if (name == "close_retry")
            closeRetry();
        else
            return EXIT_FAILURE;
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
