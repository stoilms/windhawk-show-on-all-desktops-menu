// ==WindhawkMod==
// @id              show-on-all-desktops-menu
// @name            Show on All Desktops in Window Menu
// @description     Adds "Move to" and "Move to and follow" (virtual desktop), "Show this window on all desktops", and "Show windows from this app on all desktops" to the window menu (right-click on the title bar or Alt+Space)
// @version         0.7-rc3
// @author          stoilms
// @github          https://github.com/stoilms
// @twitter         https://x.com/stoilms
// @homepage        https://stoilms.com/
// @license         Apache-2.0
// @include         *
// @exclude         sihost.exe
// @exclude         RuntimeBroker.exe
// @exclude         StartMenuExperienceHost.exe
// @exclude         ShellExperienceHost.exe
// @exclude         SearchHost.exe
// @exclude         TextInputHost.exe
// @compilerOptions -lole32 -luuid -ladvapi32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Show on All Desktops in Window Menu

Adds the Task View virtual desktop options to the normal window menu, the one you get by right-clicking a window's title bar, pressing Alt+Space, or Shift+right-clicking its taskbar button:

- **Move to ▸** (lists your existing virtual desktops so you can move a window to another desktop in one click without opening Task View)
- **Move to and follow ▸** (same list, but also switches to that desktop and keeps the window focused)
- **Show this window on all desktops**
- **Show windows from this app on all desktops**

The pin items are ticked when the option is on, just like in Task View. Clicking a ticked item turns it off again. When the whole app is shown on all desktops, the window item is ticked and greyed out, because it has no effect on its own in that state.

In the **Move to** and **Move to and follow** submenus, each desktop is shown with its custom name (or `Desktop 1`, `Desktop 2`, etc.). The desktop the window is currently on is ticked and greyed out. Both submenus are greyed out when only one desktop exists or while the window is shown on all desktops.

## How it works

The mod adds the items to each window's own menu. Pinning uses the Windows shell virtual desktop interfaces (the same way Task View does), and moving a window to another desktop uses the documented `IVirtualDesktopManager` interface together with the desktop list stored by Explorer. **Move to and follow** then switches to the window's new desktop and focuses the window. Switching desktops has no public API, so this one step uses an undocumented internal shell interface (matched safely per Windows version). The items are greyed out when Windows doesn't treat the window as one that can be moved or pinned (for example, windows that don't appear in Task View).

## Limitations

