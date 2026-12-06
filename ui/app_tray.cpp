// The tray icon and the context menu shared by the tray and the ball.

#include "app.hpp"

namespace app {

void show_menu(HWND hwnd, bool tray) {
    if (g.ball_tip) {
        SendMessageW(g.ball_tip, TTM_POP, 0, 0);
        SendMessageW(g.ball_tip, TTM_ACTIVATE, FALSE, 0);
    }
    HMENU menu = CreatePopupMenu();
    if (tray) AppendMenuW(menu, MF_STRING, 5, trw(IsWindowVisible(g.ball) ? "hide" : "show").c_str());
    AppendMenuW(menu, MF_STRING, 1, trw("refresh").c_str());
    AppendMenuW(menu, MF_STRING, 2, trw("settings").c_str());
    AppendMenuW(menu, MF_STRING, 3, trw("resetPosition").c_str());
    AppendMenuW(menu, MF_STRING, 6, trw("reportProblem").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 4, trw("quit").c_str());
    POINT point;
    GetCursorPos(&point);
    SetForegroundWindow(hwnd);
    g.menu_open = true;
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd, nullptr);
    g.menu_open = false;
    DestroyMenu(menu);
    if (g.ball_tip) SendMessageW(g.ball_tip, TTM_ACTIVATE, TRUE, 0);
    // The hide countdown was held while the menu was open; start it again.
    apply_ball(burndot::dialog_closed(g.ball_state, ball_input()));
    if (command == 1) {
        probe_agy(true);
        probe_codex(true);
        probe_claude(true);
        start_refresh();
    }
    else if (command == 2)
        edit_settings();
    else if (command == 3)
        reset_position();
    else if (command == 6)
        open_report();
    else if (command == 4)
        DestroyWindow(g.ball);
    else if (command == 5) {
        if (IsWindowVisible(g.ball)) {
            show_panel(false);
            ShowWindow(g.ball, SW_HIDE);
        } else {
            ShowWindow(g.ball, SW_SHOW);
            show_ball_fully();
            paint_ball();
            start_refresh();
        }
    }
}

void add_tray() {
    g.tray = {};
    g.tray.cbSize = sizeof(g.tray);
    g.tray.hWnd = g.ball;
    g.tray.uID = 1;
    g.tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g.tray.uCallbackMessage = kMsgTray;
    g.tray.hIcon = g.icon;
    trw("title").copy(g.tray.szTip, std::size(g.tray.szTip) - 1);
    g.tray_added = Shell_NotifyIconW(NIM_ADD, &g.tray) == TRUE;
}

// The tray icon is the application icon from the resources (id 1, see ui/version.rc.in).
// The drawn amber dot below is the fallback when the resource cannot be loaded.
HICON make_icon() {
    if (auto* loaded = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                      LR_DEFAULTCOLOR))) {
        return loaded;
    }
    BITMAPV5HEADER header{};
    header.bV5Size = sizeof(header);
    header.bV5Width = 16;
    header.bV5Height = -16;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00FF0000;
    header.bV5GreenMask = 0x0000FF00;
    header.bV5BlueMask = 0x000000FF;
    header.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!color || !bits) return LoadIconW(nullptr, IDI_APPLICATION);
    auto* pixels = static_cast<std::uint32_t*>(bits);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const int dx = x - 7;
            const int dy = y - 7;
            pixels[y * 16 + x] = (dx * dx + dy * dy <= 36) ? 0xFFE0A106u : 0;
        }
    }
    HBITMAP mask = CreateBitmap(16, 16, 1, 1, nullptr);
    ICONINFO info{};
    info.fIcon = TRUE;
    info.hbmColor = color;
    info.hbmMask = mask;
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(color);
    DeleteObject(mask);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

}  // namespace app
