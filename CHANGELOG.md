# Changelog

All notable changes to this mod are documented here, in reverse chronological order.

## Unreleased / Release Candidates (targeting `v0.5`)

### `v0.5-rc2` — 2026-12-14 ([PR #4](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/4))
- Added a **Pre-Release Manual Testing Checklist** section to `README.md` covering core desktop switching, UWP apps (Settings, Calculator), Chromium/Electron, elevated apps, Explorer restart, games, dialog-based apps, cold start, and clean unload.

### `v0.5-rc1` — 2026-12-14 ([PR #4](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/4))
- Moved menu command IDs from `0x7A10`–`0x7A30` to `0x8D10`–`0x8D30` to avoid overlapping `console-quick-paste`'s `0x7000`–`0x7FFF` range (and verified non-overlap with `always-on-top`, `window-resize-lock`, `explorer-name-windows`, and `pwa-tray-center`).
- Automatically re-inserted our menu items in `RefreshPreparedSystemMenu` if another mod or app resets a window's system menu via `GetSystemMenu(hwnd, TRUE)`.
- Added a **Compatible & Related Mods** section to `README.md` covering other system-menu and virtual desktop mods.

## Released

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
