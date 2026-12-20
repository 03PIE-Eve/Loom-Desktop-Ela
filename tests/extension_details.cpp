/** @file extension_details.cpp
 * @brief 验证扩展卡片、详情、换版审阅与桌面选择。
 */
#include "ela_shell_p.hpp"
#include <plugin_runtime/ui/extensions.hpp>
#include <ElaFocusAppearance.h>
#include <ElaPushButton.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>
#include <ElaWindow.h>
#include <QAccessible>
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QMenu>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>
#include <cmath>
#include <stdexcept>

using namespace plugin_runtime;
using namespace plugin_runtime::ui;
namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

void expect(const char* phase, const std::function<bool()>& done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 4000) QTest::qWait(5);
    require(done(), phase);
}

template <class T> T* child(QWidget* root, const char* id)
{
    auto widget = root->findChild<T*>(QString::fromLatin1(id));
    require(widget != nullptr, id);
    return widget;
}

QWidget* card(QWidget* home, const QString& moduleId)
{
    for (auto candidate : home->findChildren<QWidget*>("PluginRuntimePluginCard"))
        if (candidate->property("PluginRuntimeExtensionId").toString() == moduleId && candidate->isVisible())
            return candidate;
    return nullptr;
}

QWidget* visibleDetails()
{
    for (auto top : QApplication::topLevelWidgets())
        if (top->objectName() == "PluginRuntimeExtensionDialog" && top->isVisible()) return top;
    return nullptr;
}

void clickHomeTarget(QWidget* target, const QPoint& position)
{
    auto window = target->window();
    window->activateWindow();
    if (auto scroll = child<QWidget>(window, "PluginRuntimeWelcomePage")->findChild<QScrollArea*>())
        scroll->ensureWidgetVisible(target);
    expect("home target is visible for native mouse input", [&] {
        return window->isActiveWindow() && target->visibleRegion().contains(position);
    });
    QTest::mouseClick(window->windowHandle(), Qt::LeftButton, Qt::NoModifier, target->mapTo(window, position));
    expect("native home click opens extension details", [] { return bool(visibleDetails()); });
}

bool buttonEmphasis(const QAbstractButton* button, bool emphasized)
{
    const auto ela = qobject_cast<const ElaPushButton*>(button);
    const auto role = emphasized ? ElaThemeType::PrimaryNormal : ElaThemeType::BasicBaseAlpha;
    return ela && ela->getLightDefaultColor() == eTheme->getThemeColor(ElaThemeType::Light, role) &&
           ela->getDarkDefaultColor() == eTheme->getThemeColor(ElaThemeType::Dark, role);
}

double luminance(const QColor& color)
{
    const auto linear = [](double value) {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

QRect boundsIn(QWidget* dialog, QWidget* widget)
{
    return {widget->mapTo(dialog, QPoint{}), widget->size()};
}

QColor surfacePixel(QWidget* dialog, QWidget* field)
{
    const auto frame = dialog->grab();
    const auto point = field->mapTo(dialog, QPoint(field->width() - 4, field->height() - 5));
    return frame.toImage().pixelColor(point * frame.devicePixelRatioF());
}

void checkTabText(QWidget* dialog, QWidget* widget, QRect textArea, bool dark, QColor surface = {})
{
    require(widget->isVisible(), "extension tab text visible");
    textArea.translate(boundsIn(dialog, widget).topLeft());
    const auto frame = dialog->grab();
    const auto scale = frame.devicePixelRatioF();
    const auto image = frame.toImage().copy(QRect(textArea.topLeft() * scale, textArea.size() * scale));
    require(!image.isNull(), "render extension tab text");
    // Most fixture text leaves its right edge empty. Wrapped identifiers can fill that whole line.
    if (!surface.isValid()) surface = image.pixelColor(image.width() - 2, image.height() / 2);
    const auto background = luminance(surface);
    int readablePixels = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto ink = luminance(image.pixelColor(x, y));
            const auto contrast = dark ? (ink + 0.05) / (background + 0.05) : (background + 0.05) / (ink + 0.05);
            if (contrast >= 4.5 && ++readablePixels >= 8) return;
        }
    }
    throw std::runtime_error(QStringLiteral("%1 has insufficient rendered contrast in %2 theme, background %3")
        .arg(widget->objectName(), dark ? QStringLiteral("dark") : QStringLiteral("light"),
             surface.name(QColor::HexArgb)).toStdString());
}

void checkReadme(QWidget* dialog, QTextBrowser* reader)
{
    const auto document = reader->document();
    bool heading = false, list = false, anchor = false;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        heading |= block.blockFormat().headingLevel() == 1 && block.text() == QStringLiteral("开始使用");
        list |= block.textList() && block.text() == QStringLiteral("打开工作区。");
        for (auto part = block.begin(); !part.atEnd(); ++part)
            anchor |= part.fragment().charFormat().anchorHref() == QStringLiteral("https://example.invalid/editor");
    }
    require(heading && list && anchor, "README has actual heading, list and link formatting");

    auto sidebar = child<QScrollArea>(dialog, "PluginRuntimeExtensionInstallInfo");
    expect("wide README and narrower installation sidebar share the detail area", [&] {
        const auto readerBounds = boundsIn(dialog, reader);
        const auto sidebarBounds = boundsIn(dialog, sidebar);
        return reader->isVisible() && sidebar->isVisible() && readerBounds.right() < sidebarBounds.left() &&
               readerBounds.width() > sidebarBounds.width() && readerBounds.bottom() > sidebarBounds.top() &&
               sidebarBounds.bottom() > readerBounds.top();
    });
    expect("long README scrolls independently", [&] { return reader->verticalScrollBar()->maximum() > 0; });
    const auto sidebarPosition = sidebar->verticalScrollBar()->value();
    reader->verticalScrollBar()->setValue(reader->verticalScrollBar()->maximum());
    require(sidebar->verticalScrollBar()->value() == sidebarPosition, "reading does not scroll the sidebar");
    reader->verticalScrollBar()->setValue(0);
}

QAction* menuAction(const QMenu* menu, const QString& caption)
{
    if (!menu) return nullptr;
    for (auto action : menu->actions())
        if (action->text().contains(caption)) return action;
    return nullptr;
}

constexpr const char* headerActions[] = {
    "PluginRuntimeExtensionPrimary", "PluginRuntimeExtensionPackage", "PluginRuntimeExtensionPackageOptions",
    "PluginRuntimeExtensionMore"};

void checkHeaderControls(QWidget* dialog)
{
    for (const auto* id : headerActions)
        require(child<QWidget>(dialog, id)->isVisible(), id);
    require(!dialog->findChild<QWidget*>("PluginRuntimeExtensionWorkspaceOptions"),
            "enablement switch has no secondary button");
    const auto autoUpdate = child<QCheckBox>(dialog, "PluginRuntimeExtensionAutoUpdate");
    require(autoUpdate->isVisible() && !autoUpdate->isEnabled() && !autoUpdate->isChecked(),
            "auto update is presented without claiming an unsupported capability");
    require(!dialog->findChild<QLabel*>("PluginRuntimeExtensionInstallCount") && !dialog->findChild<QLabel*>("PluginRuntimeExtensionRating"),
            "details use repository stars in the metadata row");
}

void checkConfirmation(QWidget* dialog, const QString& caption)
{
    checkHeaderControls(dialog);
    for (const auto* id : headerActions)
        require(!child<QWidget>(dialog, id)->isEnabled(), id);
    const auto confirm = child<QPushButton>(dialog, "PluginRuntimeExtensionConfirm");
    require(confirm->isVisible() && confirm->isEnabled() && confirm->text() == caption &&
            child<QPushButton>(dialog, "PluginRuntimeExtensionCancel")->isVisible(),
            "package confirmation has its own controls");
}

void chooseFile(const QString& path)
{
    QTimer::singleShot(0, [path] {
        if (auto dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            dialog->selectFile(path);
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        }
    });
}

void askToUninstall(QWidget* dialog)
{
    auto uninstall = child<QPushButton>(dialog, "PluginRuntimeExtensionPackage");
    require(uninstall->isVisible() && uninstall->isEnabled(), "direct uninstall action");
    QTest::mouseClick(uninstall, Qt::LeftButton);
    checkConfirmation(dialog, QStringLiteral("Confirm Uninstall"));
}

