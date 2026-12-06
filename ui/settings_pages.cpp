// What each page of the Settings window shows: the kit controls and captions built from the settings in
// use. No network and no window of its own, so burndot_card_shots draws the pages too (preview).
#include "settings_layout.hpp"
#include "settings_window.hpp"
#include "draw.hpp"
#include "ui_strings.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/ball_readout.hpp"
#include "burndot/pixel_shapes.hpp"
#include "burndot/pricing.hpp"
#include "burndot/scan.hpp"
#include "burndot/source_health.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/skin_store.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"
#include "burndot/version.hpp"

#include <algorithm>
#include <cctype>
#include <cwchar>

namespace ui {
using namespace settings_detail;
using burndot::KitKind;
namespace {
// A folder path short enough for one line of the About page: Windows separators, and the middle
// replaced by an ellipsis so that the drive and the folder's own name stay visible.
std::wstring shorten_path(std::filesystem::path path) {
    constexpr std::size_t kMax = 52;  // fits the line in Segoe UI and in Microsoft YaHei UI, which is wider
    std::wstring text = path.make_preferred().wstring();
    if (text.size() <= kMax) return text;
    const std::size_t head = 16, tail = kMax - head - 1;
    return text.substr(0, head) + L"\u2026" + text.substr(text.size() - tail);
}
// `path` with a leading `home` folder replaced by "~", so that the account name is not on screen.
std::string home_relative(const std::string& path, const std::string& home) {
    if (home.empty() || path.size() < home.size()) return path;
    for (std::size_t i = 0; i < home.size(); ++i) {
        const char a = path[i], b = home[i];
        const bool slash = (a == '/' || a == '\\') && (b == '/' || b == '\\');
        if (!slash && std::tolower(static_cast<unsigned char>(a)) != std::tolower(static_cast<unsigned char>(b)))
            return path;
    }
    if (path.size() > home.size() && path[home.size()] != '/' && path[home.size()] != '\\') return path;
    return "~" + path.substr(home.size());
}

// A skin's miniature for its tile: the ball with today's value and a piece of the card, in that skin's
// colours, corners and style (a stepped disc and pixel letters for the pixel style). Drawn here at tile
// size, since the ball's own painter fills a whole window. The skin in use is put back afterwards.
void paint_skin_preview(ID2D1RenderTarget& rt, D2D1_RECT_F r, const burndot::Skin& look, const kit::Fonts& fonts,
                        const std::wstring& caption, PixelText& text, bool chinese) {
    const burndot::Skin in_use = theme::skin;
    theme::use_skin(look);
    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt.CreateSolidColorBrush(D2D1::ColorF(theme::color(Role::Surface)), &brush))) {
        const bool square = look.style == burndot::SkinStyle::Pixel;
        const float side = r.bottom - r.top;
        const float d = std::min(side, (r.right - r.left) * 0.46f);  // the ball's diameter
        const D2D1_RECT_F ball{r.left, (r.top + r.bottom - d) / 2, r.left + d, (r.top + r.bottom + d) / 2};
        const auto box = [&](D2D1_RECT_F b, Role role, float corner) {
            brush->SetColor(D2D1::ColorF(theme::color(role)));
            if (square || corner <= 0)
                rt.FillRectangle(b, brush);
            else
                rt.FillRoundedRectangle(D2D1::RoundedRect(b, corner, corner), brush);
        };
        // The card piece, to the right of the ball. Its top stays clear of the chosen tile's check badge.
        const D2D1_RECT_F card{ball.right + 6, r.top + 18, r.right, r.bottom - 2};
        const float corner = std::min(look.metrics.card_radius, 6.f) * 0.5f;
        box(card, Role::Border, corner);
        box({card.left + 1, card.top + 1, card.right - 1, card.bottom - 1}, Role::Surface, corner);
        const float w = card.right - card.left - 12, x = card.left + 6;
        // One title line, then the bars, which get the rest of the height.
        box({x, card.top + 5, x + w * 0.5f, card.top + 8}, Role::Ink, 0);
        const float base = card.bottom - 5;
        const float bars[] = {0.4f, 0.7f, 0.5f, 0.9f, 0.6f};
        for (int i = 0; i < 5; ++i) {
            const float bx = x + static_cast<float>(i) * (w / 5);
            box({bx, base - (base - card.top - 12) * bars[i], bx + w / 5 - 3, base}, i == 3 ? Role::Accent : Role::ChartBar,
                0);
        }
        // The ball: rim, face, and the value with its caption.
        const float rim = std::max(1.f, look.metrics.ball_rim_width);
        if (square) {
            constexpr int cells = 15;
            const float cell = d / cells;
            const auto disc = [&](int diameter, float inset, Role role) {
                brush->SetColor(D2D1::ColorF(theme::color(role)));
                for (const auto& run : burndot::stepped_disc(diameter))
                    rt.FillRectangle({ball.left + inset + run.x0 * cell, ball.top + inset + run.y * cell,
                                      ball.left + inset + run.x1 * cell, ball.top + inset + (run.y + 1) * cell},
                                     brush);
            };
            disc(cells, 0, Role::BallRim);
            disc(cells - 2, cell, Role::Surface);
        } else {
            const D2D1_ELLIPSE face{{(ball.left + ball.right) / 2, (ball.top + ball.bottom) / 2}, d / 2 - rim, d / 2 - rim};
            brush->SetColor(D2D1::ColorF(theme::color(Role::Surface)));
            rt.FillEllipse(face, brush);
            brush->SetColor(D2D1::ColorF(theme::color(Role::BallRim)));
            rt.DrawEllipse(face, brush, rim);
        }
        brush->Release();
        Canvas c(&rt, square ? &text : nullptr, chinese);
        const float mid = (ball.top + ball.bottom) / 2;
        c.aligned(L"$4.20", fonts.strong, {ball.left, mid - 13, ball.right, mid + 5}, Role::Ink,
                  DWRITE_TEXT_ALIGNMENT_CENTER);
        c.aligned(caption, fonts.detail, {ball.left, mid + 4, ball.right, mid + 18}, Role::InkMuted,
                  DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    theme::use_skin(in_use);
}

// The local date a file was last written ("2026-12-03"), or empty.
std::wstring file_date_text(const std::filesystem::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return {};
    FILETIME local{};
    SYSTEMTIME day{};
    if (!FileTimeToLocalFileTime(&data.ftLastWriteTime, &local) || !FileTimeToSystemTime(&local, &day)) return {};
    wchar_t text[16];
    swprintf(text, 16, L"%04u-%02u-%02u", day.wYear, day.wMonth, day.wDay);
    return text;
}

// "2026-12-03 14:05" in the zone Settings uses.
std::wstring local_time_text(const burndot::TimeZone& zone, std::int64_t epoch_ms) {
    const auto date = zone.to_local_date(epoch_ms);
    std::int64_t seconds = epoch_ms / 1000 + zone.offset_seconds(epoch_ms);
    seconds = ((seconds % 86400) + 86400) % 86400;
    wchar_t clock[8];
    swprintf(clock, 8, L"%02d:%02d", static_cast<int>(seconds / 3600), static_cast<int>(seconds / 60 % 60));
    return widen(burndot::format_date(date)) + L" " + clock;
}
}  // namespace

std::wstring SettingsWindow::label(const char* key) const { return widen(ui_string(settings->language, key)); }

// ---- Building the pages ----

void SettingsWindow::build() {
    const int focus = page.focus();
    page.controls.clear();
    page.captions.clear();
    page.viewport = {kNavWidth + 1, 0, kWidth - kNavWidth - 1, kHeight - kBarHeight};
    const auto add = [&](KitKind kind, int id, DipRect rect, std::wstring text, bool scrolls = false) -> kit::Control& {
        kit::Control c;
        c.kind = kind;
        c.id = id;
        c.rect = rect;
        c.text = std::move(text);
        c.scrolls = scrolls;
        page.controls.push_back(std::move(c));
        return page.controls.back();
    };
    const char* names[] = {"groupGeneral", "pageBall", "pageSources", "pagePricing", "pageAbout"};
    for (int i = 0; i < 5; ++i) {
        auto& nav = add(KitKind::NavItem, kPageBase + i, {12, 16 + i * 38, kNavWidth - 24, 34}, label(names[i]));
        nav.group = 1;
        nav.value = static_cast<int>(tab) == i ? 1 : 0;
    }
    // The page's own controls scroll; the page title is their first row.
    const std::size_t first = page.controls.size();
    int y = 16;
    add(KitKind::Header, kHeader, {kLeft, y, kRight - kLeft, 28}, label(names[static_cast<int>(tab)]));
    y += 40;
    switch (tab) {
        case Tab::General:
            build_general(y);
            break;
        case Tab::Ball:
            build_ball(y);
            break;
        case Tab::Sources:
            build_sources(y);
            break;
        case Tab::Pricing:
            build_pricing(y);
            break;
        case Tab::About:
            build_about(y);
            break;
    }
    for (std::size_t i = first; i < page.controls.size(); ++i) page.controls[i].scrolls = true;
    for (auto& caption : page.captions) caption.scrolls = true;
    page.captions.push_back({{kLeft, kHeight - kBarHeight + 12, kRight - kLeft - 124, kRow}, status, true, false});
    add(KitKind::Button, kClose, {kRight - 108, kHeight - kBarHeight + 12, 108, kRow}, label("close"));
    page.relayout();
    if (focus) page.set_focus(focus);
    place_zone_box();
}

void SettingsWindow::build_general(int& y) {
    const auto row = [&](const char* key) {
        page.captions.push_back({{kLeft, y, kFieldX - kLeft - 12, kRow}, label(key)});
    };
    row("language");
    kit::Control language;
    language.kind = KitKind::Segmented;
    language.id = kLanguage;
    language.rect = {kFieldX, y, kFieldW, kRow};
    language.name = label("language");
    // Each language names itself, so a person who cannot read the current one finds theirs.
    language.options = {L"English", L"中文"};
    language.value = settings->language == "zh" ? 1 : 0;
    page.controls.push_back(language);
    y += kStep;
    // The native time zone box sits here (place_zone_box); its error line below it.
    row("timezone");
    y += kStep;
    // Only an unknown zone pushes the rows below down, to make room for its error line.
    if (zone_error) {
        page.captions.push_back({{kFieldX, y - kStep + kRow + 2, kFieldW, 20}, label("unknownZone"), false, true, true});
        y += 22;
    }
    row("weekStarts");
    kit::Control week;
    week.kind = KitKind::Segmented;
    week.id = kWeekStart;
    week.rect = {kFieldX, y, kFieldW, kRow};
    week.name = label("weekStarts");
    week.options = {label("monday"), label("sunday")};
    week.value = settings->start_of_week == "sunday" ? 1 : 0;
    page.controls.push_back(week);
    y += kStep;
    row("theme");
    kit::Control theme;
    theme.kind = KitKind::MenuButton;
    theme.id = kTheme;
    theme.rect = {kFieldX, y, kFieldW, kRow};
    theme.name = label("theme");
    theme.options = {label("themeSystem"), label("themeDark"), label("themeLight")};
    theme.value = choice_of(burndot::theme_choice_name(burndot::theme_choice_from_name(settings->theme)),
                            {kThemes[0], kThemes[1], kThemes[2]});
    page.controls.push_back(theme);
    y += kStep;
}

void SettingsWindow::build_ball(int& y) {
    const auto row = [&](const char* key) {
        page.captions.push_back({{kLeft, y, kFieldX - kLeft - 12, kRow}, label(key)});
    };
    fill_skins();
    // The skins as tiles, three to a row: each a miniature of the ball and the card in that skin, chosen
    // like a radio button and applied at once. The last tile opens the skins folder.
    page.captions.push_back({{kLeft, y, kRight - kLeft, 24}, label("skin")});
    y += 30;
    const std::string wanted = burndot::normalize_skin_setting(settings->skin);
    const bool chinese = settings->language == "zh";
    std::wstring chosen_error;
    const int count = static_cast<int>(skins.size()) + 1;
    for (int i = 0; i < count; ++i) {
        const DipRect at{kLeft + (i % 3) * (kTileW + kTileGap), y + (i / 3) * (kTileH + kTileGap), kTileW, kTileH};
        if (i == count - 1) {
            kit::Control open;
            open.kind = KitKind::Button;
            open.id = kOpenSkins;
            open.rect = at;
            open.text = label("openSkins");
            std::error_code missing;
            open.enabled = !active_dir.empty() && std::filesystem::is_directory(active_dir, missing);
            page.controls.push_back(open);
            break;
        }
        const auto& entry = skins[static_cast<std::size_t>(i)];
        kit::Control tile;
        tile.kind = KitKind::Tile;
        tile.id = kSkinTileBase + i;
        tile.group = 2;
        tile.rect = at;
        tile.text = entry.label;
        tile.name = label("skin") + L": " + entry.label;
        tile.value = entry.setting == wanted ? 1 : 0;
        if (tile.value) chosen_error = entry.error;
        if (!entry.error.empty()) {
            // A broken skin shows why instead of a preview.
            tile.note = label("skinBroken");
            tile.note_is_error = true;
            const std::wstring error = entry.error;
            // The fonts are looked up when the tile paints: a DPI change rebuilds them without rebuilding the page.
            tile.preview = [this, error](ID2D1RenderTarget& rt, D2D1_RECT_F r) {
                IDWriteTextFormat* font = (host.fonts ? host.fonts() : preview_fonts).detail;
                ID2D1SolidColorBrush* brush = nullptr;
                if (!font || FAILED(rt.CreateSolidColorBrush(D2D1::ColorF(theme::color(Role::Error)), &brush))) return;
                rt.DrawText(error.c_str(), static_cast<UINT32>(error.size()), font, r, brush,
                            D2D1_DRAW_TEXT_OPTIONS_CLIP);
                brush->Release();
            };
        } else {
            tile.note = entry.local ? entry.folder : label("skinBuiltin");
            if (entry.skin) {
                const burndot::Skin look = *entry.skin;
                const std::wstring caption = label("capToday");
                PixelText* text = &pixel_text;
                tile.preview = [this, look, caption, text, chinese](ID2D1RenderTarget& rt, D2D1_RECT_F r) {
                    paint_skin_preview(rt, r, look, host.fonts ? host.fonts() : preview_fonts, caption, *text, chinese);
                };
            }
        }
        page.controls.push_back(std::move(tile));
    }
    y += ((count + 2) / 3) * (kTileH + kTileGap);
    // Why the chosen skin does not load: BITE is drawn instead.
    if (!chosen_error.empty()) {
        page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, chosen_error, false, true, true});
        y += 24;
        page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("skinFallback"), true});
        y += 24;
    }
    y += 8;
    row("ballFace");
    kit::Control face;
    face.kind = KitKind::MenuButton;
    face.id = kBallFace;
    face.rect = {kFieldX, y, kFieldW, kRow};
    face.name = label("ballFace");
    face.options = {label("faceTodayCost"), label("faceTodayTokens"), label("faceWeekCost")};
    face.value = choice_of(burndot::ball_face_name(burndot::ball_face_from_name(settings->ball_face)),
                           {kFaces[0], kFaces[1], kFaces[2]});
    page.controls.push_back(face);
    y += kStep;
    row("opacity");
    kit::Control opacity;
    opacity.kind = KitKind::Slider;
    opacity.id = kOpacity;
    opacity.rect = {kFieldX, y, kFieldW, kRow};
    opacity.name = label("opacity");
    opacity.range = {40, 100, 5};
    opacity.value = burndot::kit_snap(opacity.range, settings->opacity_percent);
    opacity.value_text = std::to_wstring(opacity.value) + L" %";
    page.controls.push_back(opacity);
    y += kStep;
    kit::Control top;
    top.kind = KitKind::Toggle;
    top.id = kAlwaysOnTop;
    top.rect = {kLeft, y, kRight - kLeft, kRow};
    top.text = label("alwaysOnTop");
    top.value = settings->always_on_top ? 1 : 0;
    page.controls.push_back(top);
    y += kStep;
}

