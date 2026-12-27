# Ela Desktop

## 2.2.11

- Make room for dragged apps without resizing their neighbors. Keep folder contents above the grid, use the same motion when dragging out and restore the layout on cancellation.
- Open a single details window before checking GitHub. Show progress, let users inspect companion extensions and wait for a download or removal choice.
- Bring account confirmation, folder naming and menus into the active theme. Show extension counts beside notifications and distinguish catalog suggestions from workspace references.
- Pair with Workspace Extensions 2.2.3 for GitHub sign-in recovery and Simplified Chinese 1.0.6 for the updated translations.

## 2.2.10

- Open installed extensions from one app grid. Drag to an edge to reorder or to the center to create or join a folder. Use arrow keys to navigate and Ctrl with an arrow key to reorder.
- Right-click, long-press or press Shift+F10 for available actions. Keep package confirmation, instance selection, update progress and restart checks.
- Match Not Installed cards to the 146 × 78 import tile. Use one rounded hover background across the icon and title in both views.
- Keep existing folders and save manual order separately from installation time. Search temporarily shows individual apps and suspends dragging.

## 2.2.9

- Add an optional app grid and folders on Start. Keep the original cards, search, sorting and installation controls.
- Distinguish downloaded files from a local package's declared update repository. Keep companion headings readable and start new descriptions at the top.
- Offer to group newly installed companion apps after verifying the installation. Reused apps and existing folders stay in place.
- List registered modules in Not Installed. Check the publisher's latest release, verify identities on every attempt and offer local import when the release has no compatible package.
- Retry brief Windows file locks when saving layout preferences. Keep changes made by other programs during a retry.
- Review folder updates individually. Select ready live updates, defer busy ones and verify each result. Show pending restarts before manual confirmation.
- Initialize the refresh icon before binding its animation to avoid a Qt warning on startup.
- Manage verified suites from a folder. Choose apps explicitly, see the effective order and why a package will be kept. Stop remaining changes and review completed steps. Uninstall never deletes plugin data.
- Retain the 2.2.8 title bar progress size and the fluid logo animation. Build with Workbench SDK 2.2.7, bundle contract 9.

## 2.2.8

- Keep the title bar update animation the same size and in the same position as the Loom logo. The outline and progress fill follow the current logo when the menu font or theme changes.
- Keep the click target, the update dot and the existing motion timing. The progress indicator stays below 100% until the installer has passed verification.

## 2.2.7

- Keep Install and Check for Updates on the Start toolbar when search is closed, including in the Not Installed view.
- Put the magnifier first and open a shorter search field beside it. On narrow windows the field opens below the toolbar. The other buttons stay in place.
- Use the same 32° halftone pattern on the Start knot and conversation background. Keep the knot horizontal and retain the motion timing from 2.2.6.
- Adjust color separation in the model picker. Light turns it off, Standard uses half the range and Strong uses the full range. Switching strength preserves motion and leaves model inference settings untouched.
- Align dot centers on CPU and OpenGL at fractional display scales, including odd window sizes.

## 2.2.6

- Manage extensions in a single compact list on Start. Each card keeps its title, status and direct actions, with full information in the tooltip and extension details.
- Open search with the magnifier or Ctrl+Shift+X. Press Escape to clear and close search. Use the Installed / Not Installed switch to find packages or reinstall a retained workspace reference.
- In the sliders menu, choose newest or oldest installation first. Items without an installation date follow dated items. Default restores catalog order.

## 2.2.5

- Let the Start header, extension list and conversation share the workbench window background. Switching themes, enabling a window material or clearing a wallpaper keeps the same surface behind the knot and the controls.
- Keep a visible outline around the workbench update knot. At zero or unknown progress, the outline is empty. The processing indicator keeps its original growth animation.
- Advance the fill at every percentage point, including at crossings. Consecutive download reports blend together and larger jumps move through the intermediate percentages. The accessible value reflects the reported progress immediately.
- Align the liquid logo and conversation background with Loom Liquid 1.1. Use fixed shader comparisons for the flow, check the driver output once and fall back to CPU rendering on incorrect samples. Both renderers adjust saturation with the selected dispersion strength.

## 2.2.4

