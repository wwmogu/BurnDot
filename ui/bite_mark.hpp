#pragma once
#include <d2d1.h>
#include <cmath>

namespace ui {
// The BITE mark: a disc with one circular bite taken out of its upper right. In a 256 unit box the
// disc has centre (128, 128) and radius 112, and the bite is a circle with centre (192, 32) and
// radius 60. `center` is the disc's centre and `diameter` its width, both in DIPs.
//
// This is the one place that draws the BITE mark (the ball and the card header). A skin that supplies
// its own mark mask is drawn by ui::pixel::draw_mark in pixel_paint.hpp instead.
inline void draw_bite_mark(ID2D1RenderTarget& rt, ID2D1Brush* brush, D2D1_POINT_2F center, float diameter) {
    if (!brush || diameter <= 0) return;
    constexpr float disc_x = 128, disc_y = 128, disc_r = 112;
    constexpr float bite_x = 192, bite_y = 32, bite_r = 60;
    const float scale = diameter / (2 * disc_r);
    const auto at = [&](float x, float y) {
        return D2D1::Point2F(center.x + (x - disc_x) * scale, center.y + (y - disc_y) * scale);
    };
    // Where the two circles cross: `top` is on top of the disc, `side` on its right side.
    const float dx = bite_x - disc_x, dy = bite_y - disc_y;
    const float d = std::sqrt(dx * dx + dy * dy);
    const float a = (disc_r * disc_r - bite_r * bite_r + d * d) / (2 * d);
    const float h = std::sqrt(disc_r * disc_r - a * a);
    const float mx = disc_x + a * dx / d, my = disc_y + a * dy / d;
    const D2D1_POINT_2F top = at(mx + h * dy / d, my - h * dx / d);
    const D2D1_POINT_2F side = at(mx - h * dy / d, my + h * dx / d);

    ID2D1Factory* factory = nullptr;
    rt.GetFactory(&factory);
    ID2D1PathGeometry* path = nullptr;
    const HRESULT created = factory->CreatePathGeometry(&path);
    factory->Release();
    if (FAILED(created)) return;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink))) {
        sink->BeginFigure(top, D2D1_FIGURE_BEGIN_FILLED);
        // The long way round the disc, then back along the inside of the bite.
        sink->AddArc(D2D1::ArcSegment(side, {disc_r * scale, disc_r * scale}, 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                      D2D1_ARC_SIZE_LARGE));
        sink->AddArc(D2D1::ArcSegment(top, {bite_r * scale, bite_r * scale}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                      D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) rt.FillGeometry(path, brush);
        sink->Release();
    }
    path->Release();
}
}  // namespace ui
