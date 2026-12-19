/** @file system_surfaces.cpp
 * @brief 在同一个 Windows 工作台观察外部系统外观变化，只读桌面配置。
 */
#include <ElaApplication.h>
#include <ElaDialog.h>
#include <ElaTheme.h>
#include <ElaWindow.h>
#include "preferences_p.hpp"
#include "workbench_dialog_p.hpp"
#include <QAbstractNativeEventFilter>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTest>
#include <QTemporaryDir>
#include <QUuid>
#include <qt_windows.h>
#include <dwmapi.h>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>

namespace {
void require(bool value, const char* reason)
{
    if (!value) throw std::runtime_error(reason);
}

struct SurfaceState {
    bool highContrast;
    bool transparency;
    int backdrop;
};

constexpr int systemBackdropAttribute = 38; // DWMWA_SYSTEMBACKDROP_TYPE

std::optional<int> nativeBackdrop(WId handle)
{
    if (!handle) return std::nullopt;
    int backdrop = -1;
    if (FAILED(DwmGetWindowAttribute(reinterpret_cast<HWND>(handle), systemBackdropAttribute, &backdrop, sizeof(backdrop))))
        return std::nullopt;
    return backdrop;
}

class FirstSurfacePaint final : public QObject {
    using Mode = ElaApplicationType::WindowDisplayMode;
public:
    explicit FirstSurfacePaint(QWidget& surface, std::optional<Mode> waitForMode = std::nullopt)
        : waitForMode_(waitForMode)
    {
        surface.installEventFilter(this);
    }

    std::optional<int> backdrop;
    std::optional<Mode> mode;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Paint && !mode) {
            auto* surface = static_cast<QWidget*>(watched);
            const auto actual = eApp->getWindowDisplayMode(surface);
            if (!waitForMode_ || *waitForMode_ == actual) {
                mode = actual;
                backdrop = nativeBackdrop(surface->internalWinId());
            }
        }
        return false;
    }

private:
    std::optional<Mode> waitForMode_;
};

class NativeShowFrame final : public QAbstractNativeEventFilter {
public:
    explicit NativeShowFrame(const QWidget& window) : window_(window) { qApp->installNativeEventFilter(this); }
    ~NativeShowFrame() override { qApp->removeNativeEventFilter(this); }

    bool showed = false;
    bool resizedFrame = false;

    bool nativeEventFilter(const QByteArray& type, void* message, long*) override
    {
        if (type != "windows_generic_MSG") return false;
        const auto* event = static_cast<MSG*>(message);
        if (!event->hwnd || event->hwnd != reinterpret_cast<HWND>(window_.internalWinId())) return false;
        if (event->message == WM_SHOWWINDOW && event->wParam) showed = true;
        if (showed && event->message == WM_WINDOWPOSCHANGING) {
            const auto* position = reinterpret_cast<const WINDOWPOS*>(event->lParam);
            if (position && (position->flags & SWP_FRAMECHANGED) && !(position->flags & SWP_NOSIZE))
                resizedFrame = true;
        }
        return false;
    }

private:
    const QWidget& window_;
};

constexpr auto personalizeKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";

SurfaceState nativeState(HWND window, HKEY account = HKEY_CURRENT_USER)
{
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    require(SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0), "SPI_GETHIGHCONTRAST");
    DWORD transparency = 1, size = sizeof(transparency);
    const auto result = RegGetValueW(account, personalizeKey,
                                     L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &transparency, &size);
    require(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND, "read EnableTransparency");
    const auto backdrop = nativeBackdrop(reinterpret_cast<WId>(window));
    require(backdrop.has_value(), "query DWM backdrop");
    return {(contrast.dwFlags & HCF_HIGHCONTRASTON) != 0,
            result == ERROR_FILE_NOT_FOUND || transparency != 0, *backdrop};
}
QByteArray pixelsDigest(const QPixmap& pixmap)
{
    require(!pixmap.isNull(), "missing selected pixmap");
    const auto image = pixmap.toImage().convertToFormat(QImage::Format_RGB32);
    QCryptographicHash digest(QCryptographicHash::Sha256);
    for (int y = 0; y < image.height(); ++y)
        digest.addData(reinterpret_cast<const char*>(image.constScanLine(y)), image.width() * 4);
    return digest.result().toHex();
}

