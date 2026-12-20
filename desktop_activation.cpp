/** @file desktop_activation.cpp
 * @brief 在应用线程创建官方桌面，本代清理排空窗口及其贡献。
 */
#include "configuration_p.hpp"
#include "desktop_contract.hpp"
#include "desktop_text.hpp"
#include "ela_shell_p.hpp"
#include "extension_repository.hpp"
#include "workspace_extension_contract.hpp"
#include <QPointer>
#include <QWidget>
#include <optional>
#include <stdexcept>

namespace plugin_runtime::workbench {
namespace {
/** @brief 每次操作单独选择当前管理器，在途异步调用由 Core 的调用租约保护。 */
struct ExtensionSessionAccess {
    std::function<Result<ServiceRef<WorkspaceExtensionSession>>()> find;
    /** @brief 只在当前调用期间借用会话对象。 */
    template<class F> Result<void> withService(F&& callback) const
    {
        const auto ref = find();
        return ref.hasValue() ? ref.value().withService(std::forward<F>(callback)) : Result<void>::failure(ref.error());
    }
    /** @brief 保留异步调用至真实完成，提供者离线时返回失败回执。 */
    template<class F> Task<void> invoke(F&& callback) const
    {
        const auto ref = find();
        return ref.hasValue() ? ref.value().invoke(std::forward<F>(callback)) : failedTask(ref.error());
    }
};

/** @brief 每次激活单独建立窗口及页面，宿主继续持有工作区。 */
class ElaDesktop final : public DesktopView, public desktop::LayoutServiceV1, public std::enable_shared_from_this<ElaDesktop> {
public:
    ElaDesktop(const std::shared_ptr<qt::QtScheduler>& scheduler, const DesktopBootstrap& host, Context owner)
        : shell(ui::detail::createDesktopShell(scheduler, host.preferencesFile, host.translations)),
          scheduler_(scheduler), owner_(std::move(owner)) {}
    Result<void> show() override { return shell.show(); }
    bool isVisible() const override { return shell.isVisible(); }
    Result<void> attach(const Context& owner, desktop::Window window) override
    {
        return shell.attachLayout(owner, std::move(window));
    }
    Result<void> invoke(const Context& owner, desktop::Action action) override
    {
        return shell.invokeLayoutAction(owner, action);
    }
    Result<void> cancelCloseRequest() override { return shell.cancelCloseRequest(); }
    Result<void> onCloseRequested(std::function<void()> callback) override
    { return shell.onCloseRequested(std::move(callback)); }
    Result<void> refresh() override { return shell.management()->refresh(); }
    std::shared_ptr<ui::DiagnosticsService> diagnostics() const override { return shell.diagnostics(); }
    std::shared_ptr<ui::UiPagesService> pages() const override { return shell.pages(); }
    std::shared_ptr<ui::OutputService> output() const override { return shell.output(); }
    Result<void> showOutputEvent(std::uint64_t sequence, QWidget* origin) override
    { return shell.showOutputEvent(sequence, origin); }

    /** @brief 避免将宿主已接受的配置误当作编辑器中的未应用草稿。 */
    Result<void> checkDetach() const override
    {
        if (!ui::canDetachConfiguration(configurationWidget_))
            return Result<void>::failure(makeError(ErrorCode::ConfigConflict,
                plugin_runtime::desktopText("configuration.detachBlocked").toStdString()));
        return Result<void>::success();
    }

    /** @brief 写入器停止时撤销归档观察，输出服务继续接受内存记录。 */
    Result<void> setArchive(const ui::detail::DesktopArchiveHandle& archive) override
    {
        return archive ? ui::detail::attachDesktopArchive(shell, archive) : shell.detachArchive();
    }

    Result<void> bindWorkspace(const std::shared_ptr<Kernel>& kernel,
        const std::shared_ptr<loader::ConfigurationSession>& session, std::string initial,
        std::vector<RuntimeId> protectedRuntimes) override
    {
        session_ = session;
        initial_ = std::move(initial);
        management_ = ui::createConfigurationManagement(session, scheduler_);
        auto attached = shell.management()->attach(kernel);
        if (!attached.hasValue()) return attached;
        auto configured = shell.management()->attachConfiguration(management_, std::move(protectedRuntimes));
        if (!configured.hasValue()) return configured;
        auto modules = shell.onModulesRequested([this] { return shell.showManagement(); });
        if (!modules.hasValue()) return modules;
        return shell.onConfigurationRequested([this] { return openConfiguration(); });
    }

