// ==WindhawkMod==
// @id              show-on-all-desktops-menu
// @name            Show on All Desktops in Window Menu
// @description     Adds "Show this window on all desktops" and "Show windows from this app on all desktops" to the window menu (right-click on the title bar or Alt+Space)
// @version         0.5-rc1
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
// @compilerOptions -lole32 -luuid
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Show on All Desktops in Window Menu

Adds the two Task View options to the normal window menu, the one you get by right-clicking a window's title bar, pressing Alt+Space, or Shift+right-clicking its taskbar button:

- **Show this window on all desktops**
- **Show windows from this app on all desktops**

The items are ticked when the option is on, just like in Task View. Clicking a ticked item turns it off again. When the whole app is shown on all desktops, the window item is ticked and greyed out, because it has no effect on its own in that state.

## How it works

The mod adds the items to each window's own menu and, when one is clicked, asks the Windows shell to pin or unpin the window or app, the same way Task View does. The items are greyed out when Windows doesn't treat the window as one that can be pinned (for example, windows that don't appear in Task View).

## Limitations

- It relies on undocumented Windows virtual desktop interfaces, which Microsoft can change in any update. It was written for Windows 11 (tested on 26H2) and should work on Windows 10 (untested).
- Apps that draw their own title bar menu (some Electron apps, for example) don't show the window menu on right-click. Alt+Space usually still works for them.
- Some elevated or sandboxed apps may still show the items greyed out if Windows blocks communication with the shell (an elevated Command Prompt has been tested to work).
- Windows that already existed when the mod was turned on get the items once you activate or right-click them, which normally happens before you open the menu.
- Because the mod targets all processes (`*`), if you play multiplayer games with anti-cheat software (or any game that dislikes DLL injection), add the game's executable or folder (for example, `*\steamapps\*`) to this mod's **Advanced → Custom process exclusion list** (or Windhawk's global exclusion list).

## Settings

You can rename both menu items, for example to match your Windows display language. You can also put `&` before a letter to assign a custom keyboard access key (for example, `Show this &window on all desktops`).
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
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
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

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
static std::wstring g_windowItemText;
static std::wstring g_appItemText;

struct ThreadHooks {
    HANDLE thread;
    HHOOK callWndProc;
    HHOOK getMessage;
};

static std::mutex g_threadHooksMutex;
static std::unordered_map<DWORD, ThreadHooks> g_threadHooks;

static std::mutex g_preparedMutex;
static std::unordered_set<HWND> g_preparedWindows;

static UINT g_runFromThreadMsg;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

static void LoadSettings() {
    PCWSTR windowText = Wh_GetStringSetting(L"windowItemText");
    PCWSTR appText = Wh_GetStringSetting(L"appItemText");

    std::lock_guard<std::mutex> lock(g_settingsMutex);
    g_windowItemText = (windowText && *windowText)
                           ? windowText
                           : L"Show this window on all desktops";
    g_appItemText = (appText && *appText)
                        ? appText
                        : L"Show windows from this app on all desktops";

    Wh_FreeStringSetting(windowText);
    Wh_FreeStringSetting(appText);
}

static void GetLabels(std::wstring& windowText, std::wstring& appText) {
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    windowText = g_windowItemText;
    appText = g_appItemText;
}

// ---------------------------------------------------------------------------
// Shell calls (always made on a dedicated persistent MTA worker thread, never
// on the app's UI thread)
// ---------------------------------------------------------------------------

enum class PinAction { Query, ToggleWindow, ToggleApp };

struct PinState {
    bool serviceAvailable = false;
    bool hasView = false;
    bool hasAppId = false;
    bool windowPinned = false;
    bool appPinned = false;
};

struct ShellClient {
    IServiceProvider* serviceProvider = nullptr;
    IApplicationViewCollection_* viewCollection = nullptr;
    IVirtualDesktopPinnedApps_* pinnedApps = nullptr;

    void Reset() {
        SafeRelease(pinnedApps);
        SafeRelease(viewCollection);
        SafeRelease(serviceProvider);
    }

    bool EnsureConnected() {
        if (serviceProvider && viewCollection && pinnedApps) {
            return true;
        }

        Reset();

        HRESULT hr = CoCreateInstance(CLSID_ImmersiveShell, nullptr,
                                      CLSCTX_LOCAL_SERVER, IID_IServiceProvider,
                                      (void**)&serviceProvider);
        if (FAILED(hr) || !serviceProvider) {
            Wh_Log(L"ImmersiveShell unavailable: 0x%08X", (unsigned)hr);
            Reset();
            return false;
        }

        hr = serviceProvider->QueryService(
            IID_IApplicationViewCollection_, IID_IApplicationViewCollection_,
            (void**)&viewCollection);
        if (FAILED(hr) || !viewCollection) {
            Wh_Log(L"IApplicationViewCollection unavailable: 0x%08X",
                   (unsigned)hr);
            Reset();
            return false;
        }

        hr = serviceProvider->QueryService(CLSID_VirtualDesktopPinnedApps,
                                           IID_IVirtualDesktopPinnedApps_,
                                           (void**)&pinnedApps);
        if (FAILED(hr) || !pinnedApps) {
            Wh_Log(L"IVirtualDesktopPinnedApps unavailable: 0x%08X",
                   (unsigned)hr);
            Reset();
            return false;
        }

        return true;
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

static PinState DoPinWorkOnce(ShellClient& client,
                              HWND hwnd,
                              PinAction action,
                              bool& rpcDisconnected) {
    PinState state;
    rpcDisconnected = false;

    IApplicationView_* view = nullptr;
    PWSTR appId = nullptr;

    do {
        if (!client.EnsureConnected()) {
            break;
        }

        state.serviceAvailable = true;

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
                    // pinned; re-query it after toggling app pin so the synced
                    // window item state reflects the real post-toggle state.
                    BOOL viewPinned = FALSE;
                    if (SUCCEEDED(
                            client.pinnedApps->IsViewPinned(view, &viewPinned))) {
                        state.windowPinned = viewPinned != FALSE;
                    } else if (!state.appPinned) {
                        state.windowPinned = false;
                    }
                }
                break;
        }
    } while (false);

    if (appId) {
        CoTaskMemFree(appId);
    }
    SafeRelease(view);

    return state;
}

static PinState DoPinWork(ShellClient& client, HWND hwnd, PinAction action) {
    bool rpcDisconnected = false;
    PinState state = DoPinWorkOnce(client, hwnd, action, rpcDisconnected);
    if (rpcDisconnected) {
        Wh_Log(L"Shell connection lost, reconnecting");
        client.Reset();
        state = DoPinWorkOnce(client, hwnd, action, rpcDisconnected);
    }
    return state;
}

struct PinRequest {
    HWND hwnd = nullptr;
    PinAction action = PinAction::Query;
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

                req->result = DoPinWork(client, req->hwnd, req->action);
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
                         PinState* out) {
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

static void InsertSeparator(HMENU menu, UINT pos) {
    MENUITEMINFOW mii = {sizeof(mii)};
    mii.fMask = MIIM_ID | MIIM_FTYPE | MIIM_DATA;
    mii.fType = MFT_SEPARATOR;
    mii.wID = ID_SEPARATOR;
    mii.dwItemData = kMenuItemMarker;
    InsertMenuItemW(menu, pos, TRUE, &mii);
}

static void RemoveItems(HMENU menu) {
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

// Adds the items just above "Close":
//   Restore / Move / Size / Minimise / Maximise
//   ---------
//   Show this window on all desktops
//   Show windows from this app on all desktops
//   ---------
//   Close
static bool EnsureItems(HMENU menu) {
    if (!menu) {
        return false;
    }

    if (MenuHasOurItem(menu, ID_PIN_WINDOW)) {
        return true;
    }

    RemoveItems(menu);  // Clean up any partial leftovers of ours.

    // Don't collide with another app or tool using the same command IDs.
    if (MenuHasCommand(menu, ID_PIN_WINDOW) ||
        MenuHasCommand(menu, ID_PIN_APP) ||
        MenuHasCommand(menu, ID_SEPARATOR)) {
        return false;
    }

    std::wstring windowText, appText;
    GetLabels(windowText, appText);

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
        InsertTextItem(menu, closePos, ID_PIN_WINDOW, windowText.c_str());
        InsertTextItem(menu, closePos + 1, ID_PIN_APP, appText.c_str());
        InsertSeparator(menu, closePos + 2);
    } else {
        InsertSeparator(menu, count);
        InsertTextItem(menu, count + 1, ID_PIN_WINDOW, windowText.c_str());
        InsertTextItem(menu, count + 2, ID_PIN_APP, appText.c_str());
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
    std::lock_guard<std::mutex> lock(g_preparedMutex);
    g_preparedWindows.erase(hwnd);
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

static void ApplyPinStateToMenu(HMENU menu,
                                bool ok,
                                const PinState& state,
                                const std::wstring& windowText,
                                const std::wstring& appText) {
    if (!ok) {
        // Query timed out (e.g. shell busy); leave items clickable and unticked
        // since clicking re-queries before toggling.
        SetItemState(menu, ID_PIN_WINDOW, windowText, true, false);
        SetItemState(menu, ID_PIN_APP, appText, true, false);
        return;
    }

    if (!state.serviceAvailable || !state.hasView) {
        SetItemState(menu, ID_PIN_WINDOW, windowText, false, false);
        SetItemState(menu, ID_PIN_APP, appText, false, false);
        return;
    }

    SetItemState(menu, ID_PIN_WINDOW, windowText, !state.appPinned,
                 state.windowPinned || state.appPinned);
    SetItemState(menu, ID_PIN_APP, appText, state.hasAppId, state.appPinned);
}

static void SyncSystemMenuAfterToggle(HWND root, const PinState& state) {
    if (g_unloading || !root || !IsWindow(root) || !state.serviceAvailable) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_preparedMutex);
        if (!g_preparedWindows.count(root)) {
            return;
        }
    }

    HMENU menu = GetSystemMenu(root, FALSE);
    if (!MenuHasOurItem(menu, ID_PIN_WINDOW)) {
        // Re-insert if another mod or the app reset the system menu via
        // GetSystemMenu(hwnd, TRUE).
        if (!IsEligibleWindow(root) || !EnsureItems(menu)) {
            return;
        }
    }

    std::wstring windowText, appText;
    GetLabels(windowText, appText);
    ApplyPinStateToMenu(menu, true, state, windowText, appText);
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
           L"appId=%d winPin=%d appPin=%d",
           source, root, menu, (int)ok, (int)state.serviceAvailable,
           (int)state.hasView, (int)state.hasAppId, (int)state.windowPinned,
           (int)state.appPinned);

    std::wstring windowText, appText;
    GetLabels(windowText, appText);
    ApplyPinStateToMenu(menu, ok, state, windowText, appText);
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
    if (!MenuHasOurItem(menu, ID_PIN_WINDOW)) {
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
    if (cmd != ID_PIN_WINDOW && cmd != ID_PIN_APP) {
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
    return MenuHasOurItem(menu, cmd);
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