void checkUpdatedChangelogAcrossRestart(const std::shared_ptr<qt::QtScheduler>& scheduler)
{
    QTemporaryDir profile;
    require(profile.isValid(), "restart fixture profile");
    const auto preferences = profile.filePath("settings.json").toStdString();
    ExtensionItem item;
    item.id = "org.test.language.es";
    item.kind = ExtensionKind::Language;
    item.name = "Spanish";
    item.version = "1.0.0";
    item.packageHash = "installed-language";
    item.readme = "<!-- plugin_runtime:readme-locales -->\n"
                  "<!-- plugin_runtime:locale en -->\nProduct introduction in English.\n"
                  "<!-- plugin_runtime:locale es -->\nIntroduccion en espanol.";
    item.changelog = "# Spanish 1.0\n\nOriginal release notes.";
    ExtensionRelease release{"https://github.com/example/spanish", "1.1.0", "spanish.pluginpkg", "updated-language", {}, item.id, 17, 100};
    auto candidate = item;
    candidate.repository = release.repository;
    candidate.version = release.version;
    candidate.packageHash = release.sha256;
    candidate.changelog = "# Spanish 1.1\n\nNew translations.";
    candidate.update.reset();
    auto controls = std::make_shared<ExtensionControls>();
    int downloads = 0, installations = 0;
    controls->list = [&] { return Result<std::vector<ExtensionItem>>::success({item}); };
    std::weak_ptr<std::function<void()>> observer;
    controls->observe = [&](auto callback) {
        auto token = std::make_shared<std::function<void()>>(std::move(callback));
        observer = token;
        return token;
    };
    controls->preview = [](QString) -> Task<ExtensionPreview> { throw std::runtime_error("unexpected file preview"); };
    controls->apply = [](ExtensionAction, QString, QString, QString) -> Task<void> {
        throw std::runtime_error("unexpected extension action");
    };
    controls->availableUpdate = [&](const QString& id) -> std::optional<ExtensionRelease> {
        return id == item.id && item.update ? std::optional{release} : std::nullopt;
    };
    controls->previewGitHub = [&](auto, auto, auto) {
        ++downloads;
        Promise<ExtensionPreview> download;
        download.resolve({candidate, "spanish.pluginpkg", release.sha256, item.version, item.packageHash,
                          release.repository, release.repositoryId, std::make_shared<int>(1)});
        return download.task();
    };
    controls->installReviewed = [&](const ExtensionPreview&) {
        ++installations;
        if (installations == 1) {
            item.pending = true;
            item.update.reset();
            item.actions = {ExtensionAction::Restart};
        } else if (installations == 2) {
            return failedTask(makeError(ErrorCode::ConfigConflict, "Update requires manual retry."));
        } else {
            item = candidate;
        }
        return completedTask();
    };
    const auto languageCard = [&] {
        QWidget* home = nullptr;
        for (auto window : QApplication::topLevelWidgets()) {
            if (window->isVisible() && qobject_cast<ElaWindow*>(window))
                home = window->findChild<QWidget*>("PluginRuntimeWelcomePage");
        }
        require(home != nullptr, "restart fixture workbench");
        const auto extension = card(home, item.id);
        require(extension != nullptr, "restart fixture extension card");
        return extension;
    };
    const auto changelogDot = [&] { return child<QWidget>(languageCard(), "PluginRuntimePluginChangelogDot"); };
    const auto openLanguageDetails = [&] {
        QTest::mouseClick(languageCard(), Qt::LeftButton, Qt::NoModifier, QPoint(3, 3));
        expect("language extension opens its details", [&] { return bool(visibleDetails()); });
        return child<QCheckBox>(visibleDetails(), "PluginRuntimeExtensionAutoUpdate");
    };
    {
        ElaShell shell(scheduler, preferences);
        shell.bindExtensions(controls).value();
        shell.show().value();
        const auto automatic = openLanguageDetails();
        require(automatic->isEnabled() && !automatic->isChecked() &&
                automatic->toolTip().contains("Install Extension from GitHub"), "older language packs can opt in before authorizing a source");
        automatic->click();
        QTest::qWait(20);
        require(automatic->isChecked() && downloads == 0, "opting in waits for a verified release candidate");
        const auto close = shell.close();
        expect("first language fixture closes", [&] { return close.isReady() && !visibleDetails(); });
        close.tryResult()->value();
    }
    {
        ElaShell shell(scheduler, preferences);
        shell.bindExtensions(controls).value();
        shell.show().value();
        const auto previousLocale = QLocale();
        QLocale::setDefault(QLocale(QLocale::Spanish, QLocale::Spain));
        const auto automatic = openLanguageDetails();
        require(automatic->isEnabled() && automatic->isChecked() && downloads == 0,
                "opt-in survives reopening with no approved release yet");
        item.repository = candidate.repository;
        item.update = ExtensionUpdate{release.version};
        const auto approvedSource = observer.lock();
        require(bool(approvedSource), "updated source inventory observer");
        (*approvedSource)();
        expect("staged update reports restart", [&] {
            const auto details = visibleDetails();
            return details && child<QPushButton>(details, "PluginRuntimeExtensionPackage")->text() == "Restart";
        });
        require(downloads == 1 && installations == 1, "an opted-in language pack installs its first authorized candidate");
        QLocale::setDefault(previousLocale);
        const auto details = visibleDetails();
        const auto language = child<QComboBox>(details, "PluginRuntimeExtensionIntroductionLanguage");
        const auto introduction = child<QTextBrowser>(details, "PluginRuntimeExtensionDescription");
        const auto notes = child<QTextBrowser>(details, "PluginRuntimeExtensionChangelog");
        require(language->isVisible() && language->count() == 2 && language->currentData().toString() == "es" &&
                introduction->toPlainText().contains("Introduccion en espanol"), "introduction uses the workspace locale");
        language->setCurrentIndex(language->findData("en"));
        require(introduction->toPlainText().contains("Product introduction in English"), "language selection updates introduction");
        item.readme.replace("Product introduction in English", "Refreshed English introduction");
        const auto refresh = observer.lock();
        require(bool(refresh), "language fixture inventory observer");
        (*refresh)();
        require(language->currentData().toString() == "en" && introduction->toPlainText().contains("Refreshed English introduction"),
                "same-extension refresh retains introduction language");
        require(notes->toPlainText().contains("Original release notes"),
                "pending update retains the prior version changelog");
        require(!changelogDot()->isVisible(), "pending update has no unread changelog dot");
        auto sections = child<QTabWidget>(details, "PluginRuntimeExtensionTabs");
        QTest::mouseClick(sections->tabBar(), Qt::LeftButton, Qt::NoModifier,
                          sections->tabBar()->tabRect(sections->indexOf(notes)).center());
        require(notes->isVisible(), "pending update can display the prior installed version's notes");
        QSettings pending(profile.filePath("extension-updates.ini"), QSettings::IniFormat);
        require(pending.value("updatedChangelog").toStringList().contains(release.version),
                "reading the prior version never consumes the pending version's unread marker");
        const auto close = shell.close();
        expect("staged update shell closes", [&] { return close.isReady() && !visibleDetails(); });
        close.tryResult()->value();
    }
    item = candidate;
    {
        ElaShell shell(scheduler, preferences);
        shell.bindExtensions(controls).value();
        require(!visibleDetails(), "restoring unread markers never opens details");
        shell.show().value();
        expect("relaunch projects the active update on its card", [&] { return changelogDot()->isVisible(); });
        require(!visibleDetails(), "a single unread update does not open a window after startup");
        const auto extension = languageCard();
        const auto icon = child<QLabel>(extension, "PluginRuntimePluginIcon");
        const auto artwork = icon->pixmap(Qt::ReturnByValue);
        const auto scale = icon->devicePixelRatioF();
        const auto expectedPixels = icon->size() * scale;
        require(qFuzzyCompare(artwork.devicePixelRatio(), scale) && artwork.size() == expectedPixels,
                qPrintable(QStringLiteral("card icon has %1x%2 pixels at DPR %3; expected %4x%5 at DPR %6")
                    .arg(artwork.width()).arg(artwork.height()).arg(artwork.devicePixelRatio())
                    .arg(expectedPixels.width()).arg(expectedPixels.height()).arg(scale)));
        const QColor packageColor("#b5347f");
        QImage packageArtwork(192, 96, QImage::Format_ARGB32);
        packageArtwork.fill(packageColor);
        QBuffer encoded(&item.icon);
        require(encoded.open(QIODevice::WriteOnly) && packageArtwork.save(&encoded, "PNG"), "encode package artwork");
        const auto refreshArtwork = observer.lock();
        require(bool(refreshArtwork), "package artwork inventory observer");
        (*refreshArtwork)();
        expect("real PNG retains aspect ratio and color at the device scale", [&] {
            const auto package = icon->pixmap(Qt::ReturnByValue);
            return qFuzzyCompare(package.devicePixelRatio(), scale) &&
                   package.size() == QSize(expectedPixels.width(), expectedPixels.height() / 2) &&
                   package.toImage().pixelColor(package.rect().center()) == packageColor;
        });
        const auto badge = changelogDot();
        const auto iconBounds = boundsIn(extension, icon);
        const auto badgeBounds = boundsIn(extension, badge);
        require(iconBounds.contains(badgeBounds) && badgeBounds.center().x() > iconBounds.center().x() &&
                badgeBounds.center().y() < iconBounds.center().y() &&
                badgeBounds.right() < boundsIn(extension, child<QLabel>(extension, "PluginRuntimePluginTitle")).left(),
                "unread badge stays beside the icon in its upper-right corner, outside the title row");
        require(!qobject_cast<QAbstractButton*>(badge), "unread badge has no separate button action");
        require(extension->grab().save(QCoreApplication::applicationDirPath() + "/extension-unread-card-" +
                                      QString::number(qRound(extension->devicePixelRatioF() * 100)) + ".png"),
                "save unread icon badge layout");
        clickHomeTarget(badge, badge->rect().center());
        expect("clicking the icon badge opens and consumes the active updated changelog", [&] {
            const auto details = visibleDetails();
            if (!details) return false;
            const auto changelog = child<QTextBrowser>(details, "PluginRuntimeExtensionChangelog");
            return child<QTabWidget>(details, "PluginRuntimeExtensionTabs")->currentWidget() == changelog &&
                changelog->toPlainText().contains("New translations") && !changelogDot()->isVisible();
        });
        require(child<QCheckBox>(visibleDetails(), "PluginRuntimeExtensionAutoUpdate")->isChecked(), "automatic update opt-in survives restart");
        visibleDetails()->close();
        release.version = "1.2.0";
        release.sha256 = "latest-language";
        item.update = ExtensionUpdate{release.version};
        candidate.version = release.version;
        candidate.packageHash = release.sha256;
        candidate.changelog = "# Spanish 1.2\n\nLatest translations.";
        QWidget* home = nullptr;
        for (auto window : QApplication::topLevelWidgets()) {
            if (window->isVisible() && qobject_cast<ElaWindow*>(window))
                home = window->findChild<QWidget*>("PluginRuntimeWelcomePage");
        }
        require(home != nullptr, "relaunched workbench");
        const auto refresh = observer.lock();
        require(bool(refresh), "automatic update observer");
        (*refresh)();
        expect("detected release auto-updates while closed and restores manual action on failure", [&] {
            const auto extension = card(home, item.id);
            return extension && downloads == 2 && installations == 2 && !visibleDetails() &&
                child<QPushButton>(extension, "PluginRuntimePluginPackage")->isEnabled();
        });
        (*refresh)();
        QTest::qWait(20);
        require(downloads == 2, "the same failed release does not loop");
        child<QPushButton>(card(home, item.id), "PluginRuntimePluginPackage")->click();
        expect("manual retry still installs the same release", [&] {
            const auto details = visibleDetails();
            if (!details) return false;
            const auto changelog = child<QTextBrowser>(details, "PluginRuntimeExtensionChangelog");
            return downloads == 3 && installations == 3 && !changelog->isVisible() && changelogDot()->isVisible() &&
                changelog->toPlainText().contains("Latest translations");
        });
        const auto updatedDetails = visibleDetails();
        const auto sections = child<QTabWidget>(updatedDetails, "PluginRuntimeExtensionTabs");
        const auto notes = child<QTextBrowser>(updatedDetails, "PluginRuntimeExtensionChangelog");
        QTest::mouseClick(sections->tabBar(), Qt::LeftButton, Qt::NoModifier,
                          sections->tabBar()->tabRect(sections->indexOf(notes)).center());
        expect("reading the immediately active changelog consumes its unread marker", [&] {
            const auto details = visibleDetails();
            return details && child<QTextBrowser>(details, "PluginRuntimeExtensionChangelog")->isVisible() && !changelogDot()->isVisible();
        });
        const auto close = shell.close();
        expect("relaunched shell closes", [&] { return close.isReady() && !visibleDetails(); });
        close.tryResult()->value();
    }
    QSettings saved(profile.filePath("extension-updates.ini"), QSettings::IniFormat);
    require(!saved.contains("updatedChangelog"), "shown changelog consumes its startup marker");
    {
        ElaShell shell(scheduler, preferences);
        shell.bindExtensions(controls).value();
        shell.show().value();
        expect("the read update remains installed after another launch", [&] { return bool(languageCard()); });
        require(!changelogDot()->isVisible() && !visibleDetails(), "read changelog never restores its badge on restart");
        const auto extension = languageCard();
        extension->window()->activateWindow();
        extension->setFocus(Qt::OtherFocusReason);
        expect("read card receives keyboard focus", [&] { return extension->hasFocus(); });
        QTest::keyClick(extension, Qt::Key_Return);
        expect("card keyboard input opens the read extension", [&] { return bool(visibleDetails()); });
        require(child<QTabWidget>(visibleDetails(), "PluginRuntimeExtensionTabs")->currentWidget() !=
                child<QTextBrowser>(visibleDetails(), "PluginRuntimeExtensionChangelog"),
                "opening an already-read extension keeps its ordinary detail target");
        const auto close = shell.close();
        expect("read-marker fixture closes", [&] { return close.isReady() && !visibleDetails(); });
        close.tryResult()->value();
    }
}
}

