#include "DesktopLayout.h"
#include "MaximizedLayout.h"
#include "utils/Handle.h"
#include "diag/Log.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <shellapi.h>
#include <string>
#include <thread>
#include <vector>

namespace glass::window {
namespace {

constexpr UINT UpdateMessage = WM_APP + 0x245;
constexpr wchar_t WindowClass[] = L"GlassDockbar.DesktopLayout";
thread_local HWND eventWindow = nullptr;
thread_local bool eventPending = false;

bool IsTaskbarAutoHide() {
    APPBARDATA data{};
    data.cbSize = sizeof(data);
    return (SHAppBarMessage(ABM_GETSTATE, &data) & ABS_AUTOHIDE) != 0;
}

bool IsTaskbar(HWND window) {
    wchar_t name[64]{};
    GetClassNameW(window, name, std::size(name));
    return !wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd");
}

HRESULT SetWorkArea(RECT area) {
    // Broadcasting here makes Shell overwrite the custom taskbar reservation.
    if (!SystemParametersInfoW(SPI_SETWORKAREA, 0, &area, 0))
        return HRESULT_FROM_WIN32(GetLastError());
    return S_OK;
}

}

bool ShouldCoverDock(HWND foreground, HMONITOR monitor, MaximizeMode mode) {
    return ResolveDockLayer(foreground, monitor, mode).placement == LayerPlacement::Behind;
}

RECT MaximizeArea(const RECT& monitor, const RECT& work, const RECT& dock, const DesktopOptions& options,
                  UINT dpi) {
    RECT area = work;
    if (options.mode == MaximizeMode::AboveDock)
        area.bottom =
            std::min(work.bottom, dock.top - static_cast<LONG>(std::lround(options.gap * dpi / 96)));
    else
        area.bottom = std::min(monitor.bottom, work.bottom + dock.bottom - dock.top);
    area.bottom = std::max(area.top + 1, area.bottom);
    return area;
}

struct DesktopLayout::State {
    struct Monitor {
        std::wstring name;
        HMONITOR handle = nullptr;
        HWND dock = nullptr;
        RECT bounds{}, original{}, applied{};
        bool topmost = false;
        WindowLayer layer;
    };

