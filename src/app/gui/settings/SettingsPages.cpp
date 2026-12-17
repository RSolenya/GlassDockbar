#include "SettingsPages.h"
#include "SettingsFields.h"
#include "preview/PreviewCatalog.h"
#include <algorithm>
#include <commctrl.h>

namespace glass::gui {
void SettingsPages::Create(HWND content, HWND appearance, const CreateControl& create) {
    m_content = content;
    m_appearancePanel = appearance;
    auto Add = [&](const wchar_t* type, const wchar_t* text, int id, DWORD style, int page,
                   Font font = Font::BodyLarge) { return create(type, text, id, style, page, font); };
    auto Label = [&](const wchar_t* title, const wchar_t* detail, int id, int page) {
        Add(L"STATIC", title, id + LabelOffset, SS_LEFT | SS_ENDELLIPSIS, page);
        Add(L"STATIC", detail, id + HintOffset, SS_LEFT | SS_ENDELLIPSIS, page, Font::BodyMedium);
    };
    for (const auto& field : Numbers) {
        Label(field.title, field.hint, field.id, field.page);
        auto edit = Add(L"EDIT", L"", field.id, ES_AUTOHSCROLL | ES_RIGHT | WS_TABSTOP, field.page);
        SendMessageW(edit, EM_SETLIMITTEXT, 16, 0);
        auto slider = Add(TRACKBAR_CLASSW, field.title, field.id + SliderOffset,
                          TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, field.page);
        SendMessageW(slider, TBM_SETRANGEMIN, FALSE, field.minimum);
        SendMessageW(slider, TBM_SETRANGEMAX, TRUE, field.maximum);
    }
    for (int id : {IDC_MASK_COLOR, IDC_TINT_COLOR}) {
        bool mask = id == IDC_MASK_COLOR;
        Label(mask ? L"遮罩颜色" : L"回退颜色",
              mask ? L"为实时玻璃叠加一层柔和的色彩" : L"Dock 背景不可用时的亚克力颜色", id, 3);
        auto edit = Add(L"EDIT", L"", id, ES_AUTOHSCROLL | WS_TABSTOP, 3);
        SendMessageW(edit, EM_SETLIMITTEXT, 7, 0);
        Add(L"BUTTON", mask ? L"选择遮罩颜色" : L"选择回退颜色", mask ? IDC_MASK_PICK : IDC_TINT_PICK,
            BS_PUSHBUTTON | WS_TABSTOP, 3);
    }
    for (int id : {IDC_AUTO_COLOR, IDC_DOCK_ENABLED, IDC_SHELL_ENABLED, IDC_EXPLORER, IDC_MENUS}) {
        int page = id == IDC_AUTO_COLOR ? 3 : 0;
        const auto* label = id == IDC_AUTO_COLOR      ? L"自动跟随颜色"
                            : id == IDC_DOCK_ENABLED  ? L"任务栏 Dock"
                            : id == IDC_SHELL_ENABLED ? L"系统面板"
                            : id == IDC_EXPLORER      ? L"文件管理器"
                                                      : L"右键菜单";
        const auto* hint = id == IDC_AUTO_COLOR      ? L"沿用系统与各组件的配色"
                           : id == IDC_DOCK_ENABLED  ? L"关闭后保留系统任务栏"
                           : id == IDC_SHELL_ENABLED ? L"开始、搜索与通知等面板"
                           : id == IDC_EXPLORER      ? L"文件窗口的通透背景"
                                                     : L"桌面右键主菜单与子菜单的玻璃背景";
        Label(label, hint, id, page);
        Add(L"BUTTON", label, id, BS_AUTOCHECKBOX | WS_TABSTOP, page);
    }
    Label(L"内容自适应缩放", L"等比放大图标与托盘，保留固定内边距", IDC_ADAPTIVE_CONTENT, 1);
    Add(L"BUTTON", L"内容自适应缩放", IDC_ADAPTIVE_CONTENT, BS_AUTOCHECKBOX | WS_TABSTOP, 1);
    Label(L"任务栏通透与阴影", L"通透玻璃加外投影，关闭复原", IDC_DOCK_CRYSTAL_GLASS, 1);
    Add(L"BUTTON", L"任务栏通透与阴影", IDC_DOCK_CRYSTAL_GLASS, BS_AUTOCHECKBOX | WS_TABSTOP, 1);
    Label(L"添加到 Windows 启动项", L"登录时在后台启用已保存的效果", IDC_STARTUP, 1);
    Add(L"BUTTON", L"添加到 Windows 启动项", IDC_STARTUP, BS_AUTOCHECKBOX | WS_TABSTOP, 1);
    Add(L"BUTTON", L"系统启动设置", IDC_STARTUP_ACTION, BS_PUSHBUTTON | WS_TABSTOP, 1);
    Label(L"窗口最大化时", L"选择窗口与 Dock 的相处方式", IDC_MAXIMIZE, 1);
    Add(L"COMBOBOX", L"窗口最大化时", IDC_MAXIMIZE,
        CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, 1);
    for (const auto* name : {L"在 Dock 上方保留空间", L"最大化窗口覆盖 Dock", L"Dock 叠加在窗口上方"})
        SendMessageW(Find(IDC_MAXIMIZE), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    Label(L"通知与日历避开任务栏", L"开启上抬留空，关闭贴近底边",
          IDC_NOTIFICATION_ABOVE_TASKBAR, 1);
    Add(L"BUTTON", L"通知与日历避开任务栏", IDC_NOTIFICATION_ABOVE_TASKBAR,
        BS_AUTOCHECKBOX | WS_TABSTOP, 1);
    Label(L"文件窗口", L"沿用系统窗口支持的圆角大小", IDC_EXPLORER_CORNER, 1);
    auto corners = Add(L"COMBOBOX", L"文件窗口圆角", IDC_EXPLORER_CORNER,
                       CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, 1);
    for (const auto* name : {L"直角", L"小圆角 · 4 DIP", L"圆角 · 8 DIP"})
        SendMessageW(corners, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    Add(L"BUTTON", L"查看许可", IDC_LICENSES, BS_PUSHBUTTON | WS_TABSTOP, 2);
    Add(L"BUTTON", L"详细记录 5 分钟", IDC_DIAG_DETAIL, BS_PUSHBUTTON | WS_TABSTOP, 2);
    Add(L"BUTTON", L"导出诊断包", IDC_DIAG_EXPORT, BS_PUSHBUTTON | WS_TABSTOP, 2);
}

int SettingsPages::Height(int page) {
    return page == 0   ? AppearanceTop - 100 + AppearanceHeight
           : page == 1 ? CornersTop - 100 + 58 * static_cast<int>(std::size(CornerFields)) + 40
                       : 560;
}
RECT SettingsPages::Rect(int x, int y, int width, int height) const {
    return {Scale(x), Scale(y), Scale(x + width), Scale(y + height)};
}
void SettingsPages::Place(int id, int x, int y, int width, int height) {
    HWND control = Find(id);
    x -= SidebarWidth + Margin;
    y -= GetParent(control) == m_appearancePanel ? AppearanceTop : 100;
    RECT before{};
    GetWindowRect(control, &before);
    MapWindowPoints(nullptr, GetParent(control), reinterpret_cast<POINT*>(&before), 2);
    auto target = Rect(x, y, width, height);
    if (!EqualRect(&before, &target))
        SetWindowPos(control, nullptr, target.left, target.top, target.right - target.left,
                     target.bottom - target.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS);
}
void SettingsPages::Row(int id, int top, int height) {
    int left = SidebarWidth + Margin, right = m_width - Margin;
    int labelWidth = std::min(300, right - left - 330);
    Place(id + LabelOffset, left + 24, top + 11, labelWidth, 22);
    Place(id + HintOffset, left + 24, top + 33, labelWidth, 20);
    auto numeric = std::find_if(std::begin(Numbers), std::end(Numbers),
                                [id](const auto& field) { return field.id == id; });
    if (numeric != std::end(Numbers)) {
        Place(id + SliderOffset, right - 282, top + (height - 30) / 2, 156, 30);
        Place(id, right - 96, top + (height - 22) / 2, 48, 22);
    } else if (id == IDC_MAXIMIZE || id == IDC_EXPLORER_CORNER) {
        Place(id, right - 252, top + 17, 228, 180);
        SendMessageW(Find(id), CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), Scale(30));
        SendMessageW(Find(id), CB_SETITEMHEIGHT, 0, Scale(42));
    } else if (id == IDC_MASK_COLOR || id == IDC_TINT_COLOR) {
        Place(id, right - 184, top + 22, 88, 22);
        Place(id == IDC_MASK_COLOR ? IDC_MASK_PICK : IDC_TINT_PICK, right - 72, top + 14, 48, 36);
    } else {
        Place(id, right - 74, top + (height - 34) / 2, 50, 34);
    }
}

void SettingsPages::Layout(int page, int width) {
    m_page = page;
    m_width = width;
    int left = SidebarWidth + Margin, tile = (width - left - Margin - 12) / 2;
    if (m_page == 0) {
        for (int i = 0; i < 4; ++i) {
            int x = left + i % 2 * (tile + 12), y = 130 + i / 2 * 82;
            Place(Targets[i] + LabelOffset, x + 16, y + 14, tile - 86, 22);
            Place(Targets[i] + HintOffset, x + 16, y + 39, tile - 32, 20);
            Place(Targets[i], x + tile - 66, y + 8, 50, 34);
        }
        for (int row = 0; row < static_cast<int>(std::size(MaterialFields)); ++row)
            Row(MaterialFields[row], AppearanceTop + row * 64, 64);
        Row(IDC_TINT_COLOR, AppearanceTop + 546, 64);
        Row(IDC_TINT_OPACITY, AppearanceTop + 610, 64);
    } else if (m_page == 1) {
        for (int row = 0; row < static_cast<int>(std::size(DockFields)); ++row)
            Row(DockFields[row], 130 + row * 58);
        Row(IDC_ADAPTIVE_CONTENT, 362);
        Row(IDC_DOCK_CRYSTAL_GLASS, 420);
        Row(IDC_MAXIMIZE, BehaviorTop, 64);
        Row(IDC_WINDOW_GAP, BehaviorTop + 64, 64);
        Row(IDC_NOTIFICATION_ABOVE_TASKBAR, BehaviorTop + 128, 58);
        Row(IDC_STARTUP, StartupTop);
        Place(IDC_STARTUP_ACTION, width - Margin - 216, StartupTop + 12, 126, 34);
        for (int row = 0; row < static_cast<int>(std::size(CornerFields)); ++row)
            Row(CornerFields[row], CornersTop + row * 58);
    } else {
        Place(IDC_LICENSES, m_width - 174, 378, 118, 36);
        Place(IDC_DIAG_DETAIL, left + 24, 582, 160, 36);
        Place(IDC_DIAG_EXPORT, left + 200, 582, 132, 36);
    }
}
void SettingsPages::Field(HDC dc, int id, int invalid) const {
    RECT area{};
    HWND control = Find(id);
    GetWindowRect(control, &area);
    MapWindowPoints(nullptr, m_content, reinterpret_cast<POINT*>(&area), 2);
    OffsetRect(&area, Scale(SidebarWidth + Margin), Scale(100));
    InflateRect(&area, Scale(12), Scale(7));
    COLORREF border = id == invalid           ? m_theme.Colors().Danger
                      : GetFocus() == control ? m_theme.Colors().Accent
                                              : m_theme.Colors().Field;
    m_theme.Round(dc, area, Scale(7), m_theme.Colors().Field, border);
}

void SettingsPages::Paint(HDC dc, int invalid, GlassComponent component) const {
    auto fill = [&](RECT area, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    };
    RECT viewport{};
    GetClientRect(m_content, &viewport);
    fill(viewport, m_theme.Colors().Background);
    int left = SidebarWidth + Margin, width = m_width - left - Margin;
    auto card = [&](int top, int height) {
        m_theme.Round(dc, Rect(left, top, width, height), Scale(12), m_theme.Colors().Card,
                      m_theme.Colors().Card);
    };
    auto heading = [&](int top, const wchar_t* text) {
        m_theme.Text(dc, Rect(left, top, width, 24), text, m_theme.Colors().Text, Font::TitleMedium);
    };
    int saved = SaveDC(dc);

    SetViewportOrgEx(dc, -Scale(left), -Scale(100), nullptr);
    if (m_page == 0) {
        heading(100, L"应用到哪些地方");
        auto title = std::wstring(preview::Component(component).name) + L"材质";
        heading(298, title.c_str());
        int tile = (width - 12) / 2;
        for (int i = 0; i < 4; ++i)
            m_theme.Round(dc, Rect(left + i % 2 * (tile + 12), 130 + i / 2 * 82, tile, 72), Scale(10),
                          m_theme.Colors().Card, m_theme.Colors().Card);
    } else if (m_page == 1) {
        heading(100, L"Dock 布局");
        card(130, 58 * (static_cast<int>(std::size(DockFields)) + 2));
        for (int id : DockFields) {
            Field(dc, id, invalid);
            RECT area{};
            GetWindowRect(Find(id), &area);
            MapWindowPoints(nullptr, m_content, reinterpret_cast<POINT*>(&area), 2);
            OffsetRect(&area, Scale(left), Scale(100));
            m_theme.Text(dc, {area.right + Scale(18), area.top, area.right + Scale(48), area.bottom}, L"DIP",
                         m_theme.Colors().Muted, Font::BodyMedium);
        }
        heading(BehaviorTop - 32, L"窗口与面板行为");
        card(BehaviorTop, 186);
        Field(dc, IDC_WINDOW_GAP, invalid);
        heading(StartupTop - 32, L"启动");
        card(StartupTop, 58);
        heading(CornersTop - 32, L"各区域圆角");
        card(CornersTop, 58 * static_cast<int>(std::size(CornerFields)));
        for (int row = 0; row < static_cast<int>(std::size(CornerFields)); ++row) {
            int id = CornerFields[row];
            if (id == IDC_EXPLORER_CORNER)
                continue;
            Field(dc, id, invalid);
            m_theme.Text(dc, Rect(m_width - Margin - 30, CornersTop + 18 + row * 58, 30, 22), L"DIP",
                         m_theme.Colors().Muted, Font::BodyMedium);
        }
        m_theme.Text(dc, Rect(left, CornersTop + 364, width, 20),
                     L"保存并应用后改变实际桌面，图标数量以任务栏为准", m_theme.Colors().Muted,
                     Font::BodyMedium);
    } else {
        card(104, 214);
        m_icon.Draw(dc, Rect(left + 28, 132, 54, 54));
        m_theme.Text(dc, Rect(left + 100, 134, width - 130, 30), L"GlassDock", m_theme.Colors().Text,
                     Font::TitleLarge);
        m_theme.Text(dc, Rect(left + 100, 170, width - 130, 22), L"版本 0.1.0", m_theme.Colors().Muted,
                     Font::BodyMedium);
        m_theme.Text(dc, Rect(left + 28, 218, width - 56, 74),
                     L"为 Windows "
                     L"任务栏、窗口与菜单增添轻盈的玻璃质感\n\n从一处调整桌面外观，配置保存在程序目录中",
                     m_theme.Colors().Muted, Font::BodyLarge, DT_LEFT | DT_WORDBREAK);
        card(344, 104);
        m_theme.Text(dc, Rect(left + 24, 366, width - 200, 24), L"开源许可", m_theme.Colors().Text,
                     Font::TitleMedium);
        m_theme.Text(dc, Rect(left + 24, 397, width - 200, 20), L"查看第三方组件的版权与许可声明",
                     m_theme.Colors().Muted, Font::BodyMedium);
        card(474, 170);
        m_theme.Text(dc, Rect(left + 24, 494, width - 48, 24), L"问题诊断", m_theme.Colors().Text,
                     Font::TitleMedium);
        m_theme.Text(dc, Rect(left + 24, 528, width - 48, 42),
                     L"遇到问题时开启详细记录，复现后导出诊断包\n仅保存到本机，发送前可以自行检查内容",
                     m_theme.Colors().Muted, Font::BodyMedium, DT_LEFT | DT_WORDBREAK);
    }
    RestoreDC(dc, saved);
}

void SettingsPages::PaintAppearance(HDC dc, int invalid) const {
    RECT bounds{};
    GetClientRect(m_appearancePanel, &bounds);
    SetDCBrushColor(dc, m_theme.Colors().Background);
    FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    int left = SidebarWidth + Margin, width = m_width - left - Margin;
    int saved = SaveDC(dc);
    SetViewportOrgEx(dc, -Scale(left), -Scale(AppearanceTop), nullptr);
    m_theme.Round(dc, Rect(left, AppearanceTop, width, 512), Scale(12), m_theme.Colors().Card,
                  m_theme.Colors().Card);
    m_theme.Round(dc, Rect(left, AppearanceTop + 546, width, 128), Scale(12), m_theme.Colors().Card,
                  m_theme.Colors().Card);
    m_theme.Text(dc, Rect(left, AppearanceTop + 520, width, 24), L"Dock 亚克力回退", m_theme.Colors().Text,
                 Font::TitleMedium);
    for (int id : {IDC_BLUR_RADIUS, IDC_REFRACTION, IDC_EDGE_WIDTH, IDC_DISPERSION, IDC_LIGHTING,
                   IDC_MASK_COLOR, IDC_MASK_OPACITY, IDC_TINT_COLOR, IDC_TINT_OPACITY})
        Field(dc, id, invalid);
    RestoreDC(dc, saved);
}

} // namespace glass::gui
