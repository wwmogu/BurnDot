#pragma once
// The Details window: what the usage looked like over the last 7, 30 or 90 days, drawn from the analysis
// the scan builds (burndot/analysis.hpp). Modeless and read-only. Like Settings it is one painted surface
// with the control kit's controls (the range, cost or tokens, Close), and opens beside the ball and the
// card. Everything it shows comes from the usage already read; it reads no file and goes nowhere.
#include "control_kit.hpp"
#include "dialog_paint.hpp"
#include "pixel_text.hpp"
#include "burndot/analysis.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ui {
class DetailsWindow {
public:
    struct Fonts {
        kit::Fonts kit;
        IDWriteTextFormat* big = nullptr;  // the window's total
    };
    struct Host {
        Fonts (*fonts)();
        void (*closed)();  // after the window is gone
    };
    // The window's client area, in DIPs.
    static constexpr int kWidth = 640, kHeight = 560;

    HWND hwnd{};
    // Opens the window, or brings the open one forward. `anchor`: the ball and the open card, in screen
    // pixels. `settings`, `analysis` and `scan` (for the weekly limits) are the app's own, read on every rebuild.
    void show(HWND owner, RECT anchor, HMONITOR monitor, const DialogStyle&, const burndot::Settings& settings,
              const burndot::Analysis& analysis, const burndot::ScanStats& scan, Host);
    // Shows the app's data again after a scan or a settings change. Nothing when closed.
    void refresh();
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);

    // For burndot_card_shots: builds the window's content without a window, with the range `window_index`
    // (into kAnalysisWindowDays) and cost or tokens, and `hover_day` (an index into the range's days, or -1)
    // under the mouse, at the instant `now_ms` (for the weekly limits), scrolled as `scroll` says. Then paint()
    // draws it.
    enum class PreviewScroll { Top, Models, End };
    void preview(const burndot::Settings&, const burndot::Analysis&, const burndot::ScanStats&, std::int64_t now_ms,
                 int window_index, bool tokens, int hover_day, PreviewScroll scroll = PreviewScroll::Top);
    void paint(ID2D1RenderTarget&, const Fonts&, PixelText* pixel_text);

private:
    Host host{};
    DialogStyle style{};
    const burndot::Settings* settings{};
    const burndot::Analysis* analysis{};
    const burndot::ScanStats* scan{};
    std::int64_t now_ms = 0;  // when the page was built; the weekly limits are told against it
    int range = 1;            // index into kAnalysisWindowDays; 30 days at first
    bool tokens = false;      // the numbers and the chart show tokens instead of cost
    int hover_day = -1;       // the chart's day under the mouse, from the range's first day; -1 for none
    kit::Page page;
    PixelText pixel_text;
    std::optional<POINT> moved_to;  // where the person last moved the window, this run
    // Where the parts drawn outside the kit sit, in content DIPs (they scroll with the page).
    struct Layout {
        int total_y = 0;
        burndot::DipRect chart;
        int legend_y = 0;
        // Small shapes beside the text of the sections below the chart: source dots and share bars.
        struct Mark {
            burndot::DipRect rect;
            Role role = Role::Accent;
        };
        std::vector<Mark> marks;
    } layout;

    std::wstring label(const char* key) const;
    void build();
    struct TableRow;
    void build_table(int& y, int header_id, const char* title, const char* first_column,
                     const std::vector<TableRow>& rows);
    void build_models(int& y);
    void build_projects(int& y);
    void build_cost(int& y);
    void build_limits(int& y);
    void handle(const kit::Event&);
    void repaint(bool focus_changed = false, int changed_id = 0);
    void key(WPARAM vk);
    bool hover_at(float x, float y);  // updates hover_day; true when it changed
};
}  // namespace ui
