# Windhawk: Show on All Desktops in Window Menu

A [Windhawk](https://windhawk.net/) mod that adds the Task View virtual desktop options to the standard window system menu (right-click a window's title bar, press `Alt+Space`, or `Shift+right-click` its taskbar button):

- **Move to ▸** (lists your existing virtual desktops so you can move a window to another desktop in one click without opening Task View)
- **Move to and follow ▸** (same list, but also switches you to that desktop with the window focused)
- **Show this window on all desktops**
- **Show windows from this app on all desktops**

## Features (v0.7-rc3)

- **One-click Move to desktop:** Adds a **Move to ▸** submenu listing each existing virtual desktop by its custom name (or `Desktop 1`, `Desktop 2`, etc.). The window's current desktop is ticked and greyed out, and **Move to** is greyed out when only one desktop exists or while the window is pinned to all desktops. Uses the documented `IVirtualDesktopManager` API and Explorer's `VirtualDesktops` registry list so it doesn't depend on build-specific internal desktop GUIDs.
- **Move to and follow:** A second **Move to and follow ▸** submenu with the same desktop list that moves the window and then switches to its new desktop with the window focused. Switching desktops has no public API, so it uses the undocumented `IVirtualDesktopManagerInternal::SwitchDesktop`, safely probing the known interface IDs for Windows 10, Windows 11 23H2, and Windows 11 24H2+ (on an unrecognised build the window is still moved, but the desktop doesn't switch). On Windows 11 the switch uses the same slide animation as `Ctrl+Win+Left/Right` (can be turned off in settings).
- **Native Task View behavior:** Pin items are ticked when active, and clicking a ticked item turns it off again. When the whole app is shown on all desktops, the per-window item is ticked and greyed out because it has no separate effect in that state.
- **Persistent shell worker:** Runs all shell COM calls on a lazily started background MTA worker thread so app UI threads are never blocked, caches the Explorer COM interfaces, and automatically reconnects if `explorer.exe` restarts.
- **Graceful timeout fallback:** If a shell state query times out (e.g. while Explorer is busy), the pin items stay clickable and unticked rather than greyed out, and clicking re-queries the real state before toggling.
- **Safe menu item tagging:** Tags inserted menu items (and submenu items) with a `MENUITEMINFOW::dwItemData` marker so the mod never collides with, modifies, removes, or swallows another app's menu commands that happen to use the same IDs.
- **Clean unload:** Waits for in-flight hooks and removes all added menu items (including the **Move to** and **Move to and follow** submenus) from every modified window when the mod is disabled or unloaded.
- **Customizable labels:** Rename the menu items and fallback desktop prefix in settings (for example, to match your Windows display language).

## Settings

Updated labels take effect automatically the next time any window menu opens. You can include `&` before a letter in a menu item label to assign a custom keyboard access key (for example, `Show this &window on all desktops`).

| Setting | Default | Description |
| :--- | :--- | :--- |
| **Move to submenu label** (`moveToItemText`) | `Move to` | Text of the submenu that moves this window to another virtual desktop. |
| **Move to and follow submenu label** (`moveFollowItemText`) | `Move to and follow` | Text of the submenu that moves this window to another virtual desktop and switches to that desktop with the window focused. |
| **Unnamed desktop prefix** (`desktopNamePrefix`) | `Desktop` | Prefix used for desktops without a custom name (e.g. `Desktop 1`, `Desktop 2`). |
| **Animate desktop switch** (`animateDesktopSwitch`) | On | Use the `Ctrl+Win+Left/Right` slide animation when **Move to and follow** switches desktops (Windows 11). Turn off for an instant switch. |
| **Window item label** (`windowItemText`) | `Show this window on all desktops` | Text of the menu item that shows only this window on all desktops. |
| **App item label** (`appItemText`) | `Show windows from this app on all desktops` | Text of the menu item that shows every window of this app on all desktops. |

## Installation

A submission to the official Windhawk mods gallery is planned. For now, install manually:

1. Install [Windhawk](https://windhawk.net/).
2. Open Windhawk and click **Create a new mod** (bottom-right).
3. Replace the entire editor contents with [`show-on-all-desktops-menu.wh.cpp`](./show-on-all-desktops-menu.wh.cpp).
4. Click **Compile mod** and then **Exit editing mode**.

See [Changelog](./CHANGELOG.md) for full version history.

## Compatibility

- **OS:** Windows 11 (best-effort support for Windows 10, currently untested)
- **Architecture:** `x86-64` and `x86`
- **Target Process:** `*` (all processes, excluding Windhawk's own UI processes and non-window Windows shell hosts: `sihost.exe`, `RuntimeBroker.exe`, `StartMenuExperienceHost.exe`, `ShellExperienceHost.exe`, `SearchHost.exe`, `TextInputHost.exe`)
- **Tested environment:** Windows 11 26H2 — verified with standard Win32 windows, UWP apps (Settings, Calculator), elevated apps (`cmd.exe` as administrator), Chromium installed apps (`Alt+Space`), Electron-based Bitwarden (`Alt+Space`), `explorer.exe` restart while apps remain open, and Hogwarts Legacy (`Alt+Tab` / `Alt+Enter`).

## Known Limitations

- **Undocumented Windows interfaces:** Pinning relies on undocumented Windows virtual desktop shell interfaces (`ImmersiveShell`, `IApplicationViewCollection`, `IVirtualDesktopPinnedApps`), which Microsoft can change in any Windows update. Moving a window uses the documented `IVirtualDesktopManager` interface together with Explorer's `VirtualDesktops` registry list. The desktop switch in **Move to and follow** uses the undocumented `IVirtualDesktopManagerInternal`, whose interface ID changes between Windows releases; the mod only calls it when it recognises the interface ID.
- **Custom title bar menus:** Apps that draw their own title bar menu (for example, some Electron apps) don't show the standard window menu on title-bar right-click. `Alt+Space` usually still opens it.
- **Elevated or sandboxed apps:** Some elevated or sandboxed apps may show the items greyed out if Windows restricts shell COM communication (an elevated Command Prompt has been tested to work).
- **Windhawk UI:** Windhawk intentionally does not inject `@include *` mods into its own processes, so Windhawk's own window menu is unaffected.
- **Pre-existing windows:** Windows that already existed when the mod was enabled get the items once activated or right-clicked, which normally happens before opening the menu.
- **Games & anti-cheat software:** Because the mod targets all processes (`*`), if you play multiplayer games with anti-cheat (or any game that dislikes DLL injection), add the game's executable or folder (e.g. `*\steamapps\*`) to this mod's **Advanced → Custom process exclusion list** (or Windhawk's global exclusion list).

## Compatible & Related Mods

- **Other window-menu mods** (`always-on-top`, `window-resize-lock`, `explorer-name-windows`, `console-quick-paste`, `pwa-tray-center`): This mod uses non-overlapping command IDs (`0x8D10`–`0x9150`), tags its items with `MENUITEMINFOW::dwItemData` so it never touches or swallows foreign menu commands, and automatically re-inserts its items if another mod or app resets the system menu (`GetSystemMenu(hwnd, TRUE)`).
- **Virtual desktop mods** (`virtual-desktop-helper`, `secondary-monitor-pin`): Because pin state is queried live from Explorer when opening the menu and before toggling, external pin/unpin changes stay in sync. Note that if you use `secondary-monitor-pin`, manually unpinning a window on a secondary monitor may be re-pinned by that mod when the window moves or regains focus.

## Pre-Release Manual Testing Checklist

Run through these checks before promoting a major/minor release:

- **Move to desktop:** With 2+ virtual desktops (including at least one renamed desktop, e.g. containing `&`), open **Move to ▸** on a standard Win32 app, a UWP app (Settings/Calculator), and an Electron/Chromium app (`Alt+Space`). Verify the current desktop is ticked & greyed out, clicking another desktop moves the window there without switching desktops, **Move to** is greyed out while the window or app is pinned, and **Move to** is greyed out when only 1 desktop exists.
- **Move to and follow:** Repeat the above with **Move to and follow ▸** and verify the window moves, the view switches to the target desktop, and the moved window is focused (keyboard input goes to it).
- **Core toggle & desktop switching (standard Win32 app):** Open the menu via title-bar right-click, `Alt+Space`, and taskbar `Shift+right-click`. Toggle both **Show this window on all desktops** and **Show windows from this app on all desktops**, verify checkmarks and greyed-out state (window item ticked & greyed while app is pinned), and switch virtual desktops after each toggle to confirm the real state changed.
- **UWP apps (Settings & Calculator):** Test both **Settings** (extended XAML title bar) and **Calculator** — confirm checkmarks/greyed-out states update immediately (including clearing the window checkmark right after unpinning the app) and verify across virtual desktops.
- **Chromium & Electron apps:** Test a Chromium installed app and an Electron app (e.g. Bitwarden) via `Alt+Space`.
- **Elevated apps:** Test an app running as administrator (e.g. elevated `cmd.exe`).
- **Explorer restart:** Restart `explorer.exe` while an app remains open, then open its window menu and toggle an item (verifies cached COM reconnect).
- **Games / fullscreen:** Launch a fullscreen/DX12 game (e.g. Hogwarts Legacy) and test `Alt+Tab` / `Alt+Enter` to confirm no crashes or hangs.
- **Dialog-based apps:** Launch a Win32 dialog utility (e.g. `charmap.exe` or `dxdiag.exe`) after the mod is already enabled and check whether the menu items appear and work.
- **Cold start after sign-in:** Open a window menu immediately after signing in to verify initial shell query responsiveness and timeout fallback.
- **Clean unload:** Disable the mod in Windhawk and verify the added items are removed cleanly from already-open windows.

## Roadmap

### Pre-Gallery Submission
- **Screenshots:** Add screenshots to the GitHub `README.md` and the mod's built-in description (`WindhawkModReadme`).
- **Review previous Windhawk gallery AI reviews:** Inspect automated/AI review feedback on recent `ramensoftware/windhawk-mods` PRs and proactively apply relevant improvements (metadata, code style, safety, readme clarity) before submitting.
- **Final pre-gallery tests:**
  - **Dialog-based app:** Test a Win32 dialog-based utility (e.g. `charmap.exe` or `dxdiag.exe`) launched after the mod is already enabled; if missed, also hook `CreateDialogIndirectParamAorW` and `DialogBoxIndirectParamAorW`.
  - **Cold start after sign-in:** Open a window menu immediately after signing in to verify initial shell query responsiveness and timeout fallback.

## License

Licensed under the [Apache License 2.0](./LICENSE).