- Pinning relies on undocumented Windows virtual desktop interfaces, which Microsoft can change in any update. Moving a window uses the documented `IVirtualDesktopManager` interface and Explorer's `VirtualDesktops` registry list. The desktop switch in **Move to and follow** uses the undocumented internal desktop manager, which is detected per Windows version (Windows 10, Windows 11 23H2, and Windows 11 24H2 and later); on an unrecognised build the window is still moved but the desktop doesn't switch. It was written for Windows 11 (tested on 26H2) and should work on Windows 10 (untested).
- Apps that draw their own title bar menu (some Electron apps, for example) don't show the window menu on right-click. Alt+Space usually still works for them.
- Some elevated or sandboxed apps may still show the items greyed out if Windows blocks communication with the shell (an elevated Command Prompt has been tested to work).
- Windows that already existed when the mod was turned on get the items once you activate or right-click them, which normally happens before you open the menu.
- Because the mod targets all processes (`*`), if you play multiplayer games with anti-cheat software (or any game that dislikes DLL injection), add the game's executable or folder (for example, `*\steamapps\*`) to this mod's **Advanced → Custom process exclusion list** (or Windhawk's global exclusion list).

## Settings

You can rename the menu items and the fallback prefix for unnamed desktops, for example to match your Windows display language. You can also put `&` before a letter to assign a custom keyboard access key (for example, `Show this &window on all desktops`).
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- moveToItemText: Move to
  $name: Move to submenu label
  $description: Text of the submenu that moves this window to another virtual desktop
- moveFollowItemText: Move to and follow
  $name: Move to and follow submenu label
  $description: Text of the submenu that moves this window to another virtual desktop and switches to that desktop with the window focused
- desktopNamePrefix: Desktop
  $name: Unnamed desktop prefix
  $description: Prefix used for desktops that don't have a custom name (e.g. "Desktop" -> "Desktop 1", "Desktop 2")
- animateDesktopSwitch: true
  $name: Animate desktop switch
  $description: Use the same slide animation as Ctrl+Win+Left/Right when "Move to and follow" switches desktops (Windows 11). Turn off for an instant switch
- windowItemText: Show this window on all desktops
  $name: Window item label
  $description: Text of the menu item that shows only this window on all desktops
- appItemText: Show windows from this app on all desktops
  $name: App item label
  $description: Text of the menu item that shows every window of this app on all desktops
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <objbase.h>
#include <servprov.h>

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Menu item IDs. System menu command IDs must be multiples of 16 and below
// 0xF000 (the low four bits are used internally by Windows). Chosen outside
// ranges used by other Windhawk system-menu mods (e.g. console-quick-paste
// 0x6FFF..0x7FFF, window-resize-lock 0x5A10..0x5A30, always-on-top 0xEFE0,
// pwa-tray-center 0x0B80).
// ---------------------------------------------------------------------------

constexpr UINT ID_PIN_WINDOW = 0x8D10;
constexpr UINT ID_PIN_APP = 0x8D20;
constexpr UINT ID_SEPARATOR = 0x8D30;
constexpr UINT ID_MOVE_TO_SUBMENU = 0x8D40;
constexpr UINT ID_MOVE_DESKTOP_BASE = 0x8D50;
constexpr UINT kMaxMoveDesktops = 32;  // 0x8D50..0x8F40 in steps of 0x10
constexpr UINT ID_MOVE_FOLLOW_SUBMENU = 0x8F50;
constexpr UINT ID_MOVE_FOLLOW_DESKTOP_BASE = 0x8F60;  // 0x8F60..0x9150

// Tag stored in MENUITEMINFOW::dwItemData so we can tell our items apart from
// any app's own items that happen to pick the same command IDs.
constexpr ULONG_PTR kMenuItemMarker = static_cast<ULONG_PTR>(0x57485344u);  // "WHSD"

constexpr UINT WM_POPUPSYSTEMMENU_ = 0x0313;  // Undocumented, sent by the taskbar.

constexpr DWORD kQueryTimeoutMs = 250;
constexpr ULONGLONG kTimeoutBackoffMs = 5000;
constexpr ULONGLONG kQueryCacheTtlMs = 150;
constexpr size_t kMaxPendingRequests = 4;

// ---------------------------------------------------------------------------
// Undocumented shell interfaces (stable since Windows 10 20H1 as far as is
// publicly known; the IApplicationView method order has not changed either).
// ---------------------------------------------------------------------------

const CLSID CLSID_ImmersiveShell = {
    0xC2F03A33, 0x21F5, 0x47FA, {0xB4, 0xBB, 0x15, 0x63, 0x62, 0xA2, 0xF2, 0x39}};

const GUID CLSID_VirtualDesktopPinnedApps = {
    0xB5A399E7, 0x1C87, 0x46B8, {0x88, 0xE9, 0xFC, 0x57, 0x47, 0xB1, 0x71, 0xBD}};

const IID IID_IVirtualDesktopPinnedApps_ = {
    0x4CE81583, 0x1E4C, 0x4632, {0xA6, 0x21, 0x07, 0xA5, 0x35, 0x43, 0x14, 0x8F}};

const IID IID_IApplicationViewCollection_ = {
    0x1841C6D7, 0x4F9D, 0x42C0, {0xAF, 0x41, 0x87, 0x47, 0x53, 0x8F, 0x10, 0xE5}};

struct IApplicationView_ : public IUnknown {
    // IInspectable
    virtual HRESULT STDMETHODCALLTYPE vt_GetIids(ULONG*, IID**) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetRuntimeClassName(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetTrustLevel(int*) = 0;
    // IApplicationView
    virtual HRESULT STDMETHODCALLTYPE vt_SetFocus() = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_SwitchTo() = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_TryInvokeBack(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetThumbnailWindow(HWND*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetMonitor(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetVisibility(int*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_SetCloak(int, int) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetPosition(REFIID, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_SetPosition(void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_InsertAfterWindow(HWND) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetExtendedFramePosition(RECT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAppUserModelId(PWSTR* id) = 0;
    // (more methods follow, unused)
};

struct IApplicationViewCollection_ : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE vt_GetViews(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetViewsByZOrder(void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetViewsByAppUserModelId(PCWSTR,
                                                                  void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetViewForHwnd(
        HWND hwnd,
        IApplicationView_** view) = 0;
    // (more methods follow, unused)
};

struct IVirtualDesktopPinnedApps_ : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE IsAppIdPinned(PCWSTR appId,
                                                    BOOL* pinned) = 0;
    virtual HRESULT STDMETHODCALLTYPE PinAppID(PCWSTR appId) = 0;
    virtual HRESULT STDMETHODCALLTYPE UnpinAppID(PCWSTR appId) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsViewPinned(IApplicationView_* view,
                                                   BOOL* pinned) = 0;
    virtual HRESULT STDMETHODCALLTYPE PinView(IApplicationView_* view) = 0;
    virtual HRESULT STDMETHODCALLTYPE UnpinView(IApplicationView_* view) = 0;
};

// Documented Windows Virtual Desktop Manager interface (shobjidl.h).
// Runs in-proc (ThreadingModel=Both) and moves windows owned by this process
// without relying on build-specific internal COM IIDs.
const CLSID CLSID_VirtualDesktopManager_ = {
    0xAA509086, 0x5CA9, 0x4C25, {0x8F, 0x95, 0x58, 0x9D, 0x3C, 0x07, 0xB4, 0x8A}};

const IID IID_IVirtualDesktopManager_ = {
    0xA5CD92FF, 0x29BE, 0x454C, {0x8D, 0x04, 0xD8, 0x28, 0x79, 0xFB, 0x3F, 0x1B}};

struct IVirtualDesktopManager_ : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE IsWindowOnCurrentVirtualDesktop(
        HWND topLevelWindow,
        BOOL* onCurrentDesktop) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetWindowDesktopId(
        HWND topLevelWindow,
        GUID* desktopId) = 0;
    virtual HRESULT STDMETHODCALLTYPE MoveWindowToDesktop(
        HWND topLevelWindow,
        REFGUID desktopId) = 0;
};

// Undocumented internal virtual desktop manager, used only to switch the
// current desktop for "Move to and follow" (there is no public API for that).
// Its IIDs change between Windows releases, so each known IID is probed with
// QueryService, which fails safely (E_NOINTERFACE) on unknown builds instead
// of calling into a mismatched vtable. Only methods whose order is identical
// across all listed versions are used (GetDesktops and SwitchDesktop).
const GUID CLSID_VirtualDesktopManagerInternal = {
    0xC5E0CDCA, 0x7B6E, 0x41B2, {0x9F, 0xC4, 0xD9, 0x39, 0x75, 0xCC, 0x46, 0x7B}};

// IObjectArray (objectarray.h), declared locally.
struct IObjectArray_ : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT index,
                                            REFIID riid,
                                            void** ppv) = 0;
};

struct IVirtualDesktop_ : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE vt_IsViewVisible(IUnknown*, BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetID(GUID* id) = 0;
    // (more methods follow on Windows 11, unused)
};

struct IVirtualDesktopManagerInternal_ : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE vt_GetCount(UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_MoveViewToDesktop(IUnknown*,
                                                           IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_CanViewMoveDesktops(IUnknown*,
                                                             BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetCurrentDesktop(IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDesktops(IObjectArray_** desktops) = 0;
    virtual HRESULT STDMETHODCALLTYPE vt_GetAdjacentDesktop(IUnknown*,
                                                            int,
                                                            IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE SwitchDesktop(
        IVirtualDesktop_* desktop) = 0;
    // (more methods follow, differing between versions, called by vtable slot
    // index from VirtualDesktopInternalVersion where needed)
};

struct VirtualDesktopInternalVersion {
    const wchar_t* name;
    IID managerIid;
    IID desktopIid;
    // Method index (after IUnknown) of SwitchDesktopWithAnimation, or -1 if
    // the version doesn't have it.
    int switchWithAnimationIndex;
};

static const VirtualDesktopInternalVersion kVirtualDesktopInternalVersions[] = {
    // Windows 11 24H2 / 25H2 / 26H2 (builds 26100+). SwitchDesktop (6),
    // SwitchDesktopAndMoveForegroundView (7), CreateDesktop, MoveDesktop,
    // RemoveDesktop, FindDesktop, GetDesktopSwitchIncludeExcludeViews,
    // SetDesktopName, SetDesktopWallpaper, UpdateWallpaperPathForAllDesktops,
    // CopyDesktopState, CreateRemoteDesktop, SwitchRemoteDesktop,
    // SwitchDesktopWithAnimation (19).
    {L"Windows 11 24H2+",
     {0x53F5CA0B, 0x158F, 0x4124, {0x90, 0x0C, 0x05, 0x71, 0x58, 0x06, 0x0B, 0x27}},
     {0x3F07F4BE, 0xB107, 0x441A, {0xAF, 0x0F, 0x39, 0xD8, 0x25, 0x29, 0x07, 0x2C}},
     19},
    // Windows 11 22H2 / 23H2 (builds 22621.2215+ / 22631). Same as above
    // without SwitchDesktopAndMoveForegroundView.
    {L"Windows 11 23H2",
     {0xA3175F2D, 0x239C, 0x4BD2, {0x8A, 0xA0, 0xEE, 0xBA, 0x8B, 0x0B, 0x13, 0x8E}},
     {0x3F07F4BE, 0xB107, 0x441A, {0xAF, 0x0F, 0x39, 0xD8, 0x25, 0x29, 0x07, 0x2C}},
     18},
    // Windows 10 (builds 10240..19045).
    {L"Windows 10",
     {0xF31574D6, 0xB682, 0x4CDC, {0xBD, 0x56, 0x18, 0x27, 0x86, 0x0A, 0xBE, 0xC6}},
     {0xFF72FFDD, 0xBE7E, 0x43FC, {0x9C, 0x03, 0xAD, 0x81, 0x68, 0x1E, 0x88, 0xE4}},
     -1},
};

template <typename T>
static void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------

static std::atomic<bool> g_unloading{false};
static std::atomic<int> g_hooksInFlight{0};

static std::mutex g_settingsMutex;
static std::wstring g_moveToItemText;
static std::wstring g_moveFollowItemText;
static std::wstring g_desktopNamePrefix;
static std::wstring g_windowItemText;
static std::wstring g_appItemText;
static std::atomic<bool> g_animateDesktopSwitch{true};

struct ThreadHooks {
    HANDLE thread;
    HHOOK callWndProc;
    HHOOK getMessage;
};

static std::mutex g_threadHooksMutex;
static std::unordered_map<DWORD, ThreadHooks> g_threadHooks;

static std::mutex g_preparedMutex;
static std::unordered_set<HWND> g_preparedWindows;

// Maps each prepared window to the ordered list of desktop GUIDs currently
// shown in its "Move to" submenu so clicks always target the exact desktop
// that was displayed when the menu opened.
static std::mutex g_desktopListMutex;
static std::unordered_map<HWND, std::vector<GUID>> g_windowDesktopList;

static UINT g_runFromThreadMsg;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

struct MenuLabels {
    std::wstring moveToText;
    std::wstring moveFollowText;
    std::wstring desktopPrefix;
    std::wstring windowText;
    std::wstring appText;
};

static void LoadSettings() {
    PCWSTR moveToText = Wh_GetStringSetting(L"moveToItemText");
    PCWSTR moveFollowText = Wh_GetStringSetting(L"moveFollowItemText");
    PCWSTR desktopPrefix = Wh_GetStringSetting(L"desktopNamePrefix");
    PCWSTR windowText = Wh_GetStringSetting(L"windowItemText");
    PCWSTR appText = Wh_GetStringSetting(L"appItemText");

    std::lock_guard<std::mutex> lock(g_settingsMutex);
    g_moveToItemText = (moveToText && *moveToText) ? moveToText : L"Move to";
    g_moveFollowItemText = (moveFollowText && *moveFollowText)
                               ? moveFollowText
                               : L"Move to and follow";
    g_desktopNamePrefix =
        (desktopPrefix && *desktopPrefix) ? desktopPrefix : L"Desktop";
    g_windowItemText = (windowText && *windowText)
                           ? windowText
                           : L"Show this window on all desktops";
    g_appItemText = (appText && *appText)
                        ? appText
                        : L"Show windows from this app on all desktops";

    Wh_FreeStringSetting(moveToText);
    Wh_FreeStringSetting(moveFollowText);
    Wh_FreeStringSetting(desktopPrefix);
    Wh_FreeStringSetting(windowText);
    Wh_FreeStringSetting(appText);

    g_animateDesktopSwitch = Wh_GetIntSetting(L"animateDesktopSwitch") != 0;
}

static MenuLabels GetLabels() {
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    return {g_moveToItemText, g_moveFollowItemText, g_desktopNamePrefix,
            g_windowItemText, g_appItemText};
}

// ---------------------------------------------------------------------------
// Shell calls (always made on a dedicated persistent MTA worker thread, never
// on the app's UI thread)
// ---------------------------------------------------------------------------

enum class PinAction {
    Query,
    ToggleWindow,
    ToggleApp,
    MoveToDesktop,
    MoveToDesktopAndFollow,
};

static bool IsMoveAction(PinAction action) {
    return action == PinAction::MoveToDesktop ||
           action == PinAction::MoveToDesktopAndFollow;
}

struct DesktopInfo {
    GUID id = GUID_NULL;
    std::wstring customName;
};

struct PinState {
    bool serviceAvailable = false;
    bool hasView = false;
    bool hasAppId = false;
    bool windowPinned = false;
    bool appPinned = false;
    bool hasWindowDesktop = false;
    GUID windowDesktopId = GUID_NULL;
    std::vector<DesktopInfo> desktops;
};

static std::vector<DesktopInfo> ReadVirtualDesktops() {
    std::vector<DesktopInfo> result;

    HKEY hKey = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops",
            0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return result;
    }

    DWORD type = 0;
    DWORD cb = 0;
    if (RegQueryValueExW(hKey, L"VirtualDesktopIDs", nullptr, &type, nullptr,
                         &cb) == ERROR_SUCCESS &&
        type == REG_BINARY && cb >= sizeof(GUID) && (cb % sizeof(GUID)) == 0) {
        std::vector<BYTE> buf(cb);
        if (RegQueryValueExW(hKey, L"VirtualDesktopIDs", nullptr, &type,
                             buf.data(), &cb) == ERROR_SUCCESS &&
            type == REG_BINARY && cb >= sizeof(GUID) &&
            (cb % sizeof(GUID)) == 0) {
            size_t count = cb / sizeof(GUID);
            if (count > kMaxMoveDesktops) {
                count = kMaxMoveDesktops;
            }
            result.reserve(count);

            for (size_t i = 0; i < count; i++) {
                DesktopInfo info;
                std::memcpy(&info.id, buf.data() + i * sizeof(GUID),
                            sizeof(GUID));

                wchar_t guidStr[64] = {};
                if (StringFromGUID2(info.id, guidStr, ARRAYSIZE(guidStr)) > 0) {
                    std::wstring subPath = L"Desktops\\";
                    subPath += guidStr;
                    HKEY hDesktopKey = nullptr;
                    if (RegOpenKeyExW(hKey, subPath.c_str(), 0, KEY_READ,
                                      &hDesktopKey) == ERROR_SUCCESS) {
                        DWORD nameType = 0;
                        DWORD nameCb = 0;
                        if (RegQueryValueExW(hDesktopKey, L"Name", nullptr,
                                             &nameType, nullptr,
                                             &nameCb) == ERROR_SUCCESS &&
                            nameType == REG_SZ && nameCb > sizeof(wchar_t)) {
                            std::wstring name(nameCb / sizeof(wchar_t), L'\0');
                            if (RegQueryValueExW(
                                    hDesktopKey, L"Name", nullptr, &nameType,
                                    reinterpret_cast<BYTE*>(name.data()),
                                    &nameCb) == ERROR_SUCCESS &&
                                nameType == REG_SZ) {
                                while (!name.empty() && name.back() == L'\0') {
                                    name.pop_back();
                                }
                                info.customName = std::move(name);
                            }
                        }
                        RegCloseKey(hDesktopKey);
                    }
                }

                result.push_back(std::move(info));
            }
        }
    }

    RegCloseKey(hKey);
    return result;
}

struct ShellClient {
    IServiceProvider* serviceProvider = nullptr;
    IApplicationViewCollection_* viewCollection = nullptr;
    IVirtualDesktopPinnedApps_* pinnedApps = nullptr;
    IVirtualDesktopManager_* desktopManager = nullptr;
    IVirtualDesktopManagerInternal_* desktopInternal = nullptr;
    IID desktopInternalDesktopIid = {};
    int desktopInternalSwitchAnimIndex = -1;
    bool desktopInternalProbed = false;

    void Reset() {
        SafeRelease(desktopInternal);
        desktopInternalProbed = false;
        SafeRelease(desktopManager);
        SafeRelease(pinnedApps);
        SafeRelease(viewCollection);
        SafeRelease(serviceProvider);
    }

    bool EnsureConnected() {
        if (serviceProvider && viewCollection && pinnedApps) {
            return true;
        }

        SafeRelease(pinnedApps);
        SafeRelease(viewCollection);
        SafeRelease(serviceProvider);

        HRESULT hr = CoCreateInstance(CLSID_ImmersiveShell, nullptr,
                                      CLSCTX_LOCAL_SERVER, IID_IServiceProvider,
                                      (void**)&serviceProvider);
        if (FAILED(hr) || !serviceProvider) {
            Wh_Log(L"ImmersiveShell unavailable: 0x%08X", (unsigned)hr);
            SafeRelease(serviceProvider);
            return false;
        }

        hr = serviceProvider->QueryService(
            IID_IApplicationViewCollection_, IID_IApplicationViewCollection_,
            (void**)&viewCollection);
        if (FAILED(hr) || !viewCollection) {
            Wh_Log(L"IApplicationViewCollection unavailable: 0x%08X",
                   (unsigned)hr);
            SafeRelease(viewCollection);
            SafeRelease(serviceProvider);
            return false;
        }

        hr = serviceProvider->QueryService(CLSID_VirtualDesktopPinnedApps,
                                           IID_IVirtualDesktopPinnedApps_,
                                           (void**)&pinnedApps);
        if (FAILED(hr) || !pinnedApps) {
            Wh_Log(L"IVirtualDesktopPinnedApps unavailable: 0x%08X",
                   (unsigned)hr);
            SafeRelease(pinnedApps);
            SafeRelease(viewCollection);
            SafeRelease(serviceProvider);
            return false;
        }

        return true;
    }

    bool EnsureDesktopManager() {
        if (desktopManager) {
            return true;
        }

        HRESULT hr = CoCreateInstance(CLSID_VirtualDesktopManager_, nullptr,
                                      CLSCTX_INPROC_SERVER,
                                      IID_IVirtualDesktopManager_,
                                      (void**)&desktopManager);
        if (FAILED(hr) || !desktopManager) {
            Wh_Log(L"IVirtualDesktopManager unavailable: 0x%08X", (unsigned)hr);
            SafeRelease(desktopManager);
            return false;
        }

        return true;
    }

    // Requires EnsureConnected(). Probes the known internal manager IIDs once
    // per shell connection.
    bool EnsureDesktopInternal() {
        if (desktopInternal) {
            return true;
        }
        if (desktopInternalProbed || !serviceProvider) {
            return false;
        }
        desktopInternalProbed = true;

        for (const auto& version : kVirtualDesktopInternalVersions) {
            HRESULT hr = serviceProvider->QueryService(
                CLSID_VirtualDesktopManagerInternal, version.managerIid,
                (void**)&desktopInternal);
            if (SUCCEEDED(hr) && desktopInternal) {
                desktopInternalDesktopIid = version.desktopIid;
                desktopInternalSwitchAnimIndex =
                    version.switchWithAnimationIndex;
                Wh_Log(L"IVirtualDesktopManagerInternal: %s", version.name);
                return true;
            }
            desktopInternal = nullptr;
        }

        Wh_Log(L"IVirtualDesktopManagerInternal unavailable on this build");
        return false;
    }

    ~ShellClient() { Reset(); }
};

static bool IsRpcDisconnectError(HRESULT hr) {
    if (HRESULT_FACILITY(hr) == FACILITY_RPC) {
        return true;
    }
    return hr == RPC_E_DISCONNECTED || hr == CO_E_OBJNOTCONNECTED ||
           hr == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE) ||
           hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED) ||
           hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED_DNE);
}

// Switches the current virtual desktop with the same slide animation as
// Ctrl+Win+Arrow when available (Windows 11), falling back to an instant
// switch.
static HRESULT SwitchDesktopMaybeAnimated(ShellClient& client,
                                          IVirtualDesktop_* desktop) {
    if (g_animateDesktopSwitch && client.desktopInternalSwitchAnimIndex >= 0) {
        using SwitchFn =
            HRESULT(STDMETHODCALLTYPE*)(IUnknown*, IVirtualDesktop_*);
        void** vtable = *reinterpret_cast<void***>(client.desktopInternal);
        auto switchWithAnimation = reinterpret_cast<SwitchFn>(
            vtable[3 + client.desktopInternalSwitchAnimIndex]);
        HRESULT hr = switchWithAnimation(client.desktopInternal, desktop);
        Wh_Log(L"SwitchDesktopWithAnimation: 0x%08X", (unsigned)hr);
        if (SUCCEEDED(hr) || IsRpcDisconnectError(hr)) {
            return hr;
        }
    }

    return client.desktopInternal->SwitchDesktop(desktop);
}

// Switches the current virtual desktop to the given one via the internal
// desktop manager.
static HRESULT SwitchToDesktop(ShellClient& client, const GUID& desktopId) {
    if (!client.EnsureConnected() || !client.EnsureDesktopInternal()) {
        return E_NOINTERFACE;
    }

    IObjectArray_* desktops = nullptr;
    HRESULT hr = client.desktopInternal->GetDesktops(&desktops);
    if (FAILED(hr) || !desktops) {
        return FAILED(hr) ? hr : E_FAIL;
    }

    UINT count = 0;
    hr = desktops->GetCount(&count);
    HRESULT result = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    for (UINT i = 0; SUCCEEDED(hr) && i < count; i++) {
        IVirtualDesktop_* desktop = nullptr;
        if (FAILED(desktops->GetAt(i, client.desktopInternalDesktopIid,
                                   (void**)&desktop)) ||
            !desktop) {
            continue;
        }
        GUID id = GUID_NULL;
        bool match = SUCCEEDED(desktop->GetID(&id)) && IsEqualGUID(id, desktopId);
        if (match) {
            result = SwitchDesktopMaybeAnimated(client, desktop);
        }
        desktop->Release();
        if (match) {
            break;
        }
    }

    desktops->Release();
    return result;
}

// Switches to the desktop a window was just moved to and focuses the window.
// IApplicationView::SwitchTo alone doesn't change the current desktop, so
// the desktop is switched first via the internal desktop manager.
static void FollowWindowToDesktop(ShellClient& client,
                                  HWND hwnd,
                                  IApplicationView_* view,
                                  const GUID& targetDesktopId) {
    // Wait briefly until the shell reports the window on the target desktop so
    // the switch doesn't race the move.
    for (int i = 0; i < 20; i++) {
        GUID current = GUID_NULL;
        if (FAILED(client.desktopManager->GetWindowDesktopId(hwnd, &current)) ||
            IsEqualGUID(current, targetDesktopId)) {
            break;
        }
        Sleep(10);
    }

    HRESULT hr = SwitchToDesktop(client, targetDesktopId);
    Wh_Log(L"Switch to desktop for window %p: 0x%08X", hwnd, (unsigned)hr);

    // Focus the moved window on its new desktop.
    if (view) {
        hr = view->vt_SwitchTo();
        Wh_Log(L"Switch to window %p: 0x%08X", hwnd, (unsigned)hr);
    }
    if (GetForegroundWindow() != hwnd) {
        BOOL ok = SetForegroundWindow(hwnd);
        Wh_Log(L"SetForegroundWindow for window %p: %d", hwnd, (int)ok);
    }
}

static PinState DoPinWorkOnce(ShellClient& client,
                              HWND hwnd,
                              PinAction action,
                              const GUID& targetDesktopId,
                              bool& rpcDisconnected) {
    PinState state;
    rpcDisconnected = false;

    state.desktops = ReadVirtualDesktops();

    IApplicationView_* view = nullptr;
    PWSTR appId = nullptr;

    if (client.EnsureConnected()) {
        state.serviceAvailable = true;

        do {
            HRESULT hr = client.viewCollection->GetViewForHwnd(hwnd, &view);
            if (FAILED(hr) || !view) {
                if (IsRpcDisconnectError(hr)) {
                    rpcDisconnected = true;
                } else {
                    Wh_Log(L"No view for window %p: 0x%08X", hwnd, (unsigned)hr);
                }
                break;
            }

            state.hasView = true;

            BOOL pinned = FALSE;
            hr = client.pinnedApps->IsViewPinned(view, &pinned);
            if (SUCCEEDED(hr)) {
                state.windowPinned = pinned != FALSE;
            } else if (IsRpcDisconnectError(hr)) {
                rpcDisconnected = true;
                break;
            }

            hr = view->GetAppUserModelId(&appId);
            if (SUCCEEDED(hr) && appId && *appId) {
                state.hasAppId = true;
                pinned = FALSE;
                hr = client.pinnedApps->IsAppIdPinned(appId, &pinned);
                if (SUCCEEDED(hr)) {
                    state.appPinned = pinned != FALSE;
                } else if (IsRpcDisconnectError(hr)) {
                    rpcDisconnected = true;
                    break;
                }
            } else if (IsRpcDisconnectError(hr)) {
                rpcDisconnected = true;
                break;
            }

            switch (action) {
                case PinAction::Query:
                case PinAction::MoveToDesktop:
                case PinAction::MoveToDesktopAndFollow:
                    break;

                case PinAction::ToggleWindow:
                    hr = state.windowPinned ? client.pinnedApps->UnpinView(view)
                                            : client.pinnedApps->PinView(view);
                    if (IsRpcDisconnectError(hr)) {
                        rpcDisconnected = true;
                        break;
                    }
                    Wh_Log(L"%s window %p: 0x%08X",
                           state.windowPinned ? L"Unpin" : L"Pin", hwnd,
                           (unsigned)hr);
                    if (SUCCEEDED(hr)) {
                        state.windowPinned = !state.windowPinned;
                    }
                    break;

                case PinAction::ToggleApp:
                    if (!state.hasAppId) {
                        Wh_Log(L"No app ID for window %p", hwnd);
                        break;
                    }
                    hr = state.appPinned ? client.pinnedApps->UnpinAppID(appId)
                                         : client.pinnedApps->PinAppID(appId);
                    if (IsRpcDisconnectError(hr)) {
                        rpcDisconnected = true;
                        break;
                    }
                    Wh_Log(L"%s app %s: 0x%08X",
                           state.appPinned ? L"Unpin" : L"Pin", appId,
                           (unsigned)hr);
                    if (SUCCEEDED(hr)) {
                        state.appPinned = !state.appPinned;
                        // Windows reports IsViewPinned as true while the app is
                        // pinned; re-query it after toggling app pin so the
                        // synced window item state reflects the real
                        // post-toggle state.
                        BOOL viewPinned = FALSE;
                        if (SUCCEEDED(client.pinnedApps->IsViewPinned(
                                view, &viewPinned))) {
                            state.windowPinned = viewPinned != FALSE;
                        } else if (!state.appPinned) {
                            state.windowPinned = false;
                        }
                    }
                    break;
            }
        } while (false);
    }

    if (!rpcDisconnected && client.EnsureDesktopManager()) {
        if (IsMoveAction(action)) {
            HRESULT hr =
                client.desktopManager->MoveWindowToDesktop(hwnd, targetDesktopId);
            if (IsRpcDisconnectError(hr)) {
                rpcDisconnected = true;
            } else {
                Wh_Log(L"Move window %p to desktop: 0x%08X", hwnd, (unsigned)hr);
                if (SUCCEEDED(hr)) {
                    state.hasWindowDesktop = true;
                    state.windowDesktopId = targetDesktopId;

                    if (action == PinAction::MoveToDesktopAndFollow) {
                        FollowWindowToDesktop(client, hwnd, view,
                                              targetDesktopId);
                    }
                }
            }
        } else {
            GUID desktopId = GUID_NULL;
            HRESULT hr =
                client.desktopManager->GetWindowDesktopId(hwnd, &desktopId);
            if (IsRpcDisconnectError(hr)) {
                rpcDisconnected = true;
            } else if (SUCCEEDED(hr) && !IsEqualGUID(desktopId, GUID_NULL)) {
                state.hasWindowDesktop = true;
                state.windowDesktopId = desktopId;
            }
        }
    }

    if (appId) {
        CoTaskMemFree(appId);
    }
    SafeRelease(view);

    return state;
}

static PinState DoPinWork(ShellClient& client,
                          HWND hwnd,
                          PinAction action,
                          const GUID& targetDesktopId) {
    bool rpcDisconnected = false;
    PinState state =
        DoPinWorkOnce(client, hwnd, action, targetDesktopId, rpcDisconnected);
    if (rpcDisconnected) {
        Wh_Log(L"Shell connection lost, reconnecting");
        client.Reset();
        state = DoPinWorkOnce(client, hwnd, action, targetDesktopId,
                              rpcDisconnected);
    }
    return state;
}

struct PinRequest {
    HWND hwnd = nullptr;
    PinAction action = PinAction::Query;
    GUID targetDesktopId = GUID_NULL;
    PinState result;
    bool completed = false;
    HANDLE done = nullptr;

    ~PinRequest() {
        if (done) {
            CloseHandle(done);
        }
    }
};

struct PinWorkerState {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::shared_ptr<PinRequest>> queue;
    bool stopping = false;
    HMODULE module = nullptr;
};

static std::mutex g_workerControlMutex;
static std::shared_ptr<PinWorkerState> g_worker;
static std::atomic<ULONGLONG> g_shellBackoffUntil{0};

static void SyncSystemMenuAfterToggle(HWND root, const PinState& state);

static DWORD WINAPI WorkerThreadProc(LPVOID param) {
    HMODULE module;
    {
        auto* heapPtr = static_cast<std::shared_ptr<PinWorkerState>*>(param);
        std::shared_ptr<PinWorkerState> state = *heapPtr;
        delete heapPtr;

        module = state->module;

        HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ShellClient client;

            for (;;) {
                std::shared_ptr<PinRequest> req;
                {
                    std::unique_lock<std::mutex> lock(state->mutex);
                    state->cv.wait(lock, [&] {
                        return state->stopping || !state->queue.empty();
                    });
                    if (state->stopping) {
                        break;
                    }
                    req = std::move(state->queue.front());
                    state->queue.pop_front();
                }

                req->result = DoPinWork(client, req->hwnd, req->action,
                                        req->targetDesktopId);
                req->completed = true;
                if (req->action != PinAction::Query) {
                    SyncSystemMenuAfterToggle(req->hwnd, req->result);
                }
                if (req->done) {
                    SetEvent(req->done);
                }
            }

            // Release all COM objects before CoUninitialize.
            client.Reset();
        }

        if (SUCCEEDED(hrInit)) {
            CoUninitialize();
        }

        // Wake any waiters that raced with shutdown.
        std::deque<std::shared_ptr<PinRequest>> remaining;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            remaining.swap(state->queue);
        }
        for (auto& req : remaining) {
            if (req->done) {
                SetEvent(req->done);
            }
        }
    }

    // The worker holds a reference to the mod DLL so that it can't be unloaded
    // while a shell call is still running.
    FreeLibraryAndExitThread(module, 0);
    return 0;
}

static void StopPinWorker() {
    std::shared_ptr<PinWorkerState> worker;
    {
        std::lock_guard<std::mutex> lock(g_workerControlMutex);
        worker = std::move(g_worker);
    }
    if (!worker) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(worker->mutex);
        worker->stopping = true;
    }
    worker->cv.notify_one();
}

// Runs the shell work on the persistent worker thread (started lazily on first
// use). If waitMs is 0 the call is fire-and-forget. Returns false if the worker
// couldn't start or the wait timed out.
static bool RunPinWorker(HWND hwnd,
                         PinAction action,
                         DWORD waitMs,
                         PinState* out,
                         const GUID& targetDesktopId = GUID_NULL) {
    if (g_unloading) {
        return false;
    }

    // If a previous shell query timed out, avoid stalling the UI thread
    // repeatedly while Explorer is hung or broken.
    if (waitMs > 0 && GetTickCount64() < g_shellBackoffUntil.load()) {
        return false;
    }

    auto req = std::make_shared<PinRequest>();
    req->hwnd = hwnd;
    req->action = action;
    req->targetDesktopId = targetDesktopId;
    if (waitMs > 0) {
        req->done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!req->done) {
            return false;
        }
    }

    std::shared_ptr<PinWorkerState> worker;
    {
        std::lock_guard<std::mutex> lock(g_workerControlMutex);
        if (g_unloading) {
            return false;
        }

        if (!g_worker) {
            auto state = std::make_shared<PinWorkerState>();
            if (!GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&WorkerThreadProc),
                    &state->module)) {
                return false;
            }

            auto* heapPtr = new std::shared_ptr<PinWorkerState>(state);
            HANDLE thread = CreateThread(nullptr, 0, WorkerThreadProc, heapPtr,
                                         0, nullptr);
            if (!thread) {
                delete heapPtr;
                FreeLibrary(state->module);
                return false;
            }
            CloseHandle(thread);
            g_worker = std::move(state);
        }

        worker = g_worker;
    }

    {
        std::lock_guard<std::mutex> lock(worker->mutex);
        if (worker->stopping) {
            return false;
        }
        // Bound the queue so a hung COM call cannot pile up requests.
        if (worker->queue.size() >= kMaxPendingRequests) {
            Wh_Log(L"Worker queue full, skipping request for window %p", hwnd);
            return false;
        }
        worker->queue.push_back(req);
    }
    worker->cv.notify_one();

    if (waitMs == 0) {
        return true;
    }

    if (WaitForSingleObject(req->done, waitMs) != WAIT_OBJECT_0) {
        Wh_Log(L"Query for window %p timed out", hwnd);
        g_shellBackoffUntil.store(GetTickCount64() + kTimeoutBackoffMs);
        return false;
    }

    g_shellBackoffUntil.store(0);

    if (!req->completed) {
        return false;
    }

    if (out) {
        *out = req->result;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Menu handling
// ---------------------------------------------------------------------------

static bool IsEligibleWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) {
        return false;
    }

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);

    if (style & WS_CHILD) {
        return false;
    }

    if (!(style & WS_SYSMENU)) {
        return false;
    }

    bool appWindow = (exStyle & WS_EX_APPWINDOW) != 0;

    if ((exStyle & WS_EX_TOOLWINDOW) && !appWindow) {
        return false;
    }

    // Owned windows (dialogs and the like) don't have their own entry in Task
    // View unless they force a taskbar button.
    if (GetWindow(hwnd, GW_OWNER) && !appWindow) {
        return false;
    }

    return true;
}

