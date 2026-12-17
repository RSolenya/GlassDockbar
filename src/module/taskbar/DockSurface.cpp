#include "DockSurface.h"
#include "material/SurfaceStyle.h"
#include "module/xaml/GlassBrush.h"
#include "diag/Log.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <commctrl.h>
#include <cstdint>

namespace glass {
namespace {

std::atomic<bool> crystalMode{true};
constexpr wchar_t ShadowClass[] = L"GlassDockbar.DockShadow";

LRESULT CALLBACK ShadowWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    return DefWindowProcW(window, message, wParam, lParam);
}

HWND TaskbarWindow() {
    struct Result {
        HWND window = nullptr;
        unsigned count = 0;
    } result;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND window, LPARAM value) -> BOOL {
            wchar_t type[64]{};
            GetClassNameW(window, type, std::size(type));
            if (!wcscmp(type, L"Shell_TrayWnd") || !wcscmp(type, L"Shell_SecondaryTrayWnd")) {
                auto& result = *reinterpret_cast<Result*>(value);
                result.window = window;
                ++result.count;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));
    return result.count == 1 ? result.window : nullptr;
}

} // namespace

struct DockSurface::Shadow {
    HWND window = nullptr;
    HWND host = nullptr;
    int pillX = 0;
    int pillY = 0;
    int pillW = 0;
    int pillH = 0;
    int pad = 0;
    int offsetY = 0;
    int winW = 0;
    int winH = 0;
    double radiusPx = -1.0;
    bool hasBitmap = false;

    ~Shadow() {
        Reset();
    }

