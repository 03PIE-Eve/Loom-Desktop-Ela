#include "status_contributions_p.hpp"
#include "services_p.hpp"
#include "workbench_status_p.hpp"
#include <QPointer>
#include <algorithm>
#include <atomic>
#include <map>
#include <tuple>
#include <vector>

namespace plugin_runtime::ui::detail {
namespace {
using StatusKey = std::tuple<InstanceId, Epoch, std::string>;

bool validText(const std::string& value, std::size_t limit)
{
    return value.size() <= limit && value.find('\0') == std::string::npos &&
        QString::fromUtf8(value.data(), static_cast<int>(value.size())).toUtf8().toStdString() == value;
}

bool validValue(const StatusBarItemValue& value)
{
    return validText(value.text, 1024) && validText(value.tooltip, 2048) &&
        value.icon >= StatusBarIcon::None && value.icon <= StatusBarIcon::Error &&
        (!value.commandId || (!value.commandId->empty() && validText(*value.commandId, 256)));
}

ElaIconType::IconName glyph(StatusBarIcon icon)
{
    switch (icon) {
    case StatusBarIcon::Info: return ElaIconType::CircleInfo;
    case StatusBarIcon::Warning: return ElaIconType::TriangleExclamation;
    case StatusBarIcon::Error: return ElaIconType::CircleXmark;
    default: return ElaIconType::None;
    }
}

struct StatusItem final : StatusBarItemV1, std::enable_shared_from_this<StatusItem> {
    std::weak_ptr<StatusContributions> host;
    std::shared_ptr<qt::QtScheduler> scheduler;
    ContextIdentity owner;
    mutable StatusBarItemSpec spec;
    std::uint64_t sequence = 0;
    mutable std::function<Result<void>()> guard;
    mutable std::function<bool()> published;
    mutable std::shared_ptr<ScheduledJob> observation;
    std::optional<EffectToken> effect;
    bool prepared = false;
    mutable bool revoked = false;
    mutable bool watchingClose = false;
    std::atomic_bool deliveryBlocked{false};

    StatusKey key() const { return {owner.instance, owner.epoch, spec.id}; }
    bool presentable() const
    {
        return prepared && !revoked && !deliveryBlocked.load() && spec.value.visible && published && published();
    }
    Result<void> allowed() const;
    Task<void> ready() const override { return effect->ready(); }
    Result<void> update(StatusBarItemValue value) const override;
    Task<CleanupReport> close() const override;
    void revoke() const;
    void watchClose(const Task<CleanupReport>& completion) const;
    Task<void> retire();
    void invoke(const std::string& command);
};
}

struct StatusContributions final : std::enable_shared_from_this<StatusContributions> {
    std::shared_ptr<qt::QtScheduler> scheduler;
    std::weak_ptr<ServicesControl> commands;
    QPointer<WorkbenchStatusBar> bar;
    WindowAccess access;
    std::map<StatusKey, std::shared_ptr<StatusItem>> items;
    std::uint64_t sequence = 0;
    std::size_t closingItems = 0;
    bool open = true;
    bool refreshQueued = false;
    Promise<void> closed;

    Result<void> allowed() const
    {
        if (!scheduler->isCurrentThread())
            return Result<void>::failure(makeError(ErrorCode::WrongThread, "status items require the owner thread"));
        if (!scheduler->isOpen() || !open || !bar)
            return Result<void>::failure(makeError(ErrorCode::ContextClosing, "status bar is closing"));
        return Result<void>::success();
    }

    Result<std::shared_ptr<StatusBarItemV1>> add(const Context& owner, StatusBarItemSpec spec);
    void scheduleRefresh();
    void refresh();
    Task<void> close();
};

Result<void> StatusItem::allowed() const
{
    if (!scheduler->isCurrentThread())
        return Result<void>::failure(makeError(ErrorCode::WrongThread, "status item requires the owner thread"));
    const auto state = host.lock();
    if (!state || revoked || !guard)
        return Result<void>::failure(makeError(ErrorCode::ContextClosing, "status item is closed"));
    const auto access = state->allowed();
    return access.hasValue() ? guard() : access;
}

Result<void> StatusItem::update(StatusBarItemValue value) const
{
    const auto access = allowed();
    if (!access.hasValue()) return access;
    if (!validValue(value))
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "invalid status item value"));
    spec.value = std::move(value);
    if (auto state = host.lock()) state->scheduleRefresh();
    return Result<void>::success();
}

