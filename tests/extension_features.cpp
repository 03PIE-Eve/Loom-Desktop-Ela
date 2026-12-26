/** Exercise real workspace contributions and static package declarations in the feature tab. */
#include <plugin_runtime/desktop/layout.hpp>
#include <plugin_runtime/kernel.hpp>
#include "ela_shell_p.hpp"
#include <QAction>
#include <plugin_runtime/ui/extensions.hpp>
#include <ElaToggleSwitch.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <stdexcept>

using namespace plugin_runtime;
using namespace plugin_runtime::ui;
namespace {
void require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}
void expect(const char* message, const std::function<bool()>& condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 5000) QTest::qWait(5);
    require(condition(), message);
}
template<class T> void wait(const Task<T>& task)
{
    expect("feature test task", [&] { return task.isReady(); });
    task.tryResult()->value();
}
template<class T> T* widget(QWidget* parent, const char* name)
{
    auto result = parent->findChild<T*>(QString::fromLatin1(name));
    require(result, name);
    return result;
}
QWidget* details()
{
    for (auto window : QApplication::topLevelWidgets())
        if (window->objectName() == "PluginRuntimeExtensionDialog" && window->isVisible()) return window;
    return nullptr;
}
QWidget* openDetails(QWidget* home, const QString& id)
{
    const bool missing = widget<QToolButton>(home, "PluginRuntimeHomeExtensionCategory")->isChecked();
    for (auto card : home->findChildren<QWidget*>(missing ? "PluginRuntimePluginCard" : "PluginRuntimeAppIcon")) {
        if (card->property("PluginRuntimeExtensionId").toString() != id || !card->isVisible()) continue;
        QTest::mouseClick(card, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        expect("open extension details", [] { return details(); });
        return details();
    }
    throw std::runtime_error("extension card missing");
}
QTabWidget* featureTabs(QWidget* window)
{
    return widget<QTabWidget>(window, "PluginRuntimeExtensionTabs");
}
int featureTab(QWidget* window)
{
    return featureTabs(window)->indexOf(widget<QWidget>(window, "PluginRuntimeExtensionFeatures"));
}
void openFeatures(QWidget* window)
{
    auto tabs = featureTabs(window);
    const auto index = featureTab(window);
    require(tabs->isTabVisible(index), "feature tab available");
    QTest::mouseClick(tabs->tabBar(), Qt::LeftButton, Qt::NoModifier, tabs->tabBar()->tabRect(index).center());
    require(tabs->currentIndex() == index, "feature tab selected");
}
ExtensionItem item(const char* id, const char* plugin)
{
    ExtensionItem result;
    result.id = result.name = QString::fromLatin1(id);
    result.pluginId = QString::fromLatin1(plugin);
    return result;
}
}

