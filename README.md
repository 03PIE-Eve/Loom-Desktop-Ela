# Ela Desktop

Ela Desktop provides the graphical workbench. It builds as a `.pluginpkg` extension against Workbench SDK 2.2.7, PluginRuntime SDK 1.0.0 and bundle contract 9. The plugin version comes from `project()` in `CMakeLists.txt`. The release workflow uses the SDK selected by `sdk-tag`.

The [Start page](docs/start-page.md) hosts a single optional `ui.startPage/v1` contribution. Extension management remains open until a published view is ready. The header, extension list and conversation share the window theme, material and wallpaper. The workbench supplies a solid background when Windows disables transparency. Pair this desktop with Loom 2.2.4 and Loom AI UI 0.14.3 for the v83 conversation layout, frosted panels, and color dispersion. Supported GPUs render at the device pixel ratio, with a CPU fallback.

On Start, use the magnifier or **Ctrl+Shift+X** to search. Open an installed app for details. Right-click or long-press for management actions. Drag to an edge to make room or to the center to group apps. Folders open over the grid with a pointer to their icon. Drag a member outside to reveal the desktop and drop it into place. The sliders menu switches between manual order and installation time. **Not Installed** shows compact installation cards alongside the local file and GitHub import controls. The GitHub icon on each catalog card opens its repository. Open the extension details to fetch release information, then choose **Download**. Review the package and open companion icons in the same window before confirming installation. The uninstall dropdown lists the available removal scopes and asks for confirmation in that window. [应用网格与文件夹](docs/app-grid.md)

The workbench guide covers desktop preferences, GitHub accounts, extension management, and display language. [Ela 工作台使用指南](docs/workbench.md)

The desktop builds the ElaWidgetTools copy in this repository into its plugin DLL. [ElaWidgetTools integration](third_party/ela/UPSTREAM.md)

The status bar shows extension, instance and running counts next to the notification bell. Use the title bar or **Ctrl+P** for Quick Open. The status bar consumes built-in workbench state and the selected desktop's status item service. Plugin items are owned by their instance effects and become visible through the original Context publication gate. The status item service sends a value projection to the workbench and resolves clicks through the existing command service for the same instance and epoch. Closing a contribution or the shell revokes the projection before releasing its effect. The shell owns the status bar widgets, menus, and overflow behavior.

## Window appearance

Workbench preferences own the stored material, theme, wallpaper, and system transparency policy. Ela owns the selected rendering mode. The Windows backend owns the applied state of each native handle. Each workbench surface paints from its own effective mode, so a failed handle or an embedded workbench cannot change the mode of another window.

The workbench and tool windows share the wallpaper crop and opacity over the effective backdrop. Qt content uses Ela theme roles. Foreground and background changes to a native backdrop follow the Windows compositor.

Ela configures native window chrome and the backdrop at handle creation. The Qt 5 frame is recalculated at its real size before show. First show, reopening, and activation use the same prepared handle. A plugin-provided external layout owns its own outer window. The embedded workbench paints a Qt background inside it.

Ela paints the title bar controls. On Windows 11, the native frame suppresses its caption fill so the same Windows backdrop remains visible behind the title bar. The per-handle setting keeps the frame styles that Windows uses for resizing and snapping. The Windows 11 compositor was verified to honor the no-color value for the caption attribute with the system's title bar accent enabled.

Software Mica prepares images off-thread and publishes them on the GUI thread. The Qt client draws the texture directly. Switching from a Windows backdrop to a Qt background presents the opaque client before removing the backdrop. Switching to a Windows backdrop applies it before releasing the Qt background. Popup menus, embedded panels, and OS file dialogs keep their own theme surfaces.