Task<CleanupReport> StatusItem::close() const
{
    if (!scheduler->isCurrentThread()) {
        Promise<CleanupReport> rejected;
        rejected.reject(makeError(ErrorCode::WrongThread, "status item requires the owner thread"));
        return rejected.task();
    }
    revoke();
    const auto completion = effect->close();
    watchClose(completion);
    return completion;
}

void StatusItem::revoke() const
{
    if (revoked) return;
    revoked = true;
    guard = {};
    published = {};
    observation.reset();
    if (auto state = host.lock()) state->scheduleRefresh();
}

void StatusItem::watchClose(const Task<CleanupReport>& completion) const
{
    if (watchingClose) return;
    watchingClose = true;
    const auto weak = weak_from_this();
    plugin_runtime::detail::TaskAccess::observe(completion, [weak](Task<CleanupReport>::Snapshot report) {
        if (!report->hasValue() || !report->value().quiescent) return;
        if (auto record = weak.lock()) {
            if (auto state = record->host.lock()) state->items.erase(record->key());
        }
    });
}

Task<void> StatusItem::retire()
{
    revoke();
    watchClose(effect->close());
    return completedTask();
}

void StatusItem::invoke(const std::string& command)
{
    if (!presentable() || spec.value.commandId != command || !allowed().hasValue()) return;
    if (auto state = host.lock()) {
        if (auto commands = state->commands.lock()) invokeStatusCommand(commands, owner, command);
    }
}

Result<std::shared_ptr<StatusBarItemV1>> StatusContributions::add(const Context& owner, StatusBarItemSpec spec)
{
    using Registration = Result<std::shared_ptr<StatusBarItemV1>>;
    const auto gate = allowed();
    if (!gate.hasValue()) return Registration::failure(gate.error());
    if (spec.id.empty() || spec.name.empty() || !validText(spec.id, 128) || !validText(spec.name, 256) ||
        (spec.alignment != StatusBarAlignment::Left && spec.alignment != StatusBarAlignment::Right) ||
        !validValue(spec.value))
        return Registration::failure(makeError(ErrorCode::InvalidArgument, "invalid status item specification"));
    auto identity = owner.identity();
    if (!identity.hasValue()) return Registration::failure(identity.error());
    auto guard = owner.eventGuard(scheduler);
    if (!guard.hasValue()) return Registration::failure(guard.error());
    auto record = std::make_shared<StatusItem>();
    record->host = weak_from_this();
    record->scheduler = scheduler;
    record->owner = identity.value();
    record->spec = std::move(spec);
    record->guard = std::move(guard).value();
    const auto key = record->key();
    if (items.count(key))
        return Registration::failure(makeError(ErrorCode::ConfigConflict, "duplicate status item"));
    const std::weak_ptr<StatusItem> weak = record;
    auto presentation = owner.presentation(scheduler, {[weak] {
        if (auto item = weak.lock()) {
            if (item->published && item->published()) item->observation.reset();
            if (auto host = item->host.lock()) host->scheduleRefresh();
        }
    }, [weak] {
        if (auto item = weak.lock()) item->deliveryBlocked.store(true);
    }});
    if (!presentation.hasValue()) return Registration::failure(presentation.error());
    record->published = std::move(presentation.value().visible);
    record->observation = std::move(presentation.value().observation);
    record->sequence = ++sequence;
    items.emplace(key, record);
    auto effect = owner.effect([record](EffectSetupContext setup) {
        auto cleanup = setup.addCleanup([record] { return record->retire(); });
        if (!cleanup.hasValue()) return failedTask(cleanup.error());
        record->prepared = true;
        if (auto host = record->host.lock()) host->scheduleRefresh();
        return completedTask();
    }, "ui.statusBar:" + record->spec.id);
    if (!effect.hasValue()) {
        items.erase(key);
        return Registration::failure(effect.error());
    }
    record->effect = effect.value();
    plugin_runtime::detail::TaskAccess::observe(record->ready(), [weak](Task<void>::Snapshot ready) {
        if (!ready->hasValue()) {
            if (auto item = weak.lock()) (void)item->close();
        }
    });
    return Registration::success(std::move(record));
}

