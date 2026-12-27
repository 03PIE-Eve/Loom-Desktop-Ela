/** @file extension_online.cpp
 * @brief 模拟宿主回执，验证在线安装、换版确认和进度展示。
 */
#include "ela_shell_p.hpp"
#include "app_actions.hpp"
#include "extension_catalog_p.hpp"
#include "desktop_text.hpp"
#include "platform_update_access_p.hpp"
#include <plugin_runtime/ui/extensions.hpp>
#include <ElaInteractiveCard.h>
#include <ElaPushButton.h>
#include <ElaTheme.h>
#include <ElaWindow.h>
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QJsonArray>
#include <QJsonObject>
#include <QMenu>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStyleOption>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QToolButton>
#include <QTimer>
#include <algorithm>
#include <array>
#include <functional>
#include <stdexcept>
using namespace plugin_runtime;
using namespace plugin_runtime::ui;
namespace {
void need(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void until(const char* message, const std::function<bool()>& condition) {
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 4000) QTest::qWait(5);
    need(condition(), message);
}
template<typename T> T* child(QWidget* root, const char* name) {
    auto result = root->findChild<T*>(name);
    need(result != nullptr, name);
    return result;
}
QWidget* top(const char* name) {
    for (auto widget : QApplication::topLevelWidgets())
        if (widget->objectName() == name && widget->isVisible()) return widget;
    return nullptr;
}
QDialog* dialog(const char* name) {
    return qobject_cast<QDialog*>(top(name));
}
void clickHomeTarget(QWidget* target, const QPoint& position)
{
    auto window = target->window();
    window->activateWindow();
    if (auto scroll = child<QWidget>(window, "PluginRuntimeWelcomePage")->findChild<QScrollArea*>())
        scroll->ensureWidgetVisible(target);
    until("home target is visible for native mouse input", [&] {
        return window->isActiveWindow() && target->visibleRegion().contains(position);
    });
    QTest::mouseClick(window->windowHandle(), Qt::LeftButton, Qt::NoModifier, target->mapTo(window, position));
    until("native home click opens extension details", [] { return top("PluginRuntimeExtensionDialog") != nullptr; });
}
void checkProgressLabel(QProgressBar* progress)
{
    need(progress->isTextVisible() && progress->format() == "Updating" && progress->accessibleName() == "Updating",
         "the busy package action keeps a non-numeric caption");
    const auto withLabel = progress->grab().toImage();
    progress->setTextVisible(false);
    const auto background = progress->grab().toImage();
    progress->setTextVisible(true);
    const auto center = withLabel.rect().adjusted(withLabel.width() / 4, withLabel.height() / 4,
                                                  -withLabel.width() / 4, -withLabel.height() / 4);
    need(!withLabel.isNull() && withLabel.size() == background.size() &&
         withLabel.copy(center) != background.copy(center),
         qPrintable(QStringLiteral("%1 paints its centered label (range %2..%3, text '%4', %5x%6)")
                        .arg(progress->objectName()).arg(progress->minimum()).arg(progress->maximum())
                        .arg(progress->text()).arg(withLabel.width()).arg(withLabel.height())));
}
void runOnlineFlows()
{
    auto scheduler = std::make_shared<qt::QtScheduler>();
    ElaShell shell(scheduler);
    auto controls = std::make_shared<ExtensionControls>();
    ExtensionItem item;
    item.id = "com.example.plugin";
    item.pluginId = "example.plugin";
    item.name = "Test plugin";
    item.version = "1.0.0";
    item.packageHash = "installed";
    item.actions = {ExtensionAction::Install, ExtensionAction::Uninstall};
    bool available = false, findCandidate = true;
    int installed = 0, restarted = 0, platformInstalled = 0, platformDownloads = 0, downloads = 0, checks = 0, platformChecks = 0;
    std::function<void()> notify;
    Promise<ExtensionPreview> pluginDownload;
    Promise<void> pluginInstall;
    Promise<void> platformDownload;
    Promise<void> updateCheck;
    Promise<void> platformCheck;
    ExtensionCancellation cancelPlugin, cancelPlatform;
    ExtensionProgress reportPluginProgress;
    ExtensionProgress reportPlatformProgress;
    ExtensionRelease release{"https://github.com/example/plugin", "2.0.0", "plugin.pluginpkg", "test-sha", {}, item.id, 17, 100};
    ExtensionRelease platformRelease{"https://github.com/example/workbench", "3.0.0", "plugin_runtime.exe", QString(64, 'a'), {}, {}, 18, 100};
    plugin_runtime::workbench::PlatformUpdateStatus platformStatus;
    platformStatus.currentVersion = "2.4.0";
    platformStatus.currentMarkdown = "## Loom 2.4.0\n\nCurrent platform changes.";
    platformStatus.supported = true;
    ExtensionRelease manual = release;
    manual.moduleId.clear();
    controls->list = [&] { return Result<std::vector<ExtensionItem>>::success({item}); };
    controls->observe = [&](auto observer) {
        notify = std::move(observer);
        return std::make_shared<int>(1);
    };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected local preview"); };
    controls->apply = [&](ExtensionAction action, const QString& id, const QString& path, const QString& digest) {
        need(action == ExtensionAction::Restart && id == item.id && path.isEmpty() && digest.isEmpty(),
             "restart uses the pending extension's host action");
        ++restarted;
        return completedTask();
    };
    controls->checkUpdates = [&] {
        ++checks;
        available = findCandidate;
        item.update = available ? std::optional{ExtensionUpdate{release.version}} : std::nullopt;
        notify();
        return updateCheck.task();
    };
    controls->availableUpdate = [&](const QString& id) -> std::optional<ExtensionRelease> {
        if (!available) return {};
        if (id == item.id && item.update) return release;
        return {};
    };
    controls->findGitHub = [&](const QString& repository) {
        need(repository == manual.repository, "GitHub chooser preserves repository");
        auto other = manual;
        other.name = "alternate.pluginpkg";
        Promise<std::vector<ExtensionRelease>> found;
        found.resolve({other, manual});
        return found.task();
    };
    controls->previewGitHub = [&](auto selected, auto cancel, auto progress) {
        const bool isUpdate = !selected.moduleId.isEmpty();
        need(selected.name == release.name && (!isUpdate || selected.moduleId == item.id), "GitHub selected package");
        if (isUpdate) need(selected.sha256 == release.sha256, "retry uses the current release candidate");
        cancelPlugin = std::move(cancel);
        reportPluginProgress = progress;
        ++downloads;
        if (isUpdate) {
            item.update = ExtensionUpdate{selected.version, 45, 100, true};
            notify();
        }
        progress(45, 100);
        return pluginDownload.task();
    };
    controls->installReviewed = [&](const ExtensionPreview& selection) {
        need(selection.sourceRepository == release.repository && selection.sourceRepositoryId == release.repositoryId &&
             selection.sha256 == release.sha256 && selection.installedHash == item.packageHash && selection.download,
             "GitHub installation preserves trusted source and preview lease");
        ++installed;
        return pluginInstall.task();
    };
    controls->preparePlatformUpdate = [&](auto cancel, auto progress) {
        ++platformDownloads;
        cancelPlatform = std::move(cancel);
        reportPlatformProgress = std::move(progress);
        return platformDownload.task();
    };
    controls->installPlatformUpdate = [&] {
        ++platformInstalled;
        return Result<void>::success();
    };
    shell.bindExtensions(controls, {}, {
        [&] { return platformStatus; },
        [&] {
            ++platformChecks;
            platformStatus.checking = true;
            notify();
            return platformCheck.task();
        }}).value();
    shell.show().value();
    ElaWindow* window = nullptr;
    until("main window", [&] {
        for (auto widget : QApplication::topLevelWidgets())
            if (widget->isVisible() && qobject_cast<ElaWindow*>(widget)) window = qobject_cast<ElaWindow*>(widget);
        return window != nullptr;
    });
    const auto installCard = child<QWidget>(window, "PluginRuntimeHomeInstallCard");
    const auto fileInstall = child<QToolButton>(installCard, "PluginRuntimeHomeInstallFromFile");
    const auto githubInstall = child<QToolButton>(installCard, "PluginRuntimeHomeInstallFromGitHub");
    need(fileInstall->accessibleName() == QStringLiteral("Install Extension from File…") &&
         githubInstall->accessibleName() == QStringLiteral("Install Extension from GitHub…") &&
         fileInstall->toolTip() == fileInstall->accessibleName() && githubInstall->toolTip() == githubInstall->accessibleName() &&
         fileInstall->isEnabled() && githubInstall->isEnabled(), "install controls name their own available sources");
    auto brand = child<QToolButton>(window, "PluginRuntimePlatformUpdate");
    auto knot = child<QProgressBar>(window, "PluginRuntimePlatformUpdateProgress");
    auto dot = child<QWidget>(brand, "PluginRuntimePlatformUpdateDot");
    auto platformReview = child<QAction>(window, "PluginRuntimeInstallPlatformUpdate");
    const auto brandPosition = [&] { return brand->mapTo(window, brand->rect().center()); };
    const auto initialPosition = brandPosition();
    const auto initialIcon = brand->icon().cacheKey();
    need(brand->isVisible() && !brand->isEnabled() && !knot->isVisible() && !dot->isVisible(),
         "the stable logo is idle before a release");
    const auto checkAction = child<QAction>(window, "PluginRuntimeCheckUpdates");
    const auto magnifier = child<QToolButton>(window, "PluginRuntimeOverviewSearch");
    const auto refresh = child<QToolButton>(window, "PluginRuntimeHomeCheckUpdates");
    const auto search = child<QLineEdit>(window, "PluginRuntimeHomeExtensionSearch");
    const auto install = child<QToolButton>(window, "PluginRuntimeHomeInstallExtension");
    need(magnifier->isVisible() && !search->isVisible() && install->isVisible() && refresh->isVisible(),
         "install and refresh start visible with the field collapsed");
    const auto refreshAngle = [refresh] { return refresh->property("ElaIconRotate").toInt(); };
    need(refresh->isVisible() && refresh->isEnabled() && refresh->accessibleName() == checkAction->text(),
         "extension toolbar exposes the update check");
    window->setProperty("PluginRuntimeReducedMotion", false);
    refresh->click();
    need(checks == 1 && platformChecks == 0 && !refresh->isEnabled() && !checkAction->isEnabled(), "plugin check locks both plugin entries only");
    until("refresh icon rotates while the plugin check is pending", [&] { return refreshAngle() != 0; });
    magnifier->click();
    until("search opens alongside the pending check", [&] { return search->isVisible() && search->width() > 90; });
    magnifier->click();
    until("only the search field closes", [&] { return !search->isVisible(); });
    need(install->isVisible() && refresh->isVisible() && !refresh->isEnabled(), "pending check survives search");
    until("refresh still rotates with search collapsed", [&] { return refreshAngle() != 0; });
    refresh->click();
    checkAction->trigger();
    need(checks == 1, "busy toolbar does not repeat the check");
    window->setProperty("PluginRuntimeReducedMotion", true);
    QTest::qWait(50);
    need(refreshAngle() == 0 && !refresh->isEnabled(), "reduced motion holds the icon steady during checking");
    window->setProperty("PluginRuntimeReducedMotion", false);
    until("refresh icon resumes when animations are enabled", [&] { return refreshAngle() != 0; });
    refresh->hide();
    need(refreshAngle() == 0 && !refresh->isEnabled(), "a hidden toolbar stops spinning during the same check");
    refresh->show();
    until("visible toolbar reflects the pending plugin check", [&] { return refreshAngle() != 0; });
    updateCheck.resolve();
    until("both plugin entries recover after checking", [&] { return refresh->isEnabled() && checkAction->isEnabled(); });
    need(refreshAngle() == 0, "a finished check resets the refresh icon");
    auto* feedback = child<QLabel>(window, "PluginRuntimeStatusFeedback");
    need(feedback->isVisible() && feedback->text() == QStringLiteral("Available extension updates: 1."),
         "completed check tells the user when an extension update is available");
    need(!dialog("PluginRuntimePlatformUpdateDialog") && !knot->isVisible() && !dot->isVisible(),
         "plugin refresh does not present a platform update");

    child<QAction>(window, "PluginRuntimeOpenAbout")->trigger();
    until("About opens as a window", [&] { return dialog("PluginRuntimeAboutDialog") != nullptr; });
    auto about = dialog("PluginRuntimeAboutDialog");
    auto aboutTabs = child<QTabWidget>(about, "PluginRuntimeAboutTabs");
    aboutTabs->setCurrentIndex(1);
    need(child<QTextBrowser>(about, "PluginRuntimeAboutChangelog")->toPlainText().contains("Current platform changes."),
         "About loads the installed platform's versioned changelog");
    aboutTabs->setCurrentIndex(0);
    auto checkPlatform = child<QPushButton>(about, "PluginRuntimeAboutCheckForUpdates");
    checkPlatform->click();
    need(platformChecks == 1 && checks == 1 && !checkPlatform->isEnabled() && refreshAngle() == 0,
         "About checks the platform alone");
    platformStatus.checking = false;
    platformStatus.checked = true;
    platformStatus.candidate = platformRelease;
    platformStatus.candidateMarkdown = "## Loom 3.0.0\n\nNew **workspace controls**.";
    notify();
    platformCheck.resolve();
    until("the same logo presents the available platform update", [&] { return brand->isEnabled() && dot->isVisible(); });
    need(!knot->isVisible() && brandPosition() == initialPosition && brand->icon().cacheKey() == initialIcon,
         "ready state only adds a dot to the same logo geometry and artwork");
    need(dot->geometry().left() > brand->rect().center().x() && dot->geometry().bottom() < brand->rect().center().y() &&
         brand->rect().contains(dot->geometry()), "the dot stays in the upper-right of the logo control");
    const auto previousTheme = eTheme->getThemeMode();
    for (const auto theme : {ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(theme);
        const auto red = eTheme->getThemeColor(theme, ElaThemeType::StatusDanger);
        const auto appearance = dot->grab().toImage();
        need(appearance.pixelColor(appearance.rect().center()) == red &&
             appearance.pixelColor(appearance.rect().topLeft()) != red && brandPosition() == initialPosition,
             "the stable logo shows a solid round red dot in both themes");
    }
    eTheme->setThemeMode(previousTheme);
    child<QPushButton>(about, "PluginRuntimeAboutReviewUpdate")->click();
    until("About opens the shared release review", [&] { return dialog("PluginRuntimePlatformUpdateDialog") != nullptr; });
    auto notes = child<QTextBrowser>(dialog("PluginRuntimePlatformUpdateDialog"), "PluginRuntimePlatformReleaseNotes");
    need(notes->toPlainText().contains("New workspace controls.") && platformDownloads == 0,
         "markdown release notes precede any installer download");
    dialog("PluginRuntimePlatformUpdateDialog")->reject();
    until("declining keeps the same candidate ready", [&] {
        return brand->isEnabled() && dot->isVisible() && !knot->isVisible() && platformDownloads == 0;
    });
    about->reject();

    updateCheck = Promise<void>();
    checkAction->trigger();
    until("a menu check drives the same refresh icon", [&] { return refreshAngle() != 0; });
    updateCheck.reject(makeError(ErrorCode::ConfigIo, "check failed"));
    until("a failed check restores both plugin entries", [&] { return refresh->isEnabled() && checkAction->isEnabled(); });
    need(refreshAngle() == 0 && feedback->isVisible() &&
         feedback->text() == QStringLiteral("Could not check extension updates: check failed"),
         "failed checks restore controls and show the underlying reason");

    findCandidate = false;
    updateCheck = Promise<void>();
    checkAction->trigger();
    updateCheck.resolve();
    until("a check without updates reports its outcome", [&] {
        return feedback->isVisible() && feedback->text() == QStringLiteral("No extension updates found from configured sources.");
    });
    available = true;
    item.update = ExtensionUpdate{release.version};
    notify();

    brand->click();
    until("logo opens the shared release review", [&] { return dialog("PluginRuntimePlatformUpdateDialog") != nullptr; });
    platformStatus.candidate->sha256 = QString(64, 'b');
    notify();
    dialog("PluginRuntimePlatformUpdateDialog")->accept();
    need(platformDownloads == 0 && brand->isEnabled() && dot->isVisible() && !knot->isVisible(),
         "a replaced artifact needs a new review even when the version is the same");
    if (auto message = dialog("PluginRuntimePlatformUpdateDialog")) message->accept();

    const auto confirmPlatform = [&] {
        brand->click();
        until("platform confirmation", [&] { return dialog("PluginRuntimePlatformUpdateDialog") != nullptr; });
        dialog("PluginRuntimePlatformUpdateDialog")->accept();
    };
    confirmPlatform();
    need(knot->size() == brand->iconSize() && !knot->size().isEmpty(),
         "the progress outline occupies exactly the idle logo area");
    need(platformDownloads == 1 && knot->isVisible() && knot->maximum() == 0 && !dot->isVisible() &&
         knot->mapTo(window, knot->rect().center()) == initialPosition && brandPosition() == initialPosition,
         "the centered download knot is immediately visible while waiting for progress");
    for (int percent = 1; percent <= 63; ++percent) {
        reportPlatformProgress(percent * 128, 12800);
        need(knot->value() == percent && knot->maximum() == 100, "each real percentage reaches the centered knot");
    }
    const auto activateWhileBusy = [&] {
        need(!brand->isEnabled() && !platformReview->isEnabled(), "the update review entries are disabled while updating");
        QTest::mouseClick(brand, Qt::LeftButton);
        need(QMetaObject::invokeMethod(platformReview, "triggered", Qt::DirectConnection, Q_ARG(bool, true)),
             "a stale platform update command can reach the controller directly");
        need(!dialog("PluginRuntimePlatformUpdateDialog") && platformDownloads == 1, "clicks cannot reopen a review while updating");
    };
    activateWhileBusy();
    child<QAction>(window, "PluginRuntimeOpenAbout")->trigger();
    until("About can show the in-progress status", [&] { return dialog("PluginRuntimeAboutDialog") != nullptr; });
    auto aboutReview = child<QPushButton>(about, "PluginRuntimeAboutReviewUpdate");
    need(!aboutReview->isEnabled() && !checkPlatform->isEnabled(), "About cannot check or review again while downloading");
    aboutReview->click();
    about->reject();
    reportPlatformProgress(84, 100);
    need(cancelPlatform && !cancelPlatform() && knot->value() == 84 && !dialog("PluginRuntimePlatformUpdateDialog"),
         "repeated activation neither cancels the verified download nor interrupts progress");
    reportPlatformProgress(100, 100);
    need(knot->isVisible() && knot->value() == 99, "the last byte leaves progress at 99 until verification finishes");
    need(platformInstalled == 0, "platform install waits for verified download");
    platformDownload.resolve();
    until("accepted platform update handed off", [&] { return platformInstalled == 1 && !brand->isEnabled(); });
    activateWhileBusy();
    need(knot->isVisible() && knot->value() == 100 && !dot->isVisible() &&
         knot->size() == brand->iconSize() && knot->mapTo(window, knot->rect().center()) == initialPosition,
         "the fully downloaded update remains busy until handoff, without another confirmation");
    shell.cancelCloseRequest().value();
    need(brand->isEnabled() && dot->isVisible() && !knot->isVisible(),
         "recoverable close failure restores the platform update action");
    platformDownload = Promise<void>();
    confirmPlatform();
    need(knot->isVisible() && platformDownloads == 2, "retry can prepare the platform update after close cancellation");
    platformDownload.resolve();
    until("retry can hand off the prepared update again", [&] { return platformInstalled == 2; });

    QWidget* card = nullptr;
    until("extension card", [&] {
        for (auto candidate : window->findChildren<QWidget*>("PluginRuntimeAppIcon"))
            if (candidate->property("PluginRuntimeExtensionId") == item.id) card = candidate;
        return card != nullptr && card->isVisible();
    });
    const auto update = appAction(card, ExtensionAction::Update);
    const auto changelogDot = child<QWidget>(card, "PluginRuntimePluginChangelogDot");
    need(update && update->text() == "Update 2.0.0" && card->accessibleDescription().contains(update->text()),
         "update version appears on the icon and in its menu");
    const auto openDetails = [card] { clickHomeTarget(card, QPoint(3, 3)); };
    openDetails();
    const auto details = top("PluginRuntimeExtensionDialog");
    need(details != nullptr, "card opens extension details");
    const auto detailButton = child<QPushButton>(details, "PluginRuntimeExtensionPackage");
    const auto confirm = child<QPushButton>(details, "PluginRuntimeExtensionConfirm");
    const auto sections = child<QTabWidget>(details, "PluginRuntimeExtensionTabs");
    const auto changelog = child<QTextBrowser>(details, "PluginRuntimeExtensionChangelog");
    detailButton->click();
    need(downloads == 1 && cancelPlugin && !cancelPlugin(), "plugin update starts in separate details");
    const auto detailProgress = child<QProgressBar>(details, "PluginRuntimeExtensionPackageProgress");
    const auto progressOnIcon = [card](const QString& value) {
        return card->isVisible() && card->accessibleDescription().endsWith(value);
    };
    until("details update starts progress on the app", [&] { return progressOnIcon("45%"); });
    {
        const auto progress = detailProgress;
        QStyleOptionProgressBar option;
        option.initFrom(progress);
        option.state |= QStyle::State_Horizontal;
        const auto track = progress->style()->subElementRect(QStyle::SE_ProgressBarGroove, &option, progress);
        need(progress->isVisible() && progress->text() == "Updating" &&
             progress->value() == 45 && track.height() >= progress->height() - 4,
             "progress fills the button in details");
        until("accent reaches the upper part of the button", [&] {
            const auto image = progress->grab().toImage();
            return !image.isNull() && image.pixelColor(image.width() / 5, image.height() / 5) ==
                eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal);
        });
        checkProgressLabel(progress);
    }
    need(!appAction(card, ExtensionAction::Update) && !detailButton->isEnabled(), "downloading disables update");
    reportPluginProgress(45, 0);
    until("both views show progress with an unknown download size", [&] {
        return progressOnIcon(QStringLiteral("…")) && detailProgress->maximum() == 0;
    });
    checkProgressLabel(detailProgress);
    dialog("PluginRuntimeExtensionDialog")->reject();
    need(!top("PluginRuntimeExtensionDialog") && !cancelPlugin(), "closing details leaves download active");
    reportPluginProgress(72, 100);
    until("app keeps tracking progress while details are closed", [&] { return progressOnIcon("72%"); });
    openDetails();
    need(detailProgress->isVisible() && detailProgress->value() == 72 &&
         detailProgress->property("ElaProgressSurfaceValue").toReal() == 72 && downloads == 1 && !cancelPlugin(),
         "reopened details shows current progress without another download");
    dialog("PluginRuntimeExtensionDialog")->reject();
    item.update->downloading = false;
    notify();
    const auto nextVersion = [&](const QString& notes) {
        auto candidate = item;
        candidate.version = release.version;
        candidate.packageHash = release.sha256;
        candidate.repository = release.repository;
        candidate.changelog = notes;
        candidate.update.reset();
        return candidate;
    };
    const auto finishDownload = [&](const ExtensionItem& candidate) {
        pluginDownload.resolve({candidate, "extension.pluginpkg", release.sha256, item.version, item.packageHash,
                                release.repository, release.repositoryId, std::make_shared<int>(1)});
    };
    finishDownload(nextVersion({}));
    until("verified download installs while details are closed", [&] {
        return installed == 1 && progressOnIcon("100%");
    });
    need(!top("PluginRuntimeExtensionDialog") && !appAction(card, ExtensionAction::Update),
         "automatic installation leaves closed details closed");
    openDetails();
    need(detailProgress->isVisible() && detailProgress->value() == 100 && !confirm->isVisible() &&
         !detailButton->isEnabled() && downloads == 1, "reopened details show shared installation without confirmation");
    checkProgressLabel(detailProgress);
    pluginInstall.reject(makeError(ErrorCode::ConfigIo, "install failed"));
    until("failed update restores the actions", [&] {
        return appAction(card, ExtensionAction::Update) && detailButton->isEnabled() && !confirm->isVisible();
    });
    pluginDownload = Promise<ExtensionPreview>();
    pluginInstall = Promise<void>();
    release.version = "2.1.0";
    release.sha256 = "new-sha";
    item.update = ExtensionUpdate{release.version};
    const auto next = nextVersion("# 2.1.0\n\nNotes for the restarted version.");
    notify();
    child<QPushButton>(details, "PluginRuntimeExtensionRetry")->click();
    need(downloads == 2, "the details action can retry a failed update");
    item.update->downloading = false;
    notify();
    finishDownload(next);
    until("retry starts installation without another click", [&] { return installed == 2; });
    item.update.reset();
    item.pending = true;
    item.state = "Installed 2.1.0, restart to replace the running image";
    item.actions.push_back(ExtensionAction::Restart);
    notify();
    need(!appAction(card, ExtensionAction::Restart), "inventory changes do not unlock an ongoing install");
    pluginInstall.resolve();
    until("update shows restart in both action slots", [&] {
        return appAction(card, ExtensionAction::Restart) && detailButton->text() == "Restart" &&
               detailButton->isEnabled() && !progressOnIcon("100%") && !confirm->isVisible();
    });
    need(child<QLabel>(details, "PluginRuntimeExtensionStatus")->text() == item.state,
         "the inventory restart state replaces generic success after installation");
    need(sections->currentWidget() != changelog && !changelogDot->isVisible(),
         "pending restart keeps the installed-version tab selected and no changelog dot");
    need(!child<QPushButton>(details, "PluginRuntimeExtensionContextAction")->isVisible(), "restart has one primary action");
    need(triggerAppAction(card, ExtensionAction::Restart), "app restart");
    until("card restart dispatched", [&] { return restarted == 1; });
    item = next;
    notify();
    until("active inventory shows the restarted version's unread dot without opening notes", [&] {
        return appAction(card, ExtensionAction::Uninstall) && detailButton->text() == "Uninstall" && detailButton->isEnabled() &&
               sections->currentWidget() != changelog && changelogDot->isVisible();
    });
    dialog("PluginRuntimeExtensionDialog")->reject();
    openDetails();
    until("opening the updated card selects its active notes and clears its badge", [&] {
        return !changelogDot->isVisible() && sections->currentWidget() == changelog &&
            changelog->toPlainText().contains("Notes for the restarted version.");
    });

    sections->setCurrentIndex(0);
    pluginDownload = Promise<ExtensionPreview>();
    pluginInstall = Promise<void>();
    release.version = "2.2.0";
    release.sha256 = "immediate-sha";
    item.update = ExtensionUpdate{release.version};
    const auto immediate = nextVersion("# 2.2.0\n\nNotes for the immediately active version.");
    notify();
    until("app offers the next version", [&] { return appAction(card, ExtensionAction::Update); });
    need(triggerAppAction(card, ExtensionAction::Update), "app update");
    until("card starts the new update", [&] { return downloads == 3; });
    QTest::mouseClick(sections->tabBar(), Qt::LeftButton, Qt::NoModifier,
                      sections->tabBar()->tabRect(sections->indexOf(changelog)).center());
    need(sections->currentWidget() == changelog && !changelogDot->isVisible(),
         "the prior version's read changelog can remain selected during an update");
    finishDownload(immediate);
    until("new update installs automatically in the existing details", [&] { return installed == 3; });
    item = immediate;
    notify();
    pluginInstall.resolve();
    until("refreshing a selected changelog keeps the new version unread", [&] {
        return !confirm->isVisible() && detailButton->text() == "Uninstall" && sections->currentWidget() == changelog &&
               changelogDot->isVisible() && changelog->toPlainText().contains("Notes for the immediately active version.");
    });
    QTest::mouseClick(sections->tabBar(), Qt::LeftButton, Qt::NoModifier,
                      sections->tabBar()->tabRect(sections->indexOf(changelog)).center());
    until("clicking the selected changelog acknowledges the newly active version", [&] {
        return !changelogDot->isVisible() && sections->currentWidget() == changelog &&
            changelog->toPlainText().contains("Notes for the immediately active version.");
    });

    dialog("PluginRuntimeExtensionDialog")->reject();
    pluginDownload = Promise<ExtensionPreview>();
    QTimer picker;
    picker.setInterval(10);
    QElapsedTimer selectionTimer;
    QObject::connect(&picker, &QTimer::timeout, window, [&] {
        if (selectionTimer.elapsed() >= 3000) {
            for (const auto* id : {"PluginRuntimeGitHubPackagePicker", "PluginRuntimeGitHubAssetPicker"})
                if (auto prompt = dialog(id)) prompt->reject();
        } else if (auto repository = top("PluginRuntimeGitHubPackagePicker")) {
            child<QLineEdit>(repository, "PluginRuntimeGitHubPackageUrl")->setText(manual.repository);
            child<QPushButton>(repository, "PluginRuntimeGitHubContinue")->click();
        } else if (auto assets = top("PluginRuntimeGitHubAssetPicker")) {
            child<QComboBox>(assets, "PluginRuntimeGitHubPackageAssets")->setCurrentIndex(1);
            child<QPushButton>(assets, "PluginRuntimeGitHubContinue")->click();
        }
    });
    const auto chooseGitHubPackage = [&](int count, const std::function<void()>& openPicker) {
        selectionTimer.start();
        picker.start();
        openPicker();
        until("GitHub selection shows a separate download action", [&] {
            auto* current = top("PluginRuntimeExtensionDialog");
            return current && child<QPushButton>(current, "PluginRuntimeExtensionDownload")->isVisible();
        });
        picker.stop();
        auto* current = top("PluginRuntimeExtensionDialog");
        need(downloads == count - 1 && child<QTextBrowser>(current, "PluginRuntimeExtensionDescription")->toPlainText().contains(manual.name),
             "the selected asset is inspectable before any archive is requested");
        child<QPushButton>(current, "PluginRuntimeExtensionDownload")->click();
        until("explicit action begins download", [&] { return downloads == count; });
    };
    child<QToolButton>(window, "PluginRuntimeHomeExtensionCategory")->setChecked(true);
    until("GitHub install control is visible in the Not Installed card", [&] { return githubInstall->isVisible(); });
    chooseGitHubPackage(4, [githubInstall] { QTest::mouseClick(githubInstall, Qt::LeftButton); });
    need(!QApplication::activePopupWidget(), "the install card opens the GitHub picker directly");
    auto manualDetails = top("PluginRuntimeExtensionDialog");
    need(manualDetails && child<QProgressBar>(manualDetails, "PluginRuntimeExtensionDownloadProgress")->value() == 45,
         "first install displays cancellable download");
    child<QPushButton>(manualDetails, "PluginRuntimeExtensionCancel")->click();
    need(cancelPlugin(), "cancelling first download reaches backend token");
    pluginDownload.resolve({next, "extension.pluginpkg", release.sha256, item.version, item.packageHash,
                            release.repository, release.repositoryId, std::make_shared<int>(1)});
    QTest::qWait(10);
    need(!top("PluginRuntimeExtensionDialog") && installed == 3, "late download completion leaves cancelled review closed");

    pluginDownload = Promise<ExtensionPreview>();
    chooseGitHubPackage(5, [window] { child<QAction>(window, "PluginRuntimeInstallExtensionFromGitHub")->trigger(); });
    auto firstInstall = immediate;
    firstInstall.id = "com.example.new-plugin";
    firstInstall.pluginId = "example.new-plugin";
    firstInstall.version = manual.version;
    firstInstall.readme = QStringLiteral("# New plugin\n\n") + QStringLiteral("Package notes\n\n").repeated(60);
    firstInstall.packageHash = manual.sha256;
    ExtensionPreview linked{firstInstall, "extension.pluginpkg", manual.sha256, {}, {},
                            manual.repository, manual.repositoryId, std::make_shared<int>(1)};
    for (const auto id : {"ui", "session", "compression"}) {
        ExtensionPreview companion;
        companion.item.name = companion.item.id = id;
        companion.item.version = "1.2.3";
        companion.item.description = "Details for " + companion.item.name;
        companion.sourceRepository = "https://github.com/example/" + companion.item.id;
        companion.sha256 = companion.item.id + "-digest";
        companion.optional = companion.item.id == "compression";
        companion.reuse = companion.item.id == "session";
        linked.companions.push_back(std::move(companion));
    }
    pluginDownload.resolve(linked);
    until("manual GitHub installation still requests review", [&] {
        return confirm->isVisible() && confirm->isEnabled() && confirm->text() == "Confirm Installation";
    });
    need(installed == 3, "first installation waits for confirmation");
    const auto originalSize = details->size();
    const auto* heading = child<QLabel>(details, "PluginRuntimeExtensionCompanionTitle");
    const auto* readme = child<QTextBrowser>(details, "PluginRuntimeExtensionDescription");
    for (const auto& size : {originalSize, QSize(620, 640), originalSize}) {
        details->resize(size);
        QTest::qWait(50);
        need(heading->isVisible() && heading->width() >= heading->fontMetrics().horizontalAdvance(heading->text()),
             "the companion heading must stay horizontal beside the folder option");
        need(child<QTextEdit>(details, "PluginRuntimeExtensionSource")->toPlainText() == "GitHub",
             "an online preview must not report a local package");
        const auto pages = child<QTabWidget>(details, "PluginRuntimeExtensionTabs");
        auto* review = child<QScrollArea>(details, "PluginRuntimeExtensionReviewPage");
        need(pages->currentWidget() == review && pages->indexOf(review) == 0, "review precedes the package README");
        pages->setCurrentIndex(1);
        QCoreApplication::processEvents();
        need(readme->isVisible() && readme->verticalScrollBar()->maximum() > 0 && readme->verticalScrollBar()->value() == 0,
             "opening a long package description must start at its first line");
        pages->setCurrentWidget(review);
    }
    const auto companions = details->findChildren<QCheckBox*>("PluginRuntimeExtensionCompanion");
    need(companions.size() == 3 && companions.front()->isVisible() &&
            !companions.front()->isEnabled() && !companions.at(1)->isEnabled() &&
            companions.back()->isEnabled() && companions.back()->isChecked(),
         "required and reused rows are fixed and optional package is selected by default");
    companions.back()->click();
    auto* organize = child<QCheckBox>(details, "PluginRuntimeOrganizeCompanions");
    need(organize->isVisible() && organize->isEnabled() && !organize->isChecked(), "grouping must be opt-in");
    auto* appLayout = child<QAction>(window, "PluginRuntimeAppLayout");
    const QJsonObject previousFolders{{"Existing", QJsonArray{"session"}}};
    appLayout->setData(previousFolders);
    organize->click();
    const auto icons = details->findChildren<QToolButton*>("PluginRuntimeExtensionCompanionDetails");
    need(icons.size() == companions.size(), "each reviewed package has its own details icon");
    auto* back = child<QToolButton>(details, "PluginRuntimeExtensionBack");
    const auto reviewSize = details->size();
    for (int i = 0; i < icons.size(); ++i) {
        auto* icon = icons.at(i);
        const auto& member = linked.companions.at(std::size_t(i));
        need(!icon->icon().isNull() && icon->isEnabled() && icon->isVisible() &&
             icon->property("PluginRuntimeExtensionId").toString() == member.item.id, "companion icon stays independent of selection");
        QTest::mouseClick(icon, Qt::LeftButton);
        need(top("PluginRuntimeExtensionDialog") == details && details->size() == reviewSize && back->isVisible() &&
             child<QLabel>(details, "PluginRuntimeExtensionTitle")->text() == member.item.name &&
             readme->isVisible() && readme->toPlainText().contains(member.item.description) &&
             !confirm->isVisible() && !confirm->isEnabled() &&
             !child<QPushButton>(details, "PluginRuntimeExtensionDownload")->isVisible(),
             "the same window presents read-only details of required, reused and optional companions");
        if (i == 0) QTest::keyClick(details, Qt::Key_Escape);
        else if (i == 1) QTest::keyClick(details, Qt::Key_Left, Qt::AltModifier);
        else back->click();
        until("return to the parent package", [&] { return confirm->isVisible() && !back->isVisible(); });
        need(details->size() == reviewSize && heading->isVisible() && !companions.last()->isChecked() &&
             organize->isChecked() && installed == 3 && downloads == 5, "inspection preserves choices without a second download");
    }
    const auto previousList = controls->list;
    controls->installReviewed = [&](const ExtensionPreview& selected) {
        need(selected.companions.size() == 3 && selected.companions.front().selected &&
            selected.companions[1].reuse && !selected.companions.back().selected, "review preserves selection");
        need(appLayout->data().toJsonObject() == previousFolders && !appLayout->isCheckable(),
             "submitting an installation must not move applications");
        std::vector<ExtensionItem> installedItems{item, firstInstall};
        for (const auto& companion : selected.companions) {
            auto member = companion.item;
            member.packageHash = companion.sha256;
            installedItems.push_back(member);
        }
        controls->list = [installedItems] { return Result<std::vector<ExtensionItem>>::success(installedItems); };
        ++installed;
        return completedTask();
    };
    confirm->click();
    until("user confirms linked installation", [&] { return installed == 4 && !confirm->isVisible(); });
    until("offer a new folder after readback", [&] { return window->findChild<QDialog*>("PluginRuntimeNameFolder"); });
    auto* folder = child<QDialog>(window, "PluginRuntimeNameFolder");
    need(appLayout->data().toJsonObject() == previousFolders, "folder name must be confirmed");
    child<QLineEdit>(folder, "PluginRuntimeFolderNameEdit")->setText("Suite");
    child<QPushButton>(folder, "PluginRuntimeSaveFolder")->click();
    auto expectedFolders = previousFolders;
    expectedFolders.insert("Suite", QJsonArray{firstInstall.id, "ui"});
    need(!appLayout->isCheckable() && appLayout->data().toJsonObject() == expectedFolders,
         "group only new, selected applications after successful installation");
    controls->list = previousList;
    notify();

    if (auto visible = dialog("PluginRuntimeExtensionDialog")) visible->reject();
    child<QToolButton>(window, "PluginRuntimeHomeExtensionCategory")->setChecked(false);
    pluginDownload = Promise<ExtensionPreview>();
    release.version = "2.3.0";
    release.sha256 = "linked-sha";
    item.update = ExtensionUpdate{release.version};
    notify();
    until("update with linked packages is available", [&] {
        for (auto widget : window->findChildren<QWidget*>("PluginRuntimeAppIcon"))
            if (widget->isVisible() && widget->property("PluginRuntimeExtensionId") == item.id)
                return appAction(widget, ExtensionAction::Update) != nullptr;
        return false;
    });
    for (auto widget : window->findChildren<QWidget*>("PluginRuntimeAppIcon"))
        if (widget->isVisible() && widget->property("PluginRuntimeExtensionId") == item.id)
            need(triggerAppAction(widget, ExtensionAction::Update), "linked update");
    until("linked update downloads", [&] { return downloads == 6; });
    item.update->downloading = false;
    notify();
    ExtensionPreview linkedUpdate{nextVersion({}), "extension.pluginpkg", release.sha256, item.version, item.packageHash,
        release.repository, release.repositoryId, std::make_shared<int>(2)};
    linkedUpdate.companions = linked.companions;
    pluginDownload.resolve(linkedUpdate);
    until("linked update requires explicit review", [&] {
        return confirm->isVisible() && confirm->isEnabled() && confirm->text() == "Confirm Update";
    });
    need(installed == 4, "single-package update cannot authorize additional packages");
    need(!details->findChild<QCheckBox*>("PluginRuntimeOrganizeCompanions"),
         "a linked update must not rearrange an existing installation");
    child<QPushButton>(details, "PluginRuntimeExtensionCancel")->click();
    pluginDownload = Promise<ExtensionPreview>();
    release.version = "2.4.0";
    release.sha256 = "live-sha";
    item.update = ExtensionUpdate{release.version};
    notify();
    until("a new live update can be reviewed", [&] { return detailButton->isEnabled() && !confirm->isVisible(); });
    detailButton->click();
    until("live update downloads", [&] { return downloads == 7; });
    item.update->downloading = false;
    notify();
    auto live = linkedUpdate;
    live.item = nextVersion({});
    live.sha256 = release.sha256;
    live.download = std::make_shared<int>(3);
    live.companions.clear();
    live.impactFingerprint = "live-scope";
    live.waitingForIdle = true;
    live.affectedInstances = QStringList{"plugin · #17", "consumer · #22"};
    pluginInstall = Promise<void>();
    controls->installReviewed = [&](const ExtensionPreview& selected) {
        need(selected.impactFingerprint == live.impactFingerprint &&
             selected.affectedInstances == live.affectedInstances && selected.waitingForIdle && selected.download,
             "live update keeps the host's reviewed scope and download lease");
        ++installed;
        return pluginInstall.task();
    };
    pluginDownload.resolve(live);
    const auto impact = child<QPlainTextEdit>(details, "PluginRuntimeExtensionUpdateImpact");
    const auto status = child<QLabel>(details, "PluginRuntimeExtensionStatus");
    until("live update opens the scope for confirmation", [&] {
        return confirm->isVisible() && confirm->isEnabled() && impact->isVisible();
    });
    const auto scope = impact->toPlainText();
    need(installed == 4 && scope.contains(item.id) && scope.contains("busy") && scope.contains("once idle") &&
         scope.contains("Affected instances (2)\nplugin · #17\nconsumer · #22") &&
         status->text().contains("Host diagnostics") && status->text().contains("Cancel pending operation"),
         "an online update shows affected instances and cancellation instructions before mutation");
    confirm->click();
    need(installed == 5 && !confirm->isEnabled() && status->text().contains("Host diagnostics"),
         "a pending replacement retains the cancellation instructions");
    item = live.item;
    notify();
    pluginInstall.resolve();
    until("completed replacement clears its scope", [&] {
        return !confirm->isVisible() && !impact->isVisible() && !status->text().contains("Host diagnostics");
    });
    pluginDownload = Promise<ExtensionPreview>();
    release.version = "2.5.0";
    release.sha256 = "restart-sha";
    item.update = ExtensionUpdate{release.version};
    notify();
    until("a restart-only update can be reviewed", [&] { return detailButton->text() == "Update" && detailButton->isEnabled(); });
    detailButton->click();
    until("restart-only update downloads", [&] { return downloads == 8; });
    item.update->downloading = false;
    notify();
    auto deferred = nextVersion({});
    deferred.pending = true;
    deferred.state = "Takes effect after a workbench restart";
    finishDownload(deferred);
    until("a manual restart-only update pauses before commit", [&] {
        return confirm->isVisible() && confirm->isEnabled() && status->text() == deferred.state;
    });
    need(installed == 5 && !impact->isVisible(), "restart-only update cannot use the hot replacement flow");
    child<QPushButton>(details, "PluginRuntimeExtensionCancel")->click();
    until("cancelling removes the prediction and leaves the installed item intact", [&] {
        return !confirm->isVisible() && status->text() != deferred.state && installed == 5;
    });
    auto close = shell.close();
    until("clean shell shutdown", [&] { return close.isReady(); });
}
}

