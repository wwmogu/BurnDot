#pragma once

// Shared state and entry points of the Windows application layer. One global
// App `g` owns the windows, the scan worker, and the shown data; each app_*.cpp
// file handles one concern and win_app.cpp keeps start-up, window class
// registration, and the message loop. Only the window layer includes this.

#include "ball_window.hpp"
#include "panel_window.hpp"
#include "action_strip.hpp"
#include "native_properties.hpp"
#include "settings_window.hpp"
#include "details_window.hpp"
#include "report_window.hpp"
#include "ui_strings.hpp"
#include "access.hpp"
#include "dpi.hpp"
#include "brush_cache.hpp"
#include "surface.hpp"
#include "panel_paint.hpp"
#include "view_text.hpp"
#include "utf.hpp"
#include "burndot/analysis.hpp"
#include "burndot/geometry.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/source.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/refresh_state.hpp"
#include "burndot/ball_state.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <d2d1.h>
#include <dwrite.h>

namespace app {

constexpr UINT kMsgLoaded = WM_APP + 1;
constexpr UINT kMsgTray = WM_APP + 2;
constexpr UINT kMsgAgyDone = WM_APP + 3;
constexpr UINT kMsgCodexDone = WM_APP + 4;
constexpr UINT kMsgClaudeDone = WM_APP + 5;
constexpr int kBallDip = ui::theme::ball_dip;
constexpr int kPanelW = 400;
constexpr int kPanelH = 660;
constexpr int kShadow = ui::theme::shadow;
constexpr UINT_PTR kAnimTimer = 1;
constexpr UINT_PTR kHideTimer = 2;
constexpr UINT_PTR kProgressTimer = 3;
constexpr UINT_PTR kClockTimer = 4;
constexpr UINT_PTR kRefreshTimer = 5;
constexpr UINT_PTR kDwellTimer = 6;
constexpr UINT_PTR kIdleTimer = 7;
constexpr UINT_PTR kFadeTimer = 8;

struct Snapshot {
    int generation = 0;
    bool done = false;
    bool failed = false;
    burndot::Summary summary;
    burndot::ScanStats stats;
    std::vector<burndot::Warning> warnings;
    burndot::Analysis analysis;
};

struct ControlDip {
    HWND hwnd = nullptr;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct ScrollDialog {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    int content_dip = 0;
    int client_dip_w = 0;
    int client_dip_h = 0;
    int scroll = 0;
    DWORD style = 0;
    DWORD exstyle = 0;
    HFONT font = nullptr;
    std::vector<ControlDip> controls;
};

struct App {
    HINSTANCE instance = nullptr;
    HWND ball = nullptr;
    HWND panel = nullptr;
    UINT dpi = 96;
    ui::BallWindow ball_ui;
    bool panel_open = false;
    // The ball and the card are being dragged from the card's header.
    bool pair_dragging = false;
    POINT pair_ball_origin{};  // the ball window's position when that drag began
    POINT pair_last{};         // the pointer offset of its last move
    // While the card's header is dragged, the card keeps this offset from the ball (no side flip).
    POINT card_offset{};
    bool menu_open = false;
    burndot::RefreshState refresh;
    // Copy of refresh.generation that the worker thread reads.
    std::atomic<int> live_generation{0};
    burndot::PanelPeriod view = burndot::PanelPeriod::Today;
    int custom_from = 0;
    int custom_until = 0;
    int expanded = 0;
    // The card lists the sources without usage under its "Inactive (N)" row.
    bool inactive_open = false;
    // The card height, in DIPs, that the panel window was last sized for.
    int card_placed_height = -1;
    // The height the card keeps for every period (measure_card_height); 0 until first measured.
    int card_fixed_height = 0;

    std::atomic<Snapshot*> pending{nullptr};
    std::atomic<int> prog_done[burndot::kSourceCount];
    std::atomic<int> prog_total[burndot::kSourceCount];
    std::atomic<bool> scan_stop{false};
    std::thread worker;
    std::chrono::steady_clock::time_point updated_at{};
    burndot::Settings settings_data;
    // The skin the Skin setting resolved to when it was last read (start-up or Apply). BITE when a
    // local skin failed to load; the setting keeps its value, so fixing the file and applying again works.
    burndot::Skin skin = burndot::builtin_skin();
    std::filesystem::path data_dir;
    burndot::Summary summary;
    burndot::ScanStats stats;
    std::vector<burndot::Warning> warnings;
    // What the Details window shows, built from the same scan as `summary`.
    burndot::Analysis analysis;
    burndot::BallState ball_state;
    // The ball's opacity as shown, in percent, and the fade toward a lower one (kBallFadeMs).
    int ball_alpha = 100;
    int fade_from = 100;
    int fade_to = 100;
    int fade_elapsed = 0;
    bool fading = false;
    // The ball's look at the last paint outside a scan, to wake an idle ball when a failure or the
    // Attention sign appears.
    burndot::BallVisual last_ball_visual = burndot::BallVisual::Ready;
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dwrite = nullptr;
    ui::Surface ball_surface, panel_surface;
    ID2D1DCRenderTarget*& panel_target = panel_surface.target;
    IDWriteTextFormat* ball_font = nullptr;
    IDWriteTextFormat* ball_caption_font = nullptr;
    IDWriteTextFormat* title_font = nullptr;
    IDWriteTextFormat* hero_font = nullptr;
    IDWriteTextFormat* body_font = nullptr;
    IDWriteTextFormat* small_font = nullptr;
    IDWriteTextFormat* tag_font = nullptr;
    IDWriteTextFormat* strong_font = nullptr;
    IDWriteTextFormat* icon_font = nullptr;
    HWND ball_tip = nullptr;
    burndot::PanelModel panel_model;
    burndot::PanelLayout card_layout;
    HDC screen = nullptr;