void extensionFeatures()
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    auto scheduler = std::make_shared<qt::QtScheduler>();
    auto kernel = std::make_shared<Kernel>(scheduler);
    ElaShell shell(scheduler);
    shell.management()->attach(kernel).value();
    auto plugin = item("org.test.features", "test.features");
    plugin.description = "Adds editing commands and workspace views.";
    plugin.defaultConfig = R"({"mode":"safe","retries":2})";
    plugin.pending = true;
    plugin.state = QStringLiteral("Enabled in this workspace");
    plugin.actions = {ExtensionAction::Disable};
    auto missing = item("org.test.missing", "test.missing");
    missing.missing = true;
    missing.legacyReference = true;
    auto service = item("org.test.service", "test.service");
    service.kind = ExtensionKind::Service;
    service.builtin = true;
    service.description = "Records and queries workbench activity.";
    auto idle = item("org.test.idle", "test.idle");
    auto language = item("org.test.language", "");
    language.kind = ExtensionKind::Language;
    auto desktop = item("org.test.desktop", "test.desktop");
    desktop.kind = ExtensionKind::Desktop;
    auto builtin = item("org.pluginruntime.desktop", "plugin_runtime.desktop");
    builtin.kind = ExtensionKind::Desktop;
    builtin.builtin = true;
    builtin.desktopServices << "ui.pages" << "ui.commands" << plugin_runtime::desktop::layoutService;

    unsigned activations = 0, predicates = 0, commandsRun = 0;
    auto contribute = [&](Context context, const std::string& label) {
        require(shell.pages()->add(context, {label + ".page", label + " page", "",
            [] { return std::make_unique<QWidget>(); }}).hasValue(), "register page contribution");
        require(shell.pages()->add(context, {label + ".window", label + " window", "",
            [] { return std::make_unique<QWidget>(); }, PagePresentation::Dialog}).hasValue(), "register window contribution");
        auto command = shell.commands()->add(context, {label + ".command", label + " command",
            [&] { ++commandsRun; return completedTask(); },
            [&] { ++predicates; return true; }}).value();
        return command.ready();
    };
    auto runtime = kernel->registerPlugin("test.features", [&](Context context) {
        return contribute(context, ++activations == 1 ? "current" : "candidate");
    }).value();
    auto another = kernel->registerPlugin("test.other", [&](Context context) {
        return contribute(context, "unrelated");
    }).value();
    auto running = kernel->mount(runtime).value();
    auto unrelated = kernel->mount(another).value();
    auto group = kernel->holdPublication().value();
    auto unpublished = kernel->mountHeld(group, runtime).value();
    wait(running.ready());
    wait(unrelated.ready());
    wait(unpublished.ready());
    require(shell.commands()->snapshot().value().size() == 3, "held contribution exists in diagnostics");

    QTemporaryDir temporary;
    const auto filePath = temporary.filePath("preview.pluginpkg");
    QFile file(filePath);
    require(file.open(QIODevice::WriteOnly), "create preview file");
    file.close();
    auto controls = std::make_shared<ExtensionControls>();
    controls->list = [&] {
        return Result<std::vector<ExtensionItem>>::success({plugin, missing, service, idle, language, desktop, builtin});
    };
    controls->preview = [&](const QString& path) {
        require(path == filePath, "selected preview fixture");
        Promise<ExtensionPreview> promise;
        ExtensionPreview preview;
        preview.item = plugin;
        preview.path = path;
        preview.sha256 = "preview-digest";
        promise.resolve(std::move(preview));
        return promise.task();
    };
    controls->apply = [](ExtensionAction, const QString&, const QString&, const QString&) -> Task<void> {
        throw std::runtime_error("inspecting features must not apply changes");
    };
    shell.bindExtensions(controls).value();
    shell.show().value();
    QWidget* home = nullptr;
    for (auto top : QApplication::topLevelWidgets())
        if (auto found = top->findChild<QWidget*>("PluginRuntimeWelcomePage")) home = found;
    require(home, "workbench home");

    auto dialog = openDetails(home, plugin.id);
    const auto activation = widget<ElaToggleSwitch>(dialog, "PluginRuntimeExtensionPrimary");
    require(activation->isEnabled() && activation->getIsToggled(),
            "a host that only supplies Disable can still present an active switch");
    openFeatures(dialog);
    auto defaults = widget<QPlainTextEdit>(dialog, "PluginRuntimeExtensionDefaultConfig");
    auto capabilities = widget<QLabel>(dialog, "PluginRuntimeExtensionCapabilities");
    auto pages = widget<QLabel>(dialog, "PluginRuntimeExtensionFeaturePages");
    auto commands = widget<QLabel>(dialog, "PluginRuntimeExtensionFeatureCommands");
    require(capabilities->isVisible() && capabilities->text() == plugin.description,
            "package capabilities are separate from published features");
    require(defaults->isReadOnly() && defaults->toPlainText().contains(QStringLiteral("\"mode\": \"safe\"")),
            "readable package defaults");
    require(pages->text().contains("current.page") && pages->text().contains("current.window") &&
            !pages->text().contains("candidate.") && !pages->text().contains("unrelated."), "only owned published pages and windows");
    require(commands->text().contains("current.command") && !commands->text().contains("candidate.") &&
            !commands->text().contains("unrelated.") && predicates == 0 && commandsRun == 0,
            "only owned published commands without querying or executing plugin code");
    require(widget<QLabel>(dialog, "PluginRuntimeExtensionContributionVersion")->isVisible(),
            "pending version explains the origin of runtime contributions");
    wait(running.stop());
    plugin.state = QStringLiteral("Disabled in this workspace");
    plugin.actions = {ExtensionAction::Enable};
    widget<QAction>(home->window(), "PluginRuntimeRefreshPlugins")->trigger();
    require(widget<QTextEdit>(dialog, "PluginRuntimeExtensionState")->toPlainText() == plugin.state &&
            !widget<ElaToggleSwitch>(dialog, "PluginRuntimeExtensionPrimary")->getIsToggled() &&
            featureTabs(dialog)->currentIndex() == featureTab(dialog),
            "catalog refresh updates an open detail without changing tabs");
    expect("stopped generation removed from visible features", [&] {
        return !pages->isVisible() && !commands->isVisible() && defaults->isVisible() && capabilities->isVisible();
    });
    group.commit().value();
    expect("newly published generation appears without reopening details", [&] {
        return pages->isVisible() && commands->text().contains("candidate.command");
    });
    dialog->close();

    auto* scope = widget<QToolButton>(home, "PluginRuntimeHomeExtensionCategory");
    scope->setChecked(true);
    dialog = openDetails(home, missing.id);
    require(!featureTabs(dialog)->isTabVisible(featureTab(dialog)), "missing extension has no fabricated features");
    dialog->close();
    scope->setChecked(false);
    dialog = openDetails(home, service.id);
    openFeatures(dialog);
    require(capabilities->isVisible() && capabilities->text() == service.description &&
            !defaults->isVisible() && !pages->isVisible() && !commands->isVisible(),
            "built-in service exposes package capabilities without a workspace instance");
    dialog->close();
    dialog = openDetails(home, idle.id);
    openFeatures(dialog);
    require(capabilities->isVisible() && capabilities->text() == "No extension description provided.",
            "an idle business package has a feature description fallback");
    dialog->close();
    dialog = openDetails(home, language.id);
    openFeatures(dialog);
    require(widget<QLabel>(dialog, "PluginRuntimeExtensionLanguageInfo")->isVisible() && !capabilities->isVisible(),
            "language packages use the translation capability section");
    dialog->close();
    dialog = openDetails(home, desktop.id);
    openFeatures(dialog);
    auto interface = widget<QLabel>(dialog, "PluginRuntimeExtensionDesktopInterface");
    require(interface->text().contains("Provides the Loom workbench desktop"),
            "external desktop shows its workbench role");
    dialog->close();
    dialog = openDetails(home, builtin.id);
    openFeatures(dialog);
    require(interface->text().contains("ui.pages") && interface->text().contains(plugin_runtime::desktop::layoutService),
            "built-in desktop shows provided host services");
    dialog->close();

    QTimer::singleShot(0, [filePath] {
        if (auto picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            picker->selectFile(filePath);
            QMetaObject::invokeMethod(picker, "accept", Qt::QueuedConnection);
        }
    });
    auto* search = widget<QToolButton>(home, "PluginRuntimeOverviewSearch");
    if (search->isChecked()) search->click();
    auto* install = widget<QToolButton>(home, "PluginRuntimeHomeInstallExtension");
    require(install->isVisible() && install->isEnabled(), "install without opening search");
    QTest::mouseClick(install, Qt::LeftButton);
    expect("preview exposes static declarations", [] { return details() && featureTabs(details())->isTabVisible(featureTab(details())); });
    dialog = details();
    openFeatures(dialog);
    require(defaults->isVisible() && !pages->isVisible() && !commands->isVisible(),
            "same-plugin package preview never renders live contributions");
    dialog->close();

    const auto stopped = kernel->close();
    wait(stopped);
    require(stopped.tryResult()->value().quiescent, "feature fixture resources are quiescent");
    wait(shell.close());
    scheduler->close().value();
}
