#include "PopupGlass.h"
#include "GlassBrush.h"
#include "module/elements/ElementRegistry.h"
#include "diag/Log.h"
#include <algorithm>

namespace glass {
PopupGlass::PopupGlass(Element grid, std::function<void()> invalidate)
    : m_grid(std::move(grid)), m_invalidate(std::move(invalidate)), m_material(m_invalidate) {}

PopupGlass::~PopupGlass() {
    HRESULT hr = Restore();
    if (FAILED(hr))
        Log(L"Cannot restore popup glass", hr);
}

HRESULT PopupGlass::Apply(HWND host, HWND island, double radius, std::optional<ElementBounds> sample,
                          const material::GlassStyle& style) {
    if (!m_observing) {
        HRESULT hr = m_size.Attach(m_grid, m_invalidate);
        if (FAILED(hr))
            return hr;
        m_observing = true;
    }
    HRESULT hr = m_properties.Ensure(
        m_grid, L"Grid.Background",
        m_failed ? GlassTintMarkup(style) : L"<SolidColorBrush Color=\"Transparent\"/>", true);
    if (SUCCEEDED(hr))
        hr = m_properties.Ensure(m_grid, L"Grid.BorderBrush", L"Transparent");
    if (SUCCEEDED(hr))
        hr = m_properties.Ensure(m_grid, L"Grid.BorderThickness", L"0");
    if (SUCCEEDED(hr))
        hr = m_properties.Ensure(m_grid, L"Grid.CornerRadius", std::to_wstring(radius));
    if (FAILED(hr))
        return hr;
    ElementBounds bounds;
    if (sample)
        bounds = *sample;
    else
        hr = m_grid.Bounds(bounds);
    if (FAILED(hr))
        return hr == ElementExpired ? S_OK : hr;
    if (!host || !IsWindow(host) || bounds.width <= 0 || bounds.height <= 0) {
        m_failed = false;
        hr = m_material.Restore();
        m_liquid = false;
        return FAILED(hr) && hr != ElementExpired
                   ? hr
                   : m_properties.Ensure(m_grid, L"Grid.Background",
                                         L"<SolidColorBrush Color=\"Transparent\"/>", true);
    }
    if (!IsWindowVisible(host)) {
        m_failed = false;
        if (m_surface.Object()) {
            POINT origin{};
            if (island && island != host)
                MapWindowPoints(island, host, &origin, 1);
            double scale = GetDpiForWindow(host) / 96.0;
            if (scale > 0) {
                material::win32::SurfacePlacement placement{
                    host,
                    bounds.x + origin.x / scale,
                    bounds.y + origin.y / scale,
                    bounds.width,
                    bounds.height,
                    std::min({radius, bounds.width / 2, bounds.height / 2})};
                if (sample)
                    placement.samplingArea = material::win32::SamplingArea{
                        placement.x, placement.y, placement.width, placement.height};
                ComPtr<IInspectable> source;
                if (SUCCEEDED(m_grid.Resolve(IID_PPV_ARGS(source.GetAddressOf()))))
                    m_material.Apply(
                        m_surface.Object(), placement, style,
                        MaterialSurface::PositionSource{source.Get(), origin.x / scale, origin.y / scale});
            }
        }
        m_liquid = false;
        return m_properties.Ensure(m_grid, L"Grid.Background",
                                   L"<SolidColorBrush Color=\"Transparent\"/>", true);
    }
    if (m_failed)
        return S_OK;
    if (!m_surface.Object()) {
        PropertyValue parsed;
        hr = ParseSetter(L"FrameworkElement.Tag",
                         L"<Border Name=\"GlassDockbarPopupSurface\" Canvas.ZIndex=\"-1\" "
                         L"Grid.RowSpan=\"99\" Grid.ColumnSpan=\"99\" IsHitTestVisible=\"False\"/>",
                         true, parsed);
        if (SUCCEEDED(hr))
            hr = m_surface.Attach(m_grid, parsed.value.Get());
        if (FAILED(hr))
            return hr;
    }
    POINT origin{};
    if (island && island != host)
        MapWindowPoints(island, host, &origin, 1);
    double scale = GetDpiForWindow(host) / 96.0;
    material::win32::SurfacePlacement placement{host,
                                                bounds.x + origin.x / scale,
                                                bounds.y + origin.y / scale,
                                                bounds.width,
                                                bounds.height,
                                                std::min({radius, bounds.width / 2, bounds.height / 2})};
    ComPtr<IInspectable> source;
    if (sample)
        placement.samplingArea =
            material::win32::SamplingArea{placement.x, placement.y, placement.width, placement.height};
    hr = m_grid.Resolve(IID_PPV_ARGS(source.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = m_material.Apply(
            m_surface.Object(), placement, style,
            MaterialSurface::PositionSource{source.Get(), origin.x / scale, origin.y / scale});
    if (FAILED(hr)) {
        Log(L"Cannot attach popup glass; keeping glass tint", hr);
        m_failed = true;
        m_liquid = false;
        m_material.Restore();
        return m_properties.Ensure(m_grid, L"Grid.Background", GlassTintMarkup(style), true);
    }
    m_liquid = hr == S_OK;
    return m_properties.Ensure(m_grid, L"Grid.Background", L"<SolidColorBrush Color=\"Transparent\"/>",
                               true);
}

HRESULT PopupGlass::Restore() {
    m_size.Reset();
    m_observing = false;
    HRESULT hr = m_material.Restore();
    HRESULT removed = m_surface.Reset();
    HRESULT restored = m_properties.RestoreAll();
    m_failed = false;
    m_liquid = false;
    if (FAILED(restored))
        return restored;
    if (FAILED(removed) && removed != ElementExpired)
        return removed;
    return hr == ElementExpired ? S_OK : hr;
}

} // namespace glass
