#include "SettingsForm.h"
#include "Resources.h"
#include "controls/Controls.h"
#include <algorithm>
#include <commctrl.h>

namespace glass::gui {
namespace {
const FieldBinding bindings[]{
    {Setting::DockCorner, IDC_CORNER, 1, L"让 Dock 的轮廓更柔和"},
    {Setting::BottomDistance, IDC_BOTTOM_DISTANCE, 1, L"玻璃与内部元素一起移动"},
    {Setting::DockWidth, IDC_DOCK_WIDTH, 1, L"0 为自动，上限为屏幕宽度"},
    {Setting::DockHeight, IDC_DOCK_HEIGHT, 1, L"至少 44 DIP，贴合系统原生高度"},
    {Setting::WindowGap, IDC_WINDOW_GAP, 1, L"窗口在 Dock 上方最大化时生效"},
    {Setting::Blur, IDC_BLUR_RADIUS, 3, L"0 保留原有材质，调大让背景更柔和"},
    {Setting::Refraction, IDC_REFRACTION, 3, L"0 关闭折射，100 为原有强度"},
    {Setting::EdgeWidth, IDC_EDGE_WIDTH, 3, L"控制边缘向内弯曲的范围"},
    {Setting::Dispersion, IDC_DISPERSION, 3, L"0 关闭色散，100 为原有强度"},
    {Setting::Lighting, IDC_LIGHTING, 3, L"调整高光、边缘光与内阴影"},
    {Setting::MaskOpacity, IDC_MASK_OPACITY, 3, L"数值越低，背景的色彩越通透"},
    {Setting::TintOpacity, IDC_TINT_OPACITY, 3, L"Dock 实时玻璃不可用时的替代外观"},
    {Setting::TintColor, IDC_TINT_COLOR, 3, L""},
    {Setting::MaskColor, IDC_MASK_COLOR, 3, L""},
    {Setting::AutoColor, IDC_AUTO_COLOR, 3, L""},
    {Setting::DockEnabled, IDC_DOCK_ENABLED, 0, L""},
    {Setting::ShellEnabled, IDC_SHELL_ENABLED, 0, L""},
    {Setting::ExplorerEnabled, IDC_EXPLORER, 0, L""},
    {Setting::MenuEnabled, IDC_MENUS, 0, L""},
    {Setting::AdaptiveContent, IDC_ADAPTIVE_CONTENT, 1, L""},
    {Setting::DockCrystalGlass, IDC_DOCK_CRYSTAL_GLASS, 1, L""},
    {Setting::Maximize, IDC_MAXIMIZE, 1, L""},
    {Setting::NotificationAboveTaskbar, IDC_NOTIFICATION_ABOVE_TASKBAR, 1, L""},
    {Setting::TrayCorner, IDC_TRAY_CORNER, 1, L"隐藏图标弹窗的圆角"},
    {Setting::StartCorner, IDC_START_CORNER, 1, L"同时应用到搜索面板"},
    {Setting::QuickCorner, IDC_QUICK_CORNER, 1, L"网络、音量等快捷面板"},
    {Setting::NotificationCorner, IDC_NOTIFICATION_CORNER, 1, L"通知与日历面板的圆角"},
    {Setting::ExplorerCorner, IDC_EXPLORER_CORNER, 1, L"沿用系统窗口支持的圆角大小"},
    {Setting::MenuCorner, IDC_MENU_CORNER, 1, L"菜单背景与轮廓使用同一圆角"},
};
std::wstring Text(HWND control) {
    wchar_t value[128]{};
    GetWindowTextW(control, value, std::size(value));
    return value;
}
constexpr window::MaximizeMode Modes[]{window::MaximizeMode::AboveDock, window::MaximizeMode::CoverDock,
                                       window::MaximizeMode::OverlayDock};
} // namespace
std::span<const FieldBinding> FieldBindings() {
    return bindings;
}
const FieldBinding* Binding(int id) {
    auto found =
        std::find_if(std::begin(bindings), std::end(bindings), [id](const auto& b) { return b.id == id; });
    return found == std::end(bindings) ? nullptr : found;
}
int ControlId(Setting field) {
    for (const auto& binding : bindings)
        if (binding.field == field)
            return binding.id;
    return 0;
}
void SettingsForm::Bind(int id, HWND control) {
    if (Binding(id) || id == IDC_MASK_PICK || id == IDC_TINT_PICK)
        m_controls[id] = control;
}
void SettingsForm::Write(const FieldBinding& binding, HWND control) {
    const auto& spec = Spec(binding.field);
    double value = m_draft.Number(binding.field);
    if (spec.kind == FieldKind::Toggle)
        SendMessageW(control, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0);
    else if (binding.field == Setting::Maximize) {
        auto mode = static_cast<window::MaximizeMode>(static_cast<int>(value));
        auto found = std::find(std::begin(Modes), std::end(Modes), mode);
        SendMessageW(control, CB_SETCURSEL, found - std::begin(Modes), 0);
    } else if (binding.field == Setting::ExplorerCorner)
        SendMessageW(control, CB_SETCURSEL, static_cast<int>(value) / 4, 0);
    else {
        auto text = m_draft.Text(binding.field);
        if (Text(control) != text)
            SetWindowTextW(control, text.c_str());
    }
}
void SettingsForm::Refresh(bool materialOnly) {
    m_loading = true;
    for (const auto& binding : bindings)
        if ((!materialOnly || Spec(binding.field).material) && m_controls.contains(binding.id))
            Write(binding, m_controls.at(binding.id));
    m_loading = false;
    Enable(m_busy);
}
void SettingsForm::Show(const AppSettings& settings) {
    m_draft.Replace(settings);
    Refresh();
}
bool SettingsForm::Changed(int id) {
    if (m_loading || !m_controls.contains(id))
        return false;
    const auto* binding = Binding(id);
    if (!binding)
        return false;
    if (binding->field == Setting::MaskColor && m_draft.Number(Setting::AutoColor))
        return false;
    const auto& spec = Spec(binding->field);
    HWND control = m_controls.at(id);
    if (spec.kind == FieldKind::Toggle)
        m_draft.Set(binding->field, SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED);
    else if (spec.kind == FieldKind::Choice) {
        auto selection = SendMessageW(control, CB_GETCURSEL, 0, 0);
        if (selection < 0 || selection >= 3)
            return false;
        m_draft.Set(binding->field,
                    binding->field == Setting::Maximize ? static_cast<int>(Modes[selection]) : selection * 4);
    } else
        m_draft.Set(binding->field, Text(control));
    Enable(m_busy);
    return true;
}
void SettingsForm::Normalize(int id) {
    const auto* binding = Binding(id);
    if (!binding || !m_controls.contains(id) || m_loading)
        return;
    Changed(id);
    if (m_draft.Normalize(binding->field)) {
        m_loading = true;
        Write(*binding, m_controls.at(id));
        m_loading = false;
    }
}
void SettingsForm::Select(GlassComponent component) {
    m_draft.Select(component);
    Refresh(true);
}
void SettingsForm::Enable(bool busy) {
    m_busy = busy;
    for (const auto& [id, control] : m_controls) {
        bool enabled =
            !busy && (!(id == IDC_MASK_COLOR || id == IDC_MASK_PICK) || !m_draft.Number(Setting::AutoColor));
        if (bool(IsWindowEnabled(control)) != enabled)
            EnableWindow(control, enabled);
    }
    for (auto [id, field] :
         {std::pair{IDC_MASK_PICK, Setting::MaskColor}, {IDC_TINT_PICK, Setting::TintColor}}) {
        if (!m_controls.contains(id))
            continue;
        auto color = static_cast<std::uint32_t>(m_draft.Number(field));
        controls::SetButtonSwatch(m_controls.at(id),
                                  RGB((color >> 16) & 255, (color >> 8) & 255, color & 255));
    }
}
void SettingsForm::SetColor(int id, std::uint32_t color) {
    if (const auto* binding = Binding(id)) {
        m_draft.Set(binding->field, color);
        Refresh();
    }
}
std::uint32_t SettingsForm::Color(int id) const {
    const auto* binding = Binding(id);
    if (!binding || Spec(binding->field).kind != FieldKind::Color)
        throw std::invalid_argument("Not a color field");
    return static_cast<std::uint32_t>(m_draft.Number(binding->field));
}
void SettingsForm::WidthLimit(int maximum) {
    m_draft.WidthLimit(maximum);
    if (auto found = m_controls.find(IDC_DOCK_WIDTH); found != m_controls.end()) {
        m_loading = true;
        Write(*Binding(IDC_DOCK_WIDTH), found->second);
        m_loading = false;
    }
}
} // namespace glass::gui
