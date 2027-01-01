#include "ui/icons.hpp"

#include <cmath>

namespace twns::icons {

namespace {

void stroke(NVGcontext* vg, float width, NVGcolor color) {
    nvgStrokeColor(vg, color);
    nvgStrokeWidth(vg, width);
    nvgLineCap(vg, NVG_ROUND);
    nvgLineJoin(vg, NVG_ROUND);
    nvgStroke(vg);
}

}  // namespace

void backspace(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    float h = r * 0.72f, tip = r * 0.55f, k = r * 0.3f, mid = cx + tip / 2;
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r, cy);
    nvgLineTo(vg, cx - r + tip, cy - h);
    nvgLineTo(vg, cx + r, cy - h);
    nvgLineTo(vg, cx + r, cy + h);
    nvgLineTo(vg, cx - r + tip, cy + h);
    nvgClosePath(vg);
    nvgMoveTo(vg, mid - k, cy - k);
    nvgLineTo(vg, mid + k, cy + k);
    nvgMoveTo(vg, mid + k, cy - k);
    nvgLineTo(vg, mid - k, cy + k);
    stroke(vg, width, color);
}

void shift(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color, bool filled, bool bar) {
    float top = cy - r, wing = cy, foot = cy + r * (bar ? 0.55f : 0.85f), stem = r * 0.45f;
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx, top);
    nvgLineTo(vg, cx + r, wing);
    nvgLineTo(vg, cx + stem, wing);
    nvgLineTo(vg, cx + stem, foot);
    nvgLineTo(vg, cx - stem, foot);
    nvgLineTo(vg, cx - stem, wing);
    nvgLineTo(vg, cx - r, wing);
    nvgClosePath(vg);
    if (filled) {
        nvgFillColor(vg, color);
        nvgFill(vg);
    }
    stroke(vg, width, color);
    if (!bar) return;
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - stem, cy + r);
    nvgLineTo(vg, cx + stem, cy + r);
    stroke(vg, width, color);
}

void smile(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    stroke(vg, width, color);
    nvgBeginPath(vg);
    nvgArc(vg, cx, cy + r * 0.05f, r * 0.52f, NVG_PI * 0.12f, NVG_PI * 0.88f, NVG_CW);
    stroke(vg, width, color);
    nvgBeginPath(vg);
    nvgCircle(vg, cx - r * 0.36f, cy - r * 0.26f, width * 0.62f);
    nvgCircle(vg, cx + r * 0.36f, cy - r * 0.26f, width * 0.62f);
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void send(NVGcontext* vg, float cx, float cy, float r, NVGcolor color) {
    // Two wings with the fold left open between them.
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r * 0.85f, cy - r * 0.9f);
    nvgLineTo(vg, cx + r, cy);
    nvgLineTo(vg, cx - r * 0.85f, cy + r * 0.9f);
    nvgLineTo(vg, cx - r * 0.85f, cy + r * 0.2f);
    nvgLineTo(vg, cx + r * 0.25f, cy);
    nvgLineTo(vg, cx - r * 0.85f, cy - r * 0.2f);
    nvgClosePath(vg);
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void search(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    float ring = r * 0.68f, ox = cx - r * 0.25f, oy = cy - r * 0.25f, from = ring * 0.71f;
    nvgBeginPath(vg);
    nvgCircle(vg, ox, oy, ring);
    nvgMoveTo(vg, ox + from, oy + from);
    nvgLineTo(vg, cx + r * 0.9f, cy + r * 0.9f);
    stroke(vg, width, color);
}

void enter(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    float y = cy + r * 0.3f, head = r * 0.5f;
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx + r, cy - r * 0.7f);
    nvgLineTo(vg, cx + r, y);
    nvgLineTo(vg, cx - r, y);
    nvgMoveTo(vg, cx - r + head, y - head);
    nvgLineTo(vg, cx - r, y);
    nvgLineTo(vg, cx - r + head, y + head);
    stroke(vg, width, color);
}