    Result<void> openConfiguration()
    {
        if (configuration_) {
            if (configuration_->ready().isReady()) return configuration_->navigate();
            return Result<void>::success();
        }
        auto page = shell.pages()->add(owner_, {"configuration", plugin_runtime::desktopText("desktop.workspaceConfiguration").toStdString(), {}, [this] {
            auto widget = ui::createConfigurationPage(session_, initial_);
            configurationWidget_ = widget.get();
            ui::bindConfigurationFeedback(widget.get(),
                [this](std::string message, ui::OutputLevel level, ui::OutputDiagnostic diagnostic) {
                    auto event = shell.writeOutput(std::move(message), level, std::move(diagnostic));
                    return event.hasValue() ? event.value() : std::uint64_t{};
                }, [this](std::uint64_t event, QWidget* origin) { (void)shell.showOutputEvent(event, origin); });
            return widget;
        }, ui::PagePresentation::Dialog});
        if (!page.hasValue()) return Result<void>::failure(page.error());
        configuration_ = std::move(page).value();
        configuration_->ready().thenOn(scheduler_, [weak = weak_from_this()](const Result<void>& result) {
            if (auto desktop = weak.lock()) {
                const auto opened = result.hasValue() ? desktop->configuration_->navigate() : result;
                if (!opened.hasValue()) {
                    if (!result.hasValue()) desktop->configuration_.reset();
                    (void)desktop->shell.writeOutput(opened.error().message, ui::OutputLevel::Error);
                }
            }
        });
        return Result<void>::success();
    }