void onlineExtensions()
{
#ifdef Q_OS_WIN
    if (QApplication::platformName() == "offscreen")
        need(QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/msyh.ttc") >= 0,
             "system font for offscreen progress label rendering");
#endif
    runOnlineFlows();
}

void githubAccount()
{
    using Status = workbench::GitHubAccountStatus;
    using State = Status::State;
    auto scheduler = std::make_shared<qt::QtScheduler>();
    ElaShell shell(scheduler);
    auto controls = std::make_shared<ExtensionControls>();
    controls->list = [] { return Result<std::vector<ExtensionItem>>::success({}); };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected package preview"); };
    controls->apply = [](ExtensionAction, const QString&, const QString&, const QString&) { return completedTask(); };
    Status status{State::Disconnected};
    int cancellations = 0;
    int disconnects = 0;
    std::weak_ptr<std::function<void()>> observer;
    const auto notify = [&] { if (auto subscribed = observer.lock()) (*subscribed)(); };
    plugin_runtime::ui::detail::GitHubAccountAccess account;
    account.status = [&] { return status; };
    account.begin = [&] {
        status = {State::Authorizing};
        notify();
        return Result<void>::success();
    };
    account.cancel = [&] {
        ++cancellations;
        status = {State::Disconnected};
        notify();
    };
    account.disconnect = [&] {
        ++disconnects;
        status = {State::Disconnected};
        notify();
        return Result<void>::success();
    };
    account.observe = [&](std::function<void()> changed) {
        auto subscription = std::make_shared<std::function<void()>>(std::move(changed));
        observer = subscription;
        return subscription;
    };
    shell.bindExtensions(controls, {}, {}, std::move(account)).value();
    shell.show().value();
    ElaWindow* window = nullptr;
    until("main window for the account flow", [&] {
        for (auto widget : QApplication::topLevelWidgets())
            if (widget->isVisible())
                if (auto root = qobject_cast<ElaWindow*>(widget)) window = root;
        return window != nullptr;
    });
    const auto settings = child<QPushButton>(window, "PluginRuntimeSettingsGitHubAccount");
    window->userInfoCardClicked();
    auto accountDialog = dialog("PluginRuntimeGitHubAccountDialog");
    need(accountDialog, "account card opens the account dialog");
    const auto connect = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountConnect");
    const auto code = child<QLabel>(accountDialog, "PluginRuntimeGitHubAccountCode");
    connect->click();
    need(!connect->isVisible() && !code->isVisible(), "connect waits for an authorization code");
    status.userCode = "TEST-CODE";
    notify();
    until("published device code is shown", [&] { return code->isVisible() && code->text() == "TEST-CODE"; });
    child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountCopy")->click();
    need(QApplication::clipboard()->text() == "TEST-CODE", "only the public device code is copied");
    accountDialog->reject();
    need(cancellations == 1, "closing the device dialog cancels its login");

    settings->click();
    need(dialog("PluginRuntimeGitHubAccountDialog") == accountDialog, "settings opens the same account dialog");
    connect->click();
    status = {State::Connected, "plugin_runtime-user"};
    notify();
    const auto disconnect = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountDisconnect");
    until("connected account replaces the authorization code", [&] {
        return disconnect->isVisible() && !code->isVisible() &&
               child<QLabel>(accountDialog, "PluginRuntimeGitHubAccountStatus")->text().contains("plugin_runtime-user");
    });
    const auto confirmDisconnect = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountConfirmDisconnect");
    const auto close = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountClose");
    disconnect->click();
    need(disconnects == 0 && confirmDisconnect->isVisible() && close->isDefault() && !disconnect->isVisible() &&
         child<QLabel>(accountDialog, "PluginRuntimeGitHubAccountStatus")->text().contains("@plugin_runtime-user"),
         "disconnect reviews the saved identity and defaults to cancel");
    close->click();
    need(disconnects == 0 && disconnect->isVisible() && !confirmDisconnect->isVisible(), "cancel keeps the account");
    disconnect->click();
    confirmDisconnect->click();
    need(disconnects == 1 && connect->isVisible(), "disconnect restores the sign-in action");
    connect->click();
    const auto closed = shell.close();
    until("sign-in dialog closes with the workbench", [&] { return closed.isReady() && !dialog("PluginRuntimeGitHubAccountDialog"); });
    closed.tryResult()->value();
    need(observer.expired() && cancellations == 2, "shutdown cancels login and releases its account subscription");
}