static bool MenuHasCommand(HMENU menu, UINT id) {
    return menu && GetMenuState(menu, id, MF_BYCOMMAND) != (UINT)-1;
}

static bool MenuHasOurItem(HMENU menu, UINT id) {
    if (!menu) {
        return false;
    }
    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask = MIIM_DATA;
    return GetMenuItemInfoW(menu, id, FALSE, &mii) &&
           mii.dwItemData == kMenuItemMarker;
}

// Decodes a "Move to" / "Move to and follow" submenu command into the desktop
// index shown in the submenu.
static bool DecodeMoveCommand(UINT cmd, UINT* index, bool* follow) {
    for (int i = 0; i < 2; i++) {
        UINT base = i == 0 ? ID_MOVE_DESKTOP_BASE : ID_MOVE_FOLLOW_DESKTOP_BASE;
        if (cmd >= base && cmd < base + kMaxMoveDesktops * 0x10 &&
            (cmd & 0x0F) == 0) {
            if (index) {
                *index = (cmd - base) / 0x10;
            }
            if (follow) {
                *follow = i == 1;
            }
            return true;
        }
    }
    return false;
}

static bool IsMoveDesktopCommand(UINT cmd) {
    return DecodeMoveCommand(cmd, nullptr, nullptr);
}

// True if the menu already contains all of our top-level items.
static bool MenuHasAllOurItems(HMENU menu) {
    return MenuHasOurItem(menu, ID_PIN_WINDOW) &&
           MenuHasOurItem(menu, ID_MOVE_TO_SUBMENU) &&
           MenuHasOurItem(menu, ID_MOVE_FOLLOW_SUBMENU);
}

