#pragma once
#include "Resources.h"
#include "SettingsForm.h"
#include <vector>

namespace glass::gui {
inline constexpr int SidebarWidth = 176, Margin = 32, LabelOffset = 4000, HintOffset = 5000,
                     SliderOffset = 3000;
inline constexpr int BehaviorTop = 534, StartupTop = 778, CornersTop = StartupTop + 116, AppearanceTop = 338;
inline constexpr int AppearanceHeight = 688;
inline constexpr int MaterialFields[]{IDC_BLUR_RADIUS, IDC_REFRACTION, IDC_EDGE_WIDTH, IDC_DISPERSION,
                                      IDC_LIGHTING,    IDC_AUTO_COLOR, IDC_MASK_COLOR, IDC_MASK_OPACITY};

inline constexpr int DockFields[]{IDC_DOCK_WIDTH, IDC_DOCK_HEIGHT, IDC_BOTTOM_DISTANCE, IDC_CORNER};
inline constexpr int CornerFields[]{IDC_TRAY_CORNER,         IDC_START_CORNER,    IDC_QUICK_CORNER,
                                    IDC_NOTIFICATION_CORNER, IDC_EXPLORER_CORNER, IDC_MENU_CORNER};
struct Numeric {
    int id, page, maximum;
    const wchar_t* title;
    const wchar_t* hint;
    int minimum = 0;
};
inline const auto Numbers = [] {
    std::vector<Numeric> numbers;
    for (const auto& binding : FieldBindings()) {
        const auto& spec = Spec(binding.field);
        if (spec.kind == FieldKind::Number)
            numbers.push_back({binding.id, binding.page, static_cast<int>(spec.maximum), spec.title,
                               binding.hint, static_cast<int>(spec.minimum)});
    }
    return numbers;
}();
inline constexpr int Targets[]{IDC_DOCK_ENABLED, IDC_SHELL_ENABLED, IDC_EXPLORER, IDC_MENUS};

inline GlassComponent CornerComponent(int id) {
    switch (id) {
    case IDC_TRAY_CORNER:
        return GlassComponent::Tray;
    case IDC_START_CORNER:
        return GlassComponent::Start;
    case IDC_QUICK_CORNER:
        return GlassComponent::QuickSettings;
    case IDC_NOTIFICATION_CORNER:
        return GlassComponent::Notification;
    case IDC_EXPLORER_CORNER:
        return GlassComponent::Explorer;
    case IDC_MENU_CORNER:
        return GlassComponent::Menu;
    default:
        return GlassComponent::Dock;
    }
}
} // namespace glass::gui
