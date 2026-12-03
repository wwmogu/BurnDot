#include "source_row.hpp"
#include "theme.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/i18n.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"

namespace ui {
void paint_row(Canvas& c, IDWriteFactory* factory, RowFonts font, const burndot::PanelModelRow& row, D2D1_RECT_F r,
               int base_height, bool expanded, std::int64_t peak, std::string_view lang) {
    const auto tr = [&](const char* id) { return widen(burndot::tr(lang, id)); };
    constexpr unsigned colors[] = {0xE08A5A, 0x3DDC97, 0x8B93F5, 0x5BC0EB, 0xF2A2C0};
    const unsigned color = colors[burndot::source_index(row.source)];
    const float left = r.left, right = r.right, top = r.top;
    c.round({left, top + 8, left + 8, top + 16}, 4, color);
    const auto name = tr(row.label_key);
    float x = left + 14;
    c.text(name, font.body, {x, top + 2, right - 160, top + 22}, row.show_numbers ? theme::ink : theme::muted);
    x += Canvas::width(factory, font.body, name) + 4;
    auto tag = [&](const char* id, unsigned ink) {
        const auto label = tr(id);
        const float w = Canvas::width(factory, font.tag, label) + 8;
        if (x + w > right - 150) return;
        c.round({x, top + 4, x + w, top + 18}, 4, ink, true);
        c.text(label, font.tag, {x + 4, top + 5, x + w, top + 18}, ink);
        x += w + 4;
    };
    if (row.estimate) tag("est", theme::muted);
    if (row.no_price) tag("noPrice", theme::accent);
    if (row.partial) tag("partialTag", theme::accent);
    auto number = [&](std::wstring_view value, IDWriteTextFormat* f, float end, float min_x, unsigned ink) {
        const float start = std::max(min_x, end - Canvas::width(factory, f, value) - 1);
        c.text(value, f, {start, top + 2, end, top + 22}, ink);
    };
    if (row.show_numbers) {
        number(widen(burndot::compact_count(row.tokens)), font.body, right - 84, right - 168, theme::muted);
        number(widen(money_short(row.cost)), font.body, right, right - 80, theme::ink);
        const float track = top + static_cast<float>(std::max(base_height - 10, 24));
        c.round({left, track, right, track + 3}, 1.5f, theme::line);
        const float w = (right - left) * static_cast<float>(row.tokens) / static_cast<float>(peak);
        if (w > 0) c.round({left, track, left + w, track + 3}, 1.5f, color);
    } else {
        number(tr(row.status == burndot::SourceStatus::NoLogs ? "noLogsYet" : "folderMissing"), font.detail, right,
               left + 80, theme::muted);
    }
    if (!expanded) return;
    float y = top + static_cast<float>(base_height);
    const char* keys[] = {"input", "output", "cacheRead", "cacheWrite"};
    const std::int64_t values[] = {row.input_tokens, row.output_tokens, row.cache_read_tokens, row.cache_write_tokens};
    const float col = (right - left) / 4;
    for (int i = 0; i < 4; ++i) {
        const float cx = left + col * static_cast<float>(i);
        c.text(tr(keys[i]) + L" " + widen(burndot::compact_count(values[i])), font.detail,
               {cx, y, cx + col - 2, y + 14}, theme::muted);
    }
    y += 14;
    // Keep all model lines inside the fixed expansion allocated by panel_layout.
    const int count = static_cast<int>(row.models.size()) + (row.more_models > 0 ? 1 : 0) + (row.deepseek_line ? 1 : 0);
    const float step = std::min(14.f, (r.bottom - y) / static_cast<float>(std::max(1, count)));
    for (const auto& model : row.models) {
        auto label =
            widen(model.name + "  " + burndot::compact_count(model.tokens) + "  " + money_short(model.cost));
        if (model.no_price || model.estimate) label += L"  " + tr(model.no_price ? "noPrice" : "est");
        c.text(label, font.tag, {left, y, right, y + step}, theme::ink);
        y += step;
    }
    if (row.more_models > 0) {
        auto label = tr("moreModels");
        auto pos = label.find(L"{n}");
        if (pos != std::wstring::npos) label.replace(pos, 3, std::to_wstring(row.more_models));
        c.text(label, font.tag, {left, y, right, y + step}, theme::muted);
        y += step;
    }
    if (row.deepseek_line) c.text(tr("dshEstimateLine"), font.tag, {left, y, right, r.bottom}, theme::muted);
}
}  // namespace ui
