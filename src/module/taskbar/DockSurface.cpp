#include "DockSurface.h"
#include "material/SurfaceStyle.h"
#include "module/xaml/GlassBrush.h"
#include "diag/Log.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace glass {
namespace {

std::atomic<bool> crystalMode{true};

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

struct DockSurface::Shadow {};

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
    const bool crystal = crystalMode.load(std::memory_order_relaxed);
    if (SUCCEEDED(hr) && static_cast<bool>(m_shadow) != crystal) {
        ComPtr<xaml::IDependencyObject> surface;
        hr = m_surface.Object()->QueryInterface(xaml::DependencyObjectId,
                                                reinterpret_cast<void**>(surface.GetAddressOf()));
        PropertyValue brush, thickness;
        if (SUCCEEDED(hr)) {
            hr = ParseSetter(L"Border.BorderBrush",
                             crystal ? L"<SolidColorBrush Color=\"#26000000\"/>"
                                     : L"<SolidColorBrush Color=\"#00000000\"/>",
                             true, brush);
        }
        if (SUCCEEDED(hr)) {
            hr = ParseSetter(L"Border.BorderThickness", crystal ? L"1" : L"0", false, thickness);
        }
        if (SUCCEEDED(hr)) {
            hr = surface->SetValue(brush.property.Get(), brush.value.Get());
        }
        if (SUCCEEDED(hr)) {
            hr = surface->SetValue(thickness.property.Get(), thickness.value.Get());
        }
        if (SUCCEEDED(hr)) {
            if (crystal)
                m_shadow = std::make_unique<Shadow>();
            else
                m_shadow.reset();
        }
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
            style.innerShadow = 0.26f;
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
    m_shadow.reset();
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