void SettingsWindow::build_sources(int& y) {
    // When the last scan finished, and a way to scan again without leaving Settings.
    const std::wstring age = host.scan_age ? host.scan_age() : L"\u2014";
    page.captions.push_back({{kLeft, y, kFieldX - kLeft + 60, kRow}, fill(label("lastScan"), L"{t}", age), true});
    kit::Control rescan;
    rescan.kind = KitKind::Button;
    rescan.id = kRescan;
    rescan.rect = {kRight - 120, y, 120, kRow};
    rescan.text = label("rescan");
    page.controls.push_back(rescan);
    y += kStep;
    // Each source: its name (opens its details), how its last scan went, and whether it is read at all.
    kit::Caption column{{kRight - 160, y, 160, 20}, label("readSource"), true};
    column.right = true;  // over the toggles, which sit at the right edge
    page.captions.push_back(column);
    y += 22;
    std::string parse_error;
    burndot::TimeZone zone;
    if (!burndot::TimeZone::parse(settings->timezone.empty() ? "local" : settings->timezone, zone, parse_error))
        burndot::TimeZone::parse("UTC", zone, parse_error);
    for (const auto& spec : burndot::source_registry()) {
        const int slot = static_cast<int>(spec.id);
        const auto& row = scan->sources[slot];
        const bool open = (expanded >> slot) & 1u;
        kit::Control name;
        name.kind = KitKind::Expander;
        name.id = kSourceOpenBase + slot;
        name.rect = {kLeft, y, 176, kRow};
        name.text = label(spec.label_key);
        name.value = open ? 1 : 0;
        page.controls.push_back(name);
        const auto health = warnings ? burndot::source_health(*scan, *warnings, spec.id)
                                     : burndot::source_health(*scan, {}, spec.id);
        const bool read = (settings->ball_sources & spec.mask_bit) != 0;
        std::wstring state = label(read ? burndot::source_health_key(health) : "sourceOff");
        if (read && (health == burndot::SourceHealth::Ok || health == burndot::SourceHealth::Partial))
            state += L" \u00b7 " + widen(burndot::tr_count(settings->language, "filesCount", row.files));
        kit::Caption word{{kLeft + 184, y, kRight - 72 - kLeft - 184, kRow}, state};
        word.role = !read                                      ? Role::InkMuted
                    : health == burndot::SourceHealth::Ok      ? Role::Success
                    : health == burndot::SourceHealth::Failed  ? Role::Error
                    : health == burndot::SourceHealth::Partial ? Role::Warning
                                                               : Role::InkMuted;
        page.captions.push_back(word);
        kit::Control on;
        on.kind = KitKind::Toggle;
        on.id = kSourceBase + slot;
        on.rect = {kRight - 64, y, 64, kRow};
        on.name = label(spec.label_key) + L", " + label("readSourceName");
        on.value = read ? 1 : 0;
        page.controls.push_back(on);
        y += kRow;
        const int inner = kLeft + 24, width = kRight - inner;
        const std::wstring latest = row.latest_ms > 0 ? local_time_text(zone, row.latest_ms) : label("latestNone");
        page.captions.push_back({{inner, y, width, 20}, fill(label("latestUsage"), L"{t}", latest), true});
        y += 22;
        if (open) {
            std::wstring counts = fill(label("rowsTokens"), L"{rows}", widen(grouped(row.rows)));
            counts = fill(counts, L"{tokens}", widen(grouped(row.tokens)));
            page.captions.push_back({{inner, y, width, 20}, counts, true});
            y += 22;
            // The folders searched, with the home folder shown as ~.
            for (const auto& dir : scan->searched) {
                if (dir.source != spec.id) continue;
                std::wstring where = shorten_path(widen(home_relative(dir.path, scan->home)));
                where +=
                    L" \u00b7 " + (dir.exists ? widen(burndot::tr_count(settings->language, "filesCount", dir.files))
                                              : label("healthFolderMissing"));
                page.captions.push_back({{inner, y, width, 20}, where, true});
                y += 22;
            }
        }
        y += 12;
    }
    // Account quota (#234): off by default, since it starts agy, which goes online with its own login.
    page.captions.push_back({{kLeft, y, kRight - kLeft, kRow}, label("accountQuota")});
    y += kRow;
    kit::Control agy;
    agy.kind = KitKind::Toggle;
    agy.id = kAgyQuota;
    agy.rect = {kLeft, y, kRight - kLeft, kRow};
    agy.text = label("agyQuota");
    agy.value = settings->antigravity_quota ? 1 : 0;
    page.controls.push_back(agy);
    y += kRow + 4;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("agyQuotaHint"), true});
    y += 22;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("agyQuotaHint2"), true});
    y += 22;
    if (settings->antigravity_quota && host.agy_status) {
        const std::wstring note = host.agy_status();
        if (!note.empty()) {
            page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, note, true});
            y += 22;
        }
    }
    y += 8;
    kit::Control codex;
    codex.kind = KitKind::Toggle;
    codex.id = kCodexQuota;
    codex.rect = {kLeft, y, kRight - kLeft, kRow};
    codex.text = label("codexQuota");
    codex.value = settings->codex_quota ? 1 : 0;
    page.controls.push_back(codex);
    y += kRow + 4;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("codexQuotaHint"), true});
    y += 22;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("codexQuotaHint2"), true});
    y += 22;
    if (settings->codex_quota && host.codex_status) {
        const std::wstring note = host.codex_status();
        if (!note.empty()) {
            page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, note, true});
            y += 22;
        }
    }
    y += 8;
    kit::Control claude;
    claude.kind = KitKind::Toggle;
    claude.id = kClaudeQuota;
    claude.rect = {kLeft, y, kRight - kLeft, kRow};
    claude.text = label("claudeQuota");
    claude.value = settings->claude_quota ? 1 : 0;
    page.controls.push_back(claude);
    y += kRow + 4;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("claudeQuotaHint"), true});
    y += 22;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, label("claudeQuotaHint2"), true});
    y += 22;
    if (settings->claude_quota && host.claude_status) {
        const std::wstring note = host.claude_status();
        if (!note.empty()) {
            page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, note, true});
            y += 22;
        }
    }
    y += 12;
}

