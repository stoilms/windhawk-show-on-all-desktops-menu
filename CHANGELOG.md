# Changelog

All notable changes to this mod are documented here, in reverse chronological order.

## Unreleased / Release Candidates (targeting `v0.7`)

### `v0.7-rc3` — 2026-12-20 ([PR #6](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/6))
- **Move to and follow** now switches desktops with the same slide animation as `Ctrl+Win+Left/Right` on Windows 11, via `IVirtualDesktopManagerInternal::SwitchDesktopWithAnimation` (method index 19 on 24H2+, 18 on 23H2), falling back to the instant `SwitchDesktop` if it fails or on Windows 10.
- Added the **Animate desktop switch** (`animateDesktopSwitch`, default on) setting to choose between the slide animation and an instant switch.

### `v0.7-rc2` — 2026-12-20 ([PR #6](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/6))
- Fixed **Move to and follow** not switching desktops: `IApplicationView::SwitchTo` returns success but doesn't change the current desktop. The current desktop is now switched with `IVirtualDesktopManagerInternal::SwitchDesktop` (matching the target by `IVirtualDesktop::GetID` from `GetDesktops`), and the window is then focused with `IApplicationView::SwitchTo` and, if needed, `SetForegroundWindow`.
- Probed the known internal manager interface IDs (Windows 11 24H2+ `53F5CA0B`, Windows 11 23H2 `A3175F2D`, Windows 10 `F31574D6`) with `QueryService` so unknown builds fail safely (window still moves, desktop doesn't switch) instead of calling a mismatched vtable.

### `v0.7-rc1` — 2026-12-20 ([PR #6](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/6))
- Added a **Move to and follow ▸** submenu below **Move to ▸** with the same desktop list; it moves the window and then switches to the target desktop with the window focused.
- Implemented the follow step by waiting (up to ~200 ms) for `IVirtualDesktopManager::GetWindowDesktopId` to report the target desktop, then calling `IApplicationView::SwitchTo` (as the taskbar does), with a `SetForegroundWindow` fallback.
- Added the **Move to and follow submenu label** (`moveFollowItemText`) setting and new command IDs `0x8F50` (submenu) and `0x8F60`–`0x9150` (desktop items).

## Released

### `v0.6` — 2026-12-15 ([PR #5](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/5))
- Added a **Move to ▸** submenu to the window system menu (above **Show this window on all desktops**, matching Task View order) listing all existing virtual desktops so any window can be moved to another desktop directly from its window menu without switching desktops.
- Populated desktop names from `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VirtualDesktops` (escaping `&` in custom names and falling back to `<prefix> N`), ticked and disabled the window's current desktop via the documented `IVirtualDesktopManager::GetWindowDesktopId`, and moved windows in-process via `IVirtualDesktopManager::MoveWindowToDesktop` (avoiding build-specific undocumented `IVirtualDesktopManagerInternal` IIDs).
- Disabled **Move to** when only one desktop exists, when the window is pinned to all desktops (by window or app), or when the window is not a Task View window.
- Added customizable settings for the **Move to submenu label** (`moveToItemText`) and **Unnamed desktop prefix** (`desktopNamePrefix`).

### `v0.5` — 2026-12-14 ([PR #4](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/4))
- Moved menu command IDs from `0x7A10`–`0x7A30` to `0x8D10`–`0x8D30` to avoid overlapping `console-quick-paste`'s `0x7000`–`0x7FFF` range (and verified non-overlap with `always-on-top`, `window-resize-lock`, `explorer-name-windows`, and `pwa-tray-center`).
- Automatically re-inserted our menu items in `RefreshPreparedSystemMenu` if another mod or app resets a window's system menu via `GetSystemMenu(hwnd, TRUE)`.
- Added **Compatible & Related Mods** and **Pre-Release Manual Testing Checklist** sections to `README.md`.

### `v0.4` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Fixed UWP / `ApplicationFrameHost.exe` apps (such as Settings and Calculator) not displaying ticked/greyed menu states by refreshing the system menu on posted/sent menu-open messages (`WM_NCRBUTTONUP`, `WM_POPUPSYSTEMMENU`, `WM_CONTEXTMENU`, `WM_SYSCOMMAND` `SC_KEYMENU`/`SC_MOUSEMENU`) with a 150 ms per-window query cache, syncing the system menu immediately after each toggle, and re-querying `IsViewPinned` after `PinAppID`/`UnpinAppID`.
- Hardened graceful degradation against shell COM hangs: bounded the persistent worker queue (`kMaxPendingRequests = 4`), added a 5-second timeout backoff (`g_shellBackoffUntil`), guarded post-toggle sync on `g_unloading` and `serviceAvailable`, and switched timers to `GetTickCount64()`.
- Added `@exclude` entries for non-window Windows shell hosts (`sihost.exe`, `RuntimeBroker.exe`, `StartMenuExperienceHost.exe`, `ShellExperienceHost.exe`, `SearchHost.exe`, `TextInputHost.exe`) while keeping `ApplicationFrameHost.exe` included for UWP apps.
- Documented how to exclude games/anti-cheat software via Windhawk's **Advanced → Custom process exclusion list** and custom `&` access keys in both `README.md` and the built-in mod readme, and cleaned up completed/dropped roadmap items.

### `v0.3` — 2026-12-14 ([PR #2](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/2))
- Added `@twitter`, `@homepage`, and `@license Apache-2.0` to the mod metadata header to match `windhawk-multi-monitor-osd`.
- Updated the `README.md` roadmap to add screenshots (GitHub README and built-in mod description) and remove Windows 10 verification.

### `v0.2` — 2026-12-14 ([PR #1](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/1))
- Replaced per-call worker threads with a persistent, lazily started MTA worker thread that caches the Explorer shell COM interfaces and automatically reconnects if Explorer restarts.
- Left menu items clickable and unticked if a shell state query times out instead of greying them out (clicking re-queries before toggling).
- Tagged inserted menu items with a `MENUITEMINFOW::dwItemData` marker so the mod never collides with, modifies, removes, or swallows another app's menu commands using the same IDs.
- Fixed an unload race in `CallWndProcHook` and `GetMessageHook` by incrementing `g_hooksInFlight` before checking `g_unloading`, and waited for in-flight hooks before cleaning up menus.
- Skipped calling `UnhookWindowsHookEx` on already-exited threads during unload.
- Updated the built-in mod readme to name the tested Windows 11 26H2 build directly and reflect elevated app test results.
- Added repository conventions (`AGENTS.md`), changelog (`CHANGELOG.md`), and deferred items / testing backlog (`docs/ROADMAP.md`).

### `v0.1` — 2026-12-13
- Initial version adding "Show this window on all desktops" and "Show windows from this app on all desktops" to the window system menu, with customizable item labels.