// Only this disposable test process gets a different predefined HKCU. Every write
// uses a key descended directly from the private hive handle.
class PrivateTransparencyHive {
public:
    void open()
    {
        require(files_.isValid(), "private hive directory");
        const auto path = QDir::toNativeSeparators(files_.filePath("settings.hiv")).toStdWString();
        require(RegOpenCurrentUser(KEY_READ, &realAccount_) == ERROR_SUCCESS, "open actual account read-only");
        require(RegLoadAppKeyW(path.c_str(), &root_, KEY_ALL_ACCESS, REG_PROCESS_APPKEY, 0) == ERROR_SUCCESS,
                "load private app hive");
        require(RegCreateKeyExW(root_, personalizeKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &personalize_, nullptr)
                == ERROR_SUCCESS, "create private Personalize key");
        const DWORD value = 1;
        require(RegSetValueExW(root_, marker_.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value),
                               sizeof(value)) == ERROR_SUCCESS, "mark private hive");
        setTransparency(true);
        require(RegOverridePredefKey(HKEY_CURRENT_USER, root_) == ERROR_SUCCESS, "redirect test process HKCU");
        redirected_ = true;
        require(markerStatus() == ERROR_SUCCESS, "private hive marker must be readable through process HKCU");
    }
    void setTransparency(bool enabled)
    {
        const DWORD value = enabled ? 1 : 0;
        require(RegSetValueExW(personalize_, L"EnableTransparency", 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS,
                "set private transparency value");
    }
    HKEY actualAccount() const { return realAccount_; }
    void finish()
    {
        require(RegOverridePredefKey(HKEY_CURRENT_USER, nullptr) == ERROR_SUCCESS, "restore process HKCU");
        redirected_ = false;
        require(markerStatus() == ERROR_FILE_NOT_FOUND, "private marker still visible through restored process HKCU");
        closeHandles();
        require(files_.remove(), "remove temporary application hive");
    }
    ~PrivateTransparencyHive()
    {
        if (redirected_) RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        closeHandles();
    }
private:
    LSTATUS markerStatus() const
    {
        DWORD value = 0, size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, nullptr, marker_.c_str(), RRF_RT_REG_DWORD, nullptr, &value, &size);
    }
    void closeHandles()
    {
        for (HKEY* key : {&personalize_, &root_, &realAccount_}) {
            if (*key) RegCloseKey(*key);
            *key = nullptr;
        }
    }
    QTemporaryDir files_;
    const std::wstring marker_ = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdWString();
    HKEY realAccount_ = nullptr, root_ = nullptr, personalize_ = nullptr;
    bool redirected_ = false;
};
} // namespace

bool acrylicAllowed(ElaWindow& window)
{
    const auto state = nativeState(reinterpret_cast<HWND>(window.winId()));
    return !state.highContrast && state.transparency;
}

void verifyNativeSurface(ElaWindow& window, ElaApplicationType::WindowDisplayMode mode, int backdrop)
{
    require(eApp->getWindowDisplayMode(&window) == mode, "the selected native backdrop must be effective for this window");
    require(nativeState(reinterpret_cast<HWND>(window.winId())).backdrop == backdrop,
            "DWM must apply the selected backdrop");
    require(window.palette().brush(QPalette::Window) == QBrush(Qt::transparent),
            "Qt window background must expose the native backdrop");
}

void verifyAcrylicSurface(ElaWindow& window)
{
    verifyNativeSurface(window, ElaApplicationType::Acrylic, 3); // DWMSBT_TRANSIENTWINDOW
}

void verifyAcrylicFirstFrame(ElaWindow& window)
{
    constexpr auto acrylic = ElaApplicationType::Acrylic;
    constexpr auto normal = ElaApplicationType::Normal;
    constexpr int acrylicBackdrop = 3; // DWMSBT_TRANSIENTWINDOW

    ElaWindow embedded(&window);
    embedded.setParent(&window, Qt::Widget);
    require(!embedded.isWindow(), "registered workbench is embedded for this phase");
    eApp->setWindowDisplayMode(acrylic);
    require(eApp->getWindowDisplayMode() == acrylic, "embedded window cannot change the shared selection");
    require(eApp->getWindowDisplayMode(&embedded) == normal, "embedded window paints its own solid fallback");
    verifyAcrylicSurface(window);

    const std::unique_ptr<ElaDialog> dialog(plugin_runtime::ui::detail::createWorkbenchDialog(&window));
    dialog->setIsStayTop(false);
    dialog->resize(380, 260);
    dialog->moveToCenter();
    {
        FirstSurfacePaint first(*dialog);
        NativeShowFrame frame(*dialog);
        dialog->show();
        require(QTest::qWaitFor([&] { return first.mode.has_value(); }), "the first Acrylic dialog frame must paint");
        require(first.mode == acrylic && first.backdrop == acrylicBackdrop, "the backdrop is configured at first Qt paint");
        require(frame.showed && !frame.resizedFrame, "native show does not resize the prepared window frame");
    }

    embedded.setParent(&window, Qt::Window);
    require(embedded.isWindow(), "register the same workbench again as a top level");
    const auto embeddedHandle = embedded.winId();
    require(!embedded.isVisible() && !IsWindowVisible(reinterpret_cast<HWND>(embeddedHandle)),
            "acquiring a native handle leaves the workbench hidden");
    require(eApp->getWindowDisplayMode(&embedded) == acrylic && nativeBackdrop(embeddedHandle) == acrylicBackdrop,
            "the new top-level handle acquires Acrylic while hidden");
    embedded.setParent(&window, Qt::Widget);
    require(eApp->getWindowDisplayMode(&embedded) == normal && nativeBackdrop(dialog->internalWinId()) == acrylicBackdrop,
            "reparenting one window leaves the open dialog backdrop intact");
    dialog->reject();
    verifyAcrylicSurface(window);
}