void copy(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    const float w = r * 1.2f, h = r * 1.45f, step = r * 0.5f, corner = r * 0.2f;
    const float left = cx - (w + step) / 2, top = cy - (h + step) / 2;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, left + step, top + step, w, h, corner);
    // Of the sheet behind only what the front one leaves free.
    nvgMoveTo(vg, left, top + h);
    nvgArcTo(vg, left, top, left + w, top, corner);
    nvgLineTo(vg, left + w, top);
    stroke(vg, width, color);
}

void paste(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, cx - r * 0.75f, cy - r * 0.8f, r * 1.5f, r * 1.8f, r * 0.2f);
    stroke(vg, width, color);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, cx - r * 0.4f, cy - r * 1.05f, r * 0.8f, r * 0.5f, r * 0.15f);
    nvgFillColor(vg, color);
    nvgFill(vg);
    nvgBeginPath(vg);
    for (float dy : {0.05f, 0.45f}) {
        nvgMoveTo(vg, cx - r * 0.35f, cy + r * dy);
        nvgLineTo(vg, cx + r * 0.35f, cy + r * dy);
    }
    stroke(vg, width, color);
}

void cross(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r, cy - r);
    nvgLineTo(vg, cx + r, cy + r);
    nvgMoveTo(vg, cx + r, cy - r);
    nvgLineTo(vg, cx - r, cy + r);
    stroke(vg, width, color);
}

void plus(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r, cy);
    nvgLineTo(vg, cx + r, cy);
    nvgMoveTo(vg, cx, cy - r);
    nvgLineTo(vg, cx, cy + r);
    stroke(vg, width, color);
}

void move(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    static constexpr float WAYS[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    float head = r * 0.3f;  // the empty middle is as wide as one arrowhead
    nvgBeginPath(vg);
    for (auto& [dx, dy] : WAYS) {
        float tx = cx + dx * r, ty = cy + dy * r;
        nvgMoveTo(vg, cx + dx * head, cy + dy * head);
        nvgLineTo(vg, tx, ty);
        nvgMoveTo(vg, tx - dx * head - dy * head, ty - dy * head - dx * head);
        nvgLineTo(vg, tx, ty);
        nvgLineTo(vg, tx - dx * head + dy * head, ty - dy * head + dx * head);
    }
    stroke(vg, width, color);
}

void moveAside(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    float head = r * 0.45f;
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r, cy);
    nvgLineTo(vg, cx + r, cy);
    for (float side : {-1.0f, 1.0f}) {
        nvgMoveTo(vg, cx + side * (r - head), cy - head);
        nvgLineTo(vg, cx + side * r, cy);
        nvgLineTo(vg, cx + side * (r - head), cy + head);
    }
    stroke(vg, width, color);
}

void player(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color, NVGcolor behind, bool off) {
    const float h = r * 0.8f, play = r * 0.3f, playY = cy - h * 0.25f, buttonsY = cy + h * 0.55f;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, cx - r, cy - h, r * 2, h * 2, r * 0.25f);
    stroke(vg, width, color);
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - play * 0.8f, playY - play);
    nvgLineTo(vg, cx + play, playY);
    nvgLineTo(vg, cx - play * 0.8f, playY + play);
    nvgClosePath(vg);
    for (float dx : {-0.5f, 0.0f, 0.5f}) nvgCircle(vg, cx + r * dx, buttonsY, width * 0.55f);
    nvgFillColor(vg, color);
    nvgFill(vg);
    if (!off) return;
    for (bool gap : {true, false}) {
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx - r, cy + r);
        nvgLineTo(vg, cx + r, cy - r);
        stroke(vg, gap ? width * 3 : width, gap ? behind : color);
    }
}

