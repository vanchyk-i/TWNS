#pragma once

#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <borealis.hpp>

#include <map>
#include <string>

/// Helpers for the drawn pictures of «Керування» and of the tutorial.
namespace twns::sketch {

inline void fill(NVGcontext* vg, NVGcolor color) {
    nvgFillColor(vg, color);
    nvgFill(vg);
}

inline void font(NVGcontext* vg, float size, NVGcolor color, int align) {
    nvgFontFaceId(vg, brls::Application::getDefaultFont());
    nvgFontSize(vg, size);
    nvgFillColor(vg, color);
    nvgTextAlign(vg, align);
}

/// One line at (x, y).
inline void line(NVGcontext* vg, const std::string& text, float x, float y, float size, NVGcolor color,
                 int align = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE) {
    font(vg, size, color, align);
    nvgText(vg, x, y, text.c_str(), nullptr);
}

/// A paragraph in a column `w` wide from (x, y) down; `align` is horizontal only. Returns
/// where it ends. nvgTextBox counts the space at a break, which shifts such lines.
inline float paragraph(NVGcontext* vg, const std::string& text, float x, float y, float w, float size, NVGcolor color, int align) {
    font(vg, size, color, align | NVG_ALIGN_TOP);
    if (align & NVG_ALIGN_CENTER) x += w / 2;
    else if (align & NVG_ALIGN_RIGHT) x += w;
    float height = 0;
    nvgTextMetrics(vg, nullptr, nullptr, &height);
    NVGtextRow row;
    const char* rest = text.c_str();
    while (nvgTextBreakLines(vg, rest, nullptr, w, &row, 1)) {
        const char *from = row.start, *to = row.end;
        while (from < to && *from == ' ') from++;
        while (to > from && to[-1] == ' ') to--;
        if (from < to) nvgText(vg, x, y, from, to);
        y += height * 1.3f;
        rest = row.next;
    }
    return y;
}

/// The body of a Joy-Con: round on the outer side.
inline void joyCon(NVGcontext* vg, float x, float y, float w, float h, bool left) {
    const float out = w * 0.45f, in = 8;
    nvgBeginPath(vg);
    if (left) nvgRoundedRectVarying(vg, x, y, w, h, out, in, in, out);
    else nvgRoundedRectVarying(vg, x, y, w, h, in, out, out, in);
    fill(vg, left ? nvgRGB(63, 189, 240) : nvgRGB(255, 95, 86));
}

/// Strokes the lines of an arrow.
inline void arrowLine(NVGcontext* vg, float width) {
    nvgStrokeColor(vg, theme::accentLight());
    nvgStrokeWidth(vg, width);
    nvgLineCap(vg, NVG_ROUND);
    nvgLineJoin(vg, NVG_ROUND);
    nvgStroke(vg);
}

/// A Joy-Con from the side with its nose to the right, `raised` by degrees; `twist`: with an
/// arrow round it.
inline void joyConFromSide(NVGcontext* vg, float cx, float cy, float raised, bool left, bool twist) {
    constexpr float LONG = 176, THICK = 26;
    nvgSave(vg);
    nvgTranslate(vg, cx, cy);
    nvgRotate(vg, -raised * NVG_PI / 180);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, -LONG / 2, -THICK / 2, LONG, THICK, 9);
    fill(vg, left ? nvgRGB(63, 189, 240) : nvgRGB(255, 95, 86));
    nvgBeginPath(vg);
    for (float at : {-34.0f, 34.0f}) nvgRoundedRect(vg, at - 13, -THICK / 2 - 6, 26, 7, 2);  // the buttons
    fill(vg, theme::muted());
    if (twist) {
        // Round the body: the near half of a ring, with a point at both ends.
        constexpr float RX = 13, RY = 36;
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0, -RY);
        nvgBezierTo(vg, -RX * 1.6f, -RY, -RX * 1.6f, RY, 0, RY);
        for (float end : {-RY, RY}) {
            const float back = end < 0 ? 1 : -1;
            nvgMoveTo(vg, -13, end - 6 * back);
            nvgLineTo(vg, 2, end);
            nvgLineTo(vg, -9, end + 12 * back);
        }
        arrowLine(vg, 5);
    }
    nvgRestore(vg);
}

/// The app's own icons (resources/icons), loaded once and freed with the view.
class Icons {
public:
    ~Icons() {
        if (NVGcontext* vg = brls::Application::getNVGContext())
            for (auto& [name, image] : images) nvgDeleteImage(vg, image);
    }
    void draw(NVGcontext* vg, const std::string& name, float cx, float cy, float w, float h, NVGcolor tint = nvgRGB(255, 255, 255)) {
        auto it = images.find(name);
        if (it == images.end()) {
            std::string path = std::string(BRLS_ASSET("icons/")) + name + ".png";
            it = images.emplace(name, nvgCreateImage(vg, path.c_str(), 0)).first;
        }
        if (it->second <= 0) return;
        nvgBeginPath(vg);
        nvgRect(vg, cx - w / 2, cy - h / 2, w, h);
        NVGpaint picture = nvgImagePattern(vg, cx - w / 2, cy - h / 2, w, h, 0, it->second, 1);
        picture.innerColor = picture.outerColor = tint;  // the icons are white
        nvgFillPaint(vg, picture);
        nvgFill(vg);
    }

private:
    std::map<std::string, int> images;
};

}  // namespace twns::sketch
