#include "ElaWinShadowHelper.h"

#ifdef Q_OS_WIN
#include <QDebug>
#include <QWidget>

ElaWinShadowHelper::ElaWinShadowHelper(QObject* parent)
    : QObject(parent)
{
    _pIsWinVersionGreater10 = true;
    _pIsWinVersionGreater11 = true;
    HMODULE module = LoadLibraryW(L"ntdll.dll");
    if (module)
    {
        auto pRtlGetVersion = reinterpret_cast<RtlGetVersionFunc>(::GetProcAddress(module, "RtlGetVersion"));
        Q_ASSERT(pRtlGetVersion);
        _windowsVersion.dwOSVersionInfoSize = sizeof(_windowsVersion);
        pRtlGetVersion(&_windowsVersion);
        _pIsWinVersionGreater10 = compareWindowsVersion(Win10_Origin);
        _pIsWinVersionGreater11 = compareWindowsVersion(Win11_Origin);
    }
}

ElaWinShadowHelper::~ElaWinShadowHelper()
{
}

bool ElaWinShadowHelper::initWinAPI()
{
    HMODULE dwmModule = LoadLibraryW(L"dwmapi.dll");
    if (dwmModule)
    {
        if (!_dwmExtendFrameIntoClientArea)
        {
            _dwmExtendFrameIntoClientArea = reinterpret_cast<DwmExtendFrameIntoClientAreaFunc>(GetProcAddress(dwmModule, "DwmExtendFrameIntoClientArea"));
        }
        if (!_dwmSetWindowAttribute)
        {
            _dwmSetWindowAttribute = reinterpret_cast<DwmSetWindowAttributeFunc>(GetProcAddress(dwmModule, "DwmSetWindowAttribute"));
        }
        if (!_dwmIsCompositionEnabled)
        {
            _dwmIsCompositionEnabled = reinterpret_cast<DwmIsCompositionEnabledFunc>(GetProcAddress(dwmModule, "DwmIsCompositionEnabled"));
        }
        if (!_dwmEnableBlurBehindWindow)
        {
            _dwmEnableBlurBehindWindow = reinterpret_cast<DwmEnableBlurBehindWindowFunc>(GetProcAddress(dwmModule, "DwmEnableBlurBehindWindow"));
        }
        if (!(_dwmExtendFrameIntoClientArea && _dwmSetWindowAttribute && _dwmIsCompositionEnabled && _dwmEnableBlurBehindWindow))
        {
            qCritical() << "Dwm Func Init Incomplete!";
            return false;
        }
    }
    else
    {
        qCritical() << "dwmapi.dll Load Fail!";
        return false;
    }
    HMODULE user32Module = LoadLibraryW(L"user32.dll");
    if (user32Module)
    {
        if (!_setWindowCompositionAttribute)
        {
            _setWindowCompositionAttribute = reinterpret_cast<SetWindowCompositionAttributeFunc>(GetProcAddress(user32Module, "SetWindowCompositionAttribute"));
        }
        if (!_getDpiForWindow)
        {
            _getDpiForWindow = reinterpret_cast<GetDpiForWindowFunc>(GetProcAddress(user32Module, "GetDpiForWindow"));
        }
        if (!_getSystemMetricsForDpi)
        {
            _getSystemMetricsForDpi = reinterpret_cast<GetSystemMetricsForDpiFunc>(GetProcAddress(user32Module, "GetSystemMetricsForDpi"));
        }
        if (!(_setWindowCompositionAttribute && _getDpiForWindow && _getSystemMetricsForDpi))
        {
            qCritical() << "User32 Func Init Incomplete!";
            return false;
        }
    }
    else
    {
        qCritical() << "user32.dll Load Fail!";
        return false;
    }

    HMODULE shCoreModule = LoadLibraryW(L"SHCore.dll");
    if (shCoreModule)
    {
        if (!_getDpiForMonitor)
        {
            _getDpiForMonitor = reinterpret_cast<GetDpiForMonitorFunc>(GetProcAddress(shCoreModule, "GetDpiForMonitor"));
        }
        if (!(_getDpiForMonitor))
        {
            qCritical() << "SHCore Func Init Incomplete!";
            return false;
        }
    }
    else
    {
        qCritical() << "SHCore.dll Load Fail!";
        return false;
    }
    return true;
}

void ElaWinShadowHelper::setWindowShadow(quint64 hwnd)
{
    static const MARGINS shadow = {1, 0, 0, 0};
    _dwmExtendFrameIntoClientArea((HWND)hwnd, &shadow);
}

void ElaWinShadowHelper::hideWindowCaptionFill(HWND hwnd) const
{
    if (!_pIsWinVersionGreater11 || !_dwmSetWindowAttribute)
        return;
    // Keep the native frame styles while allowing the backdrop to cover the custom title bar.
    constexpr COLORREF noColor = 0xFFFFFFFE; // DWMWA_COLOR_NONE
    _dwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &noColor, sizeof(noColor));
}