    DesktopOptions options;
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle ready{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::thread worker;
    std::vector<Monitor> monitors;
    MaximizedLayout maximized;
    std::atomic<HRESULT> result{S_OK};
    HWND window = nullptr;
    bool dirty = true;

    static void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND target, LONG object, LONG child, DWORD,
                                     DWORD) noexcept {
        if (!eventWindow || !target || target == eventWindow)
            return;
        bool surface = object == OBJID_WINDOW && child == CHILDID_SELF;
        if (event == EVENT_SYSTEM_MINIMIZESTART ||
            (surface && (event == EVENT_OBJECT_DESTROY || event == EVENT_OBJECT_HIDE))) {
            auto* self = reinterpret_cast<State*>(GetWindowLongPtrW(eventWindow, GWLP_USERDATA));
            if (self)
                self->maximized.Forget(target);
        }
        if (eventPending)
            return;
        if (event == EVENT_SYSTEM_FOREGROUND || event == EVENT_SYSTEM_MINIMIZESTART ||
            event == EVENT_SYSTEM_MINIMIZEEND ||
            ((event == EVENT_OBJECT_LOCATIONCHANGE || event == EVENT_OBJECT_SHOW ||
              event == EVENT_OBJECT_HIDE || event == EVENT_OBJECT_DESTROY || event == EVENT_OBJECT_REORDER ||
              event == EVENT_OBJECT_UNCLOAKED) &&
             surface && (event == EVENT_OBJECT_DESTROY || GetAncestor(target, GA_ROOT) == target)))
            eventPending = PostMessageW(eventWindow, UpdateMessage, 0, 0) != FALSE;
    }

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<State*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self && (message == UpdateMessage || message == WM_DISPLAYCHANGE || message == WM_SETTINGCHANGE))
            self->dirty = true;
        if (message == UpdateMessage)
            eventPending = false;
        return DefWindowProcW(window, message, wParam, lParam);
    }

    HRESULT Update() {
        const bool autoHide = IsTaskbarAutoHide();
        struct Enumeration {
            std::vector<HWND> windows;
            bool failed = false;
        } found;
        EnumWindows(
            [](HWND window, LPARAM data) -> BOOL {
                auto& found = *reinterpret_cast<Enumeration*>(data);
                try {
                    found.windows.push_back(window);
                    return TRUE;
                } catch (...) {
                    found.failed = true;
                    return FALSE;
                }
            },
            reinterpret_cast<LPARAM>(&found));
        if (found.failed)
            return E_OUTOFMEMORY;
        for (HWND dock : found.windows) {
            if (!IsTaskbar(dock))
                continue;
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            HMONITOR handle = MonitorFromWindow(dock, MONITOR_DEFAULTTONEAREST);
            RECT rect{};
            if (!GetMonitorInfoW(handle, &info) || !GetWindowRect(dock, &rect))
                continue;
            if (rect.right - rect.left < rect.bottom - rect.top)
                continue;
            auto entry = std::find_if(monitors.begin(), monitors.end(),
                                      [&](const Monitor& state) { return state.name == info.szDevice; });
            if (entry == monitors.end()) {
                monitors.push_back({info.szDevice,
                                    handle,
                                    dock,
                                    info.rcMonitor,
                                    info.rcWork,
                                    info.rcWork,
                                    (GetWindowLongPtrW(dock, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0,
                                    {}});
                entry = std::prev(monitors.end());
            }
            auto& state = *entry;
            if (!EqualRect(&state.bounds, &info.rcMonitor) || !EqualRect(&info.rcWork, &state.applied))
                state.original = info.rcWork;
            state.bounds = info.rcMonitor;
            state.handle = handle;
            state.dock = dock;
            RECT target = autoHide
                              ? state.original
                              : MaximizeArea(info.rcMonitor, state.original, rect, options, GetDpiForWindow(dock));
            if (!EqualRect(&target, &info.rcWork)) {
                HRESULT hr = SetWorkArea(target);
                if (FAILED(hr))
                    return hr;
            }
            state.applied = target;
        }
        HWND foreground = GetForegroundWindow();
        for (auto& state : monitors) {
            if (!IsWindow(state.dock))
                continue;
            if (!autoHide) {
                for (HWND candidate : found.windows) {
                    if (MonitorFromWindow(candidate, MONITOR_DEFAULTTONULL) == state.handle)
                        maximized.Apply(candidate, state.applied);
                }
            }
            HRESULT hr =
                state.layer.Apply(state.dock, ResolveDockLayer(foreground, state.handle, options.mode));
            if (FAILED(hr))
                return hr;
        }
        return S_OK;
    }

    HRESULT Restore() {
        HRESULT status = S_OK;
        for (const auto& state : monitors) {
            MONITORINFO info{sizeof(info), {}, {}, 0};
            if (GetMonitorInfoW(state.handle, &info) && EqualRect(&info.rcWork, &state.applied)) {
                HRESULT hr = SetWorkArea(state.original);
                if (FAILED(hr)) {
                    status = hr;
                } else {
                    struct RestoreWindows {
                        HMONITOR monitor;
                        RECT work;
                        MaximizedLayout* layout;
                        bool failed = false;
                    } restore{state.handle, state.original, &maximized};
                    EnumWindows(
                        [](HWND candidate, LPARAM data) -> BOOL {
                            auto& restore = *reinterpret_cast<RestoreWindows*>(data);
                            try {
                                if (MonitorFromWindow(candidate, MONITOR_DEFAULTTONULL) == restore.monitor)
                                    restore.layout->Apply(candidate, restore.work);
                                return TRUE;
                            } catch (...) {
                                restore.failed = true;
                                return FALSE;
                            }
                        },
                        reinterpret_cast<LPARAM>(&restore));
                    if (restore.failed)
                        status = E_OUTOFMEMORY;
                }
            }
            if (IsWindow(state.dock))
                SetWindowPos(state.dock, state.topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                                 SWP_ASYNCWINDOWPOS);
        }
        monitors.clear();
        return status;
    }

    void Run() noexcept {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSW type{};
        type.lpfnWndProc = WindowProc;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = WindowClass;
        RegisterClassW(&type);
        window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, WindowClass, L"", WS_POPUP, 0, 0, 0, 0,
                                 nullptr, nullptr, type.hInstance, this);
        eventWindow = window;
        HWINEVENTHOOK objects = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_UNCLOAKED, nullptr,
                                                WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        HWINEVENTHOOK system = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND, nullptr,
                                               WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        try {
            result = window && objects && system ? Update() : E_FAIL;
            SetEvent(ready.Get());
            MSG message{};
            while (SUCCEEDED(result) && WaitForSingleObject(stop.Get(), 0) != WAIT_OBJECT_0) {
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                if (std::exchange(dirty, false)) {
                    HRESULT hr = Update();
                    if (FAILED(hr))
                        Log(L"Cannot update desktop layout", hr);
                }
                HANDLE event = stop.Get();
                if (MsgWaitForMultipleObjectsEx(1, &event, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) ==
                    WAIT_FAILED)
                    break;
            }
        } catch (...) {
            result = E_FAIL;
            SetEvent(ready.Get());
        }
        if (objects)
            UnhookWinEvent(objects);
        if (system)
            UnhookWinEvent(system);
        eventWindow = nullptr;
        HRESULT hr = Restore();
        if (FAILED(hr))
            result = hr;
        if (window)
            DestroyWindow(window);
    }
};

DesktopLayout::DesktopLayout() = default;

DesktopLayout::~DesktopLayout() {
    HRESULT hr = Stop();
    if (FAILED(hr))
        Log(L"Cannot restore desktop layout", hr);
}

HRESULT DesktopLayout::Start(const DesktopOptions& options) {
    if (m_state)
        return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
    if (!std::isfinite(options.gap) || options.gap < 0 || options.gap > 64 ||
        (options.mode != MaximizeMode::CoverDock && options.mode != MaximizeMode::OverlayDock &&
         options.mode != MaximizeMode::AboveDock))
        return E_INVALIDARG;
    auto state = std::make_unique<State>();
    if (!state->stop || !state->ready)
        return HRESULT_FROM_WIN32(GetLastError());
    state->options = options;
    state->worker = std::thread([self = state.get()] { self->Run(); });
    WaitForSingleObject(state->ready.Get(), INFINITE);
    HRESULT hr = state->result;
    m_state = std::move(state);
    if (FAILED(hr))
        Stop();
    return hr;
}

HRESULT DesktopLayout::Stop() {
    if (!m_state)
        return S_OK;
    SetEvent(m_state->stop.Get());
    m_state->worker.join();
    HRESULT hr = m_state->result;
    m_state.reset();
    return hr;
}

}