void SettingsWindow::build_pricing(int& y) {
    const auto section = [&](int id, std::wstring text) {
        kit::Control header;
        header.kind = KitKind::Header;
        header.id = id;
        header.rect = {kLeft, y, kRight - kLeft, 26};
        header.text = std::move(text);
        page.controls.push_back(header);
        y += 34;
    };
    const auto line = [&](std::wstring text, Role role = Role::InkMuted) {
        kit::Caption caption{{kLeft, y, kRight - kLeft, 20}, std::move(text)};
        caption.role = role;
        page.captions.push_back(caption);
        y += 24;
    };

    // The price table in use, and the explicit download. The page title already says Pricing, so this
    // first group has no header of its own.
    const Path file_path = active_dir.empty() ? Path() : active_dir / "prices.json";
    std::error_code error;
    const bool file = !file_path.empty() && std::filesystem::is_regular_file(file_path, error);
    std::wstring table;
    if (file) {
        const std::wstring date = file_date_text(file_path);
        table = date.empty() ? label("priceFile") : fill(label("priceFileDate"), L"{d}", date);
    } else {
        const std::string date = burndot::builtin_price_date();
        table = date.empty() ? label("priceBuiltin") : fill(label("priceBuiltinDate"), L"{d}", widen(date));
    }
    page.captions.push_back({{kLeft, y, kRight - kLeft, kRow}, table});
    y += kStep - 8;
    kit::Control update;
    update.kind = KitKind::Button;
    update.id = kUpdatePrices;
    update.rect = {kFieldX, y, kFieldW, kRow};
    update.text = label(updating ? "updating" : "updatePrices");
    update.enabled = !updating && !active_dir.empty();
    page.controls.push_back(update);
    y += kStep;
    // Advanced, off by default (Auto): a stored "display" also shows off; the CLI keeps all three modes.
    kit::Control recalc;
    recalc.kind = KitKind::Toggle;
    recalc.id = kCostMode;
    recalc.rect = {kLeft, y, kRight - kLeft, kRow};
    recalc.text = label("recalcCost");
    recalc.value = settings->cost_mode == "calculate" ? 1 : 0;
    page.controls.push_back(recalc);
    y += kRow + 4;
    line(label("recalcCostHint"));
    y += 12;

    // One group per vendor that has an option or a model without a price. DeepSeek always has its
    // holiday option.
    std::vector<std::pair<std::string, std::vector<std::string>>> vendors = {
        {"DeepSeek", {}}, {"Anthropic", {}}, {"OpenAI", {}}, {"Google", {}}, {"xAI", {}}, {"", {}}};
    for (const auto& model : scan->unpriced_models) {
        const std::string vendor(burndot::model_vendor(model));
        for (auto& [name, models] : vendors)
            if (name == vendor) models.push_back(model);
    }
    int vendor_id = kVendorBase + 1;
    for (const auto& [name, models] : vendors) {
        const bool deepseek = name == "DeepSeek";
        if (!deepseek && models.empty()) continue;
        section(vendor_id++, name.empty() ? label("otherVendor") : widen(name));
        if (deepseek) {
            kit::Control holidays;
            holidays.kind = KitKind::Toggle;
            holidays.id = kHolidays;
            holidays.rect = {kLeft, y, kRight - kLeft, kRow};
            holidays.text = label("holidayCalendar");
            holidays.value = settings->exclude_cn_holidays ? 1 : 0;
            SYSTEMTIME now{};
            GetLocalTime(&now);
            const bool ended = now.wYear > burndot::cn_holiday_last_year();
            holidays.enabled = !ended;
            page.controls.push_back(holidays);
            y += kRow + 4;
            std::wstring coverage = fill(label("holidayCoverage"), L"{from}", std::to_wstring(burndot::cn_holiday_first_year()));
            coverage = fill(coverage, L"{to}", std::to_wstring(burndot::cn_holiday_last_year()));
            line(coverage);
            if (ended)
                line(fill(label("holidayEnded"), L"{n}", std::to_wstring(burndot::cn_holiday_last_year())), Role::Warning);
        }
        if (!models.empty()) {
            // At most four names on the line, then how many more.
            std::wstring names;
            for (std::size_t i = 0; i < models.size() && i < 4; ++i) names += (i ? L", " : L"") + widen(models[i]);
            if (models.size() > 4) names += L" +" + std::to_wstring(models.size() - 4);
            line(fill(label("unpricedList"), L"{models}", names), Role::Warning);
        }
        y += 8;
    }
}

