# Roadmap & Deferred Items

Items deferred from the `v0.2` review, plus remaining manual test cases.

## Deferred Improvements

### 1. Dialog-based applications
- **Context:** Thread hooks are currently installed when a thread calls `CreateWindowExW` or `CreateWindowExA` (plus at mod init for already-existing windows via `EnumWindows`). Windows creates dialogs through an internal path that can bypass `CreateWindowEx*`, so a thread whose only top-level window is a dialog opened after the mod loads may not receive the menu items.
- **Next step:** Test with a Win32 dialog-based utility opened after the mod is loaded. If missed, also hook `CreateDialogIndirectParamAorW` and `DialogBoxIndirectParamAorW`.

### 2. Process exclusions for anti-cheat / games (`@exclude`)
- **Context:** The mod uses `@include *` so it can attach to any app's window menu. Some games' anti-cheat systems react poorly to injected DLLs.
- **Next step:** Consider adding an `@exclude` list for common anti-cheat / game executables and/or adding a note in the readme before submitting to the Windhawk mod gallery.

### 3. Pre-gallery submission checks & compatibility review
- **Review previous AI reviews in `ramensoftware/windhawk-mods`:** Inspect automated/AI review feedback on recent Windhawk mod gallery PRs and proactively apply relevant improvements (metadata, code style, safety, readme clarity) before submitting.
- **Check for clashes with existing Windhawk mods:** Review existing Windhawk mods that modify the window system menu, title bar, or virtual desktops, and handle any potential conflicts or edge cases.
- **Gallery metadata:** Repository `LICENSE` (Apache-2.0) is in place; verify whether `@license` or any other header fields are expected by `ramensoftware/windhawk-mods`.

### 4. Nice-to-have UX enhancements
- **Access key mnemonics (`&`)** in default menu item labels for faster keyboard access via Alt+Space.
- **Localized default labels** read from Windows' own shell resources instead of hardcoded English strings (while still allowing user overrides via settings).
- **Hide instead of grey out** setting for windows that cannot be shown on all desktops.

## Testing Status

### Verified (Windows 11 26H2)
- Elevated application (`cmd.exe` running as administrator) — menu items appear and work.
- Chromium installed app via Alt+Space — works.
- Electron-based Bitwarden via Alt+Space — works.
- **Explorer restart:** Restarted `explorer.exe` while an app was open and used the menu afterward — cached COM reconnect works.

### Remaining to Test (final checks before Windhawk gallery submission)
- **Dialog-based app:** Open a Win32 dialog-based utility (e.g. `charmap.exe` or `dxdiag.exe`) after the mod is already loaded and check whether the menu items appear.
- **Cold start after sign-in:** Open a window menu immediately after signing in to verify initial shell query responsiveness and timeout fallback.
- **Windows 10:** Best-effort / currently untested.