static std::wstring EscapeMenuAccelerators(const std::wstring& text) {
    std::wstring escaped;
    escaped.reserve(text.size());
    for (wchar_t ch : text) {
        if (ch == L'&') {
            escaped += L"&&";
        } else {
            escaped += ch;
        }
    }
    return escaped;
}

static void InsertTextItem(HMENU menu, UINT pos, UINT id, const wchar_t* text) {
    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask = MIIM_ID | MIIM_STRING | MIIM_FTYPE | MIIM_STATE | MIIM_DATA;
    mii.fType = MFT_STRING;
    mii.fState = MFS_ENABLED;
    mii.wID = id;
    mii.dwItemData = kMenuItemMarker;
    mii.dwTypeData = const_cast<LPWSTR>(text);
    InsertMenuItemW(menu, pos, TRUE, &mii);
}

static bool InsertSubMenuItem(HMENU menu,
                              UINT pos,
                              UINT id,
                              const wchar_t* text) {
    HMENU subMenu = CreatePopupMenu();
    if (!subMenu) {
        return false;
    }

    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask =
        MIIM_ID | MIIM_SUBMENU | MIIM_STRING | MIIM_FTYPE | MIIM_STATE | MIIM_DATA;
    mii.fType = MFT_STRING;
    mii.fState = MFS_DISABLED;
    mii.wID = id;
    mii.hSubMenu = subMenu;
    mii.dwItemData = kMenuItemMarker;
    mii.dwTypeData = const_cast<LPWSTR>(text);
    if (!InsertMenuItemW(menu, pos, TRUE, &mii)) {
        DestroyMenu(subMenu);
        return false;
    }
    return true;
}

