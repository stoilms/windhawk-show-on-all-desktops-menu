# Show on All Desktops in Window Menu

A [Windhawk](https://windhawk.net) mod that adds the two Task View options to the normal window menu (right-click on a window's title bar, Alt+Space, or Shift+right-click on its taskbar button):

- **Show this window on all desktops**
- **Show windows from this app on all desktops**

The items are ticked when the option is on, just like in Task View, and clicking a ticked item turns it off again.

## Install

1. In Windhawk, click **Create a new mod**.
2. Replace the template with the contents of [`show-on-all-desktops-menu.wh.cpp`](show-on-all-desktops-menu.wh.cpp).
3. Click **Compile Mod**, then **Exit Editing Mode**.

## Status

Early version (`0.2-rc1`, targeting `0.2`), tested on Windows 11 26H2. It relies on undocumented Windows virtual desktop interfaces, so a future Windows update could break it. Windows 10 support is best effort and untested. A submission to the Windhawk mod gallery is planned.

See [CHANGELOG.md](CHANGELOG.md) for version history and [docs/ROADMAP.md](docs/ROADMAP.md) for planned improvements and remaining test cases.
