#include "DockGroup.h"
#include "DockLayout.h"
#include "LayoutError.h"
#include "diag/Log.h"
#include "module/xaml/XamlHost.h"
#include <algorithm>
#include <cmath>

namespace glass {

DockGroup::DockGroup(ElementRegistry& elements, Element frame, Element tray, std::function<void()> invalidate)
    : m_elements(elements), m_frame(std::move(frame)), m_tray(std::move(tray)),
      m_invalidate(std::move(invalidate)), m_trayLayout(elements, m_invalidate), m_surface(m_invalidate),
      m_weather(elements, m_invalidate) {}

DockGroup::~DockGroup() {
    Restore();
}

bool DockGroup::Matches(const Element& tray) const {
    ElementInfo frameInfo, trayInfo, current, rootInfo, hostInfo;
    if (!tray.Id() && !m_tray.Id() && SUCCEEDED(m_frame.Describe(frameInfo))) {
        return frameInfo.parent == m_parent.Id() &&
               (!m_embeddedSurface || SUCCEEDED(m_surfaceHost.Describe(hostInfo)));
    }
    return tray.Id() == m_tray.Id() && SUCCEEDED(m_frame.Describe(frameInfo)) &&
           SUCCEEDED(m_tray.Describe(trayInfo)) && SUCCEEDED(m_parent.Describe(current)) &&
           SUCCEEDED(m_trayRoot.Describe(rootInfo)) && m_elements.HasAncestor(rootInfo.id, m_tray.Id()) &&
           frameInfo.parent == current.id && trayInfo.parent == current.id;
}

HRESULT DockGroup::Set(const Element& element, const std::wstring& property, const std::wstring& value,
                       bool objectValue) {
    HRESULT hr = m_properties.Ensure(element, property, value, objectValue);
    return FAILED(hr) ? LayoutError("group.property", element, hr, property) : hr;
}

HRESULT DockGroup::Initialize() {
    ElementInfo frameInfo, trayInfo;
    HRESULT hr = m_frame.Describe(frameInfo);
    if (SUCCEEDED(hr) && m_tray.Id()) {
        hr = m_tray.Describe(trayInfo);
    }
    if (FAILED(hr) || (m_tray.Id() && (!frameInfo.parent || frameInfo.parent != trayInfo.parent))) {
        return FAILED(hr) ? hr : E_INVALIDARG;
    }
    m_parent = m_elements.Get(frameInfo.parent);
    m_surfaceHost = m_parent;
    m_embeddedSurface = false;
    constexpr IID panelId = {0xa50a4bbd, 0x8361, 0x469c, {0x90, 0xda, 0xe9, 0xa4, 0x0c, 0x74, 0x74, 0xdf}};
    ComPtr<IInspectable> panelCheck;
    if (!m_tray.Id() &&
        FAILED(m_parent.Resolve(panelId, reinterpret_cast<void**>(panelCheck.GetAddressOf())))) {
        auto grids = m_elements.Find({L"Windows.UI.Xaml.Controls.Grid", L"RootGrid", m_frame.Id()});
        if (grids.empty())
            grids = m_elements.Find({L"Windows.UI.Xaml.Controls.Grid", L"", m_frame.Id()});
        if (grids.empty())
            return HRESULT_FROM_WIN32(ERROR_NOT_READY);
        m_surfaceHost = grids.front();
        m_embeddedSurface = true;
    }
    ElementSize frameSize;
    if (SUCCEEDED(m_frame.Size(frameSize)) && frameSize.height > 0)
        m_contentHeight = frameSize.height;
    if (m_tray.Id()) {
        auto roots = m_elements.Find({L"", L"SystemTrayFrameGrid", m_tray.Id()});
        if (roots.empty())
            return HRESULT_FROM_WIN32(ERROR_NOT_READY);
        m_trayRoot = roots.front();
        hr = m_trayLayout.Bind(m_trayRoot);
        if (FAILED(hr))
            return LayoutError("tray.probe.panel", m_trayRoot, hr);
        hr = m_parentLayout.Apply(m_parent, {L"*", L"Auto", std::to_wstring(DockSectionGap), L"Auto", L"*"});
        if (FAILED(hr))
            return LayoutError("group.columns", m_parent, hr);
        hr = m_traySize.Attach(m_tray, m_invalidate);
        if (FAILED(hr))
            return LayoutError("tray.observe.size", m_tray, hr);
    }
    if (m_parent.Id()) {
        hr = m_parentSize.Attach(m_parent, m_invalidate);
        if (FAILED(hr))
            return LayoutError("parent.observe.size", m_parent, hr);
    }
    hr = m_frameSize.Attach(m_frame, m_invalidate);
    if (FAILED(hr))
        return LayoutError("frame.observe.size", m_frame, hr);
    m_initialized = true;
    return S_OK;
}

HRESULT DockGroup::Arrange() {
    if (!m_tray.Id()) {
        return S_OK;
    }
    HRESULT hr = Set(m_frame, L"Grid.Column", L"1");
    if (SUCCEEDED(hr)) {
        hr = Set(m_tray, L"Grid.Column", L"3");
    }
    if (SUCCEEDED(hr)) {
        hr = Set(m_tray, L"FrameworkElement.HorizontalAlignment", L"Left");
    }
    return FAILED(hr) ? hr : Set(m_tray, L"FrameworkElement.Margin", L"0");
}

void DockGroup::OnChanged(ElementChange change, const Element& element) {
    m_weather.OnChanged(change, element);
    m_trayLayout.OnChanged(change, element);
    ElementInfo info;
    if (SUCCEEDED(element.Describe(info)) && info.type == L"Taskbar.AugmentedEntryPointButton") {
        m_weatherResult = S_OK;
    }
    if (change != ElementChange::Added) {
        m_properties.Retire(element);
        m_contentProperties.Retire(element);
    }
}

HRESULT DockGroup::ScaleContent(const Element& element, ElementSize size, double scale) {
    if (!element.Id())
        return S_OK;
    auto horizontal = std::to_wstring(size.width * (scale - 1) / 2);
    auto vertical = std::to_wstring(size.height * (scale - 1) / 2);
    auto amount = std::to_wstring(scale);
    // Reserve the transformed footprint in layout so native hit testing, popup
    // anchors and the tray all agree with what is drawn, without resizing icons.
    for (const auto& rule : std::vector<StyleRule>{
             {L"UIElement.RenderTransformOrigin", L"0.5,0.5"},
             {L"UIElement.RenderTransform",
              L"<ScaleTransform ScaleX=\"" + amount + L"\" ScaleY=\"" + amount + L"\"/>", true},
             {L"FrameworkElement.Margin",
              horizontal + L"," + vertical + L"," + horizontal + L"," + vertical}}) {
        HRESULT hr = m_contentProperties.Ensure(element, rule.property, rule.value, rule.objectValue);
        if (FAILED(hr))
            return LayoutError("content.scale", element, hr, rule.property);
    }
    return S_OK;
}

HRESULT DockGroup::Apply(const Settings& settings) {
    HRESULT hr = m_initialized ? S_OK : Initialize();
    if (FAILED(hr)) {
        return hr;
    }
    hr = m_properties.RestoreRetired();
    if (SUCCEEDED(hr))
        hr = m_contentProperties.RestoreRetired();
    if (SUCCEEDED(hr)) {
        hr = Arrange();
    }
    if (FAILED(hr)) {
        return hr;
    }
    ElementSize frameSize, traySize, parentSize;
    m_frame.Size(frameSize);
    m_tray.Size(traySize);
    m_parent.Size(parentSize);
    // ActualWidth can temporarily include oversized Auto columns after icons
    // change. Fit against the assigned viewport, never that expanded content.
    ElementBounds allocated;
    if (SUCCEEDED(m_parent.LayoutSlot(allocated)) && allocated.width > 0)
        parentSize.width = allocated.width;
    TrayMetrics metrics;
    metrics.height = std::max(48.0, m_contentHeight);
    if (m_trayLayout.Supported()) {
        if (SUCCEEDED(m_weatherResult)) {
            m_weatherResult = m_weather.Apply(m_frame, m_trayRoot, metrics.clock);
            if (FAILED(m_weatherResult)) {
                Log(L"Compact weather unavailable; keeping native weather", m_weatherResult);
            }
        }
        if (FAILED(m_weatherResult)) {
            hr = m_weather.Restore();
            if (FAILED(hr)) {
                return hr;
            }
        }
        hr = m_trayLayout.Apply(m_trayRoot, metrics);
        if (FAILED(hr)) {
            return hr;
        }
    }
    double gap = m_tray.Id() ? DockSectionGap : 0;
    auto lists = m_elements.Find({L"", L"TaskbarFrameRepeater", m_frame.Id()});
    Element repeater = lists.empty() ? Element{} : lists.front();
    hr = m_taskListWidth.Observe(repeater, m_elements, m_invalidate);
    if (FAILED(hr))
        return LayoutError("frame.observe.items", m_frame, hr);
    double available = 0;
    if (parentSize.width > 0) {
        available = std::max(160.0, parentSize.width - traySize.width - gap - 2 * DockHorizontalInset);
        hr = Set(m_frame, L"FrameworkElement.MaxWidth", std::to_wstring(std::floor(available)));
        if (SUCCEEDED(hr))
            hr = Set(m_frame, L"FrameworkElement.MinWidth",
                     std::to_wstring(std::min(m_taskListWidth.Width(), std::floor(available))));
        if (FAILED(hr)) {
            return hr;
        }
    }
    double contentWidth = frameSize.width + traySize.width + gap;
    if (m_embeddedSurface && available > 0)
        contentWidth = std::min(contentWidth, std::floor(available));
    double contentHeight = m_tray.Id() ? std::max(m_contentHeight, metrics.height) : m_contentHeight;
    auto geometry = ResolveDockGeometry(settings, contentWidth, contentHeight,
                                        parentSize.width > 0 ? parentSize.width : 4096, gap);
    m_height = geometry.height;
    double surfaceWidth = geometry.width;
    if (m_embeddedSurface && available > 0)
        surfaceWidth = std::min(surfaceWidth, std::floor(available));
    for (const auto& element : {m_parent, m_frame, m_tray}) {
        if (!element.Id())
            continue;
        double height = element.Id() == m_parent.Id()                       ? geometry.height
                        : element.Id() == m_frame.Id() && m_embeddedSurface ? geometry.height
                        : element.Id() == m_frame.Id()                      ? m_contentHeight
                                                                            : metrics.height;
        for (const auto& rule : std::vector<StyleRule>{{L"FrameworkElement.Height", std::to_wstring(height)},
                                                       {L"FrameworkElement.VerticalAlignment", L"Center"}}) {
            hr = Set(element, rule.property, rule.value);
            if (FAILED(hr))
                return hr;
        }
    }
    if (m_embeddedSurface && repeater.Id()) {
        for (const auto& rule : std::vector<StyleRule>{
                 {L"FrameworkElement.Height", std::to_wstring(m_contentHeight)},
                 {L"FrameworkElement.VerticalAlignment", L"Center"}}) {
            hr = Set(repeater, rule.property, rule.value);
            if (FAILED(hr))
                return hr;
        }
    }
    if (geometry.contentScale > 1) {
        Element scaleTarget = (m_embeddedSurface && repeater.Id()) ? repeater : m_frame;
        ElementSize scaleSize = frameSize;
        if (m_embeddedSurface && repeater.Id())
            repeater.Size(scaleSize);
        hr = ScaleContent(scaleTarget, {scaleSize.width, m_contentHeight}, geometry.contentScale);
        if (SUCCEEDED(hr))
            hr = ScaleContent(m_tray, {traySize.width, metrics.height}, geometry.contentScale);
    } else {
        hr = m_contentProperties.RestoreAll();
    }
    if (FAILED(hr))
        return hr;
    Element surfaceTray = m_trayRoot;
    if (!surfaceTray.Id()) {
        auto trays = m_elements.Find({L"", L"SystemTrayFrameGrid", m_frame.Id()});
        if (!trays.empty())
            surfaceTray = trays.front();
    }
    XamlHost xamlHost{};
    HWND hostWindow =
        SUCCEEDED(ResolveXamlHost(m_elements, m_frame, xamlHost)) ? xamlHost.window : nullptr;
    hr = m_surface.Apply(m_surfaceHost, surfaceTray, settings, surfaceWidth, geometry.height, hostWindow,
                         !m_embeddedSurface);
    if (FAILED(hr))
        return LayoutError("surface.apply", m_surfaceHost, hr);
    ElementQuery query;
    query.ancestor = m_frame.Id();
    query.name = L"BackgroundFill";
    for (const auto& background : m_elements.Find(query)) {
        ElementInfo info;
        background.Describe(info);
        bool taskbarBackground = false;
        for (unsigned depth = 0; info.parent && depth < 16; ++depth) {
            if (FAILED(m_elements.Get(info.parent).Describe(info))) {
                break;
            }
            if (info.type == L"Taskbar.TaskbarBackground") {
                taskbarBackground = true;
                break;
            }
        }
        if (!taskbarBackground) {
            continue;
        }
        hr = Set(background, L"UIElement.Visibility", L"Collapsed");
        if (FAILED(hr)) {
            return hr;
        }
    }
    auto controls = m_elements.Find({L"", L"ControlCenterButton",
                                     surfaceTray.Id() ? surfaceTray.Id() : m_frame.Id()});
    m_surface.Anchor(controls.empty() ? Element{} : controls.front(), hostWindow);
    return S_OK;
}

HRESULT DockGroup::Restore() {
    m_taskListWidth.Reset();
    m_parentSize.Reset();
    m_frameSize.Reset();
    m_traySize.Reset();
    HRESULT scaled = m_contentProperties.RestoreAll();
    HRESULT tray = m_trayLayout.Restore();
    HRESULT result = m_weather.Restore();
    if (FAILED(scaled))
        result = scaled;
    if (FAILED(tray)) {
        result = tray;
    }
    HRESULT surface = m_surface.Restore();
    if (FAILED(surface)) {
        result = surface;
    }
    HRESULT restored = m_properties.RestoreAll();
    if (FAILED(restored)) {
        result = restored;
    }
    HRESULT layout = m_parentLayout.Restore();
    if (FAILED(layout)) {
        result = layout;
    }
    if (SUCCEEDED(result)) {
        m_weatherResult = S_OK;
        m_initialized = false;
        m_embeddedSurface = false;
        m_surfaceHost = {};
    }
    return result;
}

} // namespace glass