void verifyElaMicaLifecycle(ElaWindow& window)
{
    require(window.isVisible(), "software Mica test requires a visible window");
    eApp->setWindowDisplayMode(ElaApplicationType::Normal);
    eApp->setElaMicaImagePath(eApp->getElaMicaImagePath());
    QObject observer;
    int micaNotifications = 0;
    bool windowReady = true;
    QObject::connect(eApp, &ElaApplication::pWindowDisplayModeChanged, &observer, [&] {
        if (eApp->getWindowDisplayMode() == ElaApplicationType::ElaMica) {
            ++micaNotifications;
            windowReady = windowReady && eApp->getWindowDisplayMode(&window) == ElaApplicationType::ElaMica;
        }
    });

    eApp->setWindowDisplayMode(ElaApplicationType::ElaMica);
    require(eApp->getWindowDisplayMode() == ElaApplicationType::Normal, "cold request leaves the prior mode effective");
    eApp->setWindowDisplayMode(ElaApplicationType::Normal);
    QTest::qWait(400);
    require(eApp->getWindowDisplayMode() == ElaApplicationType::Normal && micaNotifications == 0,
            "a superseded texture request must not reactivate software Mica");

    eApp->setWindowDisplayMode(ElaApplicationType::ElaMica);
    QElapsedTimer deadline;
    deadline.start();
    while (eApp->getWindowDisplayMode() != ElaApplicationType::ElaMica && deadline.elapsed() < 5000)
        QTest::qWait(10);
    require(eApp->getWindowDisplayMode() == ElaApplicationType::ElaMica && micaNotifications == 1 && windowReady,
            "software Mica commits once with the per-window surface ready");
    const auto checkTexturePaint = [&] {
        QImage pixels(window.size(), QImage::Format_ARGB32_Premultiplied);
        pixels.fill(Qt::transparent);
        // Read the workbench client paint independent of the native backdrop and child widgets.
        window.render(&pixels, {}, {}, QWidget::RenderFlags{});
        const auto painted = pixels.pixelColor(pixels.rect().center());
        require(painted.alpha() == 255 && painted != ElaThemeColor(eTheme->getThemeMode(), WindowBase),
                "software Mica paints the prepared image instead of solid fallback");
        require(window.palette().brush(QPalette::Window) == QBrush(Qt::transparent),
                "software Mica does not leak its texture into child widget palettes");
        return painted;
    };
    checkTexturePaint();

    eApp->setWindowDisplayMode(ElaApplicationType::ElaMica);
    require(micaNotifications == 1, "reapplying the same software Mica state must be idle");
    eApp->setWindowDisplayMode(ElaApplicationType::Normal);
    require(eApp->getWindowDisplayMode(&window) == ElaApplicationType::Normal, "leaving software Mica restores solid client paint");
    eApp->setWindowDisplayMode(ElaApplicationType::ElaMica);
    require(eApp->getWindowDisplayMode() == ElaApplicationType::ElaMica && micaNotifications == 2 && windowReady,
            "a warm request reuses its texture");
    const auto originalTheme = eTheme->getThemeMode();
    const auto originalPixel = checkTexturePaint();
    eTheme->setThemeMode(originalTheme == ElaThemeType::Light ? ElaThemeType::Dark : ElaThemeType::Light);
    const auto originalSize = window.size();
    window.resize(originalSize - QSize(21, 17));
    require(checkTexturePaint() != originalPixel, "theme and size changes repaint the active software surface");
    window.resize(originalSize);
    eTheme->setThemeMode(originalTheme);

    if (nativeBackdrop(window.winId()) && acrylicAllowed(window)) {
        eApp->setWindowDisplayMode(ElaApplicationType::Acrylic);
        if (eApp->getWindowDisplayMode(&window) == ElaApplicationType::Acrylic) {
            verifyAcrylicSurface(window);
            FirstSurfacePaint first(window, ElaApplicationType::ElaMica);
            eApp->setWindowDisplayMode(ElaApplicationType::ElaMica);
            require(first.mode == ElaApplicationType::ElaMica && first.backdrop == 3,
                    "keep native Acrylic behind the new opaque software frame");
            require(nativeBackdrop(window.internalWinId()) == 1, "release Acrylic after the software frame");
            checkTexturePaint();
        }
    }
    eApp->setWindowDisplayMode(ElaApplicationType::Normal);
}