static void InsertSeparator(HMENU menu, UINT pos) {
    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask = MIIM_ID | MIIM_FTYPE | MIIM_DATA;
    mii.fType = MFT_SEPARATOR;
    mii.wID = ID_SEPARATOR;
    mii.dwItemData = kMenuItemMarker;
    InsertMenuItemW(menu, pos, TRUE, &mii);
}

static void RemoveItems(HMENU menu) {
    if (MenuHasOurItem(menu, ID_MOVE_TO_SUBMENU)) {
        DeleteMenu(menu, ID_MOVE_TO_SUBMENU, MF_BYCOMMAND);
    }
    if (MenuHasOurItem(menu, ID_MOVE_FOLLOW_SUBMENU)) {
        DeleteMenu(menu, ID_MOVE_FOLLOW_SUBMENU, MF_BYCOMMAND);
    }
    if (MenuHasOurItem(menu, ID_PIN_WINDOW)) {
        DeleteMenu(menu, ID_PIN_WINDOW, MF_BYCOMMAND);
    }
    if (MenuHasOurItem(menu, ID_PIN_APP)) {
        DeleteMenu(menu, ID_PIN_APP, MF_BYCOMMAND);
    }
    if (MenuHasOurItem(menu, ID_SEPARATOR)) {
        DeleteMenu(menu, ID_SEPARATOR, MF_BYCOMMAND);
    }
}

// Adds the items just above "Close" (matching Task View order):
//   Restore / Move / Size / Minimise / Maximise
//   ---------
//   Move to                        >
//   Move to and follow             >
//   Show this window on all desktops
//   Show windows from this app on all desktops
//   ---------
//   Close
static bool EnsureItems(HMENU menu) {
    if (!menu) {
        return false;
    }

    if (MenuHasAllOurItems(menu)) {
        return true;
    }

    RemoveItems(menu);  // Clean up any partial leftovers of ours.

    // Don't collide with another app or tool using the same command IDs.
    if (MenuHasCommand(menu, ID_MOVE_TO_SUBMENU) ||
        MenuHasCommand(menu, ID_MOVE_FOLLOW_SUBMENU) ||
        MenuHasCommand(menu, ID_PIN_WINDOW) ||
        MenuHasCommand(menu, ID_PIN_APP) ||
        MenuHasCommand(menu, ID_SEPARATOR)) {
        return false;
    }

    MenuLabels labels = GetLabels();

    int count = GetMenuItemCount(menu);
    if (count < 0) {
        return false;
    }

    int closePos = -1;
    for (int i = 0; i < count; i++) {
        if (GetMenuItemID(menu, i) == SC_CLOSE) {
            closePos = i;
            break;
        }
    }

    if (closePos >= 0) {
        UINT pos = (UINT)closePos;
        if (InsertSubMenuItem(menu, pos, ID_MOVE_TO_SUBMENU,
                              labels.moveToText.c_str())) {
            pos++;
        }
        if (InsertSubMenuItem(menu, pos, ID_MOVE_FOLLOW_SUBMENU,
                              labels.moveFollowText.c_str())) {
            pos++;
        }
        InsertTextItem(menu, pos++, ID_PIN_WINDOW, labels.windowText.c_str());
        InsertTextItem(menu, pos++, ID_PIN_APP, labels.appText.c_str());
        InsertSeparator(menu, pos);
    } else {
        UINT pos = (UINT)count;
        InsertSeparator(menu, pos++);
        if (InsertSubMenuItem(menu, pos, ID_MOVE_TO_SUBMENU,
                              labels.moveToText.c_str())) {
            pos++;
        }
        if (InsertSubMenuItem(menu, pos, ID_MOVE_FOLLOW_SUBMENU,
                              labels.moveFollowText.c_str())) {
            pos++;
        }
        InsertTextItem(menu, pos++, ID_PIN_WINDOW, labels.windowText.c_str());
        InsertTextItem(menu, pos, ID_PIN_APP, labels.appText.c_str());
    }

    return true;
}