void ElaWinShadowHelper::disableWindowTransitions(HWND hwnd) const
{
    const BOOL disabled = TRUE;
    if (_dwmSetWindowAttribute)
        _dwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled));
}

bool ElaWinShadowHelper::applyWindowTheme(HWND hwnd, bool isLightMode) const
{
    if (!compareWindowsVersion(Win10_1809) || !_dwmSetWindowAttribute)
        return false;
    const BOOL useDark = !isLightMode;
    const auto attribute = compareWindowsVersion(Win10_20H1)
        ? _DWMWA_USE_IMMERSIVE_DARK_MODE : _DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1;
    return SUCCEEDED(_dwmSetWindowAttribute(hwnd, attribute, &useDark, sizeof(useDark)));
}

ElaWinShadowHelper::BackdropBackend ElaWinShadowHelper::backdropBackend(
    ElaApplicationType::WindowDisplayMode mode) const
{
    switch (mode)
    {
    case ElaApplicationType::Normal:
    case ElaApplicationType::ElaMica:
        return BackdropBackend::None;
    case ElaApplicationType::Mica:
        if (!compareWindowsVersion(Win11_Origin) || !_dwmSetWindowAttribute)
            return BackdropBackend::Unavailable;
        return compareWindowsVersion(Win11_22H2) ? BackdropBackend::SystemBackdrop : BackdropBackend::LegacyMica;
    case ElaApplicationType::MicaAlt:
    case ElaApplicationType::Acrylic:
        return compareWindowsVersion(Win11_22H2) && _dwmSetWindowAttribute
            ? BackdropBackend::SystemBackdrop : BackdropBackend::Unavailable;
    case ElaApplicationType::DWMBlur:
        if (compareWindowsVersion(Win10_Origin) && _setWindowCompositionAttribute)
            return BackdropBackend::Accent;
        if (!compareWindowsVersion(Win8_Origin) && _dwmEnableBlurBehindWindow)
            return BackdropBackend::LegacyBlur;
        return BackdropBackend::Unavailable;
    }
    return BackdropBackend::Unavailable;
}

bool ElaWinShadowHelper::applyBackdrop(HWND hwnd, BackdropBackend backend,
                                      ElaApplicationType::WindowDisplayMode mode) const
{
    const bool enabled = mode != ElaApplicationType::Normal;
    switch (backend)
    {
    case BackdropBackend::None:
        return true;
    case BackdropBackend::SystemBackdrop:
    {
        auto backdrop = _DWMSBT_NONE;
        if (mode == ElaApplicationType::Mica) backdrop = _DWMSBT_MAINWINDOW;
        if (mode == ElaApplicationType::MicaAlt) backdrop = _DWMSBT_TABBEDWINDOW;
        if (mode == ElaApplicationType::Acrylic) backdrop = _DWMSBT_TRANSIENTWINDOW;
        return SUCCEEDED(_dwmSetWindowAttribute(hwnd, _DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop)));
    }
    case BackdropBackend::LegacyMica:
    {
        const BOOL enable = enabled;
        return SUCCEEDED(_dwmSetWindowAttribute(hwnd, _DWMWA_MICA_EFFECT, &enable, sizeof(enable)));
    }
    case BackdropBackend::Accent:
    {
        _ACCENT_POLICY policy{};
        policy.dwAccentState = enabled ? _ACCENT_ENABLE_BLURBEHIND : _ACCENT_DISABLED;
        const _WINDOWCOMPOSITIONATTRIBDATA data{_WCA_ACCENT_POLICY, &policy, sizeof(policy)};
        return _setWindowCompositionAttribute(hwnd, &data);
    }
    case BackdropBackend::LegacyBlur:
    {
        DWM_BLURBEHIND blur{};
        blur.fEnable = enabled;
        blur.dwFlags = DWM_BB_ENABLE;
        return SUCCEEDED(_dwmEnableBlurBehindWindow(hwnd, &blur));
    }
    default:
        return false;
    }
}

bool ElaWinShadowHelper::applyFrameMargins(HWND hwnd, BackdropBackend backend) const
{
    if (!_dwmExtendFrameIntoClientArea)
        return false;
    MARGINS margins{};
    if (backend == BackdropBackend::SystemBackdrop || backend == BackdropBackend::LegacyMica)
        margins = {-1, -1, -1, -1};
    else if (backend == BackdropBackend::Accent || backend == BackdropBackend::LegacyBlur)
        margins = {0, 1, 0, 0};
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 3) && QT_VERSION <= QT_VERSION_CHECK(6, 6, 1)
    else
        margins = {1, 0, 0, 0};
#endif
    return SUCCEEDED(_dwmExtendFrameIntoClientArea(hwnd, &margins));
}