void extensionDetails()
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#ifdef Q_OS_WIN
    if (QApplication::platformName() == "offscreen")
        require(QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/msyh.ttc") >= 0,
                "system font for offscreen glyph rendering");
#endif
    auto scheduler = std::make_shared<qt::QtScheduler>();
    ElaShell shell(scheduler);
    auto controls = std::make_shared<ExtensionControls>();
    ExtensionItem desktop;
    desktop.id = "org.pluginruntime.desktop";
    desktop.name = "Ela";
    desktop.kind = ExtensionKind::Desktop;
    desktop.builtin = desktop.current = true;
    desktop.defaultOnNextLaunch = true;
    desktop.version = "1.0";
    desktop.publisher = "PluginRuntime";
    ExtensionItem business;
    business.id = "org.test.editor";
    business.moduleId = business.id + QString(120, QLatin1Char('x'));
    business.name = QStringLiteral("工作区编辑器");
    business.pluginId = "sample.editor";
    business.description = QStringLiteral("在当前工作区打开和编辑本地文件，按实例管理编辑器配置。");
    business.readme = QStringLiteral(
        "# 开始使用\n\n"
        "编辑器在本地工作区运行。每个实例可以使用不同的配置。\n\n"
        "- 打开工作区。\n"
        "- 启用编辑器实例，选择要编辑的文件。\n\n"
        "## 配置实例\n\n"
        "在 **工作区实例** 中选中目标，点击 **配置实例** 查看配置。"
        "详细选项见[编辑器使用说明](https://example.invalid/editor)。\n\n"
        "## 更新扩展\n\n"
        "展开卸载按钮旁的菜单，选择本地 `.pluginpkg` 文件。核对版本与文件摘要后确认安装。\n\n"
        "## 运行日志\n\n"
        "从齿轮菜单打开 **查看日志**，可以查看当前插件的输出。\n\n"
        "## 卸载和恢复\n\n"
        "卸载会保留工作区的实例配置。重新安装对应扩展后，可继续使用已有实例。\n\n");
    business.packageHash = "installed-hash";
    business.version = "1.10.0";
    business.changelog = QStringLiteral("# 1.10.0\n\n改进编辑功能。");
    business.defaultConfig = QStringLiteral("{\"autosave\":true}");
    business.categories << QStringLiteral("编辑工具");
    business.repository = "https://example.invalid/source";
    business.license = "MIT";
    business.packageBytes = 3072;
    business.installedAt = QDateTime::currentDateTimeUtc();
    business.publisher = "Test publisher";
    business.state = QStringLiteral("Some instances enabled");
    business.enablement = ExtensionEnablement::Mixed;
    business.instances = 2;
    business.actions = {ExtensionAction::Enable, ExtensionAction::Disable, ExtensionAction::ShowLogs,
                        ExtensionAction::Install, ExtensionAction::Uninstall, ExtensionAction::Recreate,
                        ExtensionAction::Recover};
    std::vector<ExtensionItem> inventory{desktop};
    controls->list = [&] { return Result<std::vector<ExtensionItem>>::success(inventory); };
    std::weak_ptr<std::function<void()>> observer;
    controls->observe = [&](std::function<void()> changed) {
        require(observer.expired(), "one inventory subscription per shell");
        auto token = std::make_shared<std::function<void()>>(std::move(changed));
        observer = token;
        return token;
    };
    const auto report = [&](Task<void> task) {
        task.thenOn(scheduler, [observer](const Result<void>&) {
            if (const auto changed = observer.lock()) (*changed)();
        });
        return task;
    };
    QTemporaryDir temporary;
    const auto path = temporary.filePath("editor.pluginpkg");
    QFile file(path);
    require(file.open(QFile::WriteOnly), "test file");
    file.close();
    Promise<ExtensionPreview> abandoned, reviewed;
    Promise<void> disabled, pendingPurge;
    std::vector<ExtensionAction> lifecycle;
    int previews = 0, installations = 0, disables = 0, removals = 0, clearedSettings = 0, purgeRequests = 0;
    bool failClearSettings = false;
    controls->preview = [&](QString selected) {
        require(selected == path, "chosen path");
        return ++previews == 1 ? abandoned.task() : reviewed.task();
    };
    controls->apply = [&](ExtensionAction action, QString id, QString selected, QString hash) {
        require(id == business.id, "selected identity");
        if (action == ExtensionAction::Install) {
            require(selected == path && hash == "reviewed-hash", "reviewed package");
            ++installations;
            inventory.push_back(business);
        } else if (action == ExtensionAction::Recreate || action == ExtensionAction::Recover) {
            require(selected.isEmpty() && hash == business.packageHash, "operate on the displayed installation");
            lifecycle.push_back(action);
            return completedTask();
        } else if (action == ExtensionAction::Disable) {
            require(selected.isEmpty() && hash == business.packageHash, "disable targets the reviewed workspace package");
            ++disables;
            auto& installed = inventory.back();
            installed.state = QStringLiteral("Disabled in this workspace");
            installed.enablement = ExtensionEnablement::Disabled;
            installed.actions.erase(installed.actions.begin() + 1);
            return report(disabled.task());
        } else {
            require((action == ExtensionAction::Uninstall || action == ExtensionAction::UninstallAndRemoveWorkspaceConfig ||
                     action == ExtensionAction::UninstallAndDeleteData) && selected.isEmpty(), "reviewed uninstall action");
            if (hash != inventory.back().packageHash)
                return report(failedTask(makeError(ErrorCode::ConfigConflict, "Installed version has changed.")));
            if (action == ExtensionAction::UninstallAndDeleteData) {
                require(!hash.isEmpty() && !inventory.back().missing, "full removal requires the reviewed installed package");
                ++purgeRequests;
                return report(pendingPurge.task());
            }
            if (action == ExtensionAction::UninstallAndRemoveWorkspaceConfig) {
                require(!hash.isEmpty() && !inventory.back().builtin,
                        "clearing settings requires a reviewed, installed package");
                if (failClearSettings)
                    return report(failedTask(makeError(ErrorCode::ConfigIo, "Could not write workspace configuration.")));
                ++clearedSettings;
            }
            ++removals;
            inventory.pop_back();
        }
        return report(completedTask());
    };
    shell.bindExtensions(controls, [&business](QString id) {
        Promise<qint64> count;
        if (id == business.id) count.resolve(12345);
        else count.reject(makeError(ErrorCode::DependencyMissing, "no repository"));
        return count.task();
    }).value();
    shell.show().value();
    QWidget* window = nullptr;
    for (auto top : QApplication::topLevelWidgets())
        if (qobject_cast<ElaWindow*>(top) && top->findChild<QAction*>("PluginRuntimeOpenExtensions")) window = top;
    require(window != nullptr, "extension shortcut");
    auto home = child<QWidget>(window, "PluginRuntimeWelcomePage");
    auto tabs = child<QTabBar>(window, "PluginRuntimePageTabs");
    const auto checkInitialSwitch = [](ElaToggleSwitch* control) {
        const qreal right = control->width() - control->height() / 2 - 2;
        require(control->getIsToggled() && qFuzzyCompare(control->property("circleCenterX").toReal(), right),
                "the initial checkbox state is already at the confirmed endpoint");
        for (auto* animation : control->findChildren<QPropertyAnimation*>())
            require(animation->propertyName() != "circleCenterX" || animation->state() != QAbstractAnimation::Running,
                    "the initial checkbox state must not start a position animation");
    };
    expect("home receives the installed desktop on startup", [&] { return card(home, desktop.id) != nullptr; });
    checkInitialSwitch(child<ElaToggleSwitch>(card(home, desktop.id), "PluginRuntimePluginActivation"));
    window->activateWindow();
    expect("activate workbench", [&] { return window->isActiveWindow(); });
    child<QAction>(window, "PluginRuntimeOpenSettings")->trigger();
    expect("left home before shortcut", [&] { return !home->isVisible(); });
    // Deliver window shortcuts through Qt's platform input path, including on Windows.
    QTest::keyClick(window->windowHandle(), Qt::Key_X, Qt::ControlModifier | Qt::ShiftModifier);
    expect("shortcut returns to home cards", [&] { return card(home, desktop.id) != nullptr; });
    require(!window->findChild<QWidget*>("PluginRuntimeExtensionsPage") && !visibleDetails(), "no extensions navigation node");
    const auto homeTabs = tabs->count();
    auto commands = child<QListView>(window, "PluginRuntimeCommandList");
    require(!commands->model()->match(commands->model()->index(0, 0), Qt::DisplayRole, QStringLiteral("Install Extension from File"), 1,
                                     Qt::MatchContains).isEmpty(), "install action in palette");

    const auto available = window->screen()->availableGeometry();
    QRect workbenchBounds(QPoint{}, QSize(780, 560).boundedTo(available.size()));
    workbenchBounds.moveCenter(available.center());
    window->setGeometry(workbenchBounds);
    chooseFile(path);
    child<QAction>(window, "PluginRuntimeInstallExtension")->trigger();
    expect("pending package review", [&] { return previews == 1 && visibleDetails(); });
    auto previewWindow = visibleDetails();
    const auto ownerSize = window->frameGeometry().size().boundedTo(available.size());
    const auto expectedSize = QSize(qRound(ownerSize.width() * 0.80), qRound(ownerSize.height() * 0.77));
    require(!previewWindow->isMaximized() &&
            window->frameGeometry().contains(previewWindow->frameGeometry()) &&
            (window->frameGeometry().center() - previewWindow->frameGeometry().center()).manhattanLength() <= 2 &&
            previewWindow->size() == expectedSize,
            qPrintable(QStringLiteral("detail geometry %1,%2 %3x%4, workbench %5,%6 %7x%8, expected %9x%10")
                .arg(previewWindow->frameGeometry().left()).arg(previewWindow->frameGeometry().top())
                .arg(previewWindow->width()).arg(previewWindow->height())
                .arg(window->frameGeometry().left()).arg(window->frameGeometry().top())
                .arg(window->frameGeometry().width()).arg(window->frameGeometry().height())
                .arg(expectedSize.width()).arg(expectedSize.height())));
    QTest::keyClick(visibleDetails(), Qt::Key_Escape);
    expect("dismiss pending review", [] { return !visibleDetails(); });
    QTest::mouseClick(card(home, desktop.id), Qt::LeftButton);
    expect("card opens desktop details", [] { return visibleDetails() != nullptr; });
    auto dialog = visibleDetails();
    auto title = child<QLabel>(dialog, "PluginRuntimeExtensionTitle");
    require(title->text() == desktop.name, "desktop identity");
    require(child<QTextEdit>(dialog, "PluginRuntimeExtensionSource")->toPlainText() == "Loom Installation" &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionDefaultSelection")->toPlainText() == "Default" &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionCurrentSelection")->toPlainText() == "Active",
            "installation ownership, next selection and current runtime are separate");
    checkHeaderControls(dialog);
    const auto protectedSwitch = child<ElaToggleSwitch>(dialog, "PluginRuntimeExtensionPrimary");
    checkInitialSwitch(protectedSwitch);
    require(!protectedSwitch->isEnabled() && protectedSwitch->getIsToggled() &&
            !child<QPushButton>(dialog, "PluginRuntimeExtensionPackage")->isEnabled() &&
            !child<QPushButton>(dialog, "PluginRuntimeExtensionPackageOptions")->isEnabled() &&
            child<QToolButton>(dialog, "PluginRuntimeExtensionMore")->isEnabled(),
            "protected desktop keeps unavailable controls and exposes its manage menu");
    abandoned.resolve({business, path, "stale-hash"});
    // Process the actual scheduled callback after returning to a different extension.
    auto barrier = completedTask().thenOn(scheduler, [](const Result<void>&) {});
    expect("abandoned review callback delivered", [&] { return barrier.isReady(); });
    require(title->text() == desktop.name && installations == 0, "late preview did not displace selected desktop");
    dialog->close();
    expect("desktop details dismissed", [] { return !visibleDetails(); });

    auto categoryView = child<QToolButton>(home, "PluginRuntimeHomeExtensionCategory");
    auto search = child<QLineEdit>(home, "PluginRuntimeHomeExtensionSearch");
    auto installCard = child<QWidget>(home, "PluginRuntimeHomeInstallCard");
    auto localInstall = child<QToolButton>(installCard, "PluginRuntimeHomeInstallFromFile");
    auto linkInstall = child<QToolButton>(installCard, "PluginRuntimeHomeInstallFromGitHub");
    auto installBanner = child<QToolButton>(home, "PluginRuntimeHomeInstallExtension");
    auto magnifier = child<QToolButton>(home, "PluginRuntimeOverviewSearch");
    require(magnifier->isChecked() && search->isVisible(), "Ctrl+Shift+X opens the search on Start");
    magnifier->click();
    expect("magnifier collapses the field in place", [&] { return !search->isVisible(); });
    require(categoryView->isVisible() && categoryView->isCheckable() && !categoryView->isChecked() &&
            categoryView->accessibleName() == QStringLiteral("Installed") && magnifier->isVisible() &&
            !search->isVisible() && installBanner->isVisible() && !localInstall->isVisible(),
            "install stays available with search collapsed");
    child<QAction>(window, "PluginRuntimeOpenExtensions")->trigger();
    expect("extension shortcut opens inline search with install controls", [&] {
        return search->isVisible() && search->width() > 90 && installBanner->isVisible() &&
               magnifier->isChecked() && !localInstall->isVisible();
    });
    const auto cardSize = card(home, desktop.id)->size();
    categoryView->setChecked(true);
    expect("not installed shows an install card with both sources", [&] {
        return installCard->isVisible() && installCard->size() == cardSize &&
            localInstall->isVisible() && localInstall->isEnabled() && linkInstall->isVisible() && !linkInstall->isEnabled() &&
            !card(home, desktop.id) && categoryView->accessibleName() == "Not Installed" && installBanner->isVisible() && search->isEnabled() &&
            !child<QLabel>(home, "PluginRuntimeHomeNoMatchingExtensions")->isVisible();
    });
    const auto fileControl = boundsIn(installCard, localInstall);
    const auto linkControl = boundsIn(installCard, linkInstall);
    require(fileControl.size() == linkControl.size() && fileControl.right() < linkControl.left() &&
            installCard->rect().contains(fileControl.united(linkControl)) &&
            fileControl.united(linkControl).center() == installCard->rect().center(),
            "the equal install controls are centered inside the card");
    require(localInstall->accessibleName() == QStringLiteral("Install Extension from File…") &&
            localInstall->toolTip() == localInstall->accessibleName() &&
            localInstall->focusPolicy() == Qt::StrongFocus, "local install control is accessible");
    chooseFile(path);
    localInstall->setFocus();
    QTest::keyClick(localInstall, Qt::Key_Space);
    expect("local install card shares the preview action", [&] { return previews == 2 && visibleDetails(); });
    dialog = visibleDetails();
    auto candidate = business;
    candidate.installedAt = {};
    reviewed.resolve({candidate, path, "reviewed-hash"});
    auto confirm = child<QPushButton>(dialog, "PluginRuntimeExtensionConfirm");
    expect("preview ready", [&] { return confirm->isVisible() && confirm->isEnabled(); });
    auto trust = child<QLabel>(dialog, "PluginRuntimeExtensionPackageReview");
    require(trust->isVisible() && trust->text().contains("reviewed-hash") && installations == 0, "digest before install");
    checkConfirmation(dialog, QStringLiteral("Confirm Installation"));
    confirm->click();
    expect("installation completes without changing the current category", [&] {
        return installations == 1 && !card(home, business.id) && localInstall->isVisible() && confirm->isHidden();
    });
    if (visibleDetails()) visibleDetails()->close();
    expect("return to home after installation", [] { return !visibleDetails(); });
    categoryView->setChecked(false);
    expect("installed shows new and existing local cards", [&] {
        return card(home, business.id) && card(home, desktop.id) && !localInstall->isVisible() &&
            installBanner->isVisible() && search->isEnabled();
    });
    window->resize(window->width() - 50, window->height() - 24);

    search->setText("test publisher SAMPLE.EDITOR");
    expect("home search matches publisher and plugin identity", [&] {
        return card(home, business.id) && !card(home, desktop.id);
    });
    categoryView->setChecked(true);
    expect("not installed does not apply the local query to the install card", [&] {
        return localInstall->isVisible() && !card(home, business.id) && search->isEnabled();
    });
    categoryView->setChecked(false);
    expect("returning to installed restores the local query", [&] {
        return card(home, business.id) && !card(home, desktop.id) && search->isEnabled() &&
            search->text() == QStringLiteral("test publisher SAMPLE.EDITOR");
    });
    search->setText("no matching extension");
    expect("home search shows an empty result", [&] {
        return !card(home, business.id) && child<QLabel>(home, "PluginRuntimeHomeNoMatchingExtensions")->isVisible();
    });
    search->clear();
    expect("clearing search restores all installed cards", [&] {
        return card(home, business.id) && card(home, desktop.id);
    });

    auto editorCard = card(home, business.id);
    auto desktopCard = card(home, desktop.id);
    for (const auto* id : {"PluginRuntimePluginActivation", "PluginRuntimePluginPackage"}) {
        const auto builtInAction = child<QWidget>(desktopCard, id);
        const auto businessAction = child<QWidget>(editorCard, id);
        require(builtInAction->isVisible() && !builtInAction->isEnabled() &&
                businessAction->isVisible() && businessAction->isEnabled(), id);
    }
    {
        const auto refresh = observer.lock();
        require(bool(refresh), "inventory observer active");
        auto& installed = inventory.back();
        const auto longTitle = business.name + QStringLiteral(" with a title long enough to exceed the card width");
        const auto longStatus = QStringLiteral("Some instances are still waiting for the workspace configuration\n"
                                               "before they can start");
        installed.name = longTitle;
        installed.state = longStatus;
        (*refresh)();
        expect("extension cards keep equal sizes and align text and actions with long rows", [&] {
            if (desktopCard->size() != editorCard->size()) return false;
            for (const auto* row : {"PluginRuntimePluginTitle", "PluginRuntimePluginPackage", "PluginRuntimePluginActivation"}) {
                if (child<QWidget>(desktopCard, row)->mapTo(desktopCard, QPoint{}).y() !=
                    child<QWidget>(editorCard, row)->mapTo(editorCard, QPoint{}).y()) return false;
            }
            return true;
        });
        const auto cardTitle = child<QLabel>(editorCard, "PluginRuntimePluginTitle");
        const auto fitsOneLine = [](QLabel* label, const QString& original) {
            return !label->wordWrap() && label->text().size() < original.size() &&
                   label->fontMetrics().horizontalAdvance(label->text()) <= label->contentsRect().width() &&
                   label->accessibleName() == original;
        };
        require(fitsOneLine(cardTitle, longTitle) && editorCard->accessibleDescription().contains(longStatus) &&
                editorCard->toolTip().contains(longStatus.toHtmlEscaped()),
                "long rows are elided on one line with full accessible and hover text");
        require(desktopCard->toolTip().contains(QStringLiteral("PluginRuntime · 1.0")) &&
                desktopCard->accessibleDescription().contains(QStringLiteral("Loom Installation")),
                "publisher and version lead the card metadata while the source remains accessible");
        QImage outline(desktopCard->size(), QImage::Format_ARGB32_Premultiplied);
        outline.fill(Qt::transparent);
        desktopCard->render(&outline, {}, {}, QWidget::RenderFlags{});
        require(outline.pixelColor(1, 1).alpha() == 0 && outline.pixelColor(outline.width() / 2, 1).alpha() > 0,
                "card outline retains its rounded corner");
        installed.name = business.name;
        installed.state = business.state;
        (*refresh)();
    }
    {
        const auto activationOnCard = child<ElaToggleSwitch>(editorCard, "PluginRuntimePluginActivation");
        const auto accessibility = QAccessible::queryAccessibleInterface(activationOnCard);
        require(activationOnCard->accessibleName().endsWith(QStringLiteral("Enable")) &&
                activationOnCard->toolTip() == QStringLiteral("Disable") && activationOnCard->getIsToggled() &&
                accessibility && accessibility->state().checkable && accessibility->state().checked,
                "mixed card displays a checked and accessible switch");
        window->activateWindow();
        if (auto scroll = home->findChild<QScrollArea*>()) scroll->ensureWidgetVisible(activationOnCard);
        const auto center = activationOnCard->rect().center();
        expect("home activation control is visible and ready for input", [&] {
            return window->isActiveWindow() && activationOnCard->visibleRegion().contains(center);
        });
        const auto thumbPosition = [activationOnCard] { return activationOnCard->property("circleCenterX").toReal(); };
        const qreal left = activationOnCard->height() / 2;
        const qreal right = activationOnCard->width() - left - 2;
        expect("checked card switch has reached its right endpoint", [&] { return qFuzzyCompare(thumbPosition(), right); });
        QTest::mouseClick(window->windowHandle(), Qt::LeftButton, Qt::NoModifier,
                          activationOnCard->mapTo(window, center));
        expect("home disables an extension directly", [&] { return disables == 1 && !visibleDetails(); });
        require(activationOnCard->getIsToggled() && qFuzzyCompare(thumbPosition(), right),
                "submitting keeps the confirmed state and thumb position");
        disabled.resolve();
        expect("home turns off the same switch after disabling", [&] {
            return !visibleDetails() && activationOnCard->isVisible() && activationOnCard->isEnabled() &&
                activationOnCard->toolTip() == QStringLiteral("Enable") && !activationOnCard->getIsToggled() &&
                editorCard->accessibleDescription().startsWith(QStringLiteral("Disabled in this workspace"));
        });
        const auto positionAnimation = [activationOnCard]() -> QPropertyAnimation* {
            for (auto animation : activationOnCard->findChildren<QPropertyAnimation*>())
                if (animation->propertyName() == "circleCenterX" && animation->state() == QAbstractAnimation::Running)
                    return animation;
            return nullptr;
        };
        const auto slide = positionAnimation();
        require(slide && qFuzzyCompare(slide->startValue().toReal(), right), "confirmed switch animates from its right endpoint");
        slide->setCurrentTime(slide->duration() / 2);
        const auto midway = thumbPosition();
        require(midway > left && midway < right, "confirmed switch animation visits an intermediate position");
        // Restore the mixed inventory so the details dropdown can exercise the same host action.
        disabled = Promise<void>{};
        inventory.back() = business;
        const auto refresh = observer.lock();
        require(bool(refresh), "inventory observer active");
        (*refresh)();
        const auto reverse = positionAnimation();
        require(reverse && qFuzzyCompare(reverse->startValue().toReal(), midway) && qFuzzyCompare(thumbPosition(), midway),
                "an inventory reversal starts from the visible position");
    }
    window->activateWindow();
    expect("return focus to workbench", [&] { return window->isActiveWindow(); });
    editorCard->setFocus(Qt::TabFocusReason);
    expect("keyboard focus on extension card", [&] { return editorCard->hasFocus(); });
    QTest::keyClick(editorCard, Qt::Key_Return);
    expect("card keyboard activation", [] { return visibleDetails() != nullptr; });
    dialog = visibleDetails();
    const auto detailsWindow = qobject_cast<QDialog*>(dialog);
    require(detailsWindow && detailsWindow->isWindow() && !detailsWindow->isModal() && tabs->count() == homeTabs,
            "plugin information opens in a standalone modeless window");
    const auto resizedOwner = window->frameGeometry().size().boundedTo(available.size());
    require(!dialog->isMaximized() && dialog->width() == qRound(resizedOwner.width() * 0.80) &&
            dialog->width() < expectedSize.width() && dialog->height() <= resizedOwner.height(),
            "reopening uses the resized workbench and leaves room for the stacked layout");
    // Use a wide window for the dual-column and Markdown checks even on Qt's small offscreen screen.
    dialog->resize(QSize(740, dialog->height()).boundedTo(available.size()));
    require(child<QLabel>(dialog, "PluginRuntimeExtensionTitle")->text() == business.name, "business title");
    require(child<QLabel>(dialog, "PluginRuntimeExtensionMetadata")->text().contains(business.publisher), "plugin publisher");
    const auto moduleIdentity = child<QTextEdit>(dialog, "PluginRuntimeExtensionIdentity");
    expect("the full module ID wraps in the installation sidebar", [&] {
        const auto lines = moduleIdentity->document()->begin().layout()->lineCount();
        return moduleIdentity->isVisible() && lines > 1 && moduleIdentity->verticalScrollBar()->maximum() == 0 &&
               moduleIdentity->toPlainText() == business.moduleId;
    });
    moduleIdentity->selectAll();
    require(moduleIdentity->textCursor().selectedText() == business.moduleId, "copy preserves the exact module ID");
    auto identityCursor = moduleIdentity->textCursor();
    identityCursor.clearSelection();
    moduleIdentity->setTextCursor(identityCursor);
    auto summary = child<QLabel>(dialog, "PluginRuntimeExtensionSummary");
    auto reader = child<QTextBrowser>(dialog, "PluginRuntimeExtensionDescription");
    require(summary->isVisible() && summary->text() == business.description, "plugin summary");
    checkReadme(dialog, reader);
    require(!child<QTextEdit>(dialog, "PluginRuntimeExtensionPackageBytes")->toPlainText().isEmpty() &&
            !child<QTextEdit>(dialog, "PluginRuntimeExtensionInstalledAt")->toPlainText().isEmpty() &&
            child<QLabel>(dialog, "PluginRuntimeExtensionLicense")->text().contains("MIT") &&
            !child<QPushButton>(dialog, "PluginRuntimeExtensionRepository")->isHidden(), "local package facts and declared resources");

    auto primary = child<ElaToggleSwitch>(dialog, "PluginRuntimeExtensionPrimary");
    auto uninstall = child<QPushButton>(dialog, "PluginRuntimeExtensionPackage");
    auto packageOptions = child<QPushButton>(dialog, "PluginRuntimeExtensionPackageOptions");
    auto more = child<QToolButton>(dialog, "PluginRuntimeExtensionMore");
    auto manageMenu = child<QMenu>(dialog, "PluginRuntimeExtensionManageMenu");
    const auto iconBounds = boundsIn(dialog, child<QLabel>(dialog, "PluginRuntimeExtensionIcon"));
    const auto summaryBounds = boundsIn(dialog, summary);
    const auto primaryBounds = boundsIn(dialog, primary);
    const auto publisherBounds = boundsIn(dialog, child<QLabel>(dialog, "PluginRuntimeExtensionMetadata"));
    const auto stars = child<QLabel>(dialog, "PluginRuntimeExtensionGitHubStars");
    expect("GitHub star count arrives", [&] { return stars->isVisible() && stars->accessibleName().contains(QLocale().toString(qint64{12345})); });
    const auto starBounds = boundsIn(dialog, stars);
    const auto autoUpdateBounds = boundsIn(dialog, child<QCheckBox>(dialog, "PluginRuntimeExtensionAutoUpdate"));
    require(iconBounds.right() < summaryBounds.left() && summaryBounds.left() == primaryBounds.left() &&
            summaryBounds.bottom() < primaryBounds.top(), "summary and action row align to the right of the icon");
    require(publisherBounds.right() < starBounds.left() && starBounds.bottom() < summaryBounds.top(),
            "publisher and repository star count share the metadata row");
    const auto uninstallBounds = boundsIn(dialog, uninstall);
    require(primaryBounds.right() < uninstallBounds.left() &&
            qAbs(primaryBounds.center().y() - uninstallBounds.center().y()) <= 1 &&
            uninstallBounds.right() < boundsIn(dialog, packageOptions).left() &&
            boundsIn(dialog, packageOptions).right() < autoUpdateBounds.left() &&
            autoUpdateBounds.right() < boundsIn(dialog, more).left(), "header action order matches the shared layout");
    checkHeaderControls(dialog);
    require(primary->accessibleName() == QStringLiteral("Enable") && primary->isEnabled() && primary->getIsToggled() &&
            uninstall->text() == QStringLiteral("Uninstall") && uninstall->isEnabled() && buttonEmphasis(uninstall, false) &&
            packageOptions->isEnabled() &&
            more->isEnabled() && !more->menu() && !more->accessibleName().isEmpty() &&
            menuAction(manageMenu, QStringLiteral("Copy Module ID")),
            "mixed extensions expose the switch, uninstall and the package and manage menus");
    more->click();
    expect("gear opens its own menu without a menu indicator", [&] { return manageMenu->isVisible(); });
    manageMenu->close();
    const auto wideSize = dialog->size();
    auto sidebar = child<QScrollArea>(dialog, "PluginRuntimeExtensionInstallInfo");
    dialog->resize(560, wideSize.height());
    expect("narrow windows stack the installation sidebar after the README", [&] {
        return boundsIn(dialog, reader).bottom() < boundsIn(dialog, sidebar).top();
    });
    checkHeaderControls(dialog);
    dialog->resize(wideSize);
    expect("restoring width places installation information beside the README", [&] {
        return boundsIn(dialog, reader).right() < boundsIn(dialog, sidebar).left();
    });
    // Use a manual size above the layout's minimum while the native window settles.
    dialog->resize(wideSize + QSize(-12, 30));
    const auto manualSize = dialog->size();
    for (const auto& label : {QStringLiteral("Recreate Workspace Instances"), QStringLiteral("Retry Failed Instances")}) {
        const auto action = menuAction(manageMenu, label);
        require(action && action->isEnabled(), "manage exposes the host lifecycle action");
        action->trigger();
        expect("lifecycle receipt refreshed the item", [&] { return more->isEnabled() && primary->isEnabled(); });
    }
    require(lifecycle == std::vector<ExtensionAction>{ExtensionAction::Recreate, ExtensionAction::Recover},
            "recreate and recover remain distinct management actions");
    auto disable = menuAction(manageMenu, QStringLiteral("Disable Workspace Instances"));
    auto enable = menuAction(manageMenu, QStringLiteral("Enable Workspace Instances"));
    require(disable && disable->isEnabled() && enable && enable->isEnabled(),
            "Manage shows both actions for a mixed extension");
    require(menuAction(packageOptions->menu(), QStringLiteral("Install Another Version")), "package dropdown exposes local version selection");
    auto sections = child<QTabWidget>(dialog, "PluginRuntimeExtensionTabs");
    dialog->activateWindow();
    expect("activate extension details before using the switch", [&] { return dialog->isActiveWindow(); });
    primary->setFocus(Qt::MouseFocusReason);
    require(primary->hasFocus(), "the pointer switch owns focus before it is temporarily disabled");
    QTest::mouseClick(primary, Qt::LeftButton);
    expect("switch submits a disable", [&] { return disables == 2; });
    require(disables == 2 && !primary->isEnabled() && !uninstall->isEnabled() &&
            !packageOptions->isEnabled() && !more->isEnabled(),
            "pending action blocks other submissions");
    require(!dialog->property("ElaKeyboardFocus").toBool() && !elaShowsKeyboardFocus(sections->tabBar()),
            "focus transferred from the pointer switch does not outline the selected tab");
    disabled.resolve();
    expect("workspace action refreshes the available action and state", [&] {
        const auto disabledAction = menuAction(manageMenu, QStringLiteral("Disable Workspace Instances"));
        return primary->isEnabled() && disabledAction && !disabledAction->isEnabled() &&
            !primary->getIsToggled() &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionState")->toPlainText() == QStringLiteral("Disabled in this workspace");
    });
    require(sections->currentIndex() == 0, "introduction shown first");
    auto changelog = child<QTextBrowser>(dialog, "PluginRuntimeExtensionChangelog");
    sections->setCurrentWidget(changelog);
    require(changelog->isVisible() && changelog->document()->firstBlock().blockFormat().headingLevel() == 1,
            "changelog tab renders supplied Markdown");
    int workspaceTab = -1;
    for (int i = 0; i < sections->count(); ++i)
        if (sections->tabText(i) == QStringLiteral("Workspace Instances")) workspaceTab = i;
    require(workspaceTab > 0, "workspace instance tab");
    for (const auto mode : {ElaThemeType::Dark, ElaThemeType::Light}) {
        eTheme->setThemeMode(mode);
        auto bar = sections->tabBar();
        window->setProperty("PluginRuntimeWallpaperVisible", false);
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, bar->tabRect(0).center());
        const auto plainSurface = surfacePixel(dialog, reader->viewport());
        sections->setCurrentWidget(changelog);
        const auto plainChangelog = surfacePixel(dialog, changelog->viewport());
        auto features = child<QWidget>(dialog, "PluginRuntimeExtensionFeatures");
        sections->setCurrentWidget(features);
        auto defaults = child<QPlainTextEdit>(features, "PluginRuntimeExtensionDefaultConfig");
        require(defaults->isVisible() && defaults->toPlainText().contains(QStringLiteral("\"autosave\": true")),
                "default configuration visible before changing the backdrop");
        const auto plainDefaults = surfacePixel(dialog, defaults->viewport());

        QPixmap wallpaper(24, 24);
        wallpaper.fill(mode == ElaThemeType::Dark ? QColor("#294257") : QColor("#e5d7ec"));
        qobject_cast<ElaWindow*>(window)->setWindowPixmap(mode, wallpaper);
        window->setProperty("PluginRuntimeWallpaperVisible", true);
        sections->setCurrentWidget(features);
        require(surfacePixel(dialog, defaults->viewport()) != plainDefaults, "feature editor reveals the wallpaper");
        const auto code = defaults->cursorRect(QTextCursor(defaults->document()->findBlockByNumber(1)));
        checkTabText(dialog, defaults->viewport(), QRect(0, code.top(), defaults->viewport()->width(), code.height()),
                     mode == ElaThemeType::Dark);
        sections->setCurrentWidget(changelog);
        require(surfacePixel(dialog, changelog->viewport()) != plainChangelog, "changelog reveals the wallpaper");
        const auto changelogHeading = changelog->cursorRect(QTextCursor(changelog->document()->firstBlock()));
        checkTabText(dialog, changelog->viewport(),
                     QRect(0, changelogHeading.top(), changelog->viewport()->width(), changelogHeading.height()),
                     mode == ElaThemeType::Dark);
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, bar->tabRect(0).center());
        const auto canvas = surfacePixel(dialog, dialog);
        require(surfacePixel(dialog, reader->viewport()) == canvas && canvas != plainSurface,
                "README shares the window wallpaper");
        require(surfacePixel(dialog, sidebar->viewport()) == canvas, "installation sidebar shares the window wallpaper");
        const auto factForeground = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
        const auto factViewport = moduleIdentity->viewport();
        for (auto group : {QPalette::Active, QPalette::Inactive}) {
            require(moduleIdentity->palette().color(group, QPalette::Text) == factForeground &&
                    factViewport->palette().color(group, QPalette::Text) == factForeground,
                    "installation fact and viewport use the Ela foreground with or without focus");
        }
        const auto factLine = moduleIdentity->cursorRect(QTextCursor(moduleIdentity->document()->firstBlock()));
        checkTabText(dialog, factViewport, QRect(0, factLine.top(), factViewport->width(), factLine.height()),
                     mode == ElaThemeType::Dark, canvas);
        const auto heading = reader->cursorRect(QTextCursor(reader->document()->firstBlock()));
        checkTabText(dialog, reader->viewport(), QRect(0, heading.top(), reader->viewport()->width(), heading.height()),
                     mode == ElaThemeType::Dark);
        QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, bar->tabRect(workspaceTab).center());
        auto workspace = child<QLabel>(dialog, "PluginRuntimeExtensionWorkspace");
        checkTabText(dialog, workspace, workspace->rect(), mode == ElaThemeType::Dark);
    }
    window->setProperty("PluginRuntimeWallpaperVisible", false);
    auto logs = child<QPushButton>(dialog, "PluginRuntimeExtensionShowLogs");
    require(logs->isVisible() && logs->isEnabled(), "plugin log action");
    auto menuLogs = menuAction(manageMenu, QStringLiteral("View Logs"));
    require(menuLogs && menuLogs->isEnabled(), "gear exposes the plugin log action");
    menuLogs->trigger();
    expect("log action exposes selected source", [&] {
        return !visibleDetails() && child<QComboBox>(window, "PluginRuntimeOutputTarget")->currentData().toString() == "plugin/sample.editor";
    });

    QTest::mouseClick(card(home, business.id), Qt::LeftButton);
    expect("reopen card", [] { return visibleDetails() != nullptr; });
    dialog = visibleDetails();
    require(!dialog->isMaximized() && dialog->size() == manualSize,
            qPrintable(QStringLiteral("reopening changes the manually resized window %1x%2 -> %3x%4")
                .arg(manualSize.width()).arg(manualSize.height()).arg(dialog->width()).arg(dialog->height())));
    const auto impact = child<QPlainTextEdit>(dialog, "PluginRuntimeExtensionUpdateImpact");
    bool scopeChanged = false;
    controls->installReviewed = [&](const ExtensionPreview& selection) {
        require(selection.installedHash == business.packageHash && selection.sha256 == "candidate-hash",
                "confirmed review carries both package identities");
        require(selection.impactFingerprint == "scope-before" && selection.affectedInstances.isEmpty(),
                "confirmed live update preserves an empty impact scope and its fingerprint");
        scopeChanged = true;
        return report(failedTask(makeError(ErrorCode::ConfigConflict, "Version changed in another window.")));
    };
    for (const auto& version : {QStringLiteral("1.11.0"), QStringLiteral("1.9.0"), business.version}) {
        controls->preview = [&, version](QString selected) {
            auto next = candidate;
            next.version = version;
            Promise<ExtensionPreview> result;
            ExtensionPreview review;
            review.item = next;
            review.path = selected;
            review.sha256 = "candidate-hash";
            review.installedVersion = business.version;
            review.installedHash = business.packageHash;
            if (version == "1.11.0") {
                review.impactFingerprint = scopeChanged ? "scope-after" : "scope-before";
                if (scopeChanged) review.affectedInstances.append("editor · #93");
            }
            result.resolve(std::move(review));
            return result.task();
        };
        chooseFile(path);
        menuAction(packageOptions->menu(), QStringLiteral("Install Another Version"))->trigger();
        const auto caption = version == "1.9.0" ? QStringLiteral("Confirm Downgrade") :
                             version == business.version ? QStringLiteral("Confirm Reinstall") : QStringLiteral("Confirm Update");
        expect("version change reviewed before mutation", [&] {
            return confirm->text() == caption && trust->text().contains(business.version) && trust->text().contains(version);
        });
        checkConfirmation(dialog, caption);
        if (version == "1.11.0") {
            const auto text = impact->toPlainText();
            require(impact->isVisible() && impact->isReadOnly() && text.contains(business.moduleId) &&
                    text.contains("when idle") && text.contains("Affected instances (0)") &&
                    !text.contains("restart", Qt::CaseInsensitive) && !text.contains("scope-before"),
                    "the in-session update shows the full module and explicit zero scope before confirmation");
        } else {
            require(!impact->isVisible() && impact->toPlainText().isEmpty(), "other installs clear the live scope");
        }
        sections->setCurrentWidget(changelog);
        require(changelog->isVisible(), "candidate changelog available during confirmation");
        if (version == "1.11.0") {
            confirm->click();
            auto retry = child<QPushButton>(dialog, "PluginRuntimeExtensionRetry");
            expect("invalidated review only permits re-preview", [&] {
                return retry->isVisible() && retry->text() == QStringLiteral("Preview Again") && !confirm->isEnabled();
            });
            retry->click();
            expect("re-preview restores a fresh confirmation", [&] {
                return !retry->isVisible() && confirm->isEnabled() && confirm->text() == caption &&
                    impact->isVisible() && impact->toPlainText().contains("Affected instances (1)\neditor · #93");
            });
        }
        child<QPushButton>(dialog, "PluginRuntimeExtensionCancel")->click();
        require(installations == 1, "cancelling a version selection keeps the original package");
    }
    sections->setCurrentIndex(0);
    auto category = child<QPushButton>(dialog, "PluginRuntimeExtensionCategory");
    categoryView->setChecked(true);
    QTest::keyClick(category, Qt::Key_Space);
    expect("category activates an exact filter on home", [&] {
        return !visibleDetails() && !categoryView->isChecked() &&
               search->text() == QStringLiteral("category:编辑工具") &&
               card(home, business.id) && !card(home, desktop.id);
    });
    search->clear();
    const auto uninstallOnCard = child<QAbstractButton>(card(home, business.id), "PluginRuntimePluginPackage");
    require(uninstallOnCard->isVisible() && uninstallOnCard->isEnabled() &&
            uninstallOnCard->text() == QStringLiteral("Uninstall") &&
            buttonEmphasis(uninstallOnCard, false), "home exposes the standard uninstall label");
    QTest::mouseClick(uninstallOnCard, Qt::LeftButton);
    expect("home opens the existing uninstall confirmation", [&] { return visibleDetails() && confirm->isVisible(); });
    checkConfirmation(dialog, QStringLiteral("Confirm Uninstall"));
    require(!child<QPushButton>(dialog, "PluginRuntimeExtensionUninstallAndClearSettings")->isVisible() &&
            !child<QPushButton>(dialog, "PluginRuntimeExtensionUninstallAndDeleteData")->isVisible() &&
            child<QLabel>(dialog, "PluginRuntimeExtensionStatus")->text().contains(QStringLiteral("will be kept")),
            "older providers explain retention and leave the unavailable clear option hidden");
    require(removals == 0, "home uninstall requires confirmation");
    child<QPushButton>(dialog, "PluginRuntimeExtensionCancel")->click();
    require(removals == 0 && card(home, business.id), "cancel keeps installed card");
    askToUninstall(dialog);
    inventory.back().version = "1.12.0";
    inventory.back().packageHash = "replacement-hash";
    confirm->click();
    expect("stale uninstall exits confirmation and shows the current version", [&] {
        return removals == 0 && uninstall->isEnabled() && !confirm->isVisible() &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionVersion")->toPlainText() == "1.12.0" &&
            !child<QPushButton>(dialog, "PluginRuntimeExtensionRetry")->isVisible();
    });
    askToUninstall(dialog);
    confirm->click();
    // 目录通知可先于提交回执到达。收到完成提示后才能开始下一次审阅。
    expect("uninstall refreshes home and acknowledges completion", [&] {
        return removals == 1 && !card(home, business.id) && visibleDetails() &&
            child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Extension uninstalled.");
    });
    if (visibleDetails()) visibleDetails()->close();

    auto reference = business;
    reference.missing = true;
    reference.version.clear();
    reference.packageHash.clear();
    reference.actions = {ExtensionAction::Install, ExtensionAction::Uninstall};
    inventory.push_back(reference);
    if (const auto changed = observer.lock()) (*changed)();
    require(!card(home, business.id), "a retained reference is not an installed package");
    categoryView->setChecked(true);
    expect("missing reference is shown under Not Installed", [&] { return card(home, business.id); });
    const auto directRemove = child<QPushButton>(card(home, business.id), "PluginRuntimePluginRemove");
    require(directRemove->isVisible() && directRemove->isEnabled() && directRemove->text() == QStringLiteral("Remove"),
            "the missing card offers removal beside install");
    QTest::mouseClick(directRemove, Qt::LeftButton);
    expect("card removal opens a confirmation", [&] { return visibleDetails() && confirm->isVisible(); });
    checkConfirmation(visibleDetails(), QStringLiteral("Confirm Remove Workspace Reference"));
    child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionCancel")->click();
    require(removals == 1 && card(home, business.id), "cancel keeps the reference");
    visibleDetails()->close();
    QTest::mouseClick(card(home, business.id), Qt::LeftButton);
    expect("missing reference details open", [] { return visibleDetails() != nullptr; });
    const auto missingDetails = visibleDetails();
    const auto removeReference = child<QPushButton>(missingDetails, "PluginRuntimeExtensionContextAction");
    require(removeReference->isVisible() && removeReference->isEnabled() &&
            removeReference->text() == QStringLiteral("Remove Workspace Reference") &&
            child<QPushButton>(missingDetails, "PluginRuntimeExtensionPackage")->text() == QStringLiteral("Install"),
            "missing references expose distinct removal and package recovery actions");
    removeReference->click();
    checkConfirmation(missingDetails, QStringLiteral("Confirm Remove Workspace Reference"));
    require(!child<QPushButton>(missingDetails, "PluginRuntimeExtensionUninstallAndClearSettings")->isVisible() &&
            !child<QPushButton>(missingDetails, "PluginRuntimeExtensionUninstallAndDeleteData")->isVisible(),
            "missing-reference removal retains its dedicated confirmation");
    require(child<QLabel>(missingDetails, "PluginRuntimeExtensionStatus")->text().contains(
                QStringLiteral("saved instance settings in this workspace will be removed")) && removals == 1,
            "workspace reference confirmation explains its scope before writing");
    child<QPushButton>(missingDetails, "PluginRuntimeExtensionConfirm")->click();
    expect("reference removal refreshes home and reports success", [&] {
        return removals == 2 && !card(home, business.id) &&
               child<QLabel>(missingDetails, "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Workspace reference removed.");
    });
    missingDetails->close();
    categoryView->setChecked(false);

    const auto reviewUninstallChoices = [&](bool reload, bool purgeAvailable = false) {
        if (reload) {
            inventory.push_back(business);
            inventory.back().actions.push_back(ExtensionAction::UninstallAndRemoveWorkspaceConfig);
            if (purgeAvailable) inventory.back().actions.push_back(ExtensionAction::UninstallAndDeleteData);
            if (const auto changed = observer.lock()) (*changed)();
            expect("installed extension reappears on home", [&] { return card(home, business.id); });
            QTest::mouseClick(card(home, business.id), Qt::LeftButton);
            expect("installed extension details open", [] { return visibleDetails() != nullptr; });
        }
        auto* details = visibleDetails();
        child<QPushButton>(details, "PluginRuntimeExtensionPackage")->click();
        checkConfirmation(details, purgeAvailable ? QStringLiteral("Uninstall and Keep Plugin Data")
                                                 : QStringLiteral("Uninstall and Keep Settings"));
        auto* clear = child<QPushButton>(details, "PluginRuntimeExtensionUninstallAndClearSettings");
        auto* purge = child<QPushButton>(details, "PluginRuntimeExtensionUninstallAndDeleteData");
        require(clear->isVisible() && clear->isEnabled() && !clear->isDefault() && !clear->autoDefault() &&
                clear->text() == (purgeAvailable ? QStringLiteral("Uninstall and Clear This Workspace’s Settings")
                                                : QStringLiteral("Uninstall and Clear Settings")),
                "capable providers offer a distinct, non-default clear action");
        const auto message = child<QLabel>(details, "PluginRuntimeExtensionStatus")->text();
        require(message.contains(QStringLiteral("card for reinstallation")), "explain why retained settings leave a card");
        if (purgeAvailable) {
            require(purge->isVisible() && purge->isEnabled() && !purge->isDefault() && !purge->autoDefault() &&
                    purge->text() == QStringLiteral("Uninstall and Delete Plugin Data"),
                    "full removal requires a separate explicit choice");
            require(message.contains(QStringLiteral("all managed workspaces")) &&
                    message.contains(QStringLiteral("history in registered alternate locations and model keys")) &&
                    message.contains(QStringLiteral("Original files and exported copies are kept.")),
                    "full removal describes registered data, workspace scope and preserved files");
        } else {
            require(!purge->isVisible() && message.contains(QStringLiteral("instance configuration and enabled states")) &&
                    message.contains(QStringLiteral("Your documents and history will be kept.")),
                    "the legacy uninstall review describes settings and preserved user data");
        }
        return clear;
    };
    reviewUninstallChoices(true);
    require(removals == 2 && clearedSettings == 0, "opening the choice does not uninstall anything");
    child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionConfirm")->click();
    expect("explicit keep choice uninstalls without clearing settings", [&] {
        return removals == 3 && clearedSettings == 0 && !card(home, business.id) && visibleDetails() &&
            child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Extension uninstalled.");
    });
    visibleDetails()->close();

    auto* clear = reviewUninstallChoices(true);
    inventory.back().packageHash = "changed-after-uninstall-review";
    clear->click();
    expect("stale clear choice exits review without making changes", [&] {
        return removals == 3 && clearedSettings == 0 && !clear->isVisible() &&
            child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Installed version has changed.");
    });
    clear = reviewUninstallChoices(false);
    failClearSettings = true;
    clear->click();
    expect("failed clear is reported and can only be retried with an explicit choice", [&] {
        auto* details = visibleDetails();
        return removals == 3 && clearedSettings == 0 && clear->isVisible() && clear->isEnabled() &&
            !child<QPushButton>(details, "PluginRuntimeExtensionRetry")->isVisible() &&
            child<QLabel>(details, "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Could not write workspace configuration.");
    });
    failClearSettings = false;
    clear->click();
    expect("explicit clear choice uninstalls and reports that settings were cleared", [&] {
        return removals == 4 && clearedSettings == 1 && !card(home, business.id) &&
            child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() ==
                QStringLiteral("Extension uninstalled and workspace settings cleared.");
    });
    visibleDetails()->close();

    reviewUninstallChoices(true, true);
    require(purgeRequests == 0, "opening full removal review makes no changes");
    child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionCancel")->click();
    require(purgeRequests == 0 && card(home, business.id), "cancelling full removal leaves the extension installed");
    reviewUninstallChoices(false, true);
    auto* purge = child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionUninstallAndDeleteData");
    inventory.back().packageHash = "replacement-after-full-removal-review";
    purge->click();
    expect("a stale full removal requires reviewing the replacement", [&] {
        return purgeRequests == 0 && !purge->isVisible() &&
            child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Installed version has changed.");
    });
    reviewUninstallChoices(false, true);
    purge->click();
    require(purgeRequests == 1 && !purge->isEnabled() && !confirm->isEnabled() && card(home, business.id),
            "full removal submits the reviewed digest and locks alternate choices while pending");
    pendingPurge.reject(makeError(ErrorCode::ConfigIo, "Could not remove registered application data."));
    expect("full removal failure is visible and requires an explicit retry", [&] {
        return purge->isEnabled() && !child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionRetry")->isVisible() &&
            child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() ==
                QStringLiteral("Could not remove registered application data.");
    });
    pendingPurge = Promise<void>();
    purge->click();
    require(purgeRequests == 2, "explicit full removal retries the same installed package");
    inventory.pop_back();
    pendingPurge.resolve();
    expect("successful full removal refreshes the installed card and reports completion", [&] {
        return !card(home, business.id) && child<QLabel>(visibleDetails(), "PluginRuntimeExtensionStatus")->text() ==
            QStringLiteral("Extension uninstalled and plugin data deleted.");
    });
    visibleDetails()->close();
    // 文件损坏时只允许按原安装记录撤销，绝不能调用该插件的私有数据入口。
    auto broken = business;
    broken.missing = true;
    broken.actions = {ExtensionAction::Install, ExtensionAction::Uninstall, ExtensionAction::UninstallAndRemoveWorkspaceConfig,
                      ExtensionAction::UninstallAndDeleteData};
    inventory.push_back(broken);
    if (const auto changed = observer.lock()) (*changed)();
    expect("damaged package is shown on home", [&] { return card(home, business.id); });
    auto* uninstallBroken = child<QPushButton>(card(home, business.id), "PluginRuntimePluginRemove");
    require(uninstallBroken->isVisible() && uninstallBroken->isEnabled() &&
            uninstallBroken->text() == QStringLiteral("Uninstall"), "damaged packages remain uninstallable");
    QTest::mouseClick(uninstallBroken, Qt::LeftButton);
    expect("damaged uninstall opens its review", [&] { return visibleDetails() && confirm->isVisible(); });
    checkConfirmation(visibleDetails(), QStringLiteral("Uninstall and Keep Settings"));
    auto* clearBroken = child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionUninstallAndClearSettings");
    require(clearBroken->isVisible() && clearBroken->isEnabled() &&
            !child<QPushButton>(visibleDetails(), "PluginRuntimeExtensionUninstallAndDeleteData")->isVisible(),
            "only the reviewed settings can be cleared when the module is missing");
    clearBroken->click();
    expect("clearing a damaged package removes the card without requesting private data deletion", [&] {
        return removals == 5 && clearedSettings == 2 && purgeRequests == 2 && !card(home, business.id);
    });
    visibleDetails()->close();
    require(tabs->count() == homeTabs && home->isVisible(), "details do not leave navigation tabs");

    child<QAction>(window, "PluginRuntimeMenuBack")->trigger();
    auto choose = child<QPushButton>(window, "PluginRuntimeSettingsChooseDesktop");
    expect("back returns straight to settings", [&] { return choose->isVisible(); });
    bool picked = false;
    QTimer::singleShot(0, [&] {
        auto menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu || menu->objectName() != "PluginRuntimeSettingsDesktopMenu") return;
        for (auto action : menu->actions()) {
            if (action->data().toString() != desktop.id) continue;
            picked = true;
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
            break;
        }
    });
    choose->click();
    expect("desktop picked from native menu", [&] { return picked && visibleDetails(); });
    require(child<QLabel>(visibleDetails(), "PluginRuntimeExtensionTitle")->text() == desktop.name && choose->isVisible(),
            "settings opens selected desktop in place");
    visibleDetails()->close();
    child<QAction>(window, "PluginRuntimeOpenExtensions")->trigger();
    expect("language extensions are managed on Home", [&] { return home->isVisible(); });

    ExtensionItem language;
    language.id = "org.test.language.fr";
    language.name = "French";
    language.kind = ExtensionKind::Language;
    language.enablement = ExtensionEnablement::Disabled;
    language.packageHash = "language-hash";
    language.actions = {ExtensionAction::Enable, ExtensionAction::Install, ExtensionAction::Uninstall};
    const auto languagePath = temporary.filePath("fr.pluginpkg");
    QFile languageFile(languagePath);
    require(languageFile.open(QFile::WriteOnly), "language test file");
    languageFile.close();
    controls->preview = [&](QString selected) {
        require(selected == languagePath, "file chooser accepts language packages");
        Promise<ExtensionPreview> ready;
        ExtensionPreview fromFile{language, selected, language.packageHash};
        fromFile.sourceRepository = "https://github.com/example/language";
        fromFile.sourceRepositoryId = 91;
        ready.resolve(fromFile);
        return ready.task();
    };
    controls->installReviewed = [&](const ExtensionPreview& selected) {
        require(selected.item.id == language.id && selected.sha256 == language.packageHash, "language installation uses package review");
        inventory.push_back(language);
        return report(completedTask());
    };
    controls->apply = [&](ExtensionAction action, QString id, QString, QString hash) {
        require(id == language.id && hash == language.packageHash, "language changes check the installed digest");
        if (action == ExtensionAction::Enable) {
            inventory.back().defaultOnNextLaunch = true;
            inventory.back().enablement = ExtensionEnablement::Enabled;
            inventory.back().actions.front() = ExtensionAction::Disable;
        } else if (action == ExtensionAction::Disable) {
            inventory.back().defaultOnNextLaunch = false;
            inventory.back().enablement = ExtensionEnablement::Disabled;
            inventory.back().actions.front() = ExtensionAction::Enable;
            inventory.back().current = true;
        } else {
            require(action == ExtensionAction::Uninstall, "language extension can be uninstalled");
            inventory.pop_back();
        }
        return report(completedTask());
    };

    chooseFile(languagePath);
    child<QAction>(window, "PluginRuntimeInstallExtension")->trigger();
    expect("review language extension", [&] {
        const auto detail = visibleDetails();
        return detail && child<QLabel>(detail, "PluginRuntimeExtensionMetadata")->text().contains("Language Extension") &&
            child<QLabel>(detail, "PluginRuntimeExtensionPackageReview")->text().contains("workbench translation data");
    });
    dialog = visibleDetails();
    primary = child<ElaToggleSwitch>(dialog, "PluginRuntimeExtensionPrimary");
    checkConfirmation(dialog, QStringLiteral("Confirm Installation"));
    require(child<QTextEdit>(dialog, "PluginRuntimeExtensionSource")->toPlainText() == "Local Package",
            "a local preview must identify the file selected by the user");
    const auto sourceNote = child<QLabel>(dialog, "PluginRuntimeExtensionPackageReview")->text();
    require(sourceNote.contains("https://github.com/example/language") && !sourceNote.contains("GitHub source"),
            "a package-declared update repository is not a download receipt");
    require(child<QLabel>(dialog, "PluginRuntimeExtensionLanguageInfo")->text().contains("Restart the workbench"),
            "features explain when translations become active");
    confirm->click();
    expect("show installed language action", [&] {
        return card(home, language.id) && primary->isEnabled() && !primary->getIsToggled();
    });
    checkHeaderControls(dialog);
    QTest::keyClick(primary, Qt::Key_Space);
    expect("selected language turns on the switch in both views", [&] {
        const auto languageCard = card(home, language.id);
        const auto activation = languageCard ? child<ElaToggleSwitch>(languageCard, "PluginRuntimePluginActivation") : nullptr;
        return activation && primary->toolTip() == QStringLiteral("Disable") &&
            primary->getIsToggled() && activation->getIsToggled();
    });
    require(child<QTextEdit>(dialog, "PluginRuntimeExtensionSource")->toPlainText() == "User Installation" &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionEnablement")->toPlainText() == "Enabled" &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionDefaultSelection")->toPlainText() == "Default" &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionCurrentSelection")->isHidden(),
            "selecting a user language changes the next launch while preserving this run");
    auto* cardGrid = child<QWidget>(home, "PluginRuntimePluginCards");
    const QPointer<QLayout> originalFlow = cardGrid->layout();
    const QPointer<QWidget> retainedDesktop = card(home, desktop.id);
    require(originalFlow && retainedDesktop, "the installed desktop shares the language card layout");
    const int desktopIndex = originalFlow->indexOf(retainedDesktop);
    const int initialCount = originalFlow->count();
    inventory.back().state = QStringLiteral("Changed by service");
    {
        const auto notify = observer.lock();
        require(bool(notify), "shell is subscribed to inventory changes");
        (*notify)();
    }
    expect("service notification refreshes both open details and the home card", [&] {
        const auto languageCard = card(home, language.id);
        return languageCard && languageCard->accessibleDescription().startsWith(inventory.back().state) &&
            child<QTextEdit>(dialog, "PluginRuntimeExtensionState")->toPlainText() == inventory.back().state;
    });
    require(originalFlow && originalFlow == cardGrid->layout(), "a status refresh keeps the current layout");
    QTest::keyClick(primary, Qt::Key_Return);
    expect("language can be selected again", [&] {
        return primary->toolTip() == QStringLiteral("Enable") && !primary->getIsToggled();
    });
    askToUninstall(dialog);
    require(child<QLabel>(dialog, "PluginRuntimeExtensionStatus")->text() == QStringLiteral("Uninstall French?"),
            "language uninstall does not refer to workspace instances");
    confirm->click();
    expect("language row removed with restart notice", [&] {
        return inventory.size() == 1 && !card(home, language.id) &&
            child<QLabel>(dialog, "PluginRuntimeExtensionStatus")->text().contains("Restart Loom");
    });

    require(!originalFlow && cardGrid->layout() && cardGrid->layout()->count() == initialCount - 1,
            "removing a card releases the old layout and its geometry cache");
    require(retainedDesktop && retainedDesktop == card(home, desktop.id) && desktopIndex >= 0 &&
            cardGrid->layout()->indexOf(retainedDesktop) == desktopIndex, "retained cards keep their widgets and order");

    dialog->close();
    auto userDesktop = desktop;
    userDesktop.id = QStringLiteral("org.test.desktop");
    userDesktop.name = QStringLiteral("User Desktop");
    userDesktop.builtin = false;
    userDesktop.packageHash = QStringLiteral("user-desktop-digest");
    userDesktop.actions = {ExtensionAction::Install};
    auto& bundledDesktop = inventory.front();
    bundledDesktop.current = bundledDesktop.defaultOnNextLaunch = false;
    bundledDesktop.actions = {ExtensionAction::UseDesktop};
    inventory.push_back(userDesktop);
    {
        const auto refresh = observer.lock();
        require(bool(refresh), "inventory observer active");
        (*refresh)();
    }
    expect("active external desktop has a card", [&] { return card(home, userDesktop.id); });
    QTest::mouseClick(card(home, userDesktop.id), Qt::LeftButton);
    expect("active external desktop opens details", [&] {
        return visibleDetails() && child<QLabel>(dialog, "PluginRuntimeExtensionTitle")->text() == userDesktop.name;
    });
    checkHeaderControls(dialog);
    const auto installVersion = menuAction(packageOptions->menu(), QStringLiteral("Install Another Version"));
    require(!uninstall->isEnabled() && packageOptions->isEnabled() && installVersion && installVersion->isEnabled(),
            "uninstall and the version menu have independent availability for the active desktop");
    uninstall->click();
    require(!confirm->isVisible(), "disabled uninstall cannot start a confirmation");
    inventory.back().missing = true;
    {
        const auto refresh = observer.lock();
        require(bool(refresh), "inventory observer active");
        (*refresh)();
    }
    expect("missing package uses install on the same card and detail controls", [&] {
        const auto packageOnCard = child<QAbstractButton>(card(home, userDesktop.id), "PluginRuntimePluginPackage");
        return packageOnCard->isVisible() && packageOnCard->isEnabled() &&
            packageOnCard->text() == QStringLiteral("Install") && uninstall->isEnabled() &&
            uninstall->text() == QStringLiteral("Install");
    });

    auto closed = shell.close();
    expect("shell closes its details", [&] { return closed.isReady() && !visibleDetails(); });
    closed.tryResult()->value();
    require(observer.expired(), "shell releases its inventory subscription on close");
    scheduler->close().value();
}

void extensionChangelog()
{
    const auto scheduler = std::make_shared<qt::QtScheduler>();
    checkUpdatedChangelogAcrossRestart(scheduler);
    scheduler->close().value();
}