void reply(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    float left = cx - r;
    nvgBeginPath(vg);
    nvgMoveTo(vg, left + r * 2, cy + r * 0.75f);
    nvgLineTo(vg, left + r * 2, cy + r * 0.2f);
    nvgQuadTo(vg, left + r * 2, cy - r * 0.45f, left + r * 1.35f, cy - r * 0.45f);
    nvgLineTo(vg, left, cy - r * 0.45f);
    nvgMoveTo(vg, left + r * 0.6f, cy - r);
    nvgLineTo(vg, left, cy - r * 0.45f);
    nvgLineTo(vg, left + r * 0.6f, cy + r * 0.1f);
    stroke(vg, width, color);
}

void tick(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor plate, NVGcolor color, bool on) {
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, on ? r : r - width / 2);
    if (!on) return stroke(vg, width, plate);
    nvgFillColor(vg, plate);
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r * 0.45f, cy + r * 0.05f);
    nvgLineTo(vg, cx - r * 0.1f, cy + r * 0.4f);
    nvgLineTo(vg, cx + r * 0.48f, cy - r * 0.32f);
    stroke(vg, width, color);
}

void star(NVGcontext* vg, float cx, float cy, float r, NVGcolor color, bool filled) {
    constexpr int CORNERS = 10;
    constexpr float INNER = 0.45f, WIDTH = 1.8f;
    nvgBeginPath(vg);
    for (int i = 0; i < CORNERS; i++) {
        const float angle = NVG_PI * (2.0f * i / CORNERS - 0.5f), at = i % 2 ? r * INNER : r;
        const float x = cx + std::cos(angle) * at, y = cy + std::sin(angle) * at;
        i ? nvgLineTo(vg, x, y) : nvgMoveTo(vg, x, y);
    }
    nvgClosePath(vg);
    stroke(vg, WIDTH, color);  // with it the filled one has round points and the same size
    if (!filled) return;
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void chevronUp(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx - r, cy + r * 0.5f);
    nvgLineTo(vg, cx, cy - r * 0.5f);
    nvgLineTo(vg, cx + r, cy + r * 0.5f);
    stroke(vg, width, color);
}

void fullScreen(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color) {
    float arm = r * 0.6f;
    nvgBeginPath(vg);
    for (float sx : {-1.0f, 1.0f})
        for (float sy : {-1.0f, 1.0f}) {
            nvgMoveTo(vg, cx + sx * (r - arm), cy + sy * r);
            nvgLineTo(vg, cx + sx * r, cy + sy * r);
            nvgLineTo(vg, cx + sx * r, cy + sy * (r - arm));
        }
    stroke(vg, width, color);
}

void chevron(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color, bool closed) {
    nvgBeginPath(vg);
    if (closed) {
        nvgMoveTo(vg, cx - r * 0.5f, cy - r);
        nvgLineTo(vg, cx + r * 0.5f, cy);
        nvgLineTo(vg, cx - r * 0.5f, cy + r);
    } else {
        nvgMoveTo(vg, cx - r, cy - r * 0.5f);
        nvgLineTo(vg, cx, cy + r * 0.5f);
        nvgLineTo(vg, cx + r, cy - r * 0.5f);
    }
    stroke(vg, width, color);
}

void reload(NVGcontext* vg, float cx, float cy, float r, float width, NVGcolor color, bool mirrored) {
    float d = mirrored ? -1 : 1;
    auto px = [&](float ang) { return cx + d * std::cos(ang) * r; };
    auto py = [&](float ang) { return cy + std::sin(ang) * r; };
    constexpr float HEAD = NVG_PI * 1.20f, TAIL = NVG_PI * 0.70f;  // ~8 o'clock round to ~10
    nvgBeginPath(vg);
    nvgMoveTo(vg, px(HEAD), py(HEAD));
    for (int i = 1; i <= 40; i++) {
        float ang = HEAD + (2 * NVG_PI - (HEAD - TAIL)) * i / 40;
        nvgLineTo(vg, px(ang), py(ang));
    }
    float hx = px(HEAD), hy = py(HEAD), arm = r * 0.41f;
    nvgMoveTo(vg, hx, hy - arm);
    nvgLineTo(vg, hx, hy);
    nvgLineTo(vg, hx + d * arm, hy);
    stroke(vg, width, color);
}

}  // namespace twns::icons