bool ElaWinShadowHelper::setWindowAppearance(const QWidget* widget, ElaApplicationType::WindowDisplayMode mode, bool isLightMode)
{
    const auto target = backdropBackend(mode);
    const auto hwnd = widget->isWindow() ? reinterpret_cast<HWND>(widget->internalWinId()) : nullptr;
    if (!hwnd)
    {
        forgetWindowAppearance(widget);
        return target == BackdropBackend::None;
    }
    auto& applied = _windowAppearance[widget];
    if (applied.handle != hwnd)
        applied = WindowAppearance{hwnd, ElaApplicationType::Normal, {}};
    if (applied.isLight != isLightMode && applyWindowTheme(hwnd, isLightMode))
        applied.isLight = isLightMode;
    if (target == BackdropBackend::Unavailable)
        return false;

    const auto previous = backdropBackend(applied.mode);
    if (target == BackdropBackend::None)
    {
        if (previous == BackdropBackend::None)
            return true;
        if (!applyBackdrop(hwnd, previous, ElaApplicationType::Normal))
            return false;
        applied.mode = ElaApplicationType::Normal;
        return applyFrameMargins(hwnd, target);
    }
    if (!applyFrameMargins(hwnd, target))
        return false;
    if (!applyBackdrop(hwnd, target, mode))
    {
        applyFrameMargins(hwnd, previous);
        return false;
    }
    if (previous != target && previous != BackdropBackend::None &&
        !applyBackdrop(hwnd, previous, ElaApplicationType::Normal))
    {
        applyBackdrop(hwnd, target, ElaApplicationType::Normal);
        applyFrameMargins(hwnd, previous);
        return false;
    }
    applied.mode = mode;
    return true;
}

void ElaWinShadowHelper::forgetWindowAppearance(const QWidget* widget)
{
    _windowAppearance.remove(widget);
}

bool ElaWinShadowHelper::getIsCompositionEnabled() const
{
    BOOL isCompositionEnabled = false;
    if (_dwmIsCompositionEnabled)
    {
        _dwmIsCompositionEnabled(&isCompositionEnabled);
    }
    return isCompositionEnabled;
}

bool ElaWinShadowHelper::getIsFullScreen(const HWND& hwnd)
{
    RECT windowRect{};
    ::GetWindowRect(hwnd, &windowRect);
    RECT rcMonitor = getMonitorForWindow(hwnd).rcMonitor;
    return windowRect.top == rcMonitor.top && windowRect.left == rcMonitor.left && windowRect.right == rcMonitor.right && windowRect.bottom == rcMonitor.bottom;
}

MONITORINFOEXW ElaWinShadowHelper::getMonitorForWindow(const HWND& hwnd)
{
    HMONITOR monitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    ::GetMonitorInfoW(monitor, &monitorInfo);
    return monitorInfo;
}

quint32 ElaWinShadowHelper::getResizeBorderThickness(const HWND& hwnd)
{
    return getSystemMetricsForDpi(hwnd, SM_CXSIZEFRAME) + getSystemMetricsForDpi(hwnd, SM_CXPADDEDBORDER);
}

quint32 ElaWinShadowHelper::getDpiForWindow(const HWND& hwnd)
{
    if (_getDpiForWindow)
    {
        return _getDpiForWindow(hwnd);
    }
    else if (_getDpiForMonitor)
    {
        HMONITOR monitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        UINT dpiX{0};
        UINT dpiY{0};
        _getDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        return dpiX;
    }
    else
    {
        HDC hdc = ::GetDC(nullptr);
        const int dpiX = ::GetDeviceCaps(hdc, LOGPIXELSX);
        ::ReleaseDC(nullptr, hdc);
        return quint32(dpiX);
    }
}

int ElaWinShadowHelper::getSystemMetricsForDpi(const HWND& hwnd, const int index)
{
    const quint32 dpi = getDpiForWindow(hwnd);
    if (_getSystemMetricsForDpi)
    {
        return _getSystemMetricsForDpi(index, dpi);
    }
    const int result = ::GetSystemMetrics(index);
    if (dpi != USER_DEFAULT_SCREEN_DPI)
    {
        return result;
    }
    const qreal dpr = qreal(dpi) / qreal(USER_DEFAULT_SCREEN_DPI);
    return qRound(qreal(result) / dpr);
}

bool ElaWinShadowHelper::compareWindowsVersion(const QString& windowsVersion) const
{
    QStringList versionList = windowsVersion.split(".");
    if (versionList.count() != 3)
    {
        return false;
    }
    return (_windowsVersion.dwMajorVersion > versionList[0].toUInt()) || (_windowsVersion.dwMajorVersion == versionList[0].toUInt() && (_windowsVersion.dwMinorVersion > versionList[1].toUInt() || _windowsVersion.dwBuildNumber >= versionList[2].toUInt()));
}

#endif