// Gives the window its own copy of the system menu (so the shared default menu
// is never touched) and adds the items to it. Must be done before the menu is
// opened, which is why it runs on activation, right-click, Alt key and so on.
static void PrepareWindow(HWND hwnd) {
    if (!hwnd) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        if (g_preparedWindows.count(hwnd)) {
            return;
        }
    }

    if (!IsEligibleWindow(hwnd)) {
        return;
    }

    HMENU menu = GetSystemMenu(hwnd, FALSE);
    if (!menu) {
        return;
    }

    if (!EnsureItems(menu)) {
        return;
    }

    std::lock_guard<std::mutex> lock(g_preparedMutex);
    g_preparedWindows.insert(hwnd);
}

static void ForgetWindow(HWND hwnd) {
    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        g_preparedWindows.erase(hwnd);
    }
    {
        std::lock_guard<std::mutex> lock(g_desktopListMutex);
        g_windowDesktopList.erase(hwnd);
    }
}

static void SetItemState(HMENU menu,
                         UINT id,
                         const std::wstring& text,
                         bool enabled,
                         bool checked) {
    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask = MIIM_STRING | MIIM_STATE;
    mii.dwTypeData = const_cast<LPWSTR>(text.c_str());
    mii.fState = (enabled ? MFS_ENABLED : MFS_DISABLED) |
                 (checked ? MFS_CHECKED : MFS_UNCHECKED);
    SetMenuItemInfoW(menu, id, FALSE, &mii);
}

static void FillMoveSubMenu(HMENU menu,
                            UINT subMenuId,
                            UINT baseId,
                            const std::wstring& subMenuText,
                            bool canMove,
                            size_t count,
                            const PinState& state,
                            const MenuLabels& labels) {
    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask = MIIM_SUBMENU;
    if (!GetMenuItemInfoW(menu, subMenuId, FALSE, &mii) || !mii.hSubMenu) {
        return;
    }
    HMENU subMenu = mii.hSubMenu;

    while (DeleteMenu(subMenu, 0, MF_BYPOSITION)) {
    }

    SetItemState(menu, subMenuId, subMenuText, canMove, false);

    if (!canMove) {
        return;
    }

    for (size_t i = 0; i < count; i++) {
        const DesktopInfo& d = state.desktops[i];
        std::wstring label =
            d.customName.empty()
                ? (labels.desktopPrefix + L" " + std::to_wstring(i + 1))
                : EscapeMenuAccelerators(d.customName);

        bool isCurrent =
            state.hasWindowDesktop && IsEqualGUID(d.id, state.windowDesktopId);

        MENUITEMINFOW item = {sizeof(item)};
        item.fMask = MIIM_ID | MIIM_STRING | MIIM_FTYPE | MIIM_STATE | MIIM_DATA;
        item.fType = MFT_STRING;
        item.fState = isCurrent ? (MFS_DISABLED | MFS_CHECKED)
                                : (MFS_ENABLED | MFS_UNCHECKED);
        item.wID = baseId + static_cast<UINT>(i) * 0x10;
        item.dwItemData = kMenuItemMarker;
        item.dwTypeData = const_cast<LPWSTR>(label.c_str());
        InsertMenuItemW(subMenu, static_cast<UINT>(i), TRUE, &item);
    }
}

static void PopulateMoveToSubMenus(HWND root,
                                   HMENU menu,
                                   bool ok,
                                   const PinState& state,
                                   const MenuLabels& labels) {
    bool canMove = ok && state.desktops.size() >= 2 &&
                   !state.windowPinned && !state.appPinned &&
                   (state.hasWindowDesktop ||
                    (state.serviceAvailable && state.hasView));

    size_t count = state.desktops.size();
    if (count > kMaxMoveDesktops) {
        count = kMaxMoveDesktops;
    }

    FillMoveSubMenu(menu, ID_MOVE_TO_SUBMENU, ID_MOVE_DESKTOP_BASE,
                    labels.moveToText, canMove, count, state, labels);
    FillMoveSubMenu(menu, ID_MOVE_FOLLOW_SUBMENU, ID_MOVE_FOLLOW_DESKTOP_BASE,
                    labels.moveFollowText, canMove, count, state, labels);

    std::lock_guard<std::mutex> lock(g_desktopListMutex);
    if (!canMove) {
        g_windowDesktopList.erase(root);
        return;
    }

    // Both submenus list the same desktops in the same order.
    std::vector<GUID> targetGuids;
    targetGuids.reserve(count);
    for (size_t i = 0; i < count; i++) {
        targetGuids.push_back(state.desktops[i].id);
    }
    g_windowDesktopList[root] = std::move(targetGuids);
}

static void ApplyPinStateToMenu(HWND root,
                                HMENU menu,
                                bool ok,
                                const PinState& state,
                                const MenuLabels& labels) {
    PopulateMoveToSubMenus(root, menu, ok, state, labels);

    if (!ok) {
        // Query timed out (e.g. shell busy); leave pin items clickable and
        // unticked since clicking re-queries before toggling.
        SetItemState(menu, ID_PIN_WINDOW, labels.windowText, true, false);
        SetItemState(menu, ID_PIN_APP, labels.appText, true, false);
        return;
    }

    if (!state.serviceAvailable || !state.hasView) {
        SetItemState(menu, ID_PIN_WINDOW, labels.windowText, false, false);
        SetItemState(menu, ID_PIN_APP, labels.appText, false, false);
        return;
    }

    SetItemState(menu, ID_PIN_WINDOW, labels.windowText, !state.appPinned,
                 state.windowPinned || state.appPinned);
    SetItemState(menu, ID_PIN_APP, labels.appText, state.hasAppId,
                 state.appPinned);
}

static void SyncSystemMenuAfterToggle(HWND root, const PinState& state) {
    if (g_unloading || !root || !IsWindow(root) ||
        (!state.serviceAvailable && !state.hasWindowDesktop)) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        if (!g_preparedWindows.count(root)) {
            return;
        }
    }

    HMENU menu = GetSystemMenu(root, FALSE);
    if (!MenuHasAllOurItems(menu)) {
        // Re-insert if another mod or the app reset the system menu via
        // GetSystemMenu(hwnd, TRUE).
        if (!IsEligibleWindow(root) || !EnsureItems(menu)) {
            return;
        }
    }

    MenuLabels labels = GetLabels();
    ApplyPinStateToMenu(root, menu, true, state, labels);
}

struct CachedPinQuery {
    HWND hwnd = nullptr;
    ULONGLONG tick = 0;
    bool ok = false;
    PinState state;
};

static std::mutex g_queryCacheMutex;
static CachedPinQuery g_queryCache;

static void InvalidateQueryCache(HWND root) {
    std::lock_guard<std::mutex> lock(g_queryCacheMutex);
    if (g_queryCache.hwnd == root) {
        g_queryCache.hwnd = nullptr;
    }
}

static bool QueryPinStateCached(HWND root, PinState& outState) {
    ULONGLONG now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lock(g_queryCacheMutex);
        if (g_queryCache.hwnd == root && now - g_queryCache.tick < kQueryCacheTtlMs) {
            outState = g_queryCache.state;
            return g_queryCache.ok;
        }
    }

    PinState state;
    bool ok = RunPinWorker(root, PinAction::Query, kQueryTimeoutMs, &state);
    {
        std::lock_guard<std::mutex> lock(g_queryCacheMutex);
        g_queryCache.hwnd = root;
        g_queryCache.tick = GetTickCount64();
        g_queryCache.ok = ok;
        g_queryCache.state = state;
    }

    outState = state;
    return ok;
}

static bool IsApplicationFrameWindow(HWND hwnd) {
    wchar_t className[32] = {};
    return hwnd && GetClassNameW(hwnd, className, ARRAYSIZE(className)) > 0 &&
           wcscmp(className, L"ApplicationFrameWindow") == 0;
}

static bool ShouldRefreshOnContextMenu(HWND hwnd) {
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) {
        root = hwnd;
    }
    return hwnd == root || IsApplicationFrameWindow(root);
}