void githubAccountSelection()
{
    using Status = workbench::GitHubAccountStatus;
    using State = Status::State;
    auto scheduler = std::make_shared<qt::QtScheduler>();
    ElaShell shell(scheduler);
    auto controls = std::make_shared<ExtensionControls>();
    controls->list = [] { return Result<std::vector<ExtensionItem>>::success({}); };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected package preview"); };
    controls->apply = [](ExtensionAction, const QString&, const QString&, const QString&) { return completedTask(); };
    Status status{State::Disconnected};
    workbench::GitHubAccountProfile profile;
    int confirmations = 0;
    std::function<void()> notify;
    plugin_runtime::ui::detail::GitHubAccountAccess account;
    account.status = [&] { return status; };
    account.profile = [&] { return profile; };
    account.begin = [&] {
        status.state = State::Authorizing;
        status.userCode = "TEST-CODE";
        notify();
        return Result<void>::success();
    };
    account.cancel = [&] {
        status.state = status.login.isEmpty() ? State::Disconnected : State::Connected;
        status.userCode.clear();
        profile.pendingLogin.clear();
        profile.pendingAvatar.clear();
        notify();
    };
    account.disconnect = [&] {
        status = {State::Disconnected};
        profile = {};
        notify();
        return Result<void>::success();
    };
    account.confirm = [&] {
        need(!profile.pendingLogin.isEmpty(), "confirmation requires a candidate");
        ++confirmations;
        status = {State::Connected, std::move(profile.pendingLogin)};
        profile.avatar = std::move(profile.pendingAvatar);
        profile.pendingAvatar.clear();
        notify();
        return Result<void>::success();
    };
    account.observe = [&](std::function<void()> changed) {
        notify = std::move(changed);
        return std::make_shared<bool>(true);
    };
    shell.bindExtensions(controls, {}, {}, std::move(account)).value();
    shell.show().value();
    ElaWindow* window = nullptr;
    until("main window for account selection", [&] {
        for (auto widget : QApplication::topLevelWidgets())
            if (widget->isVisible())
                if (auto root = qobject_cast<ElaWindow*>(widget)) window = root;
        return window != nullptr;
    });
    const auto card = window->findChild<ElaInteractiveCard*>();
    need(card, "Ela account card is present");
    window->userInfoCardClicked();
    const auto accountDialog = dialog("PluginRuntimeGitHubAccountDialog");
    need(accountDialog, "account selection uses the shared login dialog");
    const auto connect = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountConnect");
    const auto change = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountSwitch");
    const auto confirm = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountConfirm");
    const auto accountStatus = child<QLabel>(accountDialog, "PluginRuntimeGitHubAccountStatus");
    const auto dialogAvatar = child<QLabel>(accountDialog, "PluginRuntimeGitHubAccountAvatar");
    auto offer = [&](const QString& login, const QColor& color) {
        QImage avatar(64, 64, QImage::Format_ARGB32);
        avatar.fill(color);
        QBuffer encoded;
        need(encoded.open(QIODevice::WriteOnly) && avatar.save(&encoded, "PNG"), "encode the GitHub avatar fixture");
        profile.pendingLogin = login;
        profile.pendingAvatar = encoded.data();
        status.userCode.clear();
        notify();
        until("confirmed GitHub identity is shown for review", [&] {
            const auto pixmap = dialogAvatar->pixmap(Qt::ReturnByValue);
            return confirm->isVisible() && dialogAvatar->isVisible() && !pixmap.isNull() &&
                   accountStatus->text().contains(QStringLiteral("@") + login) && pixmap.toImage().pixelColor(20, 20) == color;
        });
    };
    const auto visibleAvatar = [card] { return card->getCardPixmap().toImage().pixelColor(20, 20); };
    connect->click();
    const auto progress = child<QProgressBar>(accountDialog, "PluginRuntimeGitHubAccountProgress");
    const auto heading = child<QLabel>(accountDialog, "PluginRuntimeGitHubAccountHeading");
    need(accountStatus->text().contains("browser profile") && accountStatus->text().contains("confirm") &&
         progress->isVisible() && progress->maximum() == 0, "device flow explains the return and confirmation steps");
    offer("first-account", Qt::red);
    need(confirmations == 0 && card->getTitle() != "@first-account" &&
         heading->text() == "Confirm your account" && !progress->isVisible() &&
         !child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountCopy")->isVisible(),
         "candidate remains unconnected until confirmed and the used code disappears");
    confirm->click();
    need(confirmations == 1 && change->isVisible() && dialogAvatar->isVisible() &&
         card->getTitle() == "@first-account" && visibleAvatar() == Qt::red, "confirmation publishes the account and its avatar");
    const auto originalTheme = eTheme->getThemeMode();
    eTheme->setThemeMode(originalTheme == ElaThemeType::Dark ? ElaThemeType::Light : ElaThemeType::Dark);
    need(visibleAvatar() == Qt::red, "theme change preserves the current GitHub avatar");

    change->click();
    offer("second-account", Qt::blue);
    need(card->getTitle() == "@first-account" && visibleAvatar() == Qt::red, "the existing account stays visible while reviewing a switch");
    accountDialog->reject();
    window->userInfoCardClicked();
    need(change->isVisible() && !confirm->isVisible() && confirmations == 1 && visibleAvatar() == Qt::red,
         "canceling discards the candidate and preserves the active account");

    change->click();
    offer("second-account", Qt::blue);
    confirm->click();
    need(confirmations == 2 && card->getTitle() == "@second-account" && visibleAvatar() == Qt::blue,
         "confirming the switch replaces both the active account and avatar");
    const auto disconnect = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountDisconnect");
    const auto confirmDisconnect = child<QPushButton>(accountDialog, "PluginRuntimeGitHubAccountConfirmDisconnect");
    disconnect->click();
    status.login = "replacement";
    notify();
    until("account change dismisses obsolete disconnect consent", [&] {
        return disconnect->isVisible() && !confirmDisconnect->isVisible() && heading->text() == "Signed in";
    });
    disconnect->click();
    confirmDisconnect->click();
    need(connect->isVisible() && card->getTitle() != "@second-account" && visibleAvatar() != Qt::blue,
         "disconnect restores the generic account card");
    eTheme->setThemeMode(originalTheme);
    const auto closed = shell.close();
    until("account selection shell closes", [&] { return closed.isReady(); });
    closed.tryResult()->value();
}