- Update the knot highlights on every rendered frame. Both OpenGL and CPU now request a frame every 16 ms and sample the clock when rendering can start.
- Show a monochrome growing knot in the conversation footer during processing. The top-left icon follows verified workbench update progress. Both marks respect reduced motion.
- Apply the current theme to conversation controls the first time they open on an already visible desktop.
- Share CPU rendering across at most three threads on systems with at least four logical processors. Keep the original dot pattern, resolution budget, and motion on fallback.
- Remove stale workspace references from extension cards after confirmation. Broken installations also offer uninstall. Keeping settings leaves a reference for later reinstallation.
- To restore UI extensions after a cold start on Windows, update the Loom host to 2.2.4 as well. Workbench contract 9 and the SDK 2.2.0 build baseline are unchanged.

## 2.2.3

- Match the standalone v83 Start page with a centered knot, an animated drawer and compact extension cards. Search, details and full management use the existing actions.
- Apply frosted glass under the conversation controls and messages. Keep the original dot resolution and reuse color calculations within each dot on supported GPUs.
- Honor custom wallpapers, reduced motion, high contrast and system transparency settings. Pair with Loom AI UI 0.14.2 for the full Start page.
- Use the same activity, color and reading-area hints on the CPU and OpenGL paths. Workbench contract 9 is unchanged.

## 2.2.2

- Animate the Start page using the v83 knot and liquid field. Loom AI UI 0.14.1 supplies activity and reading-area hints for the conversation view.
- Render at physical pixel resolution with Qt OpenGL on supported systems. Keep the current animation phase when falling back to CPU. Pause rendering when hidden or minimized.
- Retain workbench contract 9 and the Workbench SDK 2.2.0 build baseline. Hardware frame rate, cross-monitor scaling and video memory still need manual verification.

## 2.2.1

- Initialize Ela and register its fonts once per application. Reuse the fallback icon when reopening the desktop.
- Release obsolete window subscriptions, layout records, styles and animations when the desktop or extension manager is reattached. Preserve editor focus handling during shutdown.
- Built with Workbench SDK 2.2.0 and PluginRuntime SDK 1.0.0 for workbench contract 9.

## 2.2.0

- Build Ela Desktop with Workbench SDK 2.2.0, PluginRuntime SDK 1.0.0 and bundle contract 9.

## 2.1.0

- Recreate workspace instances or retry failed instances from extension details. Review affected instances and follow the host's final result.
- Use the matching Loom 2.1.0 host and extension manager. The desktop now builds with Workbench SDK 2.1.0 and contract 8.

## 2.0.0

- Restore desktop views with the existing workspace. Keep document edits safe when the user closes the window.
- Reconnect the extension manager and log viewer independently. Review affected instances before an idle update.
- Retry briefly when Windows blocks an atomic settings save. Preserve intervening edits from other programs.
- Build against Workbench SDK 2.0.0 and contract 8.

## 1.1.0

- Show companion versions and repositories before installation. Required packages are fixed and optional packages can be deselected.

- Start hosts a managed view inside the plugin drawer. The toggle appears only when the view is available.
- The animated brand surface follows the system motion preference and pauses when hidden.
- Requires Workbench SDK 1.1.0 and contract 7.

## 1.0.4

- Offer full plugin data removal when the extension manager supports it. The confirmation describes configuration across managed workspaces and registered plugin data.

## 1.0.3

- Show how many extension updates were found, when none were found, or why the check failed.
- Let users choose whether to keep or clear the current workspace's instance settings when uninstalling an extension.
- Let users remove an unavailable external extension reference and its saved instances from the current workspace.

## 1.0.2

- Draw title bar and common workbench symbols as fine outlines through Ela's native controls. The maximize button shows an outlined window and switches to the restore symbol when maximized.
- Use the current theme color for icons in the status bar overflow menu.
- Render the title bar and About logos, as well as extension card artwork, at the display's pixel density. Keep package artwork colors and proportions.

## 1.0.1

- Drag the divider beside the expanded navigation to resize it. The workbench remembers the adjusted width when navigation is collapsed and expanded.
- Show a thin rounded mark on both workbench dividers. Hovering or dragging highlights the mark without filling the entire hit area.

## 1.0.0

- Provide the Loom graphical workbench, including workspace navigation, extensions, settings, output, and diagnostics.
- Build the desktop extension against Workbench SDK 1.0.0 and contract 6.