void SettingsWindow::build_about(int& y) {
    page.captions.push_back({{kLeft, y, kRight - kLeft, kRow}, widen(std::string("BurnDot ") + burndot::kVersion)});
    y += kStep;
    page.captions.push_back({{kLeft, y, kFieldX - kLeft - 12, kRow}, label("dataFolder")});
    kit::Control browse;
    browse.kind = KitKind::Button;
    browse.id = kBrowse;
    browse.rect = {kFieldX, y, kFieldW, kRow};
    browse.text = label("browse");
    page.controls.push_back(browse);
    y += kStep;
    page.captions.push_back(
        {{kLeft, y, kRight - kLeft, kRow}, active_dir.empty() ? label("notSaving") : shorten_path(active_dir), true});
    y += kStep;
    // Shows the scrubbed problem report to copy or save; nothing is sent.
    page.captions.push_back({{kLeft, y, kFieldX - kLeft - 12, kRow}, label("reportProblem")});
    kit::Control report;
    report.kind = KitKind::Button;
    report.id = kReport;
    report.rect = {kFieldX, y, kFieldW, kRow};
    report.text = label("reportOpen");
    report.name = label("reportProblem");
    page.controls.push_back(report);
    y += kStep;
}

// The Skin list: BITE, Pixel, then each local skin in <data folder>/skins. Every local skin is read
// and checked here, when the Ball page is built: at most 128 folders of at most 32 KiB each, so the
// list can show each skin's name and say at once why one does not load. A local skin's row shows its
// folder, so a skin named "Pixel" cannot pass for the built-in one.
void SettingsWindow::fill_skins() {
    skins.clear();
    static_assert(burndot::kBuiltinSkins.size() == 2, "add each built-in skin to the Skin list");
    for (const auto choice : burndot::kBuiltinSkins) {
        SkinEntry entry;
        entry.setting = burndot::skin_id(choice);
        entry.label = label(choice == burndot::SkinChoice::Bite ? "skinBite" : "skinPixel");
        entry.skin = burndot::builtin_skin(choice);
        skins.push_back(std::move(entry));
    }
    auto ids = burndot::list_local_skins(active_dir);
    // The chosen skin stays in the list even when its folder is gone or beyond the first 128 entries,
    // so that opening Settings never changes the choice by itself.
    const std::string chosen(burndot::local_skin_id(settings->skin));
    if (!chosen.empty() && std::find(ids.begin(), ids.end(), chosen) == ids.end()) ids.push_back(chosen);
    for (const auto& id : ids) {
        const std::wstring folder = L"skins/" + widen(id);
        SkinEntry entry;
        entry.setting = burndot::local_skin_setting(id);
        entry.label = folder;
        entry.local = true;
        entry.folder = folder;
        const auto loaded = burndot::load_local_skin(active_dir, id);
        if (loaded.ok()) {
            if (!loaded.skin->name.empty()) entry.label = widen(loaded.skin->name);
            entry.skin = loaded.skin->skin;
        } else {
            entry.error = widen(burndot::skin_load_error_text(settings->language, id, loaded.error));
            const bool folder_gone = loaded.error.store == burndot::SkinStoreError::NotFound &&
                                     loaded.error.path != narrow(folder) + "/skin.json";
            if (folder_gone || loaded.error.store == burndot::SkinStoreError::NoDataFolder)
                entry.label += L"  (" + label("folderMissing") + L")";
        }
        skins.push_back(std::move(entry));
    }
}

