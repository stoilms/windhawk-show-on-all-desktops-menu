# Changelog

All notable changes to this mod are documented here, in reverse chronological order.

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
