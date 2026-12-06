#include "settings_window.hpp"
#include "settings_layout.hpp"
#include "native_properties.hpp"
#include <shellapi.h>
#include "utf.hpp"
#include "ui_strings.hpp"
#include "burndot/zones.hpp"
#include <windowsx.h>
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
#include "burndot/version.hpp"

#include <algorithm>
#include <thread>

namespace ui {
using namespace settings_detail;
namespace {
constexpr UINT kPriceDone = WM_APP + 8;
// True while a price download thread runs. The thread clears it when it ends, which may be after
// Settings has closed: closing does not wait for the download.
std::atomic<bool> price_download_running{false};
struct PriceNote {
    bool ok = false;
    std::string detail;
};
}  // namespace
void SettingsWindow::filter_zones(const std::wstring& typed) {
    if (zone_guard || !zone_box) return;
    zone_guard = true;
    std::vector<std::string> names;
    names.push_back(narrow(label("systemZoneLong")));
    names.emplace_back("UTC");
    for (int hour = -12; hour <= 14; ++hour)
        if (hour) names.push_back((hour > 0 ? "UTC+" : "UTC") + std::to_string(hour));
    for (const char* zone :
         {"UTC-3:30", "UTC+3:30", "UTC+5:30", "UTC+5:45", "UTC+6:30", "UTC+8:45", "UTC+9:30", "UTC+12:45"})
        names.emplace_back(zone);
    for (const auto& zone : burndot::iana_zone_names()) names.push_back(zone);
    SendMessageW(zone_box, CB_RESETCONTENT, 0, 0);
    for (const auto& name : burndot::filter_zones(narrow(typed), names)) {
        const std::wstring wide = widen(name);
        SendMessageW(zone_box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str()));
    }
    SetWindowTextW(zone_box, typed.c_str());
    SendMessageW(zone_box, CB_SETEDITSEL, 0,
                 MAKELPARAM(static_cast<int>(typed.size()), static_cast<int>(typed.size())));
    zone_guard = false;
}