void observeSystemSurfaces(ElaWindow& window, const QString& settingsPath, const QString& imagePath,
                           const QString& isolatedRestriction)
{
    const bool privateHive = isolatedRestriction == "private-hive";
    const bool isolated = !isolatedRestriction.isEmpty() && !privateHive;
    const bool automated = privateHive || isolated;
    const auto kind = privateHive ? QStringLiteral("transparency") :
                      isolated ? isolatedRestriction : qEnvironmentVariable("PLUGIN_RUNTIME_SURFACE_KIND");
    require(kind == "contrast" || kind == "transparency", "set PLUGIN_RUNTIME_SURFACE_KIND to contrast or transparency");
    QTemporaryDir temporary;
    const auto destination = qEnvironmentVariable("PLUGIN_RUNTIME_SURFACE_EVIDENCE", automated ? temporary.path() : QString());
    require(!destination.isEmpty() && QDir().mkpath(destination), "set PLUGIN_RUNTIME_SURFACE_EVIDENCE to a new directory");
    const QDir directory(destination);
    require(directory.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty(), "evidence directory must be empty");
    const bool baselineOnly = !automated && qEnvironmentVariable("PLUGIN_RUNTIME_SURFACE_BASELINE_ONLY") == "1";
    const auto material = window.findChild<QComboBox*>("PluginRuntimeSettingsMaterial");
    const auto layer = window.findChild<QWidget*>("WorkbenchHostWallpaper", Qt::FindDirectChildrenOnly);
    require(material && layer, "expected settings material and wallpaper layer");
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    const auto digest = pixelsDigest(window.getWindowPixmap(ElaThemeType::Light));
    const auto initial = nativeState(hwnd);
    plugin_runtime::ui::detail::WorkbenchPreferences* preferences = nullptr;
    // The restored phase requires DWM to accept Mica under the real desktop policy.
    if (automated && (initial.highContrast || !initial.transparency)) {
        std::cout << "SKIP: desktop currently requires solid surfaces" << std::endl;
        return;
    }
    if (isolated) {
        for (auto child : window.children())
            if (auto value = dynamic_cast<plugin_runtime::ui::detail::WorkbenchPreferences*>(child)) preferences = value;
        require(preferences, "expected workbench-owned preferences");
    }
    std::optional<PrivateTransparencyHive> hive;
    if (privateHive) hive.emplace().open();
    const auto actualAccount = hive ? hive->actualAccount() : HKEY_CURRENT_USER;
    auto capture = [&](const QString& phase, bool restricted) {
        const plugin_runtime::ui::detail::SystemSurfaceSettings policy{restricted && kind == "contrast",
                                                               !(restricted && kind == "transparency")};
        if (isolated) preferences->applySystemSurfaceSettings(policy);
        if (hive) {
            // Flush the prior phase's queued refresh before altering its input.
            QTest::qWait(30);
            hive->setTransparency(!restricted);
            require(nativeState(hwnd).transparency == !restricted, "redirected account input");
            if (phase != "baseline") {
                QTest::qWait(30);
                require(window.property("PluginRuntimeWallpaperVisible").toBool() == restricted,
                        "window state must still reflect previous phase before WM_SETTINGCHANGE");
            }
            DWORD_PTR response = 0;
            require(SendMessageTimeoutW(hwnd, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"),
                                        SMTO_ABORTIFHUNG, 2000, &response) != 0, "notify own workbench HWND");
        }
        QElapsedTimer timer;
        timer.start();
        auto state = nativeState(hwnd, actualAccount);
        const auto matches = [&] {
            state = nativeState(hwnd, actualAccount);
            const bool osMatches = restricted
                ? (kind == "contrast" ? state.highContrast : !state.highContrast && !state.transparency)
                : !state.highContrast && state.transparency;
            // Ela releases Mica by resetting DWM to AUTO. NONE is also an explicit solid fallback.
            const bool effective = restricted
                ? eApp->getWindowDisplayMode(&window) == ElaApplicationType::Normal && (state.backdrop == 0 || state.backdrop == 1)
                : eApp->getWindowDisplayMode(&window) == ElaApplicationType::Mica && state.backdrop == 2;
            const bool osUnchanged = state.highContrast == initial.highContrast && state.transparency == initial.transparency;
            return (automated ? osUnchanged : osMatches) && effective &&
                   window.property("PluginRuntimeReducedTransparency").toBool() == restricted &&
                   window.property("PluginRuntimeWallpaperVisible").toBool() == !restricted &&
                   layer->isVisible() == !restricted && window.property("PluginRuntimeRequestedMaterialAccepted").toBool() == !restricted;
        };
        while (!matches() && timer.elapsed() < (automated || phase == "baseline" ? 5000 : 180000)) QTest::qWait(50);
        const bool observed = matches();
        const auto restrictionText = kind == "contrast" ? QStringLiteral("contrast theme") : QStringLiteral("transparency is off");
        const auto waitForToolTip = [&] {
            return QTest::qWaitFor([&] {
                return restricted ? material->toolTip().contains(restrictionText) : material->toolTip().isEmpty();
            }, 1500);
        };
        const bool correctToolTip = waitForToolTip();
        // Capture only this widget tree, even when Windows Settings covers the HWND.
        const auto screenshot = (observed ? phase : phase + "-timeout") + ".png";
        require(window.grab().save(directory.filePath(screenshot)), "save settings window screenshot");
        QFile file(settingsPath);
        require(file.open(QIODevice::ReadOnly), "read isolated PluginRuntime preferences");
        const auto values = QJsonDocument::fromJson(file.readAll()).object();
        const auto currentDigest = pixelsDigest(window.getWindowPixmap(ElaThemeType::Light));
        const bool choices = material->currentIndex() == ElaApplicationType::Mica &&
                             values.value("workbench.windowMaterial").toString() == "mica" &&
                             values.value("workbench.wallpaper").toString() == imagePath && currentDigest == digest;
        QJsonObject result{
            {"observed", observed && choices && correctToolTip}, {"phase", phase}, {"restriction", kind},
            {"observationMode", privateHive ? "private-app-hive-native-message" :
                                isolated ? "isolated-application-policy" : "external-windows-settings"},
            {"baselineOnly", baselineOnly}, {"timestampUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"hwnd", QString::number(reinterpret_cast<quintptr>(hwnd))},
            {"highContrast", state.highContrast}, {"transparency", state.transparency}, {"dwmBackdrop", state.backdrop},
            {"selectedMaterial", material->currentIndex()}, {"effectiveElaMaterial", static_cast<int>(eApp->getWindowDisplayMode(&window))},
            {"requestedMaterialAccepted", window.property("PluginRuntimeRequestedMaterialAccepted").toBool()},
            {"wallpaperLayerVisible", layer->isVisible()}, {"storedWallpaperSha256", QString::fromLatin1(currentDigest)},
            {"wallpaperPreferenceMatches", values.value("workbench.wallpaper").toString() == imagePath},
            {"savedMaterial", values.value("workbench.windowMaterial")}, {"materialToolTip", material->toolTip()},
            {"screenshot", screenshot}, {"screenshotSource", "Qt window grab, DWM attribute read separately"}};
        if (isolated) {
            result.insert("policyHighContrast", policy.highContrast);
            result.insert("policyTransparencyEnabled", policy.transparencyEnabled);
            if (restricted && observed && correctToolTip) {
                const auto wide = window.size();
                window.resize(700, 620);
                require(waitForToolTip(), "narrow workbench lost the material tooltip");
                require(window.grab().save(directory.filePath("restricted-narrow.png")), "capture narrow material settings");
                window.resize(wide);
            }
        }
        if (hive) result.insert("redirectedAccountTransparency", nativeState(hwnd).transparency);
        const auto name = observed && choices && correctToolTip ? phase : phase + "-failed";
        const auto bytes = QJsonDocument(result).toJson();
        QSaveFile output(directory.filePath(name + ".json"));
        require(output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size() && output.commit(),
                "save phase measurements");
        std::cout << name.toStdString() << std::endl;
        require(observed && choices && correctToolTip, "surface phase did not match, see phase measurements");
    };
    capture("baseline", false);
    if (baselineOnly) return;
    capture("restricted", true);
    capture("restored", false);
    if (hive) {
        hive->finish();
        const auto finalState = nativeState(hwnd);
        require(finalState.transparency == initial.transparency && finalState.highContrast == initial.highContrast,
                "actual account must match the original settings after remapping");
        std::cout << "process HKCU restored, private marker absent and hive files removed" << std::endl;
    }
}