static void RefreshMenuState(HWND root, HMENU menu, const wchar_t* source) {
    if (!root || !menu) {
        return;
    }

    static thread_local bool s_inQuery = false;
    if (s_inQuery) {
        return;
    }
    struct QueryGuard {
        bool& flag;
        QueryGuard(bool& f) : flag(f) { flag = true; }
        ~QueryGuard() { flag = false; }
    } queryGuard(s_inQuery);

    PinState state;
    bool ok = QueryPinStateCached(root, state);

    Wh_Log(L"RefreshMenu(%s) hwnd=%p menu=%p ok=%d svc=%d view=%d "
           L"appId=%d winPin=%d appPin=%d desktops=%u hasDesk=%d",
           source, root, menu, (int)ok, (int)state.serviceAvailable,
           (int)state.hasView, (int)state.hasAppId, (int)state.windowPinned,
           (int)state.appPinned, (unsigned)state.desktops.size(),
           (int)state.hasWindowDesktop);

    MenuLabels labels = GetLabels();
    ApplyPinStateToMenu(root, menu, ok, state, labels);
}

static void RefreshPreparedSystemMenu(HWND hwnd, const wchar_t* source) {
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) {
        root = hwnd;
    }

    PrepareWindow(root);

    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        if (!g_preparedWindows.count(root)) {
            return;
        }
    }

    HMENU menu = GetSystemMenu(root, FALSE);
    if (!MenuHasAllOurItems(menu)) {
        // Re-insert if another mod or the app reset the system menu via
        // GetSystemMenu(hwnd, TRUE).
        if (!IsEligibleWindow(root) || !EnsureItems(menu)) {
            return;
        }
    }

    RefreshMenuState(root, menu, source);
}

static void OnInitMenuPopup(HWND hwnd, HMENU menu, bool isSystemMenu) {
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) {
        root = hwnd;
    }

    if (isSystemMenu && IsEligibleWindow(root)) {
        // Make sure the window's own menu has the items, for this time if it's
        // the menu being shown, or for next time otherwise.
        HMENU privateMenu = GetSystemMenu(root, FALSE);
        if (EnsureItems(privateMenu)) {
            std::lock_guard<std::mutex> lock(g_preparedMutex);
            g_preparedWindows.insert(root);
        }
    }

    // Also covers apps that show the system menu themselves with
    // TrackPopupMenu (e.g. Chromium-based apps), where isSystemMenu is false,
    // as well as hosts that clone the system menu without preserving
    // dwItemData.
    bool hasOurItem = MenuHasOurItem(menu, ID_PIN_WINDOW);
    if (!hasOurItem && menu && MenuHasCommand(menu, ID_PIN_WINDOW)) {
        HMENU privateMenu = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_preparedMutex);
            if (g_preparedWindows.count(root)) {
                privateMenu = GetSystemMenu(root, FALSE);
            }
        }
        hasOurItem = MenuHasOurItem(privateMenu, ID_PIN_WINDOW);
    }
    if (!hasOurItem) {
        return;
    }

    RefreshMenuState(root, menu, L"WM_INITMENUPOPUP");
}

static bool IsOurMenuCommand(HWND hwnd, WPARAM wParam) {
    UINT cmd = (UINT)(wParam & 0xFFF0);
    if (cmd != ID_PIN_WINDOW && cmd != ID_PIN_APP &&
        !IsMoveDesktopCommand(cmd)) {
        return false;
    }

    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) {
        root = hwnd;
    }

    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        if (!g_preparedWindows.count(root)) {
            return false;
        }
    }

    HMENU menu = GetSystemMenu(root, FALSE);
    if (MenuHasOurItem(menu, cmd)) {
        return true;
    }

    // Also handle apps that clone the system menu before WM_INITMENUPOPUP so
    // the submenu items were populated on the clone rather than privateMenu.
    UINT idx = 0;
    bool follow = false;
    if (DecodeMoveCommand(cmd, &idx, &follow) &&
        MenuHasOurItem(menu,
                       follow ? ID_MOVE_FOLLOW_SUBMENU : ID_MOVE_TO_SUBMENU)) {
        std::lock_guard<std::mutex> lock(g_desktopListMutex);
        auto it = g_windowDesktopList.find(root);
        return it != g_windowDesktopList.end() && idx < it->second.size();
    }

    return false;
}

static void OnOurCommand(HWND hwnd, WPARAM wParam) {
    UINT cmd = (UINT)(wParam & 0xFFF0);

    // Guard against the same click arriving both as a sent and a posted
    // message.
    static std::mutex debounceMutex;
    static HWND lastHwnd = nullptr;
    static UINT lastCmd = 0;
    static ULONGLONG lastTick = 0;
    {
        std::lock_guard<std::mutex> lock(debounceMutex);
        ULONGLONG now = GetTickCount64();
        if (hwnd == lastHwnd && cmd == lastCmd && now - lastTick < 300) {
            return;
        }
        lastHwnd = hwnd;
        lastCmd = cmd;
        lastTick = now;
    }

    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) {
        root = hwnd;
    }

    InvalidateQueryCache(root);

    UINT idx = 0;
    bool follow = false;
    if (DecodeMoveCommand(cmd, &idx, &follow)) {
        GUID targetDesktopId = GUID_NULL;
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(g_desktopListMutex);
            auto it = g_windowDesktopList.find(root);
            if (it != g_windowDesktopList.end() && idx < it->second.size()) {
                targetDesktopId = it->second[idx];
                found = true;
            }
        }
        if (found) {
            RunPinWorker(root,
                         follow ? PinAction::MoveToDesktopAndFollow
                                : PinAction::MoveToDesktop,
                         0, nullptr, targetDesktopId);
        }
        return;
    }

    RunPinWorker(root,
                 cmd == ID_PIN_WINDOW ? PinAction::ToggleWindow
                                      : PinAction::ToggleApp,
                 0, nullptr);
}