void StatusContributions::scheduleRefresh()
{
    if (!open || refreshQueued) return;
    refreshQueued = true;
    const auto weak = weak_from_this();
    if (!scheduler->post({[weak] {
        if (auto state = weak.lock()) {
            state->refreshQueued = false;
            state->refresh();
        }
    }, {}})) refreshQueued = false;
}

void StatusContributions::refresh()
{
    if (!open || !bar) return;
    std::vector<std::shared_ptr<StatusItem>> sorted;
    for (const auto& pair : items) {
        if (pair.second->presentable()) sorted.push_back(pair.second);
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto& left, const auto& right) {
        if (left->spec.priority != right->spec.priority) return left->spec.priority > right->spec.priority;
        return left->sequence < right->sequence;
    });
    std::vector<StatusBarEntry> entries;
    const auto commandService = commands.lock();
    for (const auto& item : sorted) {
        const auto& value = item->spec.value;
        StatusBarEntry entry;
        entry.key = QString::number(item->sequence);
        entry.text = QString::fromStdString(value.text.empty() ? item->spec.name : value.text);
        entry.tooltip = QString::fromStdString(value.tooltip.empty() ? item->spec.name : value.tooltip);
        entry.icon = glyph(value.icon);
        entry.left = item->spec.alignment == StatusBarAlignment::Left;
        entry.enabled = value.commandId && hasStatusCommand(commandService, item->owner, *value.commandId);
        if (value.commandId) entry.actionId = QString::fromStdString(*value.commandId);
        if (entry.enabled) entry.trigger = [weak = std::weak_ptr<StatusItem>(item), command = *value.commandId] {
            if (auto record = weak.lock()) record->invoke(command);
        };
        entries.push_back(std::move(entry));
    }
    const auto view = bar;
    access([view, entries = std::move(entries)]() mutable {
        if (view) view->setPluginEntries(std::move(entries));
    });
}

Task<void> StatusContributions::close()
{
    if (!open) return closed.task();
    open = false;
    const auto pending = items;
    closingItems = pending.size();
    if (closingItems == 0) closed.resolve();
    const auto self = shared_from_this();
    for (const auto& pair : pending) {
        plugin_runtime::detail::TaskAccess::observe(pair.second->close(), [self](Task<CleanupReport>::Snapshot report) {
            if (!report->hasValue() || !report->value().quiescent) {
                auto error = makeError(ErrorCode::CleanupFailed, "status item effect did not quiesce");
                if (report->hasValue()) error.causes = report->value().errors;
                else error.causes.push_back(report->error());
                self->closed.reject(std::move(error));
            }
            if (--self->closingItems == 0) self->closed.resolve();
        });
    }
    return closed.task();
}

std::shared_ptr<StatusContributions> createStatusContributions(std::shared_ptr<qt::QtScheduler> scheduler,
    const std::shared_ptr<ServicesControl>& commands, WorkbenchStatusBar* bar, WindowAccess access)
{
    auto view = std::make_shared<StatusContributions>();
    view->scheduler = std::move(scheduler);
    view->commands = commands;
    view->bar = bar;
    view->access = std::move(access);
    observeStatusCommands(commands, [weak = std::weak_ptr<StatusContributions>(view)] {
        if (auto host = weak.lock()) host->scheduleRefresh();
    });
    return view;
}

std::shared_ptr<StatusBarServiceV1> statusBarService(const std::shared_ptr<StatusContributions>& control)
{
    class Facade final : public StatusBarServiceV1 {
    public:
        explicit Facade(const std::shared_ptr<StatusContributions>& host) : host_(host) {}
        Result<std::shared_ptr<StatusBarItemV1>> add(const Context& owner, StatusBarItemSpec spec) const override
        {
            if (auto host = host_.lock()) return host->add(owner, std::move(spec));
            return Result<std::shared_ptr<StatusBarItemV1>>::failure(
                makeError(ErrorCode::ContextClosing, "status bar host is closed"));
        }
    private:
        std::weak_ptr<StatusContributions> host_;
    };
    return std::make_shared<Facade>(control);
}

Task<void> closeStatusContributions(const std::shared_ptr<StatusContributions>& control)
{
    return control ? control->close() : completedTask();
}
}
