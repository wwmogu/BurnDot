#include "settings_window.hpp"
#include "native_properties.hpp"
#include "utf.hpp"
#include "ui_strings.hpp"
#include "burndot/zones.hpp"
#include <windowsx.h>
#include <cstdlib>
#include <iterator>
#include <string>
#include "burndot/geometry.hpp"
#include "burndot/ball_readout.hpp"
#include "burndot/i18n.hpp"
#include "burndot/price_update.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/skin_store.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include <algorithm>

namespace ui {
namespace {
constexpr UINT kPriceDone = WM_APP + 8;
// Control ids, one per control. Captions that nothing looks up by id share kNoId. Apply and Close keep
// IDOK and IDCANCEL, so Enter and Esc reach them.
constexpr int kNoId = 0;
constexpr int kApply = IDOK;
constexpr int kClose = IDCANCEL;
constexpr int kBrowse = 3;
constexpr int kUpdatePrices = 4;
constexpr int kLanguage = 10;
constexpr int kCostMode = 11;
constexpr int kTimeZone = 12;
constexpr int kWeekStart = 13;
constexpr int kDataPath = 14;
constexpr int kAlwaysOnTop = 15;
constexpr int kOpacity = 16;
// The idle opacity choices; 100% never fades.
constexpr int kIdleOpacities[] = {100, 85, 70, 55, 40};
constexpr int kBallFace = 20;
constexpr int kStatus = 21;
constexpr int kHolidays = 22;
constexpr int kTheme = 23;
constexpr int kSkin = 24;
constexpr int kSourceCheck = 30;  // one per source, in Source order
constexpr int kZoneError = 40;
constexpr int kPriceStatus = 41;
constexpr int kSkinError = 42;
constexpr int kSourceStatus = 50;  // one per source, in Source order
static_assert(kSourceCheck + burndot::kSourceCount <= kZoneError, "source checkbox ids overlap the next id");
// True while a price download thread runs. The thread clears it when it ends, which may be after
// Settings has closed: closing does not wait for the download.
std::atomic<bool> price_download_running{false};
struct PriceNote {
    bool ok = false;
    std::string detail;
};
std::wstring fill_n(const std::wstring& text, int count) {
    std::wstring out = text;
    const auto at = out.find(L"{n}");
    if (at != std::wstring::npos) out.replace(at, 3, std::to_wstring(count));
    return out;
}
}  // namespace

std::wstring SettingsWindow::label(const char* key) const { return widen(ui_string(settings->language, key)); }
void SettingsWindow::path_caption() {
    SetWindowTextW(path_label, pending_dir.empty() ? label("notSaving").c_str() : pending_dir.c_str());
    price_caption();
}
void SettingsWindow::price_caption() {
    if (!price_label) return;
    const bool file = !active_dir.empty() && std::filesystem::is_regular_file(active_dir / "prices.json");
    SetWindowTextW(price_label, label(file ? "priceFile" : "priceBuiltin").c_str());
}
void SettingsWindow::source_captions() {
    for (const auto& spec : burndot::source_registry()) {
        const int slot = static_cast<int>(spec.id);
        const std::wstring text = label("onBall") + L"  " + label(spec.label_key);
        SetWindowTextW(source_checks[slot], text.c_str());
        const auto& scan_row = scan.sources[slot];
        std::wstring status = label("folderMissing");
        if (scan_row.status == burndot::SourceStatus::Ok)
            status = widen(burndot::tr_count(settings->language, "filesCount", scan_row.files));
        else if (scan_row.status == burndot::SourceStatus::NoLogs)
            status = label("noLogsYet");
        else if (scan_row.status == burndot::SourceStatus::NoHome)
            status = label("noAgentLogs");
        SetWindowTextW(source_status[slot], status.c_str());
    }
}
std::vector<std::string> SettingsWindow::zone_catalog() const {
    std::vector<std::string> names;
    names.push_back(narrow(label("systemZoneLong")));
    names.emplace_back("UTC");
    for (int hour = -12; hour <= 14; ++hour)
        if (hour) names.push_back((hour > 0 ? "UTC+" : "UTC") + std::to_string(hour));
    for (const char* zone :
         {"UTC-3:30", "UTC+3:30", "UTC+5:30", "UTC+5:45", "UTC+6:30", "UTC+8:45", "UTC+9:30", "UTC+12:45"})
        names.emplace_back(zone);
    for (const auto& zone : burndot::iana_zone_names()) names.push_back(zone);
    return names;
}
bool SettingsWindow::zone_accepted(std::string& stored) const {
    wchar_t text[160]{};
    GetWindowTextW(zone_box, text, 160);
    stored = narrow(text);
    for (const char* alias : {"", "local", "Local", "System"})
        if (stored == alias) {
            stored = "local";
            return true;
        }
    if (stored == burndot::tr("en", "systemZone") || stored == burndot::tr("zh", "systemZone") ||
        stored == burndot::tr("en", "systemZoneLong") || stored == burndot::tr("zh", "systemZoneLong")) {
        stored = "local";
        return true;
    }
    burndot::TimeZone zone;
    std::string error;
    return burndot::TimeZone::parse(stored, zone, error);
}
void SettingsWindow::note_zone(const std::wstring& current) {
    std::string stored;
    zone_ok = current.empty() || zone_accepted(stored);
    if (zone_error) {
        SetWindowTextW(zone_error, zone_ok ? L"" : label("unknownZone").c_str());
        ShowWindow(zone_error, zone_ok ? SW_HIDE : SW_SHOW);
    }
}
void SettingsWindow::apply() {
    std::string zone;
    if (!zone_accepted(zone)) {
        note_zone(widen(zone));
        return;
    }
    auto draft = *settings;
    const auto selection = [](HWND box) { return SendMessageW(box, CB_GETCURSEL, 0, 0); };
    const auto checked = [](HWND box) { return SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED; };
    draft.language = selection(language_box) == 1 ? "zh" : "en";
    const auto mode = selection(mode_box);
    draft.cost_mode = mode == 1 ? "calculate" : mode == 2 ? "display" : "auto";
    draft.timezone = zone;
    draft.start_of_week = selection(week_box) == 1 ? "sunday" : "monday";
    const auto theme_choice = selection(theme_box);
    draft.theme = theme_choice == 1 ? "dark" : theme_choice == 2 ? "light" : "system";
    const auto skin_row = selection(skin_box);
    if (skin_row >= 0 && static_cast<std::size_t>(skin_row) < skin_entries.size())
        draft.skin = skin_entries[static_cast<std::size_t>(skin_row)].setting;
    const auto opacity = selection(opacity_box);
    if (opacity >= 0 && opacity < static_cast<int>(std::size(kIdleOpacities)))
        draft.opacity_percent = kIdleOpacities[opacity];
    draft.always_on_top = checked(top_box);
    const auto face = selection(face_box);
    draft.ball_face = face == 1 ? "todayTokens" : face == 2 ? "weekCost" : "todayCost";
    draft.ball_sources = 0;
    for (const auto& spec : burndot::source_registry()) {
        if (checked(source_checks[static_cast<int>(spec.id)])) draft.ball_sources |= spec.mask_bit;
    }
    draft.exclude_cn_holidays = checked(holiday_box);
    const bool relabel = draft.language != settings->language;
    if (!host.persist(hwnd, draft, pending_dir)) return;
    if (!pending_dir.empty()) active_dir = pending_dir;
    price_caption();
    if (relabel) {
        SetWindowTextW(hwnd, label("settings").c_str());
        for (const auto& item : captions) SetWindowTextW(item.hwnd, label(item.key).c_str());
        populate(*settings);
        path_caption();
        source_captions();
    } else {
        // The data folder may have changed, and a fixed skin file loads now: list the skins again.
        fill_skins(settings->skin);
    }
    SetWindowTextW(status_label, label(pending_dir.empty() ? "appliedSession" : "applied").c_str());
}
void SettingsWindow::finish_price(bool ok, const std::string& detail) {
    updating = false;
    if (update_button) {
        SetWindowTextW(update_button, label("updatePrices").c_str());
        EnableWindow(update_button, TRUE);
    }
    std::wstring text = label(ok ? "priceOk" : "priceFail");
    if (!detail.empty()) text += L" " + widen(detail);
    SetWindowTextW(status_label, text.c_str());
    price_caption();
    if (ok) host.prices_changed(active_dir);
}
void SettingsWindow::update_prices() {
    const auto title = label("title");
    if (updating) return;
    if (active_dir.empty() && pending_dir.empty()) {
        MessageBoxW(hwnd, label("notSaving").c_str(), title.c_str(), MB_ICONINFORMATION);
        return;
    }
    if (pending_dir != active_dir) {
        MessageBoxW(hwnd, label("applyFolderFirst").c_str(), title.c_str(), MB_ICONINFORMATION);
        return;
    }
    if (MessageBoxW(hwnd, label("updateConfirm").c_str(), title.c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (price_download_running.load()) {
        // A download started before Settings was last closed is still running.
        SetWindowTextW(status_label, label("updating").c_str());
        return;
    }
    updating = true;
    SetWindowTextW(update_button, label("updating").c_str());
    EnableWindow(update_button, FALSE);
    const Path dir = active_dir;
    const HWND window = hwnd;
    price_download_running.store(true);
    try {
        // Detached: closing Settings must not wait for the network. The thread uses only copies, and the
        // message to a closed window fails, so the note is freed here.
        std::thread([dir, window] {
            const auto result = burndot::update_prices(dir, {});
            auto* note = new PriceNote{result.ok, result.message};
            if (!PostMessageW(window, kPriceDone, 0, reinterpret_cast<LPARAM>(note))) delete note;
            price_download_running.store(false);
        }).detach();
    } catch (...) {
        price_download_running.store(false);
        finish_price(false, {});
    }
}
void SettingsWindow::rebuild_font() {
    if (!hwnd) return;
    const UINT dpi = window_dpi(hwnd);
    HFONT next = CreateFontW(-pixels(15, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             theme::family(settings && settings->language == "zh"));
    for (const auto& child : children) SendMessageW(child.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
    if (font) DeleteObject(font);
    font = next;
}
void SettingsWindow::layout() {
    if (!hwnd) return;
    RECT client{};
    GetClientRect(hwnd, &client);
    const auto dpi = window_dpi(hwnd);
    const int view = std::max(1, static_cast<int>(dips(client.bottom, dpi)));
    scroll.measure({0, 0, 500, view}, content_dip);
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMax = content_dip - 1;
    si.nPage = static_cast<UINT>(view);
    si.nPos = scroll.offset();
    SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
    for (const auto& child : children) {
        const auto& r = child.rect;
        MoveWindow(child.hwnd, pixels(r.x, dpi), pixels(r.y - scroll.offset(), dpi), pixels(r.w, dpi), pixels(r.h, dpi),
                   TRUE);
    }
}
void SettingsWindow::show(HWND owner, HWND panel, HMONITOR monitor, const DialogStyle& style,
                          const burndot::Settings& data, const Path& dir, const burndot::ScanStats& usage,
                          Host callbacks) {
    if (hwnd) {
        SetForegroundWindow(hwnd);
        return;
    }
    host = callbacks;
    settings = &data;
    pending_dir = dir;
    active_dir = dir;
    scan = usage;
    done = false;
    updating = false;
    scroll.scroll_by(-scroll.offset());
    constexpr DWORD flags = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VSCROLL | WS_CLIPCHILDREN;
    constexpr DWORD ex = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    const UINT dpi = dpi_for_monitor(monitor);
    RECT frame{0, 0, pixels(500, dpi), pixels(620, dpi)};
    adjust_frame(frame, flags, ex, dpi);
    const auto r =
        burndot::center_in_work(work_of(monitor), frame.right - frame.left, frame.bottom - frame.top).outer;
    auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE));
    hwnd = CreateWindowExW(ex, L"BurnDotSettings", label("settings").c_str(), flags, r.x, r.y, r.w, r.h, owner,
                           nullptr, instance, this);
    if (!hwnd) return;
    themed_caption(hwnd);
    font = CreateFontW(-pixels(15, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, theme::family(data.language == "zh"));
    create_fields(
        [&](const wchar_t* cls, const wchar_t* text, DWORD child_style, int x, int y, int w, int h, int id) {
            HWND child = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | child_style, 0, 0, 1, 1, hwnd,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            children.push_back({child, {x, y, w, h}});
            return child;
        },
        style);
    populate(data);
    path_caption();
    source_captions();
    layout();
    run_modal(hwnd, owner, panel);
    MSG leftover{};
    while (PeekMessageW(&leftover, hwnd, kPriceDone, kPriceDone, PM_REMOVE))
        delete reinterpret_cast<PriceNote*>(leftover.lParam);
    DestroyWindow(hwnd);
    hwnd = nullptr;
    children.clear();
    captions.clear();
    DeleteObject(font);
    font = nullptr;
}
void SettingsWindow::filter_zones(const std::wstring& current) {
    if (zone_guard || !zone_box) return;
    zone_guard = true;
    SendMessageW(zone_box, CB_RESETCONTENT, 0, 0);
    for (const auto& name : burndot::filter_zones(narrow(current), zone_catalog())) {
        const std::wstring wide = widen(name);
        SendMessageW(zone_box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str()));
    }
    SetWindowTextW(zone_box, current.c_str());
    SendMessageW(zone_box, CB_SETEDITSEL, 0,
                 MAKELPARAM(static_cast<int>(current.size()), static_cast<int>(current.size())));
    zone_guard = false;
    note_zone(current);
    bool exact = false;
    const int count = static_cast<int>(SendMessageW(zone_box, CB_GETCOUNT, 0, 0));
    for (int i = 0; i < count && !exact; ++i) {
        wchar_t item[160]{};
        SendMessageW(zone_box, CB_GETLBTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(item));
        exact = current == item;
    }
    if (!current.empty() && !exact) SendMessageW(zone_box, CB_SHOWDROPDOWN, TRUE, 0);
}
void SettingsWindow::populate(const burndot::Settings& s) {
    auto choices = [&](HWND box, std::initializer_list<const char*> keys, int selection) {
        SendMessageW(box, CB_RESETCONTENT, 0, 0);
        for (auto key : keys) SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label(key).c_str()));
        SendMessageW(box, CB_SETCURSEL, selection, 0);
    };
    accessible_property(language_box, label("language").c_str());
    accessible_property(zone_box, label("timezone").c_str());
    SendMessageW(language_box, CB_RESETCONTENT, 0, 0);
    for (auto name : {L"English", L"中文"}) SendMessageW(language_box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    SendMessageW(language_box, CB_SETCURSEL, s.language == "zh", 0);
    choices(mode_box, {"modeAuto", "modeCalculate", "modeDisplay"},
            s.cost_mode == "calculate" ? 1
            : s.cost_mode == "display" ? 2
                                       : 0);
    choices(week_box, {"monday", "sunday"}, s.start_of_week == "sunday");
    const auto theme_choice = burndot::theme_choice_from_name(s.theme);
    choices(theme_box, {"themeSystem", "themeDark", "themeLight"},
            theme_choice == burndot::ThemeChoice::Dark    ? 1
            : theme_choice == burndot::ThemeChoice::Light ? 2
                                                          : 0);
    fill_skins(s.skin);
    SendMessageW(opacity_box, CB_RESETCONTENT, 0, 0);
    int nearest = 0;
    for (int i = 0; i < static_cast<int>(std::size(kIdleOpacities)); ++i) {
        const std::wstring percent = std::to_wstring(kIdleOpacities[i]) + L"%";
        SendMessageW(opacity_box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(percent.c_str()));
        if (std::abs(kIdleOpacities[i] - s.opacity_percent) < std::abs(kIdleOpacities[nearest] - s.opacity_percent))
            nearest = i;
    }
    SendMessageW(opacity_box, CB_SETCURSEL, nearest, 0);
    auto face = burndot::ball_face_from_name(s.ball_face);
    choices(face_box, {"faceTodayCost", "faceTodayTokens", "faceWeekCost"},
            face == burndot::BallFace::TodayTokens ? 1
            : face == burndot::BallFace::WeekCost  ? 2
                                                      : 0);
    auto check = [](HWND box, bool enabled) {
        SendMessageW(box, BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    };
    check(top_box, s.always_on_top);
    check(holiday_box, s.exclude_cn_holidays);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    if (now.wYear > burndot::cn_holiday_last_year()) {
        EnableWindow(holiday_box, FALSE);
        SetWindowTextW(status_label, fill_n(label("holidayEnded"), burndot::cn_holiday_last_year()).c_str());
    }
    for (const auto& spec : burndot::source_registry())
        check(source_checks[static_cast<int>(spec.id)], (s.ball_sources & spec.mask_bit) != 0);
    source_captions();
    filter_zones(s.timezone.empty() || s.timezone == "local" ? label("systemZoneLong") : widen(s.timezone));
}
// The Skin list: BITE, Pixel, then each local skin in <data folder>/skins. Every local skin is read
// and checked here, when the list is filled (Settings opens or is applied): at most 128 folders of at
// most 32 KiB each, so the list can show each skin's name and say at once why one does not load.
// A local skin's row shows its folder, so a skin named "Pixel" cannot pass for the built-in one.
void SettingsWindow::fill_skins(const std::string& selected) {
    skin_entries.clear();
    static_assert(burndot::kBuiltinSkins.size() == 2, "add each built-in skin to the Skin list");
    skin_entries.push_back({burndot::skin_id(burndot::SkinChoice::Bite), label("skinBite"), {}});
    skin_entries.push_back({burndot::skin_id(burndot::SkinChoice::Pixel), label("skinPixel"), {}});
    auto ids = burndot::list_local_skins(active_dir);
    // The chosen skin stays in the list even when its folder is gone or beyond the first 128 entries,
    // so that opening Settings never changes the choice by itself.
    const std::string chosen(burndot::local_skin_id(selected));
    if (!chosen.empty() && std::find(ids.begin(), ids.end(), chosen) == ids.end()) ids.push_back(chosen);
    for (const auto& id : ids) {
        const std::wstring folder = L"skins/" + widen(id);
        SkinEntry entry{burndot::local_skin_setting(id), folder, {}};
        const auto loaded = burndot::load_local_skin(active_dir, id);
        if (loaded.ok()) {
            if (!loaded.skin->name.empty()) entry.label = widen(loaded.skin->name) + L"  (" + folder + L")";
        } else {
            entry.error = widen(burndot::skin_load_error_text(settings->language, id, loaded.error));
            const bool folder_gone = loaded.error.store == burndot::SkinStoreError::NotFound &&
                                     loaded.error.path != narrow(folder) + "/skin.json";
            if (folder_gone || loaded.error.store == burndot::SkinStoreError::NoDataFolder)
                entry.label += L"  (" + label("folderMissing") + L")";
        }
        skin_entries.push_back(std::move(entry));
    }
    SendMessageW(skin_box, CB_RESETCONTENT, 0, 0);
    int selection = 0;
    const std::string wanted = burndot::normalize_skin_setting(selected);
    for (std::size_t i = 0; i < skin_entries.size(); ++i) {
        SendMessageW(skin_box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(skin_entries[i].label.c_str()));
        if (skin_entries[i].setting == wanted) selection = static_cast<int>(i);
    }
    SendMessageW(skin_box, CB_SETCURSEL, selection, 0);
    note_skin();
}
// One line under the Skin list when the selected skin does not load: BITE is shown instead.
void SettingsWindow::note_skin() {
    if (!skin_error) return;
    const auto row = SendMessageW(skin_box, CB_GETCURSEL, 0, 0);
    std::wstring text;
    if (row >= 0 && static_cast<std::size_t>(row) < skin_entries.size())
        text = skin_entries[static_cast<std::size_t>(row)].error;
    SetWindowTextW(skin_error, text.c_str());
    ShowWindow(skin_error, text.empty() ? SW_HIDE : SW_SHOW);
}
void SettingsWindow::run_modal(HWND window, HWND owner, HWND panel) {
    EnableWindow(owner, FALSE);
    if (panel) EnableWindow(panel, FALSE);
    ShowWindow(window, SW_SHOW);
    MSG msg{};
    while (!done) {
        const auto got = GetMessageW(&msg, nullptr, 0, 0);
        if (!got) PostQuitMessage(static_cast<int>(msg.wParam));
        if (got <= 0) break;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
            (msg.hwnd == zone_box || IsChild(zone_box, msg.hwnd))) {
            const LRESULT count = SendMessageW(zone_box, CB_GETCOUNT, 0, 0);
            if (count > 0) {
                wchar_t text[160]{};
                SendMessageW(zone_box, CB_GETLBTEXT, 0, reinterpret_cast<LPARAM>(text));
                SendMessageW(zone_box, CB_SHOWDROPDOWN, FALSE, 0);
                filter_zones(text);
            }
            continue;
        }
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    if (panel) EnableWindow(panel, TRUE);
}
LRESULT CALLBACK SettingsWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self) return DefWindowProcW(window, msg, wp, lp);
    auto& area = self->scroll;
    switch (msg) {
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lp) == self->zone_error || reinterpret_cast<HWND>(lp) == self->skin_error)
                return themed_field(wp, Role::Error);
            return themed_field(wp);
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT:
            return themed_field(wp);
        case WM_ERASEBKGND:
            return erase_dialog(window, wp);
        case WM_SIZE:
            self->layout();
            return 0;
        case WM_DPICHANGED:
            suggested_rect(window, lp);
            self->rebuild_font();
            self->layout();
            return 0;
        case WM_MOUSEWHEEL:
            area.wheel(GET_WHEEL_DELTA_WPARAM(wp), 2);
            self->layout();
            return 0;
        case WM_VSCROLL: {
            const int step = LOWORD(wp);
            const int view = area.rect.h;
            area.scroll_by(step == SB_LINEUP       ? -24
                           : step == SB_LINEDOWN   ? 24
                           : step == SB_PAGEUP     ? -view
                           : step == SB_PAGEDOWN   ? view
                           : step == SB_THUMBTRACK ? HIWORD(wp) - area.offset()
                                                   : 0);
            self->layout();
            return 0;
        }
        case WM_CLOSE:
            self->done = true;
            return 0;
        case kPriceDone: {
            auto* note = reinterpret_cast<PriceNote*>(lp);
            if (note) {
                self->finish_price(note->ok, note->detail);
                delete note;
            }
            return 0;
        }
        case WM_COMMAND:
            if (HIWORD(wp) == CBN_EDITCHANGE && LOWORD(wp) == kTimeZone) {
                wchar_t text[160]{};
                GetWindowTextW(self->zone_box, text, 160);
                self->filter_zones(text);
                return 0;
            }
            if (HIWORD(wp) == CBN_SELCHANGE && LOWORD(wp) == kSkin) {
                self->note_skin();
                return 0;
            }
            if (HIWORD(wp) == CBN_DROPDOWN || HIWORD(wp) == CBN_CLOSEUP) {
                SetWindowPos(reinterpret_cast<HWND>(lp), HIWORD(wp) == CBN_DROPDOWN ? HWND_TOP : HWND_BOTTOM, 0, 0, 0,
                             0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                return 0;
            }
            if (HIWORD(wp) == BN_CLICKED) switch (LOWORD(wp)) {
                    case kApply:
                        self->apply();
                        return 0;
                    case kClose:
                        self->done = true;
                        return 0;
                    case kBrowse:
                        if (auto path = self->host.pick_folder(window)) {
                            self->pending_dir = *path;
                            self->path_caption();
                        }
                        return 0;
                    case kUpdatePrices:
                        self->update_prices();
                        return 0;
                }
            break;
    }
    return DefWindowProcW(window, msg, wp, lp);
}
void SettingsWindow::create_fields(const Add& add, const DialogStyle& style) {
    auto caption = [&](bool button, const char* key, DWORD flags, int x, int y, int w, int h, int id) {
        HWND child = add(button ? L"BUTTON" : L"STATIC", label(key).c_str(), flags, x, y, w, h, id);
        style_control(child, style, button);
        captions.push_back({child, key});
        return child;
    };
    auto combo = [&](const char* key, int y, int height, int id, bool editable = false) {
        caption(false, key, 0, 16, y + 2, 170, 22, kNoId);
        return add(L"COMBOBOX", L"",
                   (editable ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST) | WS_VSCROLL | WS_TABSTOP, 200, y,
                   274, height, id);
    };
    auto group = [&](const char* key, int y) { caption(false, key, 0, 16, y, 460, 22, kNoId); };
    content_dip = 896;
    group("groupGeneral", 8);
    language_box = combo("language", 32, 200, kLanguage);
    zone_box = combo("timezone", 68, 240, kTimeZone, true);
    zone_error = add(L"STATIC", L"", 0, 200, 96, 274, 18, kZoneError);
    week_box = combo("weekStarts", 118, 160, kWeekStart);
    theme_box = combo("theme", 154, 160, kTheme);
    skin_box = combo("skin", 190, 160, kSkin);
    // Why the selected skin does not load; hidden when it does. Two lines, the width of the window.
    skin_error = add(L"STATIC", L"", 0, 16, 220, 460, 36, kSkinError);
    group("groupCost", 268);
    mode_box = combo("costMode", 292, 200, kCostMode);
    constexpr DWORD check = BS_AUTOCHECKBOX | WS_TABSTOP;
    holiday_box = caption(true, "holidayLong", check, 16, 328, 460, 36, kHolidays);
    price_label = add(L"STATIC", L"", 0, 16, 370, 460, 22, kPriceStatus);
    update_button = caption(true, "updatePrices", WS_TABSTOP, 16, 396, 220, 28, kUpdatePrices);
    group("groupBall", 440);
    face_box = combo("ballFace", 464, 160, kBallFace);
    top_box = caption(true, "alwaysOnTop", check, 16, 500, 220, 24, kAlwaysOnTop);
    opacity_box = combo("opacity", 530, 160, kOpacity);
    caption(false, "onBall", 0, 16, 566, 200, 22, kNoId);
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        const int y = 592 + i * 28;
        source_checks[i] = add(L"BUTTON", L"", check, 16, y, 240, 24, kSourceCheck + i);
        style_control(source_checks[i], style, true);
        source_status[i] = add(L"STATIC", L"", 0, 270, y, 200, 24, kSourceStatus + i);
    }
    group("groupData", 768);
    caption(false, "dataFolder", 0, 16, 792, 180, 22, kNoId);
    path_label = add(L"STATIC", L"", 0, 16, 816, 460, 36, kDataPath);
    caption(true, "browse", WS_TABSTOP, 16, 858, 140, 28, kBrowse);
    status_label = add(L"STATIC", L"", 0, 16, 896, 460, 36, kStatus);
    caption(true, "apply", WS_TABSTOP | BS_DEFPUSHBUTTON, 260, 944, 100, 30, kApply);
    caption(true, "close", WS_TABSTOP, 370, 944, 100, 30, kClose);
    content_dip = 988;
}
}  // namespace ui