    HICON icon = nullptr;
    bool tray_added = false;
    NOTIFYICONDATAW tray{};

    ui::PanelWindow card;
    ui::BrushCache panel_colors;
    // The pixel style's text for the ball and the card; its GDI objects go with the surfaces.
    ui::PixelText pixel_text;
    bool have_stats = false;
    ui::SettingsWindow settings_ui;
    ui::DetailsWindow details_ui;
    ScrollDialog choice_ui;
    bool dialog_done = false;
    int dialog_result = 0;
    ui::ReportWindow report;
    HWND& report_window = report.hwnd;
};

extern App g;

using ui::narrow;
using ui::widen;

using ui::grouped;
using ui::money_full;
using ui::money_short;

using ui::adjust_frame;
using ui::dpi_for_monitor;
using ui::work_of;

// win_app.cpp: shared helpers, the ball window procedure, and start-up.
const ui::DialogStyle& dialog_style();
int scale_at(int dip, UINT dpi);
int scale(int dip);
const wchar_t* font_family();
std::wstring trw(const char* id);
HMONITOR monitor_for_ball();
HWND z_order();
void message_box(HWND owner, const std::wstring& text, UINT flags = MB_OK);
int ball_size_px();
LRESULT CALLBACK ball_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
int run_ui(HINSTANCE instance);
// Reads the Skin setting into g.skin: a built-in skin, or a local skin's file from the data folder.
// Called at start-up and when Settings are applied, never on a timer or a file change.
void load_skin_setting();
void apply_theme();

// app_fonts.cpp
void release_format(IDWriteTextFormat*& format);
void rebuild_fonts();

// app_ball.cpp
burndot::BallInput ball_input();
// Whole-monitor rectangles of every monitor except `current`, for the dock-edge checks.
burndot::MonitorRects other_monitors(HMONITOR current);
void apply_ball(const burndot::BallStep& step);
void show_ball_fully();
void release_ball();
// The ball is pressed (a drag may follow): stop its timers, and remember where the card sits.
void press_ball();
// Dragging the ball and the card from the card's header.
void begin_pair_drag();
void move_pair(int dx, int dy);
void end_pair_drag();
// The card window changed DPI and took the rect Windows suggested.
void card_dpi_changed();
// The ball window changed DPI (WM_DPICHANGED with the new DPI).
void ball_dpi_changed(UINT dpi);
void begin_half_hide();
void end_dwell();
void move_ball(int x, int y, bool paint_after);
void remember_position();
void reset_position();
burndot::BallSpot place_ball_from_settings();
void follow_monitors();
std::wstring ball_sentence(const burndot::PanelModel& model);
void paint_ball();
// One step of the ball's fade; presents the surface again without redrawing it.
void fade_ball_tick();

// app_card.cpp
int progress_done();
int progress_total();
std::wstring age_text();
void prepare_card();
// Sets card_fixed_height from the Today, Week and Month layouts of the current numbers.
void measure_card_height();
void paint_panel();
void place_panel_window();
void show_panel(bool open);
void activate_panel(HWND hwnd, int hit);

// app_refresh.cpp
void apply_snapshot();
void start_refresh();

// agy_probe.cpp: Antigravity's account quota through the official agy (#234), when the setting is on.
// manual: the user asked for a refresh, so it may run sooner than the 15-minute rhythm.
void probe_agy(bool manual);
// Handles the probe's completion message on the ball window; false for any other message.
bool handle_agy_message(UINT message, WPARAM wparam);
// The setting was turned on or off: clears a stop and, when on, runs it now.
void agy_setting_changed(bool on);
// Ends a running agy and waits for the probe thread; on quit.
void stop_agy_probe();
std::wstring agy_status_text();

// codex_probe.cpp: Codex's weekly limit from the official codex app-server (#235), the same way.
void probe_codex(bool manual);
bool handle_codex_message(UINT message, WPARAM wparam);
void codex_setting_changed(bool on);
void stop_codex_probe();
std::wstring codex_status_text();

// claude_probe.cpp: Claude's weekly limit from the user's own Claude Code (get_usage, #322), the same way.
void probe_claude(bool manual);
bool handle_claude_message(UINT message, WPARAM wparam);
void claude_setting_changed(bool on);
void stop_claude_probe();
std::wstring claude_status_text();

// app_dialogs.cpp
void layout_dialog(ScrollDialog& dialog);
void place_dialog(ScrollDialog& dialog, int client_dip_w, int client_dip_h);
HWND add_control(ScrollDialog& dialog, const wchar_t* klass, const std::wstring& text, DWORD style, int x, int y, int w,
                 int h, int id);
void destroy_dialog_font(ScrollDialog& dialog);
void copy_wide(HWND owner, const std::wstring& text);
void open_report();
void relabel_documents();
LRESULT CALLBACK choice_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
void report_action(HWND hwnd, const std::wstring& text, int id);
bool ask_custom_dates(int& from, int& until);

// app_setup.cpp
void choose_data_dir();
// `start`: the Settings page to show; empty keeps the last one.
void edit_settings(std::optional<ui::SettingsWindow::Tab> start = std::nullopt);
// Opens the Details window beside the ball and the card, or brings it forward.
void open_details();

// app_tray.cpp
void show_menu(HWND hwnd, bool tray);
void add_tray();
HICON make_icon();

}  // namespace app
