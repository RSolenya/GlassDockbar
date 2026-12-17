#include "EffectHost.h"
#include "taskbar/DockSurface.h"
#include "taskbar/TaskbarInstance.h"
#include "shell/QuickSettings.h"
#include "shell/NotificationCenter.h"
#include "shell/StartMenu.h"
#include "shell/SearchPanel.h"
#include <tuple>

namespace glass {
struct EffectHost::State {
    TaskbarInstance taskbar;
    QuickSettings quick;
    NotificationCenter notification;
    StartMenu start;
    SearchPanel search;
    State(ElementRegistry& elements, const std::function<void()>& invalidate)
        : taskbar(elements, invalidate), quick(elements, invalidate), notification(elements, invalidate),
          start(elements, invalidate), search(elements, invalidate) {}
    auto Panels() {
        return std::tie(notification, quick, start, search);
    }
    unsigned PanelCount() {
        return std::apply([](auto&... panel) { return (panel.Count() + ...); }, Panels());
    }
};
bool EffectHost::IsRootType(std::wstring_view type) {
    return TaskbarInstance::IsRootType(type) || QuickSettings::IsRootType(type) ||
           NotificationCenter::IsRootType(type) || StartMenu::IsRootType(type) ||
           SearchPanel::IsRootType(type);
}
EffectHost::EffectHost(ElementRegistry& elements, std::function<void()> invalidate)
    : m_state(std::make_unique<State>(elements, invalidate)) {}
EffectHost::~EffectHost() = default;
HRESULT EffectHost::Restore() {
    HRESULT result = m_state->taskbar.Restore();
    std::apply(
        [&](auto&... panel) {
            auto restore = [&](auto& target) {
                HRESULT hr = target.Restore();
                if (FAILED(hr))
                    result = hr;
            };
            (restore(panel), ...);
        },
        m_state->Panels());
    return result;
}
HRESULT EffectHost::Apply(const Settings& settings, std::uint32_t flags, HRESULT result) {
    DockSurface::SetCrystalMode((flags & DockCrystalGlass) != 0);
    if (SUCCEEDED(result))
        result = m_state->taskbar.Apply(settings, (flags & DockEffect) != 0);
    if (flags & (DockEffect | ShellGlass)) {
        const bool shell = (flags & ShellGlass) != 0;
        const bool dock = (flags & DockEffect) != 0;
        const bool avoidTaskbar = (flags & NotificationAboveTaskbar) != 0;
        HRESULT hr = m_state->notification.Apply(settings, shell, avoidTaskbar, dock);
        if (FAILED(hr))
            result = hr;
        auto applyOther = [&](auto& target) {
            HRESULT panelHr = target.Apply(settings, shell);
            if (FAILED(panelHr))
                result = panelHr;
        };
        applyOther(m_state->quick);
        applyOther(m_state->start);
        applyOther(m_state->search);
    }
    return result;
}
unsigned EffectHost::FrameCount() const {
    return m_state->taskbar.FrameCount() + m_state->PanelCount();
}
unsigned EffectHost::StyledCount() const {
    return m_state->taskbar.StyledCount() + m_state->PanelCount();
}
unsigned EffectHost::Failures() const {
    return m_state->taskbar.Failures();
}
} // namespace glass
