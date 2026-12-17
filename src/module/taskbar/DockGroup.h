#pragma once

#include "DockSurface.h"
#include "TaskListWidth.h"
#include "TrayLayout.h"
#include "WeatherWidget.h"
#include "module/elements/PropertyStore.h"
#include "module/xaml/GridLayout.h"
#include "module/xaml/SizeObserver.h"

namespace glass {

class DockGroup {
public:
    DockGroup(ElementRegistry& elements, Element frame, Element tray, std::function<void()> invalidate);
    ~DockGroup();
    bool Matches(const Element& tray) const;
    void OnChanged(ElementChange change, const Element& element);
    HRESULT Apply(const Settings& settings);
    HRESULT Restore();
    double Height() const {
        return m_height;
    }
    bool Contains(ElementId id) const {
        return m_properties.Contains(id) || m_contentProperties.Contains(id) || m_weather.Contains(id) ||
               m_trayLayout.Contains(id);
    }

private:
    HRESULT Initialize();
    HRESULT Arrange();
    HRESULT ScaleContent(const Element& element, ElementSize size, double scale);
    HRESULT Set(const Element& element, const std::wstring& property, const std::wstring& value,
                bool objectValue = false);
    ElementRegistry& m_elements;
    Element m_frame;
    Element m_tray;
    Element m_parent;
    Element m_surfaceHost;
    Element m_trayRoot;
    std::function<void()> m_invalidate;
    PropertyStore m_properties;
    PropertyStore m_contentProperties;
    GridLayout m_parentLayout;
    TrayLayout m_trayLayout;
    DockSurface m_surface;
    WeatherWidget m_weather;
    SizeObserver m_parentSize;
    SizeObserver m_frameSize;
    SizeObserver m_traySize;
    TaskListWidth m_taskListWidth;
    HRESULT m_weatherResult = S_OK;
    bool m_initialized = false;
    bool m_embeddedSurface = false;
    double m_contentHeight = 48;
    double m_height = 60;
};

}