    static LRESULT CALLBACK HostProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam,
                                     UINT_PTR subclass, DWORD_PTR data) {
        auto* self = reinterpret_cast<Shadow*>(data);
        LRESULT result = DefSubclassProc(hWnd, message, wParam, lParam);
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(hWnd, HostProc, subclass);
            self->host = nullptr;
            if (self->window)
                ShowWindow(self->window, SW_HIDE);
        } else if (message == WM_WINDOWPOSCHANGED || message == WM_SHOWWINDOW || message == WM_SIZE) {
            self->Sync();
        }
        return result;
    }

    bool EnsureWindow() {
        if (window && IsWindow(window))
            return true;
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&ShadowWindowProc), &module);
        WNDCLASSW type{};
        type.lpfnWndProc = ShadowWindowProc;
        type.hInstance = module;
        type.lpszClassName = ShadowClass;
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;
        window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                 ShadowClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, module, nullptr);
        if (window) {
            constexpr DWORD ExcludeFromCapture = 0x00000011;
            SetWindowDisplayAffinity(window, ExcludeFromCapture);
        }
        return window != nullptr;
        return window != nullptr;
    }

    bool RenderBitmap(double scale) {
        if (!window || winW <= 0 || winH <= 0 || pillW <= 0 || pillH <= 0)
            return false;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = winW;
        bmi.bmiHeader.biHeight = -winH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap || !bits) {
            if (bitmap)
                DeleteObject(bitmap);
            return false;
        }
        auto* pixels = static_cast<std::uint32_t*>(bits);
        const double hx = pillW * 0.5;
        const double hy = pillH * 0.5;
        const double cx = pad + hx;
        const double cy = pad + hy;
        const double r = std::clamp(radiusPx, 0.0, std::min(hx, hy));
        const double contactSigma = std::max(1.2, 2.2 * scale);
        const double blurSigma = std::max(3.0, 6.5 * scale);
        const double contactDenom = 2.0 * contactSigma * contactSigma;
        const double blurDenom = 2.0 * blurSigma * blurSigma;
        const double maxDist = std::max(1.0, static_cast<double>(pad - 1));
        for (int py = 0; py < winH; ++py) {
            const double y = py + 0.5;
            const double ady = std::abs(y - cy) - (hy - r);
            const double sdy = std::abs(y - (cy + offsetY)) - (hy - r);
            std::uint32_t* row = pixels + static_cast<std::size_t>(py) * static_cast<std::size_t>(winW);
            for (int px = 0; px < winW; ++px) {
                const double x = px + 0.5;
                const double adx = std::abs(x - cx) - (hx - r);
                const double dPill =
                    std::hypot(std::max(adx, 0.0), std::max(ady, 0.0)) + std::min(std::max(adx, ady), 0.0) - r;
                if (dPill <= -0.5) {
                    row[px] = 0;
                    continue;
                }
                const double outerMask = std::clamp((dPill + 0.5) / 1.5, 0.0, 1.0);
                const double dp = std::max(dPill, 0.0);
                const double sdx = adx;
                const double dShadow =
                    std::hypot(std::max(sdx, 0.0), std::max(sdy, 0.0)) + std::min(std::max(sdx, sdy), 0.0) - r;
                const double ds = std::max(dShadow, 0.0);
                const double contact = 0.08 * std::exp(-(dp * dp) / contactDenom);
                const double ambient = 0.15 * std::exp(-(ds * ds) / blurDenom);
                const double t = std::clamp(1.0 - dp / maxDist, 0.0, 1.0);
                const double edgeFade = t * t * (3.0 - 2.0 * t);
                const double alpha = std::clamp((contact + ambient) * outerMask * edgeFade, 0.0, 1.0);
                const auto a = static_cast<std::uint32_t>(std::lround(alpha * 255.0));
                row[px] = a << 24;
            }
        }
        HDC memDc = CreateCompatibleDC(nullptr);
        if (!memDc) {
            DeleteObject(bitmap);
            return false;
        }
        HGDIOBJ old = SelectObject(memDc, bitmap);
        SIZE size{winW, winH};
        POINT src{0, 0};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        BOOL ok = UpdateLayeredWindow(window, nullptr, nullptr, &size, memDc, &src, 0, &blend, ULW_ALPHA);
        SelectObject(memDc, old);
        DeleteDC(memDc);
        DeleteObject(bitmap);
        hasBitmap = ok != FALSE;
        return hasBitmap;
    }

    void Update(HWND targetHost, int x, int y, int w, int h, double radius, double scale) {
        if (!targetHost || !IsWindow(targetHost) || w <= 0 || h <= 0 || scale <= 0) {
            if (window)
                ShowWindow(window, SW_HIDE);
            return;
        }
        if (!EnsureWindow())
            return;
        if (host != targetHost) {
            if (host)
                RemoveWindowSubclass(host, HostProc, reinterpret_cast<UINT_PTR>(this));
            host = targetHost;
            if (!SetWindowSubclass(host, HostProc, reinterpret_cast<UINT_PTR>(this),
                                   reinterpret_cast<DWORD_PTR>(this)))
                host = nullptr;
        }
        if (!host)
            return;
        const int newPad = std::max(8, static_cast<int>(std::lround(18.0 * scale)));
        const int newOffsetY = static_cast<int>(std::lround(3.5 * scale));
        const double newRadiusPx = radius * scale;
        const bool rebuild = !hasBitmap || pillW != w || pillH != h || pad != newPad ||
                             offsetY != newOffsetY || std::abs(radiusPx - newRadiusPx) > 0.25;
        pillX = x;
        pillY = y;
        pillW = w;
        pillH = h;
        pad = newPad;
        offsetY = newOffsetY;
        radiusPx = newRadiusPx;
        winW = pillW + 2 * pad;
        winH = pillH + 2 * pad;
        if (rebuild && !RenderBitmap(scale))
            return;
        Sync();
    }

    void Sync() {
        if (!window || !host || !hasBitmap || !IsWindow(host))
            return;
        RECT rect{};
        MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
        if (!IsWindowVisible(host) || !GetWindowRect(host, &rect) ||
            !GetMonitorInfoW(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &monitor) ||
            rect.bottom - rect.top <= 8 || rect.top >= monitor.rcMonitor.bottom - 2) {
            if (IsWindowVisible(window))
                ShowWindow(window, SW_HIDE);
            return;
        }
        POINT origin{};
        if (!ClientToScreen(host, &origin))
            return;
        const int winX = static_cast<int>(origin.x) + pillX - pad;
        const int winY = static_cast<int>(origin.y) + pillY - pad;
        const bool hostTopmost = (GetWindowLongPtrW(host, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        const bool shadowTopmost = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (hostTopmost != shadowTopmost) {
            SetWindowPos(window, hostTopmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        RECT current{};
        GetWindowRect(window, &current);
        const bool posSame = current.left == winX && current.top == winY &&
                             current.right - current.left == winW && current.bottom - current.top == winH;
        const bool zSame = GetWindow(host, GW_HWNDNEXT) == window;
        if (posSame && zSame && IsWindowVisible(window))
            return;
        SetWindowPos(window, host, winX, winY, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    }

    void Reset() {
        if (host) {
            RemoveWindowSubclass(host, HostProc, reinterpret_cast<UINT_PTR>(this));
            host = nullptr;
        }
        if (window) {
            ShowWindow(window, SW_HIDE);
            DestroyWindow(window);
            window = nullptr;
        }
        hasBitmap = false;
        pillW = pillH = winW = winH = 0;
        radiusPx = -1.0;
    }
};

void DockSurface::SetCrystalMode(bool enabled) {
    crystalMode.store(enabled, std::memory_order_relaxed);
}

DockSurface::DockSurface(std::function<void()> invalidate)
    : m_material(invalidate), m_invalidate(std::move(invalidate)) {}

DockSurface::~DockSurface() {
    Restore();
}

HRESULT DockSurface::Apply(const Element& parent, const Element& tray, const Settings& settings, double width,
                           double height, HWND host, bool showSeparator) {
    if (!m_surface.Object()) {
        auto markup = L"<Border Name=\"GlassDockbarSurface\" Grid.Column=\"0\" Grid.ColumnSpan=\"5\" "
                      L"Canvas.ZIndex=\"-1\" IsHitTestVisible=\"False\" VerticalAlignment=\"Center\" "
                      L"HorizontalAlignment=\"Center\"><Border.Background>" +
                      AcrylicMarkup(settings) + L"</Border.Background></Border>";
        PropertyValue parsed;
        HRESULT hr = ParseSetter(L"FrameworkElement.Tag", markup, true, parsed);
        if (SUCCEEDED(hr)) {
            hr = m_surface.Attach(parent, parsed.value.Get());
        }
        if (SUCCEEDED(hr)) {
            hr = m_size.Attach(parsed.value.Get(), m_invalidate);
        }
        if (FAILED(hr)) {
            return hr;
        }
    }
    if (showSeparator && tray.Id() && !m_separator.Object()) {
        PropertyValue parsed;
        HRESULT hr = ParseSetter(L"FrameworkElement.Tag",
                                 L"<Border Name=\"GlassDockbarSeparator\" Grid.Column=\"2\" Width=\"3\" "
                                 L"HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" "
                                 L"CornerRadius=\"1.5\" IsHitTestVisible=\"False\" Opacity=\"0.25\" "
                                 L"Background=\"{ThemeResource SystemControlForegroundBaseHighBrush}\"/>",
                                 true, parsed);
        if (SUCCEEDED(hr)) {
            hr = m_separator.Attach(parent, parsed.value.Get());
        }
        if (FAILED(hr)) {
            return hr;
        }
    }
    double radius = std::min({settings.cornerRadius, height / 2, width / 2});
    if (m_height != height || m_width != width || m_radius != radius) {
        ComPtr<xaml::IDependencyObject> surface;
        HRESULT hr = m_surface.Object()->QueryInterface(xaml::DependencyObjectId,
                                                        reinterpret_cast<void**>(surface.GetAddressOf()));
        for (const auto& [property, value] :
             {std::pair{L"FrameworkElement.Height", height}, std::pair{L"FrameworkElement.Width", width},
              std::pair{L"Border.CornerRadius", radius}}) {
            PropertyValue parsed;
            if (SUCCEEDED(hr)) {
                hr = ParseSetter(property, std::to_wstring(value), false, parsed);
            }
            if (SUCCEEDED(hr)) {
                hr = surface->SetValue(parsed.property.Get(), parsed.value.Get());
            }
        }
        ComPtr<xaml::IFrameworkElement> separator;
        if (SUCCEEDED(hr) && m_separator.Object()) {
            hr = m_separator.Object()->QueryInterface(xaml::FrameworkElementId,
                                                      reinterpret_cast<void**>(separator.GetAddressOf()));
        }
        if (SUCCEEDED(hr) && separator) {
            hr = separator->put_Height(std::max(0.0, height - 16));
        }
        if (FAILED(hr)) {
            return hr;
        }
        m_height = height;
        m_width = width;
        m_radius = radius;
    }
    HRESULT hr = m_surface.Ensure();
    if (SUCCEEDED(hr) && m_separator.Object()) {
        hr = m_separator.Ensure();
    }
    ComPtr<xaml::IFrameworkElement> element;
    if (SUCCEEDED(hr)) {
        hr = m_surface.Object()->QueryInterface(xaml::FrameworkElementId,
                                                reinterpret_cast<void**>(element.GetAddressOf()));
    }
    width = 0;
    if (SUCCEEDED(hr)) {
        hr = element->get_ActualWidth(&width);
    }
    if (FAILED(hr) || width <= 0) {
        return hr;
    }
    HWND targetHost = host ? host : TaskbarWindow();
    ComPtr<xaml::IGeneralTransform> transform;
    xaml::Rect bounds{};
    hr = m_surface.Object()->TransformToVisual(nullptr, transform.GetAddressOf());
    if (SUCCEEDED(hr)) {
        hr = transform->TransformBounds({0, 0, static_cast<float>(width), static_cast<float>(height)},
                                        &bounds);
    }
    const bool crystal = crystalMode.load(std::memory_order_relaxed);
    if (SUCCEEDED(hr) && targetHost) {
        if (crystal) {
            if (!m_shadow)
                m_shadow = std::make_unique<Shadow>();
            double scale = GetDpiForWindow(targetHost) / 96.0;
            if (scale > 0) {
                m_shadow->Update(targetHost, static_cast<int>(std::lround(bounds.x * scale)),
                                 static_cast<int>(std::lround(bounds.y * scale)),
                                 static_cast<int>(std::lround(bounds.width * scale)),
                                 static_cast<int>(std::lround(bounds.height * scale)), radius, scale);
            }
        } else if (m_shadow) {
            m_shadow->Reset();
        }
    }
    bool liquid = false;
    if (SUCCEEDED(hr) && targetHost && !m_materialFailed) {
        material::win32::SurfacePlacement placement{targetHost,   bounds.x,      bounds.y,
                                                    bounds.width, bounds.height, radius};
        placement.matchDisplayRate = true;
       material::GlassStyle style;
        if (crystal) {
            style.blurRadius = 0.0f;
            style.regionBlurRadius = 0.0f;
            style.refractionHeight = std::clamp(bounds.height * 0.30f, 1.0f, 14.0f);
            style.refractionAmount = -24.0f;
        } else {
            ElementBounds trayBounds;
            if (SUCCEEDED(tray.Bounds(trayBounds)) && trayBounds.width > 0) {
                float start = std::clamp(static_cast<float>(trayBounds.x - bounds.x), 0.0f, bounds.width);
                constexpr float feather = 24;
                placement.blurRegion = {start, -feather, bounds.width - start + feather,
                                        bounds.height + 2 * feather, feather};
                style = material::DockStyle();
            }
        }
        hr = m_material.Apply(m_surface.Object(), placement, style);
        liquid = hr == S_OK;
        if (FAILED(hr)) {
            m_materialFailed = true;
            Log(L"Cannot attach liquid glass; keeping Acrylic", hr);
        }
    }
    if (liquid != m_liquid) {
        ComPtr<xaml::IDependencyObject> surface;
        hr = m_surface.Object()->QueryInterface(xaml::DependencyObjectId,
                                                reinterpret_cast<void**>(surface.GetAddressOf()));
        PropertyValue fill;
        if (SUCCEEDED(hr)) {
            hr = ParseSetter(L"Border.Background",
                             liquid ? L"<SolidColorBrush Color=\"#00000000\"/>" : AcrylicMarkup(settings),
                             true, fill);
        }
        if (SUCCEEDED(hr)) {
            hr = surface->SetValue(fill.property.Get(), fill.value.Get());
        }
        if (FAILED(hr)) {
            return hr;
        }
        m_liquid = liquid;
    }
    return S_OK;
}

void DockSurface::Anchor(const Element& button, HWND host) {
    ElementBounds bounds;
    HWND targetHost = host ? host : TaskbarWindow();
    if (!targetHost || !m_surface.Object()) {
        m_anchor.Reset();
        return;
    }
    ComPtr<xaml::IGeneralTransform> transform;
    xaml::Point top{};
    if (SUCCEEDED(m_surface.Object()->TransformToVisual(nullptr, transform.GetAddressOf())) &&
        SUCCEEDED(transform->TransformPoint({0, 0}, &top))) {
        double scale = GetDpiForWindow(targetHost) / 96.0;
        if (FAILED(button.Bounds(bounds)) || bounds.width <= 0) {
            RECT client{};
            GetClientRect(targetHost, &client);
            bounds.x = client.right / (2 * scale);
            bounds.width = 0;
        }
        m_anchor.Publish(targetHost,
                         {static_cast<LONG>(std::lround((bounds.x + bounds.width / 2) * scale)),
                          static_cast<LONG>(std::lround(top.y * scale))});
    }
}

HRESULT DockSurface::Restore() {
    m_anchor.Reset();
    if (m_shadow)
        m_shadow->Reset();
    m_size.Reset();
    HRESULT hr = m_material.Restore();
    HRESULT separator = m_separator.Reset();
    if (FAILED(separator)) {
        hr = separator;
    }
    HRESULT removed = m_surface.Reset();
    if (FAILED(removed)) {
        hr = removed;
    }
    if (SUCCEEDED(hr)) {
        m_height = -1;
        m_width = -1;
        m_radius = -1;
        m_liquid = false;
        m_materialFailed = false;
    }
    return hr;
}

} // namespace glass
