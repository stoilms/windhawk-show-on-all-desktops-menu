# Changelog

All notable changes to this mod are documented here, in reverse chronological order.

## Unreleased / Release Candidates (targeting `v0.4`)

### `v0.4-rc8` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Hardened graceful degradation if a Windows update causes shell COM calls to hang or fail: bounded the worker queue (`kMaxPendingRequests = 4`), added a 5-second timeout backoff (`g_shellBackoffUntil`) so timed-out queries don't repeatedly stall UI threads, and guarded post-toggle menu sync on `g_unloading` and `serviceAvailable`.
- Reverted `CoWaitForMultipleHandles` back to `WaitForSingleObject` to avoid unnecessary COM/`SendMessage` re-entrancy inside window hooks, scoped child-window `WM_CONTEXTMENU` refreshes to `ApplicationFrameWindow` (avoiding extra queries on client-area right-clicks in normal apps), and switched tick timers to `GetTickCount64()`.

### `v0.4-rc7` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Re-queried `IsViewPinned` after `PinAppID` / `UnpinAppID` in `DoPinWorkOnce` so unpinning an app immediately clears the "Show this window" checkmark in UWP menus like Settings instead of leaving a stale pre-unpin `windowPinned` state.

### `v0.4-rc6` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Updated the window's system menu item states immediately after each `ToggleWindow` / `ToggleApp` completes, and refreshed on child-window `WM_CONTEXTMENU` as well, fixing inconsistent checkmark/greyed states in Windows 11 Settings' extended XAML title bar.

### `v0.4-rc5` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Also triggered `RefreshPreparedSystemMenu` from `GetMessageHook` (on `PM_REMOVE`) for posted menu-open messages (`WM_NCRBUTTONUP`, `WM_POPUPSYSTEMMENU`, root `WM_CONTEXTMENU`, `WM_SYSCOMMAND` `SC_KEYMENU`/`SC_MOUSEMENU`), since `WH_CALLWNDPROC` only sees sent messages and missed posted title-bar right-clicks in `ApplicationFrameHost.exe`.

### `v0.4-rc4` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Refreshed system menu item states before menu-open messages (`WM_NCRBUTTONUP`, `WM_CONTEXTMENU`, `WM_POPUPSYSTEMMENU`, `WM_SYSCOMMAND` `SC_KEYMENU`/`SC_MOUSEMENU`) with a 150 ms per-window query cache so UWP hosts (`ApplicationFrameHost.exe`) that read `GetSystemMenu` without sending `WM_INITMENUPOPUP` display the real ticked/greyed states.

### `v0.4-rc3` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Handled menus cloned from a prepared window's system menu without `dwItemData` in `OnInitMenuPopup`, and added debug logging for `OnInitMenuPopup` state queries.

### `v0.4-rc2` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Switched synchronous shell state waits in `RunPinWorker` from `WaitForSingleObject` to `CoWaitForMultipleHandles` (with a re-entrancy guard in `OnInitMenuPopup`) so STA UI threads like `ApplicationFrameHost.exe` (Settings, Calculator, and other UWP apps) can service Explorer COM callbacks without deadlocking and correctly show ticked/greyed menu states.

### `v0.4-rc1` — 2026-12-14 ([PR #3](https://github.com/stoilms/windhawk-show-on-all-desktops-menu/pull/3))
- Added `@exclude` entries for non-window Windows shell hosts (`sihost.exe`, `RuntimeBroker.exe`, `StartMenuExperienceHost.exe`, `ShellExperienceHost.exe`, `SearchHost.exe`, `TextInputHost.exe`) while keeping `ApplicationFrameHost.exe` included for UWP apps.
- Documented how to exclude games/anti-cheat software via Windhawk's **Advanced → Custom process exclusion list** in both `README.md` and the built-in mod readme.
- Documented custom `&` access keys in the built-in mod readme and cleaned up completed/dropped roadmap items in `README.md`.

## Released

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