bool SettingsWindow::zone_accepted(const std::wstring& typed, std::string& stored) const {
    stored = narrow(typed);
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

// Enter, leaving the box, or picking from its list: a zone that parses is applied; anything else
// keeps the zone in use and shows the error line until the text is fixed.
void SettingsWindow::commit_zone() {
    if (!zone_box) return;
    wchar_t text[160]{};
    GetWindowTextW(zone_box, text, 160);
    std::string stored;
    const bool ok = zone_accepted(text, stored);
    if (ok != !zone_error) {
        zone_error = !ok;
        build();
        repaint();
    }
    if (!ok || stored == settings->timezone) return;
    auto draft = *settings;
    draft.timezone = stored;
    commit(draft, active_dir);
}

LRESULT CALLBACK SettingsWindow::zone_proc(HWND child, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
    auto* self = reinterpret_cast<SettingsWindow*>(data);
    switch (msg) {
        case WM_MOUSEWHEEL:
            // The wheel never changes the zone; it scrolls the page unless the list is open.
            if (!SendMessageW(self->zone_box, CB_GETDROPPEDSTATE, 0, 0))
                return SendMessageW(self->hwnd, msg, wp, lp);
            break;
        case WM_GETDLGCODE:
            return DefSubclassProc(child, msg, wp, lp) | DLGC_WANTALLKEYS;
        case WM_KEYDOWN:
            if (wp == VK_TAB) {
                // Leaves the box for the kit's controls on either side of it.
                SetFocus(self->hwnd);
                self->page.set_focus(GetKeyState(VK_SHIFT) < 0 ? kLanguage : kWeekStart);
                self->repaint(true);
                return 0;
            }
            if (wp == VK_RETURN) {
                if (SendMessageW(self->zone_box, CB_GETDROPPEDSTATE, 0, 0)) {
                    const LRESULT at = SendMessageW(self->zone_box, CB_GETCURSEL, 0, 0);
                    wchar_t item[160]{};
                    if (SendMessageW(self->zone_box, CB_GETLBTEXT, static_cast<WPARAM>(at < 0 ? 0 : at),
                                     reinterpret_cast<LPARAM>(item)) != CB_ERR)
                        self->filter_zones(item);
                    SendMessageW(self->zone_box, CB_SHOWDROPDOWN, FALSE, 0);
                }
                self->commit_zone();
                return 0;
            }
            if (wp == VK_ESCAPE) {
                if (SendMessageW(self->zone_box, CB_GETDROPPEDSTATE, 0, 0)) break;
                DestroyWindow(self->hwnd);
                return 0;
            }
            break;
        case WM_CHAR:
            if (wp == L'\t' || wp == L'\r' || wp == 27) return 0;  // no beep
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(child, zone_proc, 0);
            break;
    }
    return DefSubclassProc(child, msg, wp, lp);
}

// ---- Applying changes ----

bool SettingsWindow::commit(const burndot::Settings& draft, const Path& dir) {
    const bool relabel = draft.language != settings->language;
    const bool ok = host.persist(hwnd, draft, dir);
    if (ok) {
        active_dir = dir;
        status = active_dir.empty() ? label("sessionOnly") : std::wstring();
    }
    if (ok && relabel) {
        // The language switches live: new title, fonts and texts, on the same page.
        SetWindowTextW(hwnd, label("settings").c_str());
        make_zone_font();
        accessible_property(zone_box, label("timezone").c_str());
        const std::string zone = settings->timezone;
        filter_zones(zone.empty() || zone == "local" ? label("systemZoneLong") : widen(zone));
    }
    // Rebuilt either way: on a refusal the controls show the values in use again.
    build();
    repaint();
    return ok;
}

void SettingsWindow::change(int id, int value) {
    auto draft = *settings;
    if (id == kLanguage) draft.language = value == 1 ? "zh" : "en";
    if (id == kWeekStart) draft.start_of_week = value == 1 ? "sunday" : "monday";
    if (id == kTheme && value >= 0 && value < 3) draft.theme = kThemes[value];
    if (id == kSkin && value >= 0 && static_cast<std::size_t>(value) < skins.size())
        draft.skin = skins[static_cast<std::size_t>(value)].setting;
    if (id == kBallFace && value >= 0 && value < 3) draft.ball_face = kFaces[value];
    if (id == kOpacity) draft.opacity_percent = value;
    if (id == kAlwaysOnTop) draft.always_on_top = value != 0;
    // On: always recalculate from the price table; off: Auto (a stored "display" also turns into Auto).
    if (id == kCostMode) draft.cost_mode = value ? "calculate" : "auto";
    if (id == kHolidays) draft.exclude_cn_holidays = value != 0;
    if (id == kAgyQuota) draft.antigravity_quota = value != 0;
    if (id == kCodexQuota) draft.codex_quota = value != 0;
    if (id == kClaudeQuota) draft.claude_quota = value != 0;
    for (const auto& spec : burndot::source_registry()) {
        if (id != kSourceBase + static_cast<int>(spec.id)) continue;
        draft.ball_sources = value ? (draft.ball_sources | spec.mask_bit) : (draft.ball_sources & ~spec.mask_bit);
    }
    commit(draft, active_dir);
}

void SettingsWindow::refresh() {
    if (!hwnd) return;
    build();
    repaint();
}

void SettingsWindow::handle(const kit::Event& event) {
    switch (event.type) {
        case kit::EventType::None:
            return;
        case kit::EventType::Redraw:
            repaint();
            return;
        case kit::EventType::Changed:
            if (event.id >= kSourceOpenBase && event.id < kSourceOpenBase + burndot::kSourceCount) {
                // Opening a source shows its details below it; nothing is saved.
                const unsigned bit = 1u << (event.id - kSourceOpenBase);
                expanded = event.value ? (expanded | bit) : (expanded & ~bit);
                build();
                repaint(false, event.id);
                return;
            }
            if (event.id == kOpacity) {
                // The value label follows the knob at once; the setting is saved as it moves.
                if (auto* c = page.find(kOpacity)) c->value_text = std::to_wstring(event.value) + L" %";
            }
            change(event.id, event.value);
            repaint(false, event.id);
            return;
        case kit::EventType::OpenMenu: {
            const kit::Control* c = page.find(event.id);
            if (!c) return;
            const int chosen = kit::show_menu(hwnd, *c, page.on_page(*c));
            handle(page.choose(event.id, chosen));
            return;
        }
        case kit::EventType::Activated:
            if (event.id >= kPageBase && event.id < kPageBase + 5) {
                tab = static_cast<Tab>(event.id - kPageBase);
                page.scroll.offset = 0;
                build();
                repaint(true);
            } else if (event.id == kClose) {
                DestroyWindow(hwnd);
            } else if (event.id == kBrowse) {
                choose_folder();
            } else if (event.id == kUpdatePrices) {
                update_prices();
            } else if (event.id == kRescan) {
                host.rescan();
            } else if (event.id == kReport) {
                host.report();
            } else if (event.id >= kSkinTileBase && event.id < kSkinTileBase + static_cast<int>(skins.size())) {
                // A skin tile was chosen (click, Space or an arrow): it applies at once.
                const std::string before = settings->skin;
                change(kSkin, event.id - kSkinTileBase);
                if (settings->skin != before) repaint(false, event.id);
            } else if (event.id == kOpenSkins) {
                open_skins_folder();
            }
            return;
    }
}

// Opens <data folder>/skins in Explorer, creating it first so that there is somewhere to put a skin.
void SettingsWindow::open_skins_folder() {
    if (active_dir.empty()) return;
    const Path folder = active_dir / "skins";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    // Only a real folder is opened: a file named "skins" could otherwise be run through a default extension.
    if (!std::filesystem::is_directory(folder, error)) return;
    const std::wstring target = folder.wstring() + L"\\";
    ShellExecuteW(hwnd, L"explore", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// The data folder changes only on an explicit pick and a confirmation; then BurnDot scans again.
void SettingsWindow::choose_folder() {
    const auto path = host.pick_folder(hwnd);
    if (!path || *path == active_dir) return;
    const std::wstring question = fill(label("folderConfirm"), L"{path}", path->wstring());
    if (MessageBoxW(hwnd, question.c_str(), label("title").c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    commit(*settings, *path);
}

void SettingsWindow::finish_price(bool ok, const std::string& detail) {
    updating = false;
    status = label(ok ? "priceOk" : "priceFail");
    if (!detail.empty()) status += L" " + widen(detail);
    build();
    repaint();
    if (ok) host.prices_changed(active_dir);
}

void SettingsWindow::update_prices() {
    if (updating) return;
    const auto title = label("title");
    if (active_dir.empty()) {
        MessageBoxW(hwnd, label("notSaving").c_str(), title.c_str(), MB_ICONINFORMATION);
        return;
    }
    if (MessageBoxW(hwnd, label("updateConfirm").c_str(), title.c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (price_download_running.load()) {
        // A download started before Settings was last closed is still running.
        status = label("updating");
        build();
        repaint();
        return;
    }
    updating = true;
    status = label("updating");
    build();
    repaint();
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

// ---- The window ----

void SettingsWindow::repaint(bool focus_changed, int changed_id) {
    if (!hwnd) return;
    InvalidateRect(hwnd, nullptr, FALSE);
    kit::publish(hwnd, label("settings"), page, focus_changed, changed_id);
}

void SettingsWindow::show(HWND owner, RECT anchor, HMONITOR monitor, const DialogStyle& dialog,
                          const burndot::Settings& data, const Path& dir, const burndot::ScanStats& usage,
                          const std::vector<burndot::Warning>& problems, Host callbacks, std::optional<Tab> start) {
    if (start) tab = *start;
    if (hwnd) {
        if (start) {
            page.scroll.offset = 0;
            build();
            page.set_focus(kPageBase + static_cast<int>(tab));
            repaint(true);
        }
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return;
    }
    host = callbacks;
    style = dialog;
    settings = &data;
    scan = &usage;
    warnings = &problems;
    active_dir = dir;
    updating = false;
    zone_error = false;
    status = dir.empty() ? label("sessionOnly") : std::wstring();
    page = {};
    // Not topmost by itself: as a window owned by the ball it stays above the ball, and above other
    // windows only while the ball is always on top.
    constexpr DWORD flags = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    constexpr DWORD ex = WS_EX_CONTROLPARENT;
    const UINT dpi = dpi_for_monitor(monitor);
    RECT frame{0, 0, pixels(kWidth, dpi), pixels(kHeight, dpi)};
    adjust_frame(frame, flags, ex, dpi);
    const int w = frame.right - frame.left, h = frame.bottom - frame.top;
    const auto work = work_of(monitor);
    burndot::Placement placed;
    if (moved_to) {
        placed = burndot::clamp_outer(work, moved_to->x, moved_to->y, w, h);
    } else {
        const burndot::PxRect around{anchor.left, anchor.top, anchor.right - anchor.left, anchor.bottom - anchor.top};
        placed = burndot::place_beside(work, around, w, h, pixels(kGap, dpi));
    }
    const auto& r = placed.outer;
    auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE));
    hwnd = CreateWindowExW(ex, L"BurnDotSettings", label("settings").c_str(), flags, r.x, r.y, r.w, r.h, owner,
                           nullptr, instance, this);
    if (!hwnd) return;
    themed_caption(hwnd);
    set_app_icons(hwnd);
    zone_box = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 0,
                             0, 1, 1, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoneBox)), instance, nullptr);
    make_zone_font();
    accessible_property(zone_box, label("timezone").c_str());
    SetWindowSubclass(zone_box, zone_proc, 0, reinterpret_cast<DWORD_PTR>(this));
    COMBOBOXINFO info{};
    info.cbSize = sizeof(info);
    if (GetComboBoxInfo(zone_box, &info) && info.hwndItem)
        SetWindowSubclass(info.hwndItem, zone_proc, 0, reinterpret_cast<DWORD_PTR>(this));
    const std::string zone = data.timezone;
    filter_zones(zone.empty() || zone == "local" ? label("systemZoneLong") : widen(zone));
    build();
    page.set_focus(kPageBase + static_cast<int>(tab));
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    repaint(true);
}

void SettingsWindow::key(WPARAM vk) {
    using burndot::KitKey;
    const bool shift = GetKeyState(VK_SHIFT) < 0, control = GetKeyState(VK_CONTROL) < 0;
    if (vk == VK_ESCAPE) {
        DestroyWindow(hwnd);
        return;
    }
    if (vk == VK_TAB && control) {
        // Ctrl+Tab and Ctrl+Shift+Tab go to the next and previous page.
        const int next = (static_cast<int>(tab) + (shift ? 4 : 1)) % 5;
        page.set_focus(kPageBase + next);
        handle(page.key(KitKey::Enter));
        return;
    }
    if (vk == VK_TAB) {
        // The time zone box sits between Language and Week starts in the Tab order.
        const bool to_zone = tab == Tab::General && IsWindowVisible(zone_box) &&
                             ((!shift && page.focus() == kLanguage) || (shift && page.focus() == kWeekStart));
        if (to_zone) {
            page.set_focus(0);
            SetFocus(zone_box);
            repaint(false);
            return;
        }
        page.tab(shift);
        place_zone_box();
        repaint(true);
        return;
    }
    KitKey k;
    switch (vk) {
        case VK_LEFT:
            k = KitKey::Left;
            break;
        case VK_RIGHT:
            k = KitKey::Right;
            break;
        case VK_UP:
            k = KitKey::Up;
            break;
        case VK_DOWN:
            k = KitKey::Down;
            break;
        case VK_HOME:
            k = KitKey::Home;
            break;
        case VK_END:
            k = KitKey::End;
            break;
        case VK_PRIOR:
            k = KitKey::PageUp;
            break;
        case VK_NEXT:
            k = KitKey::PageDown;
            break;
        case VK_SPACE:
            k = KitKey::Space;
            break;
        case VK_RETURN:
            k = KitKey::Enter;
            break;
        default:
            return;
    }
    const int before = page.focus();
    handle(page.key(k));
    if (hwnd && page.focus() != before) {
        place_zone_box();
        repaint(true);
    }
}

LRESULT CALLBACK SettingsWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->hwnd) return DefWindowProcW(window, msg, wp, lp);
    const UINT dpi = window_dpi(window);
    const float x = dips(GET_X_LPARAM(lp), dpi), y = dips(GET_Y_LPARAM(lp), dpi);
    auto& page = self->page;
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(window, &ps);
            draw_dialog(window, dc, self->style, [&](Canvas& c, IDWriteTextFormat*, D2D1_RECT_F) {
                c.fill(D2D1::RectF(kNavWidth, 0, kNavWidth + 1, kHeight), Role::Border);
                c.fill(D2D1::RectF(kNavWidth + 1, kHeight - kBarHeight, kWidth, kHeight - kBarHeight + 1), Role::Border);
                page.paint(*c.target(), self->host.fonts(), &self->pixel_text, self->settings->language == "zh");
            });
            EndPaint(window, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT:
            return themed_field(wp);
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            self->handle(page.pointer_move(x, y));
            if (page.pressed()) self->place_zone_box();
            return 0;
        }
        case WM_MOUSELEAVE:
            self->handle(page.pointer_leave());
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(window);
            const int before = page.focus();
            self->handle(page.pointer_down(x, y));
            if (page.pressed()) SetCapture(window);
            if (page.focus() != before) self->repaint(true);
            return 0;
        }
        case WM_LBUTTONUP: {
            const bool captured = GetCapture() == window;
            const auto event = page.pointer_up(x, y);
            if (captured) ReleaseCapture();
            self->handle(event);
            if (self->hwnd) self->place_zone_box();
            return 0;
        }
        case WM_CAPTURECHANGED:
            page.cancel_press();
            self->repaint();
            return 0;
        case WM_MOUSEWHEEL:
            self->handle(page.wheel(GET_WHEEL_DELTA_WPARAM(wp)));
            self->place_zone_box();
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (msg == WM_SYSKEYDOWN) break;
            self->key(wp);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            self->repaint(msg == WM_SETFOCUS);
            return 0;
        case WM_GETOBJECT: {
            LRESULT result = 0;
            if (access_wm_getobject(window, wp, lp, result)) return result;
            break;
        }
        case WM_EXITSIZEMOVE: {
            RECT r{};
            if (GetWindowRect(window, &r)) self->moved_to = POINT{r.left, r.top};
            return 0;
        }
        case WM_DPICHANGED:
            suggested_rect(window, lp);
            set_app_icons(window);
            self->make_zone_font();
            self->place_zone_box();
            self->repaint();
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == kZoneBox) {
                switch (HIWORD(wp)) {
                    case CBN_EDITCHANGE: {
                        wchar_t text[160]{};
                        GetWindowTextW(self->zone_box, text, 160);
                        self->filter_zones(text);
                        if (text[0] && SendMessageW(self->zone_box, CB_GETCOUNT, 0, 0) > 0)
                            SendMessageW(self->zone_box, CB_SHOWDROPDOWN, TRUE, 0);
                        return 0;
                    }
                    case CBN_SELENDOK:
                        if (!self->zone_guard) {
                            const LRESULT at = SendMessageW(self->zone_box, CB_GETCURSEL, 0, 0);
                            wchar_t item[160]{};
                            if (at >= 0 && SendMessageW(self->zone_box, CB_GETLBTEXT, static_cast<WPARAM>(at),
                                                        reinterpret_cast<LPARAM>(item)) != CB_ERR) {
                                SetWindowTextW(self->zone_box, item);
                                self->commit_zone();
                            }
                        }
                        return 0;
                    case CBN_SETFOCUS:
                        page.set_focus(0);
                        self->repaint();
                        return 0;
                    case CBN_KILLFOCUS:
                        self->commit_zone();
                        return 0;
                }
            }
            break;
        case kPriceDone: {
            auto* note = reinterpret_cast<PriceNote*>(lp);
            if (note) {
                self->finish_price(note->ok, note->detail);
                delete note;
            }
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY: {
            MSG leftover{};
            while (PeekMessageW(&leftover, window, kPriceDone, kPriceDone, PM_REMOVE))
                delete reinterpret_cast<PriceNote*>(leftover.lParam);
            self->hwnd = nullptr;
            self->zone_box = nullptr;
            if (self->zone_font) DeleteObject(self->zone_font);
            self->zone_font = nullptr;
            self->pixel_text.release();
            if (self->host.closed) self->host.closed();
            return 0;
        }
    }
    return DefWindowProcW(window, msg, wp, lp);
}
}  // namespace ui
