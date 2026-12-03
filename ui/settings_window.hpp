#pragma once
#include "dialog_paint.hpp"
#include "burndot/price_update.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"
#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>
namespace ui {
class SettingsWindow {
public:
    using Path = std::filesystem::path;
    struct Host {
        bool (*persist)(HWND, const burndot::Settings&, const Path&);
        std::optional<Path> (*pick_folder)(HWND);
        void (*prices_changed)(const Path&);
    };
    HWND hwnd{};
    void show(HWND owner, HWND panel, HMONITOR monitor, const DialogStyle&, const burndot::Settings&, const Path&,
              const burndot::ScanStats&, Host);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);

private:
    HWND language_box{}, mode_box{}, zone_box{}, week_box{}, opacity_box{}, top_box{}, path_label{}, status_label{},
        face_box{}, holiday_box{}, theme_box{}, skin_box{};
    HWND zone_error{}, price_label{}, update_button{}, skin_error{};
    // One per row of the Skin list: the setting it stores, its label, and why it does not load (empty
    // when it loads).
    struct SkinEntry {
        std::string setting;
        std::wstring label;
        std::wstring error;
    };
    std::vector<SkinEntry> skin_entries;
    HWND source_checks[burndot::kSourceCount]{};
    HWND source_status[burndot::kSourceCount]{};
    bool zone_guard = false;
    bool done = false;
    bool zone_ok = true;
    std::atomic<bool> updating{false};
    struct Caption {
        HWND hwnd;
        const char* key;
    };
    struct Child {
        HWND hwnd;
        burndot::DipRect rect;
    };
    std::vector<Caption> captions;
    std::vector<Child> children;
    Host host{};
    // Folder chosen in the dialog, possibly not applied yet.
    Path pending_dir;
    // Folder BurnDot reads and writes now. Prices go here, never to an unapplied pending_dir.
    Path active_dir;
    burndot::ScanStats scan{};
    const burndot::Settings* settings{};
    ScrollArea scroll{0};
    HFONT font{};
    int content_dip = 860;
    void run_modal(HWND window, HWND owner, HWND panel);
    void layout();
    void apply();
    void update_prices();
    void finish_price(bool ok, const std::string& detail);
    void path_caption();
    void price_caption();
    void source_captions();
    void filter_zones(const std::wstring& current);
    void note_zone(const std::wstring& current);
    bool zone_accepted(std::string& stored) const;
    void populate(const burndot::Settings& settings);
    void fill_skins(const std::string& selected);
    void note_skin();
    void rebuild_font();
    std::wstring label(const char* key) const;
    std::vector<std::string> zone_catalog() const;
    using Add = std::function<HWND(const wchar_t*, const wchar_t*, DWORD, int, int, int, int, int)>;
    void create_fields(const Add&, const DialogStyle&);
};
}  // namespace ui
