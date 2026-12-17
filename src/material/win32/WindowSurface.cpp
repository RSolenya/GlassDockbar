#include "WindowSurface.h"
#include "SurfaceHost.h"
#include <cmath>
#include <dxgi1_2.h>

namespace glass::material::win32 {
namespace {
constexpr wchar_t BackdropClass[] = L"GlassDockbar.MaterialBackdrop";
HRESULT CanvasFor(HWND window, RECT& bounds) {
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
        return HRESULT_FROM_WIN32(GetLastError());
    bounds = monitor.rcMonitor;
    if (bounds.bottom - bounds.top > 4)
        bounds.bottom -= 2;
    return S_OK;
}

LRESULT CALLBACK BackdropProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    return DefWindowProcW(window, message, wParam, lParam);
}
}

WindowSurface::~WindowSurface() {
    Stop();
}

HRESULT WindowSurface::Start(const SurfacePlacement& placement, const GlassStyle& style,
                             std::function<void()> changed) {
    Stop();
    m_window = placement.window;
    m_placement = placement;
    HRESULT hr = CanvasFor(m_window, m_canvas);
    if (FAILED(hr))
        return hr;
    m_placement.canvasOrigin = ScreenPoint{m_canvas.left, m_canvas.top};
    HINSTANCE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&BackdropProcedure), &module);
    WNDCLASSW type{};
    type.lpfnWndProc = BackdropProcedure;
    type.hInstance = module;
    type.lpszClassName = BackdropClass;
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return HRESULT_FROM_WIN32(GetLastError());
    m_backdrop = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT, BackdropClass,
        L"", WS_POPUP, m_canvas.left, m_canvas.top, m_canvas.right - m_canvas.left,
        m_canvas.bottom - m_canvas.top, nullptr, nullptr, module, nullptr);
    if (!m_backdrop)
        return HRESULT_FROM_WIN32(GetLastError());
    if (!SetPropW(m_backdrop, MaterialHostProperty, m_window)) {
        HRESULT hr = HRESULT_FROM_WIN32(GetLastError());
        Stop();
        return hr;
    }
    hr = m_live.Start(m_placement, style, [changed](HRESULT) {
        if (changed)
            changed();
    });
    d3d11::ComPtr<IDXGISwapChain1> swap;
    d3d11::ComPtr<IDXGIDevice> device;
    if (SUCCEEDED(hr))
        hr = m_live.SwapChain()->QueryInterface(IID_PPV_ARGS(swap.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = swap->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = DCompositionCreateDevice(device.Get(), IID_PPV_ARGS(m_compositor.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = m_compositor->CreateTargetForHwnd(m_backdrop, FALSE, m_target.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = m_compositor->CreateVisual(m_visual.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = m_visual->SetContent(swap.Get());
    if (SUCCEEDED(hr))
        hr = m_target->SetRoot(m_visual.Get());
    if (SUCCEEDED(hr))
        hr = m_compositor->Commit();
    if (FAILED(hr))
        Stop();
    return hr;
}

HRESULT WindowSurface::Update(const SurfacePlacement& placement, const GlassStyle& style) {
    if (placement.window != m_window)
        return E_INVALIDARG;
    RECT canvas{};
    HRESULT hr = CanvasFor(m_window, canvas);
    if (FAILED(hr))
        return hr;
    auto next = placement;
    next.canvasOrigin = ScreenPoint{canvas.left, canvas.top};
    hr = m_live.Update(next, style);
    if (FAILED(hr))
        return hr;
    m_placement = next;
    m_canvas = canvas;
    Position();
    return hr;
}

void WindowSurface::Position() {
    if (!m_backdrop)
        return;
    if (!m_visible || !IsWindowVisible(m_window) || IsIconic(m_window)) {
        ShowWindow(m_backdrop, SW_HIDE);
        return;
    }
    POINT origin{};
    if (!ClientToScreen(m_window, &origin))
        return;
    double scale = GetDpiForWindow(m_window) / 96.0;
    RECT client{origin.x + static_cast<LONG>(std::lround(m_placement.x * scale)),
                origin.y + static_cast<LONG>(std::lround(m_placement.y * scale)), 0, 0};
    client.right = client.left + static_cast<LONG>(std::ceil(static_cast<float>(m_placement.width * scale)));
    client.bottom = client.top + static_cast<LONG>(std::ceil(static_cast<float>(m_placement.height * scale)));
    RECT clip = client;
    OffsetRect(&clip, -m_canvas.left, -m_canvas.top);
    if (!EqualRect(&clip, &m_clip)) {
        // Limit input and visibility to the host; the canvas itself remains fixed on screen.
        HRGN region = CreateRectRgn(clip.left, clip.top, clip.right, clip.bottom);
        if (!region)
            return;
        if (!SetWindowRgn(m_backdrop, region, FALSE)) {
            DeleteObject(region);
            return;
        }
        m_clip = clip;
    }
    RECT previous{};
    GetWindowRect(m_backdrop, &previous);
    UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW;
    if (EqualRect(&m_canvas, &previous))
        flags |= SWP_NOMOVE | SWP_NOSIZE;
    if (GetWindow(m_window, GW_HWNDNEXT) == m_backdrop)
        flags |= SWP_NOZORDER;
    if ((flags & (SWP_NOMOVE | SWP_NOZORDER)) == (SWP_NOMOVE | SWP_NOZORDER) && IsWindowVisible(m_backdrop))
        return;
    SetWindowPos(m_backdrop, m_window, m_canvas.left, m_canvas.top, m_canvas.right - m_canvas.left,
                 m_canvas.bottom - m_canvas.top, flags);
}

void WindowSurface::Show(bool visible) {
    m_visible = visible;
    Position();
}

void WindowSurface::Stop() {
    if (m_backdrop)
        ShowWindow(m_backdrop, SW_HIDE);
    m_live.Stop();
    if (m_target)
        m_target->SetRoot(nullptr);
    if (m_compositor)
        m_compositor->Commit();
    m_visual.Reset();
    m_target.Reset();
    m_compositor.Reset();
    if (m_backdrop)
        DestroyWindow(m_backdrop);
    m_backdrop = m_window = nullptr;
    m_visible = false;
    m_canvas = m_clip = {};
}

}