    ui::ElaShell shell;
private:
    std::shared_ptr<qt::QtScheduler> scheduler_;
    Context owner_;
    std::shared_ptr<loader::ConfigurationSession> session_;
    std::string initial_;
    std::shared_ptr<ui::IConfigurationManagement> management_;
    QPointer<QWidget> configurationWidget_;
    std::optional<ui::PageHandle> configuration_;
};
}

Task<void> activateDesktop(Context context)
{
    auto schedulerRef = context.consume<std::shared_ptr<qt::QtScheduler>>({schedulerService});
    if (!schedulerRef.hasValue()) return failedTask(schedulerRef.error());
    std::shared_ptr<qt::QtScheduler> scheduler;
    auto read = schedulerRef.value().withService([&](auto& shared) { scheduler = shared; });
    if (!read.hasValue()) return failedTask(read.error());
    auto bootstrap = context.consume<DesktopBootstrap>({desktopBootstrapKey});
    if (!bootstrap.hasValue()) return failedTask(bootstrap.error());
    ExtensionControlsHandle extensions;
    ExtensionSessionAccess ref;
    ui::detail::DesktopArchiveHandle archive;
    auto access = bootstrap.value().withService([&](const DesktopBootstrap& host) {
        extensions = host.extensions;
        ref.find = host.extensionSession;
        archive = host.archive.lock();
    });
    if (!access.hasValue()) return failedTask(access.error());
    std::function<Task<qint64>(QString)> repositoryStars;
    ui::detail::PlatformUpdateAccess platformUpdate;
    ui::detail::SuiteAccess suites;
    ui::detail::GitHubAccountAccess gitHubAccount;
    if (ref.find) {
        {
            const auto visit = [ref](const auto& operation) {
                return ref.withService([&](auto& service) {
                    if (auto* provider = dynamic_cast<GitHubAccountService*>(&service)) operation(*provider);
                });
            };
            const auto perform = [](const auto& visitProvider, auto operation) {
                std::optional<Result<void>> result;
                const auto called = visitProvider([&](auto& service) { result.emplace((service.*operation)()); });
                if (!called.hasValue()) return called;
                return result ? std::move(*result) : Result<void>::failure(makeError(ErrorCode::DependencyMissing,
                    plugin_runtime::desktopText("githubAccount.unavailable").toStdString()));
            };
            gitHubAccount.status = [visit] {
                GitHubAccountStatus status;
                (void)visit([&](GitHubAccountService& service) { status = service.gitHubAccountStatus(); });
                return status;
            };
            gitHubAccount.disconnect = [visit, perform] { return perform(visit, &GitHubAccountService::disconnectGitHub); };
            gitHubAccount.cancel = [visit] {
                (void)visit([](GitHubAccountService& service) { service.cancelGitHubLogin(); });
            };
            if (extensions) gitHubAccount.observe = extensions->observe;
            {
                const auto visitSelection = [visit](const auto& operation) {
                    return visit([&](GitHubAccountService& service) {
                        if (auto* provider = dynamic_cast<GitHubAccountServiceV2*>(&service)) operation(*provider);
                    });
                };
                gitHubAccount.profile = [visitSelection] {
                    GitHubAccountProfile profile;
                    (void)visitSelection([&](GitHubAccountServiceV2& service) { profile = service.gitHubAccountProfile(); });
                    return profile;
                };
                gitHubAccount.begin = [visitSelection, perform] {
                    return perform(visitSelection, &GitHubAccountServiceV2::beginGitHubAccountSelection);
                };
                gitHubAccount.confirm = [visitSelection, perform] {
                    return perform(visitSelection, &GitHubAccountServiceV2::confirmGitHubAccount);
                };
            }
        }
        {
            platformUpdate.status = [ref] {
                PlatformUpdateStatus status;
                (void)ref.withService([&](auto& service) {
                    if (auto* provider = dynamic_cast<PlatformUpdateService*>(&service)) status = provider->platformUpdateStatus();
                });
                return status;
            };
            platformUpdate.check = [ref] {
                return ref.invoke([](auto& service) {
                    if (auto* provider = dynamic_cast<PlatformUpdateService*>(&service)) return provider->checkPlatformUpdates();
                    return failedTask(makeError(ErrorCode::DependencyMissing, "Platform release discovery unavailable"));
                });
            };
        }
        suites.review = [ref](const SuiteRequest& request) {
            using Output = Result<SuiteReview>;
            std::optional<Output> result;
            const auto called = ref.withService([&](auto& service) {
                if (auto* provider = dynamic_cast<SuiteService*>(&service)) result.emplace(provider->reviewSuite(request));
            });
            if (!called.hasValue()) return Output::failure(called.error());
            if (result) return std::move(*result);
            return Output::failure(makeError(ErrorCode::DependencyMissing, "Suite review is unavailable."));
        };
        suites.apply = [ref](SuiteRequest request, QString fingerprint, std::shared_ptr<SuiteProgress> progress) {
            return ref.invoke([request = std::move(request), fingerprint = std::move(fingerprint), progress = std::move(progress)]
                              (auto& service) {
                if (auto* provider = dynamic_cast<SuiteService*>(&service))
                    return provider->applySuite(request, fingerprint, progress);
                return failedTask(makeError(ErrorCode::DependencyMissing, "Suite review is unavailable."));
            });
        };
        repositoryStars = [ref, scheduler](QString id) {
            Promise<qint64> count;
            const auto lookup = ref.invoke([id = std::move(id), count, scheduler](auto& service) {
                auto* repository = dynamic_cast<ExtensionRepositoryService*>(&service);
                if (!repository) return failedTask(makeError(ErrorCode::DependencyMissing, "GitHub statistics unavailable"));
                return repository->repositoryStars(id).thenOn(scheduler, [count](const Result<qint64>& reply) {
                    if (reply.hasValue()) count.resolve(reply.value());
                    else count.reject(reply.error());
                });
            });
            lookup.thenOn(scheduler, [count](const Result<void>& reply) {
                if (!reply.hasValue()) count.reject(reply.error());
            });
            return count.task();
        };
    }
    Task<void> result = completedTask();
    auto activated = bootstrap.value().withService([&](DesktopBootstrap& host) {
        auto desktop = std::make_shared<ElaDesktop>(scheduler, host, context);
        auto cleanup = context.onCleanup([desktop, scheduler](CleanupContext) {
            auto closed = desktop->shell.close();
            // Keep the owner alive through the last deferred QWidget deletion.
            closed.thenOn(scheduler, [desktop](const Result<void>&) {});
            return closed;
        });
        if (!cleanup.hasValue()) {
            // Activation failed before ownership transferred to the core's cleanup scope.
            Promise<void> rejected;
            desktop->shell.close().thenOn(scheduler, [desktop, rejected, error = cleanup.error()](const Result<void>& closed) {
                rejected.reject(closed.hasValue() ? error : closed.error());
            });
            result = rejected.task();
            return;
        }
        if (archive) {
            auto attached = ui::detail::attachDesktopArchive(desktop->shell, archive);
            if (!attached.hasValue())
                (void)desktop->shell.writeOutput(attached.error().message, ui::OutputLevel::Warning);
        }
        // The core commits the declared output set only after successful activation.
        const auto publish = [&](const char* key, const auto& service) {
            auto provided = context.provide({key}, service);
            if (!provided.hasValue()) result = failedTask(provided.error());
            return provided.hasValue();
        };
        if (publish(pagesService, desktop->shell.pages()) &&
            publish(startPageService, desktop->shell.startPage()) &&
            publish(commandsService, desktop->shell.commands()) &&
            publish(statusBarService, desktop->shell.statusBar()) &&
            publish(outputService, desktop->shell.output()) &&
            publish(notificationsService, desktop->shell.notifications()) &&
            publish(plugin_runtime::desktop::layoutService, std::static_pointer_cast<plugin_runtime::desktop::LayoutServiceV1>(desktop))) {
            auto bound = extensions ? desktop->shell.bindExtensions(extensions, std::move(repositoryStars),
                std::move(platformUpdate), std::move(gitHubAccount), std::move(suites)) : Result<void>::success();
            if (!bound.hasValue())
                result = failedTask(bound.error());
            else
                host.window = desktop;
        }
    });
    return activated.hasValue() ? result : failedTask(activated.error());
}
}