Ela-managed dialogs disable the Windows window transition when preparing their native handles. The workbench and system dialogs follow their own Windows animation policy. Windows Desktop Acrylic still transitions on activation independently of the dialog foreground. [DWM window attributes](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute) · [Windows Acrylic behavior](https://learn.microsoft.com/en-us/windows/apps/design/style/acrylic#usability-and-adaptability)

The lateral divider adjusts the width of the expanded navigation. Its drag uses the same 180–360 logical-pixel bounds and preference as the width control in Settings. Ela fixes the navigation width during its compact and expanded transitions. Adding the navigation itself to a Qt splitter would give the splitter and the animation competing control of its width. The divider delegates to the existing width setter and becomes available when the expanded layout settles. A width change during expansion retargets the active animation so it finishes at the newly saved width. Qt continues to own bottom panel resizing. Both handles show a short rounded mark inside a larger hit area, with the Ela accent on hover and during dragging, to keep the boundary visible over light, dark, and wallpaper surfaces without painting a full band.

Plugin controls display their first enablement snapshot directly. Later changes to a visible switch keep the native Ela animation. The refresh icon uses the same in-flight state as its plugin-check action.

## Build the extension

Use CMake 3.21 or newer, Ninja, Qt 5.15.2 for MSVC x64, and the x64 Visual Studio 2022 developer shell. Set `PLUGIN_RUNTIME_WORKBENCH_SDK` to the SDK install prefix and `PLUGIN_RUNTIME_QT5152_ROOT` to the Qt kit root. The SDK configuration must match the preset.

```powershell
$env:PLUGIN_RUNTIME_WORKBENCH_SDK = 'D:\SDK\PluginRuntime'
$env:PLUGIN_RUNTIME_QT5152_ROOT = 'E:\Qt\5.15.2\msvc2019_64'
cmake --preset msvc-release
cmake --build --preset msvc-release
```

The package is generated at `build/msvc-release/bin/system/packages/plugin_runtime_desktop.pluginpkg`. For platform assembly, install the plugin to a staging directory with `cmake --install build/msvc-release --prefix <staging-directory>`. The `msvc-debug` preset uses the Debug Workbench SDK.

## Test the desktop

Use the same SDK and Qt settings as the Release build.

```powershell
cmake --preset msvc-test-release
cmake --build --preset msvc-test-release
ctest --preset msvc-test-release
```

The suite uses the installed SDK and desktop-owned test fixtures. It covers the workbench, app grid, installation cards, extension actions, pages, settings, management, output views, and configuration. Online flows use an in-process extension service so they can test review, progress, and cancellation without contacting GitHub.

The extension service supplies download byte counts and the restart action after installation. The desktop tracks each installed extension’s update across download, review, and installation. Downloads can run in parallel. Verified packages share a serial install queue. The app icon and details read the same progress for each extension. Changing the selection or closing details leaves its operation and reviewed archive available. Explicit cancellation, failure, and completion release the operation. Closing the workbench cancels unfinished downloads. First-time package previews belong to the details window that opened them.

Build this revision with the matching Loom source SDK and Workspace Extensions plugin. For extensions that support it, **Recreate Workspace Instances** restarts the enabled instances in the same loaded image. **Retry Failed Instances** retries failed activations of that extension. These actions use the installation digest from the inventory. The desktop reloads the entry if the selected version has changed.

The extension switch controls enablement. The Manage menu provides both activation actions for mixed instance states. A language pack can store an automatic-update preference before its release source is authorized. The desktop starts automatic installations when the extension service offers a verified candidate.

The activity bar footer presents the Manage menu through the workbench's existing actions. The Manage button matches the navigation row's icon column and hit area. Settings uses its native page key for menus, Quick Open, and history. The Help and footer actions open one About window owned by the workbench. About reads the installed platform version and changelog, and uses the same platform update controller as the title bar. The bottom panel uses one visibility action and explicit Output and Problems actions. Each entry selects the same underlying panel and preserves the return focus captured before it opened.

The Problems panel retains the latest diagnostic snapshot and applies the text and severity filters in its own view. Its content area shows either matching rows with details or a message for an empty, filtered, or unavailable result. Clearing filters updates the same cached view. If diagnosis fails, the panel keeps any previously retrieved rows and indicates that they may be stale. The status bar reports totals from the unfiltered snapshot. Its error and warning buttons open the panel with the corresponding severity and clear the text search for that jump. Reopening the last panel preserves its filters. Status text displays notifications and action feedback when available.

Output selects a source or a named channel within a source. Live display, historical queries, and export use the same channel filter. The desktop discovers channels for the selected historical run with a cancellable archive scan. Clearing advanced filters keeps the current channel selected. Desktop preferences store the source for the next session.

To verify system animations with the native Windows Qt backend, run the manual probe with the same SDK and Qt settings. It restores the animation setting on exit.

```powershell
.\tools\verify_ui_system_animation.ps1 -TestExecutable .\build\msvc-test-release\tests\bin\plugin_runtime_ui_optimization_tests.exe -QtRoot $env:PLUGIN_RUNTIME_QT5152_ROOT
```

## GitHub Release

Build from the `msvc-test-release` preset. Use a tag matching the plugin version, such as `v2.2.11`, and attach both `plugin_runtime_desktop.pluginpkg` and `plugin-release.json` from `build/msvc-test-release/bin/system/packages/` before publishing an immutable Release. The generated manifest records the exact archive digest and the installed Workbench SDK version and bundle contract. Keep both filenames as generated.

If you cannot upload from the build machine, run **Stage release assets** on `main` with the `plugin-release-assets` artifact ID and the ID of a draft targeting the same commit. The shared [Loom upload workflow](https://github.com/03PIE-Eve/Loom/blob/sdk-v2.0.0/.github/workflows/stage-release.yml) checks both attachments without granting write access to package builds. It leaves publication to the release owner.

## License

First-party desktop code and fallback images use MIT. ElaWidgetTools and the GitHub mark retain their MIT notices. The remapped symbol font uses SIL OFL 1.1. The desktop package includes all four notices. [Project license](LICENSE) · [ElaWidgetTools license](third_party/ela/LICENSE) · [Font license](third_party/ela/FONT-LICENSE.txt) · [GitHub mark](licenses/github-mark.txt) · [Asset provenance](third_party/ela/RESOURCE-PROVENANCE.txt)