void parallelExtensionUpdates(bool manualRequests)
{
    auto scheduler = std::make_shared<qt::QtScheduler>();
    auto controls = std::make_shared<ExtensionControls>();
    QTemporaryDir profile;
    need(profile.isValid(), "private extension update preferences");
    const auto preferences = profile.filePath("preferences.json").toStdString();
    struct Package {
        ExtensionItem installed, next;
        ExtensionRelease release;
        Promise<ExtensionPreview> downloaded;
        Promise<void> applied;
        ExtensionProgress progress;
    };
    std::array<Package, 3> packages;
    {
        QSettings settings(profile.filePath("extension-updates.ini"), QSettings::IniFormat);
        settings.beginGroup("automaticUpdates");
        int i = 1;
        for (auto& package : packages) {
            auto& item = package.installed;
            item.id = QStringLiteral("com.example.plugin%1").arg(i);
            item.pluginId = item.id;
            item.name = QStringLiteral("Plugin %1").arg(i);
            item.version = "1.0.0";
            item.repository = QStringLiteral("https://github.com/example/plugin%1").arg(i);
            item.packageHash = QStringLiteral("installed-") + item.id;
            item.builtin = true;
            item.update = ExtensionUpdate{"2.0.0"};
            package.release = {item.repository, "2.0.0", "plugin.pluginpkg", QStringLiteral("release-") + item.id,
                               {}, item.id, i + 20, 100};
            package.next = item;
            package.next.version = package.release.version;
            package.next.packageHash = package.release.sha256;
            package.next.changelog = QStringLiteral("# New release\n\nNotes for %1.").arg(item.name);
            package.next.update.reset();
            if (!manualRequests || i == 3) settings.setValue(item.id, true);
            ++i;
        }
        settings.sync();
    }
    const auto locate = [&packages](const QString& id) -> Package& {
        for (auto& package : packages)
            if (package.installed.id == id) return package;
        throw std::runtime_error("unexpected package identity");
    };
    QStringList downloading, applying;
    int restarts = 0;
    std::function<void()> notify;
    controls->list = [&] {
        return Result<std::vector<ExtensionItem>>::success({packages[0].installed, packages[1].installed, packages[2].installed});
    };
    controls->observe = [&](auto observer) { notify = std::move(observer); return std::make_shared<int>(1); };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected local preview"); };
    controls->availableUpdate = [&](const auto& id) -> std::optional<ExtensionRelease> {
        auto& package = locate(id);
        return package.installed.update ? std::optional{package.release} : std::nullopt;
    };
    controls->previewGitHub = [&](auto release, auto, auto progress) {
        auto& package = locate(release.moduleId);
        need(!downloading.contains(release.moduleId), "one in-flight download per module");
        downloading.append(release.moduleId);
        package.progress = std::move(progress);
        return package.downloaded.task();
    };
    controls->installReviewed = [&](const ExtensionPreview& review) {
        auto& package = locate(review.item.id);
        need(review.download && review.installedHash == package.installed.packageHash &&
             review.sha256 == package.release.sha256, "review applies to this package's expected bytes");
        applying.append(review.item.id);
        return package.applied.task();
    };
    controls->apply = [&](ExtensionAction action, const QString&, const QString&, const QString&) {
        need(action == ExtensionAction::Restart &&
             std::all_of(packages.cbegin(), packages.cend(), [](const auto& package) { return package.installed.pending; }),
             "one restart covers all staged updates");
        ++restarts;
        return completedTask();
    };
    const auto findWindow = [] {
        for (auto widget : QApplication::topLevelWidgets())
            if (widget->isVisible() && qobject_cast<ElaWindow*>(widget)) return widget;
        throw std::runtime_error("workbench must be visible");
    };
    const auto card = [](QWidget* window, const Package& package) {
        for (auto widget : window->findChildren<QWidget*>("PluginRuntimeAppIcon"))
            if (widget->property("PluginRuntimeExtensionId") == package.installed.id) return widget;
        throw std::runtime_error("expected package card");
    };
    {
        ElaShell shell(scheduler, preferences);
        shell.bindExtensions(controls).value();
        shell.show().value();
        auto window = findWindow();
        if (manualRequests) {
            until("automatic transfer starts before the manual requests", [&] { return downloading.size() == 1; });
            need(downloading.front() == packages[2].installed.id, "only one package opted into automatic updates");
            const auto first = appAction(card(window, packages[0]), ExtensionAction::Update);
            need(first, "a distinct package offers a manual update while an automatic download runs");
            first->trigger();
            first->trigger();
            need(downloading.size() == 2 && downloading.back() == packages[0].installed.id,
                 "a repeated manual click shares the first package operation");
            QTest::mouseClick(card(window, packages[1]), Qt::LeftButton, Qt::NoModifier, QPoint(3, 3));
            const auto details = top("PluginRuntimeExtensionDialog");
            need(details, "second package details can open while the first manual update runs");
            const auto second = child<QPushButton>(details, "PluginRuntimeExtensionPackage");
            need(second->isVisible() && second->text() == "Update" && second->isEnabled(),
                 "details offer a distinct second manual update while earlier downloads run");
            second->click();
        }
        until("all three downloads start before any of them completes", [&] { return downloading.size() == 3; });
        need(applying.isEmpty(), "no installs before a download is verified");
        int progress = 15;
        for (auto& package : packages) {
            const auto widget = card(window, package);
            package.progress(progress, 100);
            until("each icon reflects its own progress", [&] {
                return widget->isVisible() && widget->accessibleDescription().endsWith(QString::number(progress) + "%");
            });
            progress += 20;
        }
        const auto complete = [](Package& package) {
            package.downloaded.resolve({package.next, "extension.pluginpkg", package.release.sha256, package.installed.version,
                                        package.installed.packageHash, package.release.repository, package.release.repositoryId,
                                        std::make_shared<int>(1)});
        };
        const auto stage = [&notify](Package& package) {
            package.installed.update.reset();
            package.installed.pending = true;
            package.installed.actions = {ExtensionAction::Restart};
            notify();
            package.applied.resolve();
        };
        complete(packages[1]);
        until("first verified package begins staging", [&] { return applying.size() == 1; });
        complete(packages[0]);
        complete(packages[2]);
        QTest::qWait(20);
        need(applying.size() == 1, "one reviewed mutation runs while others wait");
        stage(packages[1]);
        const auto restart = card(window, packages[1]);
        until("already staged app waits for the rest of the batch", [&] {
            return applying.size() == 2 && restart->accessibleDescription().contains(QStringLiteral("↻")) &&
                   !appAction(restart, ExtensionAction::Restart);
        });
        need(restarts == 0, "staging never triggers restart itself");
        auto details = card(window, packages[1]);
        QTest::mouseClick(details, Qt::LeftButton, Qt::NoModifier, QPoint(3, 3));
        const auto detailsWindow = top("PluginRuntimeExtensionDialog");
        need(detailsWindow, "staged plugin details open");
        const auto detailButton = child<QPushButton>(detailsWindow, "PluginRuntimeExtensionPackage");
        need(detailButton->text() == "Restart" && !detailButton->isEnabled(), "details share the restart gate");
        stage(packages[0]);
        until("last verified package starts staging", [&] { return applying.size() == 3; });
        stage(packages[2]);
        until("one restart is available from any staged card or its details", [&] {
            return detailButton->isEnabled() && std::all_of(packages.cbegin(), packages.cend(), [&](const auto& package) {
                return appAction(card(window, package), ExtensionAction::Restart) != nullptr;
            });
        });
        need(triggerAppAction(restart, ExtensionAction::Restart), "restart from staged app");
        until("one host restart dispatched", [&] { return restarts == 1; });
        const auto close = shell.close();
        until("workbench closes normally", [&] { return close.isReady() && !top("PluginRuntimeExtensionDialog"); });
        close.tryResult()->value();
    }
    for (auto& package : packages) package.installed = package.next;
    {
        ElaShell shell(scheduler, preferences);
        shell.bindExtensions(controls).value();
        shell.show().value();
        QTest::qWait(20);
        need(!top("PluginRuntimeExtensionDialog"), "a batch restart does not open one dialog per plugin");
        auto window = findWindow();
        for (const auto& package : packages) {
            const auto dot = child<QWidget>(card(window, package), "PluginRuntimePluginChangelogDot");
            need(dot->isVisible(), "each confirmed package has an independent unread dot");
            clickHomeTarget(dot, dot->rect().center());
            auto current = dialog("PluginRuntimeExtensionDialog");
            need(current, "updated plugin details open");
            auto sections = child<QTabWidget>(current, "PluginRuntimeExtensionTabs");
            auto notes = child<QTextBrowser>(current, "PluginRuntimeExtensionChangelog");
            need(sections->currentWidget() == notes && notes->toPlainText().contains(package.next.name),
                 "every updated package retains its own release notes after restart");
            until("opening a package changelog clears its dot", [&] { return !dot->isVisible(); });
            current->reject();
        }
        const auto close = shell.close();
        until("relaunched workbench closes", [&] { return close.isReady(); });
        close.tryResult()->value();
    }
}

