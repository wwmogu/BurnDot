#include "source_row.hpp"
#include "pixel_paint.hpp"
#include "theme.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/i18n.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"

#include <chrono>

namespace ui {
namespace {
burndot::PixelChevron pixel_shape(Chevron direction) {
    return direction == Chevron::Right  ? burndot::PixelChevron::Right
           : direction == Chevron::Down ? burndot::PixelChevron::Down
                                        : burndot::PixelChevron::Up;
}
}  // namespace

float pixel_chevron_left(Canvas& c, float x, float y, Chevron direction) {
    auto& rt = *c.target();
    return static_cast<float>(pixel::chevron_box(rt, pixel_shape(direction), {x, y}).x0) / pixel::scale_of(rt);
}

float pixel_text_air(Canvas& c) {
    const float scale = pixel::scale_of(*c.target());
    return static_cast<float>(2 * pixel::cell_px(scale)) / scale;
}

void paint_chevron(Canvas& c, float x, float y, Chevron direction, Role color) {
    if (pixel::active()) {
        pixel::draw_chevron(*c.target(), c.brush(color), pixel_shape(direction), {x, y});
        return;
    }
    constexpr float half = 3.5f;
    switch (direction) {
        case Chevron::Right:
            c.line({x - half / 2, y - half}, {x + half / 2, y}, color, 1.3f);
            c.line({x + half / 2, y}, {x - half / 2, y + half}, color, 1.3f);
            break;
        case Chevron::Down:
            c.line({x - half, y - half / 2}, {x, y + half / 2}, color, 1.3f);
            c.line({x, y + half / 2}, {x + half, y - half / 2}, color, 1.3f);
            break;
        case Chevron::Up:
            c.line({x - half, y + half / 2}, {x, y - half / 2}, color, 1.3f);
            c.line({x, y - half / 2}, {x + half, y + half / 2}, color, 1.3f);
            break;
    }
}

float paint_chip(Canvas& c, IDWriteFactory* factory, IDWriteTextFormat* font, std::wstring_view label, float x,
                 float mid_y, float limit, Role border, Role ink) {
    const float w = c.measure(factory, font, label) + 10;
    if (x + w > limit) return 0;
    if (pixel::active()) {
        // A DIP wider on each side than the smooth chip (into the gap after it) and 2 DIPs taller above and
        // below, so that the one-cell outline and its notched corners keep a pixel or more of air round the
        // text: SimSun's 12 px strike beside it is 11 px tall at 100%.
        pixel::outline(*c.target(), c.brush(border), {x - 1, mid_y - 10, x + w + 1, mid_y + 10});
    } else {
        const D2D1_RECT_F box{x + 0.5f, mid_y - 8 + 0.5f, x + w - 0.5f, mid_y + 8 - 0.5f};
        c.round(box, theme::skin.metrics.control_radius, border, true);
    }
    c.centered(label, font, {x, mid_y - 8, x + w, mid_y + 8}, ink);
    return w;
}

void paint_row(Canvas& c, IDWriteFactory* factory, RowFonts font, const burndot::PanelModelRow& row, D2D1_RECT_F r,
               int base_height, bool expanded, std::int64_t share_total, std::string_view lang) {
    const auto tr = [&](const char* id) { return widen(burndot::tr(lang, id)); };
    const auto cols = burndot::row_columns(static_cast<int>(r.right - r.left));
    const float left = r.left, right = r.right, top = r.top;
    const float line_h = static_cast<float>(base_height);
    const float mid = top + line_h / 2;
    const auto at = [&](int offset) { return left + static_cast<float>(offset); };
    const bool active = burndot::row_active(row);
    const Role ink = active && row.show_numbers ? Role::Ink : Role::InkMuted;

    // The source dot; the pixel style draws it as a square of the same size on whole device pixels.
    if (pixel::active())
        pixel::fill_rect(*c.target(), c.brush(burndot::source_role(row.source)),
                         {at(cols.dot), mid - 4, at(cols.dot) + 8, mid + 4});
    else
        c.round({at(cols.dot), mid - 4, at(cols.dot) + 8, mid + 4}, 4, burndot::source_role(row.source));
    const auto name = tr(row.label_key);
    c.aligned(name, font.body, {at(cols.name), top, at(cols.name_end), top + line_h}, ink,
              DWRITE_TEXT_ALIGNMENT_LEADING);
    float x = at(cols.name) + c.measure(factory, font.body, name) + 6;
    const float chip_limit = at(cols.name_end);
    auto tag = [&](const char* id, Role border, Role text) {
        const float w = paint_chip(c, factory, font.tag, tr(id), x, mid, chip_limit, border, text);
        if (w > 0) x += w + 4;
    };
    if (row.estimate) tag("est", Role::Border, Role::InkMuted);
    if (row.no_price) tag("noPrice", Role::Warning, Role::Warning);
    if (row.partial) tag("partialTag", Role::Warning, Role::Warning);

    auto number = [&](std::wstring_view value, int right_edge, Role color) {
        c.aligned(value, font.body, {at(right_edge) - 90, top, at(right_edge), top + line_h}, color,
                  DWRITE_TEXT_ALIGNMENT_TRAILING);
    };
    if (row.show_numbers) {
        if (share_total > 0 && active)
            number(widen(burndot::token_share_text(row.tokens, share_total)), cols.share_right, Role::InkMuted);
        number(widen(burndot::compact_count(row.tokens)), cols.tokens_right, ink);
        number(widen(money_short(row.cost)), cols.cost_right, ink);
    } else {
        c.aligned(tr(row.status == burndot::SourceStatus::NoLogs ? "noLogsYet" : "folderMissing"), font.detail,
                  {at(cols.share_right) - 40, top, at(cols.cost_right), top + line_h}, Role::InkMuted,
                  DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    paint_chevron(c, at(cols.chevron) + 5, mid, expanded ? Chevron::Down : Chevron::Right, Role::InkMuted);
    if (!expanded) return;
    float y = top + line_h + 2;
    const char* keys[] = {"input", "output", "cacheRead", "cacheWrite"};
    const std::int64_t values[] = {row.input_tokens, row.output_tokens, row.cache_read_tokens, row.cache_write_tokens};
    const float col = (right - left) / 4;
    for (int i = 0; i < 4; ++i) {
        const float cx = left + col * static_cast<float>(i);
        c.text(tr(keys[i]) + L" " + widen(burndot::compact_count(values[i])), font.detail,
               {cx, y, cx + col - 2, y + 14}, Role::InkMuted);
    }
    y += 14;
    // Keep all model lines inside the fixed expansion allocated by panel_layout.
    const int count = static_cast<int>(row.models.size()) + (row.more_models > 0 ? 1 : 0) + (row.cost_line ? 1 : 0) +
                      (row.weekly_limit ? 1 : 0);
    const float step = std::min(14.f, (r.bottom - y) / static_cast<float>(std::max(1, count)));
    for (const auto& model : row.models) {
        auto label = widen(model.name + "  " + burndot::compact_count(model.tokens) + "  " + money_short(model.cost));
        if (model.no_price || model.estimate) label += L"  " + tr(model.no_price ? "noPrice" : "est");
        c.text(label, font.tag, {left, y, right, y + step}, Role::Ink);
        y += step;
    }
    if (row.more_models > 0) {
        auto label = tr("moreModels");
        auto pos = label.find(L"{n}");
        if (pos != std::wstring::npos) label.replace(pos, 3, std::to_wstring(row.more_models));
        c.text(label, font.tag, {left, y, right, y + step}, Role::InkMuted);
        y += step;
    }
    if (row.cost_line) {
        c.text(tr(row.cost_line), font.tag, {left, y, right, row.weekly_limit ? y + step : r.bottom}, Role::InkMuted);
        y += step;
    }
    if (row.weekly_limit) {
        const auto now =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        c.text(widen(burndot::weekly_limit_text(*row.weekly_limit, now, lang)), font.tag, {left, y, right, y + step},
               Role::InkMuted);
    }
}
}  // namespace ui