// ---- The time zone box: the one native control, for typed text ----

void SettingsWindow::make_zone_font() {
    const UINT dpi = window_dpi(hwnd);
    HFONT next = CreateFontW(-pixels(13, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             theme::family(settings->language == "zh"));
    if (zone_box) {
        SendMessageW(zone_box, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
        // As tall as the kit's fields (kRow, less the box's 3 px frame) and with the same text inset.
        SendMessageW(zone_box, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), pixels(kRow, dpi) - 6);
        COMBOBOXINFO info{};
        info.cbSize = sizeof(info);
        if (GetComboBoxInfo(zone_box, &info) && info.hwndItem)
            SendMessageW(info.hwndItem, EM_SETMARGINS, EC_LEFTMARGIN, MAKELPARAM(pixels(7, dpi), 0));
    }
    if (zone_font) DeleteObject(zone_font);
    zone_font = next;
}

void SettingsWindow::place_zone_box() {
    if (!zone_box) return;
    const bool here = tab == Tab::General;
    if (!here) {
        if (GetFocus() == zone_box || IsChild(zone_box, GetFocus())) SetFocus(hwnd);
        ShowWindow(zone_box, SW_HIDE);
        return;
    }
    // Under the Language row, in the field column, scrolled with the page.
    const UINT dpi = window_dpi(hwnd);
    const int top = 16 + 40 + kStep - page.scroll.offset;
    SetWindowPos(zone_box, nullptr, pixels(kFieldX, dpi), pixels(top, dpi), pixels(kFieldW, dpi), pixels(260, dpi),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    const bool visible = top >= page.viewport.y && top + kRow <= page.viewport.bottom();
    ShowWindow(zone_box, visible ? SW_SHOWNA : SW_HIDE);
}

const kit::Page& SettingsWindow::preview(int page_index, const burndot::Settings& data, const burndot::ScanStats& usage,
                                         const std::vector<burndot::Warning>& problems, const Path& dir,
                                         unsigned open_sources, kit::Fonts fonts) {
    preview_fonts = fonts;
    settings = &data;
    scan = &usage;
    warnings = &problems;
    expanded = open_sources;
    host.scan_age = nullptr;
    host.agy_status = nullptr;
    host.codex_status = nullptr;
    host.claude_status = nullptr;
    active_dir = dir;
    tab = static_cast<Tab>(std::clamp(page_index, 0, 4));
    status = dir.empty() ? label("sessionOnly") : std::wstring();
    page = {};
    build();
    return page;
}

}  // namespace ui
