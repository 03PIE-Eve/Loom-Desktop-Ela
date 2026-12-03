#include "ui_publication_p.hpp"
#include <QStringList>
#include <QToolButton>

namespace {
using namespace presentation_test;

QToolButton* statusEntry(Scene& scene, const QString& text)
{
    for (auto* button : scene.window->findChildren<QToolButton*>("PluginRuntimeStatusPluginEntry"))
        if (button->isVisible() && button->text() == text) return button;
    return nullptr;
}

void statusContributions()
{
    Scene scene;
    scene.window->resize(1240, 760);
    auto facade = scene.shell.statusBar();
    auto group = take(scene.kernel->holdPublication());
    std::shared_ptr<StatusBarItemV1> first, second, discarded;
    std::optional<CommandHandle> firstCommand;
    int firstClicks = 0, secondClicks = 0;
    const auto expect = [&scene](const char* stage, const auto& condition) {
        try {
            until(condition);
        } catch (const std::runtime_error& error) {
            const auto* bar = scene.find<QWidget>("PluginRuntimeStatusBar");
            QStringList values;
            for (auto* button : bar->findChildren<QToolButton*>()) {
                values.push_back(QStringLiteral("%1 = %2 (%3)")
                    .arg(button->objectName(), button->text(), button->isVisible() ? "visible" : "hidden"));
            }
            throw std::runtime_error(std::string(stage) + ": " + error.what() + " / " +
                values.join(QStringLiteral(", ")).toStdString());
        }
    };
    const auto definition = [&](std::string plugin, std::string label, std::shared_ptr<StatusBarItemV1>& item,
                                int& clicks, std::optional<CommandHandle>* command = nullptr) {
        return take(scene.kernel->registerPlugin(std::move(plugin), [&, label = std::move(label), command](Context context) {
            auto action = take(scene.commands->add(context, {"same-command", label, [&clicks] {
                ++clicks;
                return completedTask();
            }, {}}));
            if (command) command->emplace(action);
            auto spec = StatusBarItemSpec{"same-id", label, StatusBarAlignment::Left, 0,
                {label, label, StatusBarIcon::Info, true, "same-command"}};
            item = take(facade->add(context, spec));
            CHECK(!facade->add(context, spec).hasValue());
            return item->ready();
        }));
    };

    auto firstInstance = take(scene.kernel->mountHeld(group, definition("fixture.status.held", "Held status",
        first, firstClicks, &firstCommand)));
    auto secondInstance = take(scene.kernel->mount(definition("fixture.status.active", "Active status",
        second, secondClicks)));
    CHECK(wait(firstInstance.ready(), scene.scheduler)->hasValue());
    CHECK(wait(secondInstance.ready(), scene.scheduler)->hasValue());
    expect("active item appears", [&] { return statusEntry(scene, "Active status"); });
    CHECK(!statusEntry(scene, "Held status"));
    take(first->update({"Published status", {}, StatusBarIcon::None, true, "same-command"}));
    barrier(scene.scheduler);
    CHECK(!statusEntry(scene, "Published status"));
    take(group.commit());
    expect("held item becomes visible after commit", [&] { return statusEntry(scene, "Published status"); });
    statusEntry(scene, "Published status")->click();
    expect("click dispatches same-epoch command", [&] { return firstClicks == 1; });
    CHECK(secondClicks == 0);

    take(first->update({"Published status", {}, StatusBarIcon::None, false, "same-command"}));
    expect("update hides active item", [&] { return !statusEntry(scene, "Published status"); });
    take(first->update({"Published status", {}, StatusBarIcon::None, true, "same-command"}));
    expect("update makes item visible again", [&] { return statusEntry(scene, "Published status"); });
    CHECK(wait(firstCommand->close(), scene.scheduler)->value().quiescent);
    expect("revoked command disables item", [&] { return !statusEntry(scene, "Published status")->isEnabled(); });
    statusEntry(scene, "Published status")->click();
    statusEntry(scene, "Active status")->click();
    expect("another instance keeps its same-named command", [&] { return secondClicks == 1; });
    CHECK(firstClicks == 1);

    auto aborted = take(scene.kernel->holdPublication());
    auto abortedInstance = take(scene.kernel->mountHeld(aborted,
        definition("fixture.status.abort", "Discarded status", discarded, firstClicks)));
    CHECK(wait(abortedInstance.ready(), scene.scheduler)->hasValue());
    take(aborted.abort());
    CHECK(wait(abortedInstance.stop(), scene.scheduler)->value().quiescent);
    CHECK(!discarded->update({"Discarded status"}).hasValue() && !statusEntry(scene, "Discarded status"));

    CHECK(wait(first->close(), scene.scheduler)->value().quiescent);
    expect("explicit close removes the item", [&] { return !statusEntry(scene, "Published status"); });
    CHECK(wait(secondInstance.stop(), scene.scheduler)->value().quiescent);
    expect("owner stop removes the item", [&] { return !statusEntry(scene, "Active status"); });
    CHECK(!second->update({"Closed status"}).hasValue());
    scene.close();
}
}

bool statusContributionsCase(const QString& name)
{
    if (name != "status_contributions") return false;
    statusContributions();
    return true;
}
