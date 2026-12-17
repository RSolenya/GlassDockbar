#include "SettingsDraft.h"
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <type_traits>

namespace glass::gui {
namespace {
template <auto Access>
constexpr SettingSpec Field(Setting field, const wchar_t* title, FieldKind kind, double minimum,
                            double maximum, bool integral, bool material, double scale) {
    return {field,
            title,
            kind,
            minimum,
            maximum,
            integral,
            material,
            [](const AppSettings& settings, GlassComponent component) -> double {
                return static_cast<double>(Access(settings, component));
            },
            [](AppSettings& settings, GlassComponent component, double value) {
                auto& target = Access(settings, component);
                target = static_cast<std::remove_reference_t<decltype(target)>>(value);
            },
            scale};
}
constexpr SettingSpec fields[]{
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.cornerRadius); }>(
        Setting::DockCorner, L"圆角半径", FieldKind::Number, 0, 48, false, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.bottomDistance); }>(
        Setting::BottomDistance, L"距屏幕底边", FieldKind::Number, 0, Settings::MaxBottomDistance, false,
        false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.width); }>(
        Setting::DockWidth, L"Dock 宽度", FieldKind::Number, 0, Settings::MaxWidth, false, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.height); }>(
        Setting::DockHeight, L"Dock 高度", FieldKind::Number, Settings::MinHeight, Settings::MaxHeight, false,
        false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.desktop.gap); }>(
        Setting::WindowGap, L"窗口间距", FieldKind::Number, 0, 64, false, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.tintOpacity); }>(
        Setting::TintOpacity, L"回退颜色浓度（%）", FieldKind::Number, 0, 100, false, false, 100),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].blurRadius); }>(
        Setting::Blur, L"背景模糊（DIP）", FieldKind::Number, 0, GlassSettings::MaxBlurRadius, true, true, 1),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].tuning.refraction); }>(
        Setting::Refraction, L"折射强度（%）", FieldKind::Number, 0, 200, true, true, 1),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].tuning.edgeWidth); }>(
        Setting::EdgeWidth, L"折射边缘宽度（%）", FieldKind::Number, 1, 200, true, true, 1),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].tuning.dispersion); }>(
        Setting::Dispersion, L"色散强度（%）", FieldKind::Number, 0, 200, true, true, 1),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].tuning.lighting); }>(
        Setting::Lighting, L"光影强度（%）", FieldKind::Number, 0, 200, true, true, 1),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].maskOpacity); }>(
        Setting::MaskOpacity, L"颜色遮罩浓度（%）", FieldKind::Number, 0, 100, false, true, 100),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.tintColor); }>(
        Setting::TintColor, L"回退颜色", FieldKind::Color, 0, 16777215, true, false, 1),
    Field<[](auto& s, GlassComponent c) -> decltype(auto) { return (s.glass[c].maskColor); }>(
        Setting::MaskColor, L"遮罩颜色", FieldKind::Color, 0, 16777215, true, true, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dockEnabled); }>(
        Setting::DockEnabled, L"任务栏 Dock", FieldKind::Toggle, 0, 1, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.shellGlass); }>(
        Setting::ShellEnabled, L"系统面板", FieldKind::Toggle, 0, 1, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.explorerGlass); }>(
        Setting::ExplorerEnabled, L"文件管理器", FieldKind::Toggle, 0, 1, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.contextMenuGlass); }>(
        Setting::MenuEnabled, L"右键菜单", FieldKind::Toggle, 0, 1, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dock.adaptiveContent); }>(
        Setting::AdaptiveContent, L"内容自适应", FieldKind::Toggle, 0, 1, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.dockCrystalGlass); }>(
        Setting::DockCrystalGlass, L"任务栏通透与阴影", FieldKind::Toggle, 0, 1, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.desktop.mode); }>(
        Setting::Maximize, L"最大化行为", FieldKind::Choice, 0, 2, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.notificationAboveTaskbar); }>(
        Setting::NotificationAboveTaskbar, L"通知与日历避开任务栏", FieldKind::Toggle, 0, 1, true, false,
        1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.corners[SurfaceCorner::Tray]); }>(
        Setting::TrayCorner, L"托盘", FieldKind::Number, 0, 48, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.corners[SurfaceCorner::Start]); }>(
        Setting::StartCorner, L"开始菜单", FieldKind::Number, 0, 48, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) {
        return (s.corners[SurfaceCorner::QuickSettings]);
    }>(Setting::QuickCorner, L"快捷设置", FieldKind::Number, 0, 48, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.corners[SurfaceCorner::Notification]); }>(
        Setting::NotificationCorner, L"通知 / 日历", FieldKind::Number, 0, 48, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.corners[SurfaceCorner::Explorer]); }>(
        Setting::ExplorerCorner, L"文件窗口", FieldKind::Choice, 0, 8, true, false, 1),
    Field<[](auto& s, GlassComponent) -> decltype(auto) { return (s.corners[SurfaceCorner::Menu]); }>(
        Setting::MenuCorner, L"右键菜单", FieldKind::Number, 0, 48, true, false, 1),
    {Setting::AutoColor, L"自动配色", FieldKind::Toggle, 0, 1, true, true,
     [](const AppSettings& s, GlassComponent c) -> double {
         return s.glass[c].maskColor == GlassSettings::AutoColor;
     },
     nullptr},
};
std::string Utf8(const std::wstring& value) {
    int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0,
                                   nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), size,
                        nullptr, nullptr);
    return result;
}
} // namespace
const SettingSpec& Spec(Setting field) {
    auto found = std::find_if(std::begin(fields), std::end(fields),
                              [field](const auto& spec) { return spec.field == field; });
    if (found == std::end(fields))
        throw std::invalid_argument("Unknown setting");
    return *found;
}
std::optional<double> ParseNumber(std::wstring_view text) {
    std::wstring input(text);
    wchar_t* end = nullptr;
    double value = std::wcstod(input.c_str(), &end);
    if (end == input.c_str())
        return {};
    while (std::iswspace(*end))
        ++end;
    return !*end && std::isfinite(value) ? std::optional(value) : std::nullopt;
}
void SettingsDraft::Replace(const AppSettings& settings) {
    m_value = settings;
    m_invalid.clear();
    for (unsigned i = 0; i < m_colors.size(); ++i) {
        auto color = settings.glass.values[i].maskColor;
        m_colors[i] = color == GlassSettings::AutoColor ? 0xFFFFFF : color;
    }
}
void SettingsDraft::MarkSaved() {
    m_saved = Read();
}
bool SettingsDraft::Dirty() const {
    return m_value != m_saved || !m_invalid.empty();
}
double SettingsDraft::Maximum(const SettingSpec& spec) const {
    return spec.field == Setting::DockWidth ? std::min(spec.maximum, m_widthLimit) : spec.maximum;
}
double SettingsDraft::Number(Setting field) const {
    if (field == Setting::MaskColor && m_value.glass[m_component].maskColor == GlassSettings::AutoColor)
        return m_colors[static_cast<unsigned>(m_component)];
    const auto& spec = Spec(field);
    return spec.read(m_value, m_component) * spec.scale;
}
std::wstring SettingsDraft::Text(Setting field) const {
    if (auto invalid = m_invalid.find(field); invalid != m_invalid.end())
        return invalid->second;
    wchar_t text[32]{};
    if (Spec(field).kind == FieldKind::Color)
        std::swprintf(text, std::size(text), L"#%06X", static_cast<unsigned>(Number(field)));
    else
        std::swprintf(text, std::size(text), L"%.6g", Number(field));
    return text;
}
bool SettingsDraft::Set(Setting field, std::wstring_view text) {
    const auto& spec = Spec(field);
    std::optional<double> value;
    if (spec.kind == FieldKind::Color) {
        if (text.size() == 7 && text.front() == L'#' &&
            text.find_first_not_of(L"0123456789abcdefABCDEF", 1) == text.npos)
            value = std::stoul(std::wstring(text.substr(1)), nullptr, 16);
    } else
        value = ParseNumber(text);
    if (!value || *value < spec.minimum || *value > Maximum(spec) ||
        (field == Setting::ExplorerCorner && *value != 0 && *value != 4 && *value != 8)) {
        m_invalid[field] = text;
        return false;
    }
    if (field == Setting::AutoColor) {
        m_value.glass[m_component].maskColor =
            *value ? GlassSettings::AutoColor : m_colors[static_cast<unsigned>(m_component)];
        if (*value)
            m_invalid.erase(Setting::MaskColor);
    } else {
        spec.write(m_value, m_component, (spec.integral ? std::round(*value) : *value) / spec.scale);
        if (field == Setting::MaskColor)
            m_colors[static_cast<unsigned>(m_component)] = static_cast<std::uint32_t>(*value);
    }
    m_invalid.erase(field);
    return true;
}
void SettingsDraft::Set(Setting field, double value) {
    if (Spec(field).kind == FieldKind::Color) {
        wchar_t color[8]{};
        std::swprintf(color, std::size(color), L"#%06X", static_cast<unsigned>(value));
        Set(field, std::wstring_view(color));
    } else
        Set(field, std::to_wstring(value));
}
bool SettingsDraft::Normalize(Setting field) {
    const auto& spec = Spec(field);
    auto value = ParseNumber(Text(field));
    if (spec.kind != FieldKind::Number || !value)
        return false;
    Set(field, std::clamp(*value, spec.minimum, Maximum(spec)));
    return true;
}
const AppSettings& SettingsDraft::Read() const {
    if (!m_invalid.empty()) {
        auto field = m_invalid.begin()->first;
        const auto& spec = Spec(field);
        auto message =
            std::wstring(spec.title) +
            (spec.kind == FieldKind::Color ? L"需要填写为 #RRGGBB" : L"需要填写有效范围内的数字");
        throw SettingError(field, Utf8(message));
    }
    if (!m_value.IsValid())
        throw std::runtime_error("Invalid settings draft");
    return m_value;
}
void SettingsDraft::Select(GlassComponent component) {
    if (component >= GlassComponent::Count)
        throw std::invalid_argument("Unknown material component");
    for (const auto& [field, text] : m_invalid)
        if (Spec(field).material)
            throw SettingError(field, "请填写有效的材质参数，再切换组件");
    m_component = component;
}
void SettingsDraft::WidthLimit(double maximum) {
    m_widthLimit = std::clamp(maximum, 0.0, double(Settings::MaxWidth));
    if (m_value.dock.width > m_widthLimit)
        m_value.dock.width = m_widthLimit;
}
} // namespace glass::gui