/** @brief 同组的独立热更新、延后换版、配套与冲突不可共用一次授权。 */
void folderUpdates()
{
    auto scheduler = std::make_shared<qt::QtScheduler>();
    auto controls = std::make_shared<ExtensionControls>();
    QTemporaryDir profile;
    need(profile.isValid(), "private group preferences");
    const QStringList ids{"waiting", "hot", "restart", "linked", "conflict", "stale", "failure", "unverified", "bundled"};
    std::vector<ExtensionItem> inventory;
    for (const auto& id : ids) {
        ExtensionItem item;
        item.id = item.name = item.pluginId = id;
        item.version = "1.0.0";
        item.builtin = id == "bundled";
        item.packageHash = "before-" + id;
        item.repository = "https://github.com/example/" + id;
        item.update = ExtensionUpdate{"1.1.0"};
        inventory.push_back(item);
    }
    QStringList installed;
    int previews = 0;
    bool pauseCommit = false;
    Promise<void> onCommit;
    bool pause = false;
    Promise<ExtensionPreview> paused;
    ExtensionCancellation aborted;
    const auto locate = [&](const QString& id) -> ExtensionItem& {
        return inventory.at(static_cast<std::size_t>(ids.indexOf(id)));
    };
    controls->list = [&] { return Result<std::vector<ExtensionItem>>::success(inventory); };
    controls->observe = [](auto) { return std::make_shared<int>(1); };
    controls->apply = [](auto, auto, auto, auto) -> Task<void> { throw std::runtime_error("unexpected unreviewed apply"); };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected local preview"); };
    controls->availableUpdate = [&](const QString& id) -> std::optional<ExtensionRelease> {
        auto& item = locate(id);
        if (!item.update) return {};
        const auto digest = QStringLiteral("6cbbe01245cd5c788342676130cf20da756b28c2cd31eb098b52cec7f18b0355");
        return ExtensionRelease{item.repository, item.update->version, "test.pluginpkg", digest, {}, id, 12, 128};
    };
    controls->previewGitHub = [&](ExtensionRelease release, ExtensionCancellation cancel, ExtensionProgress progress) {
        ++previews;
        progress(128, 128);
        if (pause) {
            aborted = std::move(cancel);
            return paused.task();
        }
        const auto& id = release.moduleId;
        const auto& current = locate(id);
        ExtensionPreview preview{current, "test.pluginpkg", release.sha256, current.version, current.packageHash,
                                 release.repository, release.repositoryId, std::make_shared<int>(1)};
        preview.item.version = release.version;
        preview.item.packageHash = release.sha256;
        preview.item.update.reset();
        if (id == "hot" || id == "waiting") {
            preview.impactFingerprint = "scope-" + id;
            preview.waitingForIdle = id == "waiting";
            preview.affectedInstances = QStringList{"example · 42"};
        } else if (id == "restart") {
            preview.item.pending = true;
            preview.item.state = "Restart workbench to replace running 1.0.0";
        } else if (id == "linked") preview.companions.emplace_back();
        else if (id == "stale") preview.installedHash = "other";
        Promise<ExtensionPreview> result;
        if (id == "conflict") result.reject(makeError(ErrorCode::ConfigConflict, "Version conflict"));
        else result.resolve(preview);
        return result.task();
    };
    controls->installReviewed = [&](const ExtensionPreview& preview) {
        const auto& id = preview.item.id;
        need(preview.download && preview.installedHash == locate(id).packageHash, "committed package stays bound");
        installed.append(id);
        if (pauseCommit) return onCommit.task();
        if (id == "hot" || id == "waiting") {
            need(preview.impactFingerprint == "scope-" + id && preview.waitingForIdle == (id == "waiting") &&
                 preview.affectedInstances == QStringList{"example · 42"}, "hot replacement retains impact");
        }
        if (id == "failure") {
            Promise<void> rejected;
            rejected.reject(makeError(ErrorCode::ConfigConflict, "Changed during review"));
            return rejected.task();
        }
        if (id != "unverified") locate(id) = preview.item;
        return completedTask();
    };
    ElaShell shell(scheduler, profile.filePath("preferences.json").toStdString());
    shell.bindExtensions(controls).value();
    shell.show().value();
    QWidget* window = nullptr;
    for (auto* widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && qobject_cast<ElaWindow*>(widget)) window = widget;
    need(window, "folder test workbench");
    auto* layout = child<QAction>(window, "PluginRuntimeAppLayout");
    layout->setData(QJsonObject{{"Group", QJsonArray::fromStringList(ids)}});
    auto* folder = child<QAbstractButton>(window, "PluginRuntimeAppFolder");
    folder->click();
    const auto open = [&] {
        auto* manage = child<QToolButton>(window, "PluginRuntimeManageFolder");
        need(manage->isVisible(), "group header");
        manage->click();
        QMenu* popup = nullptr;
        for (auto* menu : window->findChildren<QMenu*>("PluginRuntimeAppActions"))
            if (menu->isVisible()) popup = menu;
        need(popup, "group menu");
        const QPointer<QMenu> menu(popup);
        child<QAction>(menu, "PluginRuntimeReviewFolderUpdates")->trigger();
        if (menu && menu->isVisible()) menu->close();
        until("group review opens", [] { return dialog("PluginRuntimeGroupReview"); });
        return dialog("PluginRuntimeGroupReview");
    };
    auto* review = open();
    const auto member = [&](const QString& id) -> QCheckBox* {
        for (auto* box : review->findChildren<QCheckBox*>("PluginRuntimeGroupMember"))
            if (box->property("PluginRuntimeExtensionId").toString() == id) return box;
        return nullptr;
    };
    const auto status = [&](const QString& id) -> QString {
        for (auto* text : review->findChildren<QLabel*>("PluginRuntimeGroupStatus"))
            if (text->property("PluginRuntimeExtensionId").toString() == id) return text->text();
        return {};
    };
    const auto apply = [&] { return child<QPushButton>(review, "PluginRuntimeApplySelected"); };
    const auto selectLive = [&] { return child<QPushButton>(review, "PluginRuntimeOnlyLiveUpdates"); };
    until("each candidate has a preview", [&] { return previews == ids.size() - 1 && selectLive()->isEnabled(); });
    need(!apply()->isEnabled() && installed.isEmpty() &&
         !member("bundled")->isEnabled() && !member("linked")->isEnabled() && !member("conflict")->isEnabled() && !member("stale")->isEnabled() &&
         status("conflict").contains("Version conflict") && status("restart").contains("Restart workbench") &&
         status("hot").contains("example · 42") && status("waiting").contains("once idle"),
         "group reports distinct modes without granting extra authority");
    auto* hash = child<QLabel>(review, "PluginRuntimeGroupDigest");
    const auto digest = controls->availableUpdate("waiting")->sha256;
    need(hash->text().mid(9).remove(' ') == digest && hash->accessibleName().endsWith(digest),
         "wrapped digest includes the full package hash");
    child<QPushButton>(review, "PluginRuntimeGroupCopyDigest")->click();
    need(QApplication::clipboard()->text() == digest, "copy preserves all digest bytes without layout spaces");
    need(member("hot")->accessibleDescription().startsWith("Live update ready") &&
         member("waiting")->accessibleDescription().startsWith("Waiting for idle") &&
         member("linked")->accessibleDescription().startsWith("Review separately") &&
         member("conflict")->accessibleDescription().startsWith("Unavailable"),
         "each decision is available before submitting through keyboard or pointer");
    const auto theme = eTheme->getThemeMode();
    auto* summary = child<QLabel>(review, "PluginRuntimeGroupSummary");
    for (const auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
        eTheme->setThemeMode(mode);
        until("group summary and descriptions follow the theme", [&] {
            const auto ink = eTheme->getThemeColor(mode, ElaThemeType::BasicText).rgb();
            return summary->palette().color(QPalette::WindowText).rgb() == ink &&
                child<QLabel>(review, "PluginRuntimeGroupStatus")->palette().color(QPalette::WindowText).rgb() == ink;
        });
    }
    eTheme->setThemeMode(theme);
    for (const auto& key : {"waiting", "restart", "failure"}) member(key)->setChecked(true);
    selectLive()->click();
    for (const auto& key : ids)
        need(member(key)->isChecked() == (key == "hot"), "one click selects only the idle verified live update");
    need(installed.isEmpty(), "shortcut does not submit");
    apply()->click();
    until("one independent update is complete", [&] { return !apply()->isVisible(); });
    need(installed == QStringList{"hot"} && !locate("hot").pending && locate("restart").version == "1.0.0",
         "hot-only selection leaves other versions untouched");
    review->reject();
    review = open();
    until("verified candidates ready again", [&] { return member("unverified")->isEnabled(); });
    need(!member("hot") && !selectLive()->isEnabled(), "the active version is not requested again");
    for (const auto& key : {"waiting", "restart", "failure", "unverified"}) member(key)->setChecked(true);
    apply()->click();
    until("mixed operation settles", [&] { return !apply()->isVisible(); });
    QStringList expected{"hot", "restart", "failure", "unverified", "waiting"};
    need(installed == expected && locate("restart").pending && !locate("waiting").pending &&
         status("restart").contains("Restart workbench") && status("failure").contains("Changed during review") &&
         status("unverified").contains("Could not verify"), "partial outcome and deferred version remain distinct");
    review->reject();
    pauseCommit = true;
    review = open();
    until("two retry candidates can be selected", [&] { return member("unverified")->isEnabled(); });
    member("failure")->setChecked(true);
    member("unverified")->setChecked(true);
    apply()->click();
    expected.append("failure");
    until("first retry is in flight", [&] { return installed == expected; });
    review->reject();
    need(review->isVisible() && member("unverified")->accessibleDescription().startsWith("Not applied"),
         "cancel leaves the active commit alone and releases later previews");
    onCommit.reject(makeError(ErrorCode::ConfigConflict, "Last operation failed"));
    until("cancel keeps the current result", [&] { return !apply()->isVisible(); });
    need(installed == expected && status("failure").contains("Last operation failed"),
         "a late failure cannot submit a cancelled member");
    review->reject();
    pause = true;
    review = open();
    until("download in flight", [&] { return bool(aborted); });
    need(status("linked").contains("99%") && !apply()->isEnabled(), "received bytes never imply installation");
    review->reject();
    need(aborted(), "closing review cancels unfinished downloads");
    paused.reject(makeError(ErrorCode::ConfigConflict, "cancelled"));
    const auto closed = shell.close();
    until("group review shuts down cleanly", [&] { return closed.isReady(); });
    closed.tryResult()->value();
    need(installed == expected, "a late completion must not apply more packages");
}

