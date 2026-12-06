#pragma once
// The Settings window: modeless, paged, and live. Every change applies and saves at once; there is no
// Apply button. The window is one painted surface (the control kit, control_kit.hpp); the only native
// child is the time zone box, where the person types. It opens beside the ball and the card, on the side
// with more room, and remembers where it was moved for the rest of the run.
#include "control_kit.hpp"
#include "dialog_paint.hpp"
#include "pixel_text.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/source.hpp"
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
namespace ui {
class SettingsWindow {
public:
    using Path = std::filesystem::path;
    struct Host {
        // Applies and saves `draft` with the data folder `dir` (the current one, or a newly chosen one).
        // False when it was refused; Settings then shows the values in use again.
        bool (*persist)(HWND, const burndot::Settings&, const Path&);
        std::optional<Path> (*pick_folder)(HWND);
        void (*prices_changed)(const Path&);
        kit::Fonts (*fonts)();
        void (*closed)();  // after the window is gone
        void (*rescan)();  // starts a scan now
        std::wstring (*scan_age)();  // how long ago the last scan finished, e.g. "2 minutes ago"; "—" for none
        void (*report)();            // opens Report a problem
        std::wstring (*agy_status)();  // how the last Antigravity quota run went; empty for none
        std::wstring (*codex_status)();  // how the last Codex limit run went; empty for none
        std::wstring (*claude_status)();  // how the last Claude limit run went; empty for none
    };
    enum class Tab { General, Ball, Sources, Pricing, About };
    HWND hwnd{};
    // Opens the window, or brings the open one forward. `anchor`: the ball and the open card, in screen
    // pixels, which the window opens beside. `settings`, `scan` and `warnings` are the app's own, read on
    // every rebuild. `start`: the page to show; empty keeps the page shown last.
    void show(HWND owner, RECT anchor, HMONITOR monitor, const DialogStyle&, const burndot::Settings& settings,
              const Path& dir, const burndot::ScanStats& scan, const std::vector<burndot::Warning>& warnings, Host,
              std::optional<Tab> start = std::nullopt);
    // Shows the app's data again after a scan or a change made outside the window. Nothing when closed.
    void refresh();
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    // For burndot_card_shots: page `page_index` (0 General .. 4 About) as the window would show it, built
    // without a window. Not for a SettingsWindow that has one.
    // `expanded`: Sources page sources shown open, by source index.
    const kit::Page& preview(int page_index, const burndot::Settings&, const burndot::ScanStats&,
                             const std::vector<burndot::Warning>&, const Path& dir, unsigned expanded = 0,
                             kit::Fonts fonts = {});

private:
    struct SkinEntry {
        std::string setting;
        std::wstring label;
        std::wstring folder;  // "skins/<id>" for a local skin
        std::wstring error;  // why it does not load; empty when it loads
        std::optional<burndot::Skin> skin;  // the loaded skin, for its preview tile
        bool local = false;                 // from <data folder>/skins, not built in
    };
    Host host{};
    DialogStyle style{};
    const burndot::Settings* settings{};
    const burndot::ScanStats* scan{};
    const std::vector<burndot::Warning>* warnings{};
    unsigned expanded = 0;  // Sources page: bit i set when source i is open
    kit::Fonts preview_fonts;  // preview(): the fonts the skin tiles draw the ball's text with
    Path active_dir;
    Tab tab = Tab::General;
    kit::Page page;
    PixelText pixel_text;
    std::vector<SkinEntry> skins;
    std::wstring status;      // the line in the bottom bar
    bool zone_error = false;  // the typed time zone was not accepted
    bool zone_guard = false;  // filling the zone list; ignore its change notices
    bool updating = false;    // a price download started here is running
    HWND zone_box{};
    HFONT zone_font{};
    std::optional<POINT> moved_to;  // where the person last moved the window, this run

    std::wstring label(const char* key) const;
    void build();  // (re)creates the current page's controls from the settings in use
    void build_general(int& y);
    void build_ball(int& y);
    void build_sources(int& y);
    void build_pricing(int& y);
    void build_about(int& y);
    void fill_skins();
    void place_zone_box();
    void make_zone_font();
    void filter_zones(const std::wstring& typed);
    bool zone_accepted(const std::wstring& typed, std::string& stored) const;
    void commit_zone();
    void handle(const kit::Event&);
    void change(int id, int value);
    bool commit(const burndot::Settings& draft, const Path& dir);
    void choose_folder();
    void open_skins_folder();
    void update_prices();
    void finish_price(bool ok, const std::string& detail);
    void repaint(bool focus_changed = false, int changed_id = 0);
    void key(WPARAM vk);
    static LRESULT CALLBACK zone_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
};
}  // namespace ui