// Messages that come before the window menu can open.
static bool IsMenuTriggerMessage(UINT msg, WPARAM wParam) {
    switch (msg) {
        case WM_ACTIVATE:
            return LOWORD(wParam) != WA_INACTIVE;
        case WM_NCRBUTTONDOWN:
        case WM_NCRBUTTONUP:
        case WM_NCLBUTTONDOWN:
        case WM_SYSKEYDOWN:
        case WM_SYSCHAR:
        case WM_CONTEXTMENU:
        case WM_POPUPSYSTEMMENU_:
        case WM_SYSCOMMAND:
        case WM_INITMENU:
        case WM_ENTERMENULOOP:
            return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Per-thread window hooks
// ---------------------------------------------------------------------------

struct InFlightGuard {
    InFlightGuard() { g_hooksInFlight++; }
    ~InFlightGuard() { g_hooksInFlight--; }
};

static LRESULT CALLBACK CallWndProcHook(int nCode,
                                        WPARAM wParam,
                                        LPARAM lParam) {
    if (nCode == HC_ACTION) {
        InFlightGuard guard;
        if (!g_unloading) {
            const CWPSTRUCT* cwp = reinterpret_cast<const CWPSTRUCT*>(lParam);

            switch (cwp->message) {
                case WM_INITMENUPOPUP:
                    OnInitMenuPopup(cwp->hwnd, (HMENU)cwp->wParam,
                                    HIWORD(cwp->lParam) != 0);
                    break;

                case WM_NCRBUTTONUP:
                    RefreshPreparedSystemMenu(cwp->hwnd, L"WM_NCRBUTTONUP");
                    break;

                case WM_POPUPSYSTEMMENU_:
                    RefreshPreparedSystemMenu(cwp->hwnd, L"WM_POPUPSYSTEMMENU");
                    break;

                case WM_CONTEXTMENU:
                    if (ShouldRefreshOnContextMenu(cwp->hwnd)) {
                        RefreshPreparedSystemMenu(cwp->hwnd, L"WM_CONTEXTMENU");
                    } else {
                        PrepareWindow(GetAncestor(cwp->hwnd, GA_ROOT));
                    }
                    break;

                case WM_NCDESTROY:
                    ForgetWindow(cwp->hwnd);
                    break;

                case WM_SYSCOMMAND:
                    if (IsOurMenuCommand(cwp->hwnd, cwp->wParam)) {
                        // Sent (e.g. by apps that track the menu themselves).
                        // The app will pass it to DefWindowProc, which ignores
                        // unknown commands.
                        OnOurCommand(cwp->hwnd, cwp->wParam);
                        break;
                    }
                    if ((cwp->wParam & 0xFFF0) == SC_KEYMENU ||
                        (cwp->wParam & 0xFFF0) == SC_MOUSEMENU) {
                        RefreshPreparedSystemMenu(cwp->hwnd, L"WM_SYSCOMMAND");
                        break;
                    }
                    [[fallthrough]];

                default:
                    if (IsMenuTriggerMessage(cwp->message, cwp->wParam)) {
                        PrepareWindow(GetAncestor(cwp->hwnd, GA_ROOT));
                    }
                    break;
            }
        }
    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

static LRESULT CALLBACK GetMessageHook(int nCode,
                                       WPARAM wParam,
                                       LPARAM lParam) {
    if (nCode == HC_ACTION) {
        InFlightGuard guard;
        if (!g_unloading) {
            MSG* msg = reinterpret_cast<MSG*>(lParam);

            if (msg->message == WM_SYSCOMMAND &&
                IsOurMenuCommand(msg->hwnd, msg->wParam)) {
                if (wParam == PM_REMOVE) {
                    // Posted by the menu loop. Handle it and swallow it.
                    OnOurCommand(msg->hwnd, msg->wParam);
                    msg->message = WM_NULL;
                }
            } else if (wParam == PM_REMOVE &&
                       (msg->message == WM_NCRBUTTONUP ||
                        msg->message == WM_POPUPSYSTEMMENU_ ||
                        (msg->message == WM_CONTEXTMENU &&
                         ShouldRefreshOnContextMenu(msg->hwnd)) ||
                        (msg->message == WM_SYSCOMMAND &&
                         ((msg->wParam & 0xFFF0) == SC_KEYMENU ||
                          (msg->wParam & 0xFFF0) == SC_MOUSEMENU)))) {
                RefreshPreparedSystemMenu(msg->hwnd, L"GetMessage");
            } else if (IsMenuTriggerMessage(msg->message, msg->wParam)) {
                PrepareWindow(GetAncestor(msg->hwnd, GA_ROOT));
            }
        }
    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

// Installs the hooks for the calling thread. The hooks are owned by the thread
// they watch, so Windows removes them automatically when the thread exits.
static void EnsureThreadHooks() {
    if (g_unloading) {
        return;
    }

    DWORD tid = GetCurrentThreadId();

    std::lock_guard<std::mutex> lock(g_threadHooksMutex);

    // We keep a handle to each hooked thread, so a thread ID can't be reused
    // while it's in the map. An existing entry for this ID is this thread.
    if (g_threadHooks.count(tid)) {
        return;
    }

    // Drop entries for threads that have exited.
    for (auto it = g_threadHooks.begin(); it != g_threadHooks.end();) {
        if (WaitForSingleObject(it->second.thread, 0) == WAIT_OBJECT_0) {
            CloseHandle(it->second.thread);
            it = g_threadHooks.erase(it);
        } else {
            ++it;
        }
    }

    HANDLE thread = OpenThread(SYNCHRONIZE, FALSE, tid);
    if (!thread) {
        return;
    }

    HHOOK callWndProc =
        SetWindowsHookExW(WH_CALLWNDPROC, CallWndProcHook, nullptr, tid);
    HHOOK getMessage =
        SetWindowsHookExW(WH_GETMESSAGE, GetMessageHook, nullptr, tid);

    if (!callWndProc || !getMessage) {
        Wh_Log(L"SetWindowsHookEx failed for thread %u: %u", tid,
               GetLastError());
    }

    g_threadHooks[tid] = {thread, callWndProc, getMessage};
}

static void RemoveAllThreadHooks() {
    std::lock_guard<std::mutex> lock(g_threadHooksMutex);
    for (auto& [tid, hooks] : g_threadHooks) {
        // Windows removes a thread's hooks automatically when it exits, so
        // skip exited threads to avoid unhooking a stale handle value.
        if (WaitForSingleObject(hooks.thread, 0) != WAIT_OBJECT_0) {
            if (hooks.callWndProc) {
                UnhookWindowsHookEx(hooks.callWndProc);
            }
            if (hooks.getMessage) {
                UnhookWindowsHookEx(hooks.getMessage);
            }
        }
        CloseHandle(hooks.thread);
    }
    g_threadHooks.clear();
}

// Runs a function on the thread that owns a window, using a temporary hook.
// Used once at start-up for windows that existed before the mod loaded.
struct RunFromThreadParam {
    void (*proc)(void*);
    void* param;
};

constexpr WPARAM kRunFromThreadMagic = 0x57484D44;  // "WHMD"

static LRESULT CALLBACK RunFromThreadHook(int nCode,
                                          WPARAM wParam,
                                          LPARAM lParam) {
    if (nCode == HC_ACTION) {
        const CWPSTRUCT* cwp = reinterpret_cast<const CWPSTRUCT*>(lParam);
        if (cwp->message == g_runFromThreadMsg &&
            cwp->wParam == kRunFromThreadMagic) {
            auto* p = reinterpret_cast<RunFromThreadParam*>(cwp->lParam);
            p->proc(p->param);
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

static bool RunFromWindowThread(HWND hwnd, void (*proc)(void*), void* param) {
    DWORD tid = GetWindowThreadProcessId(hwnd, nullptr);
    if (!tid) {
        return false;
    }

    if (tid == GetCurrentThreadId()) {
        proc(param);
        return true;
    }

    HHOOK hook =
        SetWindowsHookExW(WH_CALLWNDPROC, RunFromThreadHook, nullptr, tid);
    if (!hook) {
        return false;
    }

    auto* p = new RunFromThreadParam{proc, param};
    DWORD_PTR result = 0;
    bool ok = SendMessageTimeoutW(hwnd, g_runFromThreadMsg, kRunFromThreadMagic,
                                  reinterpret_cast<LPARAM>(p),
                                  SMTO_ABORTIFHUNG, 1000, &result) != 0;

    UnhookWindowsHookEx(hook);

    if (ok) {
        delete p;
    }
    // On timeout the parameter is deliberately leaked, as the message could
    // still be in flight.

    return ok;
}

static BOOL CALLBACK CollectThreadsProc(HWND hwnd, LPARAM lParam) {
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (tid && pid == GetCurrentProcessId()) {
        auto* threads = reinterpret_cast<std::unordered_map<DWORD, HWND>*>(lParam);
        threads->emplace(tid, hwnd);
    }
    return TRUE;
}

// ---------------------------------------------------------------------------
// Function hooks: catch threads that create top-level windows
// ---------------------------------------------------------------------------

using CreateWindowExW_t = decltype(&CreateWindowExW);
static CreateWindowExW_t CreateWindowExW_Original;

static HWND WINAPI CreateWindowExW_Hook(DWORD dwExStyle,
                                        LPCWSTR lpClassName,
                                        LPCWSTR lpWindowName,
                                        DWORD dwStyle,
                                        int X,
                                        int Y,
                                        int nWidth,
                                        int nHeight,
                                        HWND hWndParent,
                                        HMENU hMenu,
                                        HINSTANCE hInstance,
                                        LPVOID lpParam) {
    HWND hwnd = CreateWindowExW_Original(dwExStyle, lpClassName, lpWindowName,
                                         dwStyle, X, Y, nWidth, nHeight,
                                         hWndParent, hMenu, hInstance, lpParam);
    if (hwnd && !(dwStyle & WS_CHILD)) {
        EnsureThreadHooks();
    }
    return hwnd;
}

using CreateWindowExA_t = decltype(&CreateWindowExA);
static CreateWindowExA_t CreateWindowExA_Original;

static HWND WINAPI CreateWindowExA_Hook(DWORD dwExStyle,
                                        LPCSTR lpClassName,
                                        LPCSTR lpWindowName,
                                        DWORD dwStyle,
                                        int X,
                                        int Y,
                                        int nWidth,
                                        int nHeight,
                                        HWND hWndParent,
                                        HMENU hMenu,
                                        HINSTANCE hInstance,
                                        LPVOID lpParam) {
    HWND hwnd = CreateWindowExA_Original(dwExStyle, lpClassName, lpWindowName,
                                         dwStyle, X, Y, nWidth, nHeight,
                                         hWndParent, hMenu, hInstance, lpParam);
    if (hwnd && !(dwStyle & WS_CHILD)) {
        EnsureThreadHooks();
    }
    return hwnd;
}

// ---------------------------------------------------------------------------
// Mod lifecycle
// ---------------------------------------------------------------------------

BOOL Wh_ModInit() {
    Wh_Log(L">");

    LoadSettings();

    g_runFromThreadMsg =
        RegisterWindowMessageW(L"Windhawk_RunFromThread_" WH_MOD_ID);

    Wh_SetFunctionHook((void*)CreateWindowExW, (void*)CreateWindowExW_Hook,
                       (void**)&CreateWindowExW_Original);
    Wh_SetFunctionHook((void*)CreateWindowExA, (void*)CreateWindowExA_Hook,
                       (void**)&CreateWindowExA_Original);

    return TRUE;
}

void Wh_ModAfterInit() {
    Wh_Log(L">");

    // Hook the threads of windows that existed before the mod was loaded.
    std::unordered_map<DWORD, HWND> threads;
    EnumWindows(CollectThreadsProc, reinterpret_cast<LPARAM>(&threads));

    for (auto& [tid, hwnd] : threads) {
        RunFromWindowThread(
            hwnd, [](void*) { EnsureThreadHooks(); }, nullptr);
    }
}

void Wh_ModUninit() {
    Wh_Log(L">");

    g_unloading = true;

    RemoveAllThreadHooks();

    // Give hook calls that were already running a moment to finish before
    // cleaning up menus.
    for (int i = 0; i < 50 && g_hooksInFlight > 0; i++) {
        Sleep(10);
    }

    StopPinWorker();

    // Take the items out of every menu we changed.
    {
        std::lock_guard<std::mutex> lock(g_desktopListMutex);
        g_windowDesktopList.clear();
    }
    std::unordered_set<HWND> windows;
    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        windows.swap(g_preparedWindows);
    }
    for (HWND hwnd : windows) {
        if (IsWindow(hwnd)) {
            HMENU menu = GetSystemMenu(hwnd, FALSE);
            if (menu) {
                RemoveItems(menu);
            }
        }
    }
}

void Wh_ModSettingsChanged() {
    Wh_Log(L">");

    // Labels are refreshed every time a menu opens.
    LoadSettings();
}