/** @brief 菜单、勾选、实际动作、过期选择与停止回执使用桌面真实控件和受控宿主。 */
void folderLifecycle()
{
    using host::Action;
    using workbench::SuiteReason;
    const QStringList ids{"org.loom.ai.llm", "org.loom.ai.session", "org.loom.ai.ui", "org.loom.ai.compaction"};
    const QStringList names{"Loom AI LLM", "Loom AI Session", "Loom AI UI", "Loom AI Compaction"};
    auto scheduler = std::make_shared<qt::QtScheduler>();
    auto controls = std::make_shared<ExtensionControls>();
    QTemporaryDir profile;
    need(profile.isValid(), "suite preferences");
    std::vector<ExtensionItem> inventory;
    for (int i = 0; i < ids.size(); ++i) {
        ExtensionItem item;
        item.id = item.pluginId = ids[i];
        item.name = names[i];
        item.version = QStringList{"1.6.0", "0.14.0", "0.14.3", "0.6.0"}[i];
        item.packageHash = "package-" + item.id;
        inventory.push_back(item);
    }
    controls->list = [&] { return Result<std::vector<ExtensionItem>>::success(inventory); };
    controls->observe = [](auto) { return std::make_shared<int>(1); };
    controls->apply = [](auto, auto, auto, auto) -> Task<void> { throw std::runtime_error("individual write"); };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("download"); };
    int submissions = 0;
    std::shared_ptr<workbench::SuiteProgress> pending;
    Promise<void> deferred;
    plugin_runtime::ui::detail::SuiteAccess access;
    access.review = [&](const workbench::SuiteRequest& request) {
        need(request.members.size() == 4, "folder is the maximum scope");
        workbench::SuiteReview plan;
        for (const auto& item : inventory) {
            workbench::SuiteMember row{item.id, item.version, ids.first(), {}, SuiteReason::Ready, request.action};
            if (item.id == ids.last()) {
                row.root.clear();
                row.reason = SuiteReason::Independent;
            } else if (request.action == Action::Uninstall && item.id == ids.first()) {
                row.action = Action::Disable;
                row.reason = SuiteReason::Shared;
            }
            if (request.selected.contains(item.id)) {
                need(row.selectable(), "manual package was included in a mutation");
                if (request.action == Action::Enable) plan.order.append(item.id);
                else plan.order.prepend(item.id);
            }
            plan.members.append(row);
        }
        if (!plan.order.isEmpty()) plan.fingerprint = "review-" + QString::number(plan.order.size());
        return Result<workbench::SuiteReview>::success(std::move(plan));
    };
    access.apply = [&](workbench::SuiteRequest request, QString seal, std::shared_ptr<workbench::SuiteProgress> progress) {
        ++submissions;
        need(seal == "review-3" && request.action == Action::Uninstall && request.selected.size() == 3,
             "review choices and original fingerprint required");
        pending = progress;
        progress->completed.append(ids[2]);
        progress->current = ids[1];
        return deferred.task();
    };
    ElaShell shell(scheduler, profile.filePath("preferences.json").toStdString());
    shell.bindExtensions(controls, {}, {}, {}, access).value();
    shell.show().value();
    QWidget* window = nullptr;
    for (auto* widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && qobject_cast<ElaWindow*>(widget)) window = widget;
    need(window, "suite workbench");
    auto* layout = child<QAction>(window, "PluginRuntimeAppLayout");
    const QJsonObject initial{{"Conversation", QJsonArray::fromStringList(ids)}};
    layout->setData(initial);
    child<QAbstractButton>(window, "PluginRuntimeAppFolder")->click();
    const auto open = [&] {
        auto* manage = child<QToolButton>(window, "PluginRuntimeManageFolder");
        if (!manage->isVisible()) child<QAbstractButton>(window, "PluginRuntimeAppFolder")->click();
        manage->click();
        QPointer<QMenu> menu;
        for (auto* candidate : window->findChildren<QMenu*>("PluginRuntimeAppActions"))
            if (candidate->isVisible()) menu = candidate;
        need(menu, "suite menu");
        child<QAction>(menu, "PluginRuntimeManageSuite")->trigger();
        if (menu) menu->close();
        until("suite review opens", [] { return dialog("PluginRuntimeSuiteReview"); });
        return dialog("PluginRuntimeSuiteReview");
    };
    auto* review = open();
    const auto pick = [&] { return child<QPushButton>(review, "PluginRuntimeSuiteSelect"); };
    const auto submit = [&] { return child<QPushButton>(review, "PluginRuntimeSuiteApply"); };
    const auto close = [&] { return child<QPushButton>(review, "PluginRuntimeSuiteClose"); };
    const auto summary = [&] { return child<QLabel>(review, "PluginRuntimeSuiteSummary")->text(); };
    need(!submit()->isEnabled(), "no default writes");
    pick()->click();
    need(submit()->isEnabled() && summary().indexOf(names[0]) < summary().indexOf(names[2]), "enable providers first");
    layout->setData(QJsonObject{{"Changed", QJsonArray::fromStringList(ids)}});
    need(!submit()->isEnabled() && !submissions, "invalidated folder cannot submit");
    close()->click();
    until("stale review closed", [] { return !dialog("PluginRuntimeSuiteReview"); });
    layout->setData(initial);
    review = open();
    auto modes = review->findChildren<QPushButton*>("PluginRuntimeSuiteMode");
    need(modes.size() == 3, "enable, disable and remove");
    modes[1]->click();
    pick()->click();
    need(summary().indexOf(names[2]) < summary().indexOf(names[0]), "disable consumers first");
    modes[2]->click();
    need(!submit()->isEnabled(), "changing action clears selection");
    QCheckBox* shared = nullptr;
    for (auto* row : review->findChildren<QCheckBox*>("PluginRuntimeSuiteMember"))
        if (row->property("PluginRuntimeExtensionId").toString() == ids.first()) shared = row;
    need(shared, "shared selection");
    shared->click();
    need(submit()->isEnabled() && submit()->text() == desktopText("configuration.disable"),
         "shared selection can only disable the app in this workspace");
    shared->click();
    pick()->click();
    need(submit()->text() == desktopText("extensions.suiteConfirmRemoval"),
         "a mixed selection must still confirm actual removals");
    int selected = 0;
    for (auto* row : review->findChildren<QCheckBox*>("PluginRuntimeSuiteMember")) {
        if (row->isChecked()) ++selected;
        if (row->property("PluginRuntimeExtensionId").toString() == ids.last())
            need(!row->isChecked() && !row->isEnabled(), "independent member must stay protected");
    }
    need(selected == 3, "only approved members can be selected");
    review->resize(490, 505);
    QTest::qWait(20);
    need(submit()->isVisible() && review->rect().contains(submit()->mapTo(review, submit()->rect().center())), "narrow window");
    submit()->click();
    need(submissions == 1 && pending && !pending->stop, "one confirmed request");
    close()->click();
    need(pending->stop && review->isVisible(), "stop after current step");
    pending->completed.append(ids[1]);
    pending->current.clear();
    deferred.reject(makeError(ErrorCode::OperationCancelled, "stopped <step>"));
    until("receipt after stop", [&] { return close()->isEnabled() && summary().contains('2') && summary().contains('3'); });
    need(child<QLabel>(review, "PluginRuntimeSuiteSummary")->toolTip().contains("stopped &lt;step&gt;"),
         "receipt keeps escaped failure details");
    close()->click();
    const auto closed = shell.close();
    until("suite workbench closes", [&] { return closed.isReady(); });
    closed.tryResult()->value();
}

