#include "ui/button_sign.hpp"

#include "core/button_names.hpp"

#include <cmath>

namespace twns::button_sign {

namespace {

// Shapes in heights of a letter, y from 0 (top) to 1. BAR is the thickness of every line.
constexpr float BAR = 0.21f;
constexpr float BETWEEN = 0.13f;  // two letters

/// Draws shapes given in heights of a letter at their place.
struct Pen {
    NVGcontext* vg;
    float left, top, height;

    float x(float v) const { return left + v * height; }
    float y(float v) const { return top + v * height; }
    void shape(std::initializer_list<std::pair<float, float>> points) const {
        bool first = true;
        for (auto& [px, py] : points) {
            if (first) nvgMoveTo(vg, x(px), y(py));
            else nvgLineTo(vg, x(px), y(py));
            first = false;
        }
        nvgClosePath(vg);
    }
    void to(float px, float py) const { nvgLineTo(vg, x(px), y(py)); }
    // From the current point (`from`, `upper`) round the right side at `right` to (`end`, `lower`).
    void bowl(float from, float upper, float right, float lower, float end) const {
        constexpr float ROUND = 0.5523f;  // a quarter of a circle as a Bézier curve
        const float middle = (upper + lower) / 2, half = (lower - upper) / 2;
        nvgBezierTo(vg, x(from + (right - from) * ROUND), y(upper), x(right), y(middle - half * ROUND), x(right), y(middle));
        nvgBezierTo(vg, x(right), y(middle + half * ROUND), x(end + (right - end) * ROUND), y(lower), x(end), y(lower));
    }
    void hole(float leftSide, float upper, float from, float right, float lower) const {
        nvgMoveTo(vg, x(leftSide), y(upper));
        to(from, upper);
        bowl(from, upper, right, lower, from);
        to(leftSide, lower);
        nvgClosePath(vg);
        nvgPathWinding(vg, NVG_HOLE);
    }
};

float widthOf(char letter) {
    switch (letter) {
        case 'A': return 1;
        case 'B': return 0.79f;
        case 'X': return 0.92f;
        case 'Y': return 0.94f;
        case 'Z': return 0.74f;
        case 'L': return 0.6f;
        case 'R': return 0.82f;
        case 'S': return 0.76f;
        default: return 0;
    }
}

void letterShape(const Pen& p, char letter) {
    const float w = widthOf(letter);
    switch (letter) {
        case 'A':
            p.shape({{0, 1}, {0.385f, 0}, {0.615f, 0}, {1, 1}, {0.765f, 1}, {0.684f, 0.79f}, {0.316f, 0.79f}, {0.235f, 1}});
            p.shape({{0.389f, 0.6f}, {0.5f, 0.312f}, {0.611f, 0.6f}});
            nvgPathWinding(p.vg, NVG_HOLE);
            break;
        case 'B':
            nvgMoveTo(p.vg, p.x(0), p.y(0));
            p.to(0.45f, 0);
            p.bowl(0.45f, 0, 0.74f, 0.49f, 0.5f);
            p.bowl(0.5f, 0.49f, w, 1, 0.48f);
            p.to(0, 1);
            nvgClosePath(p.vg);
            p.hole(BAR, 0.19f, 0.42f, 0.53f, 0.4f);
            p.hole(BAR, 0.59f, 0.45f, 0.58f, 0.81f);
            break;
        case 'X': {
            const float d = 0.26f, lean = w - d, notch = (w / 2 - d) / lean;
            p.shape({{0, 0}, {d, 0}, {w / 2, notch}, {lean, 0}, {w, 0}, {w - lean / 2, 0.5f}, {w, 1}, {lean, 1}, {w / 2, 1 - notch}, {d, 1}, {0, 1}, {lean / 2, 0.5f}});
            break;
        }
        case 'Y': {
            const float d = 0.25f, l = (w - BAR) / 2, r = (w + BAR) / 2;
            p.shape({{0, 0}, {d, 0}, {w / 2, 0.35f}, {w - d, 0}, {w, 0}, {r, 0.58f}, {r, 1}, {l, 1}, {l, 0.58f}});
            break;
        }
        case 'Z':
            p.shape({{0, 0}, {w, 0}, {w, 0.19f}, {0.27f, 1 - BAR}, {w, 1 - BAR}, {w, 1}, {0, 1}, {0, 0.81f}, {w - 0.27f, BAR}, {0, BAR}});
            break;
        case 'L':
            p.shape({{0, 0}, {BAR, 0}, {BAR, 1 - BAR}, {w, 1 - BAR}, {w, 1}, {0, 1}});
            break;
        case 'R':
            nvgMoveTo(p.vg, p.x(0), p.y(0));
            p.to(0.45f, 0);
            p.bowl(0.45f, 0, 0.77f, 0.6f, 0.53f);
            for (auto [px, py] : {std::pair{0.82f, 1.0f}, {0.56f, 1.0f}, {0.27f, 0.6f}, {BAR, 0.6f}, {BAR, 1.0f}, {0.0f, 1.0f}}) p.to(px, py);
            nvgClosePath(p.vg);
            p.hole(BAR, 0.19f, 0.43f, 0.555f, 0.41f);
            break;
        case 'S': {
            // A band of the thickness BAR along two arcs that meet in the middle.
            constexpr int STEPS = 14;                              // points of one arc
            constexpr float OPEN = 0.12f * NVG_PI;                 // where the ends stop, above and below the side
            const float rx = (w - BAR) / 2, ry = (1 - BAR) / 4;    // of the middle of the band
            std::vector<std::pair<float, float>> outer, inner;
            for (int arc = 0; arc < 2; arc++)
                for (int i = 0; i <= STEPS; i++) {
                    // Above: from the right end over the top to the middle; below: on to the left end.
                    const float t = (float)i / STEPS, way = 1.5f * NVG_PI - OPEN;
                    const float angle = arc == 0 ? -OPEN - t * way : -NVG_PI / 2 + t * way, turn = arc == 0 ? 1 : -1;
                    const float cx = w / 2 + rx * std::cos(angle), cy = BAR / 2 + ry * (arc == 0 ? 1 : 3) + ry * std::sin(angle);
                    float nx = std::cos(angle) / rx, ny = std::sin(angle) / ry;  // across the band
                    const float length = std::sqrt(nx * nx + ny * ny) / (BAR / 2) * turn;
                    outer.push_back({cx + nx / length, cy + ny / length});
                    inner.push_back({cx - nx / length, cy - ny / length});
                }
            nvgMoveTo(p.vg, p.x(outer[0].first), p.y(outer[0].second));
            for (auto& [px, py] : outer) p.to(px, py);
            for (auto it = inner.rbegin(); it != inner.rend(); ++it) p.to(it->first, it->second);
            nvgClosePath(p.vg);
            break;
        }
        default: break;
    }
}

/// Plus, minus or a triangle, drawn round its middle.
bool plainShape(NVGcontext* vg, const Sign& s) {
    const float h = s.height, bar = BAR * h, half = h / 2;
    const bool plus = s.name == "+" || s.name == joycon::PLUS;
    if (plus || s.name == joycon::MINUS) {
        const Pen p{vg, s.x, s.y, 1};
        const float b = bar / 2;
        if (plus) p.shape({{-b, -half}, {b, -half}, {b, -b}, {half, -b}, {half, b}, {b, b}, {b, half}, {-b, half}, {-b, b}, {-half, b}, {-half, -b}, {-b, -b}});
        else p.shape({{-half, -b}, {half, -b}, {half, b}, {-half, b}});
        return true;
    }
    // Which way the triangle points; its middle lies nearer to the wide side.
    float dx = 0, dy = 0;
    if (s.name == joycon::UP) dy = -1;
    else if (s.name == joycon::DOWN) dy = 1;
    else if (s.name == joycon::LEFT) dx = -1;
    else if (s.name == joycon::RIGHT) dx = 1;
    else return false;
    const float tip = h * 0.46f, base = -h * 0.32f, side = h * 0.45f;
    const Pen p{vg, s.x, s.y, 1};
    p.shape({{dx * tip, dy * tip}, {dx * base - dy * side, dy * base + dx * side}, {dx * base + dy * side, dy * base - dx * side}});
    return true;
}

}  // namespace

void draw(NVGcontext* vg, const std::vector<Sign>& signs, NVGcolor color) {
    nvgBeginPath(vg);
    for (auto& s : signs) {
        if (plainShape(vg, s)) continue;
        float width = -BETWEEN;
        for (char letter : s.name) width += widthOf(letter) + BETWEEN;
        float left = s.x - width / 2 * s.height;
        if (s.name == "B") left += 0.03f * s.height;  // its left side is the heavy one
        for (char letter : s.name) {
            letterShape({vg, left, s.y - s.height / 2, s.height}, letter);
            left += (widthOf(letter) + BETWEEN) * s.height;
        }
    }
    nvgFillColor(vg, color);
    nvgFill(vg);
}

}  // namespace twns::button_sign