/** @brief 发现清单不自动下载，以模块和来源匹配唯一新装包，并保留原有确认。 */
void extensionCatalogFlow()
{
    const auto& catalog = plugin_runtime::ui::detail::extensionCatalog();
    const auto* registered = plugin_runtime::ui::detail::catalogEntry("org.loom.ai.ui");
    need(registered && registered->online && !catalog.isEmpty(), "shipped UI registration");
    const auto& target = registered->item;
    const auto* language = plugin_runtime::ui::detail::catalogEntry("community.pluginruntime.language.zh-cn");
    need(language && language->online, "language catalog registration");
    const auto* local = plugin_runtime::ui::detail::catalogEntry("org.loom.platform.storage");
    need(local && !local->online, "multi-module source uses explicit local import");
    ExtensionPreview imported;
    imported.item = local->item;
    imported.sha256 = "package";
    const auto matches = [&] { return plugin_runtime::ui::detail::matchesCatalogInstall(local->item.id, imported); };
    need(matches(), "import is tied to its selected module and plugin");
    imported.item.pluginId = "other";
    need(!matches(), "unrelated plugin cannot use the same module name");
    imported.item = local->item;
    imported.installedHash = "concurrent-install";
    need(!matches(), "local import cannot overwrite an intervening installation");
    ExtensionRelease release{target.repository, "0.14.3", "asset.pluginpkg", "digest", {}, target.id, registered->repositoryId, 80};
    auto second = release;
    second.moduleId = "other";
    need(!plugin_runtime::ui::detail::catalogRelease(*registered, {release, release}) &&
         !plugin_runtime::ui::detail::catalogRelease(*registered, {second}) &&
         !plugin_runtime::ui::detail::catalogRelease(*local, {release}),
         "neither ambiguity nor another module is an acceptable fallback");
    ExtensionItem conflict;
    conflict.id = "conflict";
    conflict.moduleId = target.id;
    ExtensionItem reference;
    reference.id = "retained";
    reference.pluginId = target.pluginId;
    reference.missing = true;
    const auto unique = plugin_runtime::ui::detail::discoverExtensions({conflict, reference});
    need(!unique.contains(&target) && unique.size() + 1 == catalog.size(), "existing identities win without duplicates");
    auto scheduler = std::make_shared<qt::QtScheduler>();
    auto controls = std::make_shared<ExtensionControls>();
    QTemporaryDir profile;
    need(profile.isValid(), "private catalog preferences");
    ElaShell shell(scheduler, profile.filePath("preferences.json").toStdString());
    std::vector<ExtensionItem> inventory;
    int lookups = 0, downloads = 0, installed = 0;
    controls->list = [&] { return Result<std::vector<ExtensionItem>>::success(inventory); };
    controls->observe = [](auto) { return std::make_shared<int>(1); };
    controls->apply = [](auto, auto, auto, auto) -> Task<void> { throw std::runtime_error("catalog bypassed confirmation"); };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected local preview"); };
    Promise<std::vector<ExtensionRelease>> checking;
    int checks = 0;
    controls->findGitHub = [&](QString url) {
        ++checks;
        auto* page = top("PluginRuntimeExtensionDialog");
        need(page && page->isVisible() && child<QTabWidget>(page, "PluginRuntimeExtensionTabs")->isVisible(),
             "release metadata is requested only after the details page is shown");
        if (url == language->item.repository + "/releases/latest") return checking.task();
        Promise<std::vector<ExtensionRelease>> response;
        ++lookups;
        if (url == target.repository) {
            // 管理器按仓库枚举所有历史版本。同一个模块会有多个符合契约的发行描述。
            auto previous = release;
            previous.version = "0.14.2";
            previous.sha256 = "old";
            response.resolve({release, previous});
        } else {
            need(url == target.repository + "/releases/latest", "only query the designated latest release");
            auto incoming = release;
            if (lookups == 1) ++incoming.repositoryId;
            response.resolve({second, incoming});
        }
        return response.task();
    };
    Promise<ExtensionPreview> slow;
    ExtensionCancellation cancelled;
    controls->previewGitHub = [&](ExtensionRelease selected, ExtensionCancellation cancel, ExtensionProgress progress) {
        need(selected.moduleId == target.id && selected.repositoryId == release.repositoryId &&
             selected.version == release.version && selected.sha256 == release.sha256, "one exact release");
        ++downloads;
        if (downloads == 1) {
            cancelled = std::move(cancel);
            progress(36, 80);
            return slow.task();
        }
        progress(80, 80);
        ExtensionPreview review;
        review.item = target;
        review.item.version = selected.version;
        review.item.packageHash = review.sha256 = selected.sha256;
        review.path = "asset.pluginpkg";
        review.sourceRepository = selected.repository;
        review.sourceRepositoryId = selected.repositoryId;
        review.download = std::make_shared<int>(1);
        if (downloads == 2 || downloads == 4) review.installedHash = "installed-during-download";
        if (downloads == 5) review.item.pluginId = "wrong-plugin";
        Promise<ExtensionPreview> response;
        response.resolve(review);
        return response.task();
    };
    controls->installReviewed = [&](const ExtensionPreview& review) {
        need(review.item.id == target.id && review.installedHash.isEmpty() && review.download,
             "commit must use the reviewed new-install lease");
        if (downloads == 3) {
            Promise<void> refused;
            refused.reject(makeError(ErrorCode::ConfigConflict, "write failed"));
            return refused.task();
        }
        ++installed;
        inventory.push_back(review.item);
        return completedTask();
    };
    shell.bindExtensions(controls).value();
    shell.show().value();
    QWidget* window = nullptr;
    for (auto* w : QApplication::topLevelWidgets())
        if (w->isVisible() && qobject_cast<ElaWindow*>(w)) window = w;
    need(window, "catalog workbench");
    const auto category = child<QToolButton>(window, "PluginRuntimeHomeExtensionCategory");
    const auto find = [&](const QString& id) -> QAbstractButton* {
        for (auto* button : window->findChildren<QAbstractButton*>("PluginRuntimeCatalogApp"))
            if (button->isVisible() && button->property("PluginRuntimeExtensionId") == id) return button;
        return nullptr;
    };
    need(!find(target.id) && inventory.empty() && lookups == 0, "opening a workbench makes no catalog requests");
    auto* summary = child<QLabel>(window, "PluginRuntimeInstanceSummary");
    need(summary->text().startsWith("0 extensions") && summary->toolTip() == summary->text(),
         "the status bar counts installed extensions, excluding catalog entries");
    category->setChecked(true);
    until("catalog shows verified and local entries", [&] { return find(target.id) && find(local->item.id); });
    const auto* add = child<QWidget>(window, "PluginRuntimeHomeInstallCard");
    for (auto* tile : {find(target.id), find(local->item.id)}) {
        need(tile->size() == QSize(146, 78) && tile->size() == add->size(), "install tiles match import tile");
        need(tile->toolTip().contains("Built-in catalog") && tile->accessibleDescription().contains("Not Installed"),
             "both online and local catalog suggestions are labeled as uninstalled");
        const auto* install = child<QPushButton>(tile, "PluginRuntimePluginPackage");
        const auto* repository = child<QToolButton>(tile, "PluginRuntimeCatalogRepository");
        need(install->isVisible() && repository->isVisible() && !repository->geometry().intersects(install->geometry()) &&
             tile->rect().contains(repository->geometry().united(install->geometry())), "install and repository fit side by side");
    }
    auto* search = child<QLineEdit>(window, "PluginRuntimeHomeExtensionSearch");
    search->setText(target.id);
    need(!find(local->item.id) && find(target.id) && !lookups, "catalog search is offline");
    search->clear();
    need(find(language->item.id), "language appears in the catalog");
    find(language->item.id)->click();
    auto* details = dialog("PluginRuntimeExtensionDialog");
    need(details, "catalog lookup opens the existing review surface");
    auto* retry = child<QPushButton>(details, "PluginRuntimeExtensionRetry");
    auto* confirm = child<QPushButton>(details, "PluginRuntimeExtensionConfirm");
    auto* cancel = child<QPushButton>(details, "PluginRuntimeExtensionCancel");
    auto* header = child<QWidget>(details, "PluginRuntimeExtensionHeaderActions");
    auto* progress = child<QProgressBar>(details, "PluginRuntimeExtensionDownloadProgress");
    auto* status = child<QLabel>(details, "PluginRuntimeExtensionStatus");
    auto* sections = child<QTabWidget>(details, "PluginRuntimeExtensionTabs");
    auto* download = child<QPushButton>(details, "PluginRuntimeExtensionDownload");
    need(!checks && !header->isVisible() && sections->isVisible() && cancel->isVisible() && cancel->isEnabled() &&
         !confirm->isVisible() && !retry->isVisible() && !download->isVisible(),
         "the first frame contains local details before lookup, with no management or download action");
    need(child<QLabel>(details, "PluginRuntimeExtensionTitle")->text() == language->item.name &&
         child<QLabel>(details, "PluginRuntimeExtensionMetadata")->text().contains(language->item.publisher) &&
         child<QTextBrowser>(details, "PluginRuntimeExtensionDescription")->toPlainText().contains(language->item.repository) &&
         progress->isVisible() && progress->maximum() == 0 && status->text() == desktopText("extensions.findingGitHubRelease"),
         "the pending release keeps the registered identity and repository");
    const auto geometry = details->geometry();
    need(details->windowTitle() == desktopText("extensions.extensionDetails") && progress->height() <= 4 &&
         progress->geometry().bottom() < sections->geometry().top(), "a thin progress line precedes the original detail tabs");
    details->close();
    QTest::qWait(30);
    need(checks == 0 && !downloads, "closing before first paint cancels queued discovery");
    find(language->item.id)->click();
    until("metadata after first paint", [&] { return checks == 1; });
    checking.resolve({});
    until("incompatible descriptor offers explicit same-module import", [&] {
        return retry->isVisible() && retry->text() == desktopText("extensions.installLocalCatalog");
    });
    need(!lookups && !downloads && !installed && !confirm->isVisible(), "no implicit fallback to a different release");
    need(!progress->isVisible() && !header->isVisible() && sections->isVisible() && !download->isVisible() &&
         details->geometry() == geometry && cancel->text() == desktopText("extensions.close"),
         "failed lookup keeps the current details and offers recovery");
    details->close();
    find(target.id)->click();
    until("wrong repository identity rejected", [&] {
        return retry->isVisible() && retry->text() == desktopText("extensions.retry");
    });
    need(downloads == 0 && !confirm->isVisible() && !installed, "never download an unrelated release");
    retry->click();
    until("matching release is ready for inspection", [&] { return download->isVisible() && download->isEnabled(); });
    need(!progress->isVisible() && !downloads && !installed && !confirm->isVisible() && details->geometry() == geometry &&
         child<QTextEdit>(details, "PluginRuntimeExtensionVersion")->toPlainText() == release.version &&
         child<QTextBrowser>(details, "PluginRuntimeExtensionDescription")->toPlainText().contains(release.sha256) &&
         child<QTextEdit>(details, "PluginRuntimeExtensionSource")->toPlainText() == "GitHub",
         "a matching release exposes its version, source and digest without implicitly fetching it");
    QTest::mouseClick(download, Qt::LeftButton);
    download->click();
    until("catalog lookup can be cancelled", [&] { return downloads == 1 && cancel->isEnabled(); });
    need(!header->isVisible() && sections->isVisible() && !download->isEnabled(), "transfer leaves details readable and disables duplicate downloads");
    const auto rect = details->geometry();
    need(rect == geometry, qPrintable(QStringLiteral("transfer changed the frame from %1,%2 %3x%4 to %5,%6 %7x%8, minimum %9x%10")
        .arg(geometry.x()).arg(geometry.y()).arg(geometry.width()).arg(geometry.height())
        .arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height())
        .arg(details->minimumWidth()).arg(details->minimumHeight())));
    need(progress->isVisible() && progress->value() == 45, "byte progress updates the thin line");
    need(!progress->isTextVisible() && status->text().contains("45%"), "known download progress appears once");
    need(cancel->text() == desktopText("extensions.cancel"), "transfer can be cancelled");
    const auto track = progress->grab().toImage();
    need(track.pixelColor(track.width() / 5, track.height() / 2) !=
         track.pixelColor(track.width() * 4 / 5, track.height() / 2), "track and completed segment are both painted");
    cancel->click();
    until("closing aborts the catalog transfer", [&] { return cancelled(); });
    slow.reject(makeError(ErrorCode::ConfigConflict, "cancelled"));
    if (details->isVisible()) details->close();
    find(target.id)->click();
    until("reopening fetches release details only", [&] { return download->isEnabled() && download->isVisible(); });
    need(downloads == 1 && !installed, "no transfer without the second explicit click");
    download->click();
    until("mismatched install state cannot turn into an update", [&] { return downloads == 2 && retry->isVisible(); });
    need(!confirm->isVisible() && !installed, "unexpected overwrite is rejected");
    retry->click();
    until("review the actual package before the first write", [&] { return confirm->isVisible() && confirm->isEnabled(); });
    need(downloads == 3 && installed == 0 && inventory.empty(), "reviewing is read only");
    need(!header->isVisible() && sections->isVisible() && sections->currentIndex() == 0 &&
         sections->currentWidget() == child<QScrollArea>(details, "PluginRuntimeExtensionReviewPage") &&
         !progress->isVisible(), "the first page is the actual review without stale download controls");
    confirm->click();
    until("failed commit asks for a fresh preview", [&] { return retry->isVisible() && !confirm->isEnabled(); });
    for (int attempt : {4, 5}) {
        retry->click();
        until("retries preserve the original intent", [&] { return downloads == attempt && retry->isVisible(); });
        need(!confirm->isVisible() && !installed, "retry cannot broaden a new installation into an update");
    }
    retry->click();
    until("retry completes only on the same package", [&] { return downloads == 6 && confirm->isEnabled(); });
    confirm->click();
    until("the installed extension is removed from discovery", [&] { return installed == 1 && !find(target.id); });
    until("the global counter reflects the installation", [&] { return summary->text().startsWith("1 extensions"); });
    const auto closed = shell.close();
    until("catalog workbench closes", [&] { return closed.isReady(); });
    closed.tryResult()->value();
}
