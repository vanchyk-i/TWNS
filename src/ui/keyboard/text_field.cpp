#include "ui/keyboard/text_field.hpp"

#include "ui/emotes.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>

namespace twns {

using namespace brls;

namespace {

constexpr float FONT = 26, LINE = 38, PICTURE = LINE * 0.8f;
constexpr float PAD_X = 18, PAD_Y = 12;
constexpr float DROP = PICTURE / 2.6f;  // the drop's round part; it is as tall as the cursor
constexpr float DROP_TIP = DROP * 1.6f;
constexpr Time HANDLE_SHOWN = 4000000;
constexpr int BLINK_ON_MS = 550, BLINK_MS = 1000;

void useFont(NVGcontext* vg) {
    nvgFontSize(vg, FONT);
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
}

}  // namespace

/// Every touch of the field moves the cursor under the finger; the drop is dragged from
/// where it was taken.
class FieldTouch : public GestureRecognizer {
public:
    explicit FieldTouch(TextField* field) : field(field) {}
    GestureState recognitionLoop(TouchState touch, MouseState mouse, View*, Sound*) override {
        if (touch.phase == TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
        }
        if (!enabled || touch.phase == TouchPhase::NONE) return GestureState::FAILED;
        if (touch.phase == TouchPhase::START) state = GestureState::UNSURE;
        else if (state == GestureState::INTERRUPTED) return state;
        field->touch(touch.position, touch.phase == TouchPhase::START);
        if (touch.phase == TouchPhase::END) state = GestureState::END;
        return state;
    }

private:
    TextField* field;
};

TextField::TextField(EditBuffer* buffer) : buffer(buffer) {
    addGestureRecognizer(new FieldTouch(this));
}

View* TextField::hitTest(Point point) { return getVisibility() == Visibility::VISIBLE && getFrame().pointInside(point) ? this : nullptr; }

void TextField::showHandle() {
    handleUntil = getCPUTimeUsec() + HANDLE_SHOWN;
    Application::requestFrame();
    Application::requestFrameAt(handleUntil + 1000);
}

float TextField::rowTop(int row) const { return inner.getMinY() - scroll + row * LINE; }

void TextField::touch(Point point, bool begins) {
    if (begins) {
        bool onDrop = getCPUTimeUsec() < handleUntil && std::hypot(point.x - handle.x, point.y - handle.y) < DROP * 2;
        // Dragged by the drop the cursor stays as far above the finger as it was.
        grab = onDrop ? Point(inner.getMinX() + cursorSpot().x - point.x, rowTop(cursorSpot().row) + LINE / 2 - point.y) : Point(0, 0);
    }
    float x = point.x + grab.x - inner.getMinX();
    int row = std::clamp((int)std::floor((point.y + grab.y - rowTop(0)) / LINE), 0, rowCount - 1);
    size_t best = 0;
    // Behind the last cell of that row whose middle is left of the finger.
    for (size_t i = 0; i < spots.size(); i++) {
        if (spots[i].row > row) break;
        if (spots[i].row < row || spots[i].x + spots[i].w / 2 <= x) best = i + 1;
    }
    // Not at the end of the row above: before the row's first cell.
    if (best != buffer->cursor()) buffer->moveTo(best);
    blinkFrom = getCPUTimeUsec();
    if (!buffer->empty()) showHandle();
}

void TextField::layout(NVGcontext* vg, float width) {
    if (laidVersion == buffer->version() && laidWidth == width) return;
    if (laidVersion != buffer->version()) blinkFrom = getCPUTimeUsec();
    laidVersion = buffer->version();
    laidWidth = width;
    auto& cells = buffer->cells();
    spots.assign(cells.size(), {});
    float x = 0;
    int row = 0;
    size_t wordFrom = 0;  // the word goes to the next row as a whole
    for (size_t i = 0; i < cells.size(); i++) {
        float w = cells[i].picture.empty() ? nvgTextBounds(vg, 0, 0, cells[i].text.c_str(), nullptr, nullptr) : PICTURE + 4;
        if (x + w > width && !cells[i].space()) {
            row++;
            size_t from = wordFrom < i && spots[wordFrom].x > 0 ? wordFrom : i;
            float shift = from < i ? spots[from].x : x;
            for (size_t k = from; k < i; k++) {
                spots[k].x -= shift;
                spots[k].row = row;
            }
            x -= shift;
        }
        spots[i] = {x, w, row};
        x += w;
        if (cells[i].space() || cells[i].emote) wordFrom = i + 1;
    }
    rowCount = row + 1;
}

TextField::Spot TextField::cursorSpot() const {
    size_t at = std::min(buffer->cursor(), spots.size());
    if (at < spots.size()) return spots[at];
    if (spots.empty()) return {};
    return {std::min(spots.back().x + spots.back().w, laidWidth), 0, spots.back().row};
}

void TextField::drawText(NVGcontext* vg, float x, float top) {
    auto& cells = buffer->cells();
    float middle = top + LINE / 2;
    for (size_t i = 0; i < cells.size();) {
        float cy = middle + spots[i].row * LINE;
        if (cells[i].picture.empty()) {
            // Letters up to the next picture or row in one piece.
            std::string run;
            size_t from = i;
            for (; i < cells.size() && cells[i].picture.empty() && spots[i].row == spots[from].row; i++) run += cells[i].text;
            nvgFillColor(vg, a(theme::text()));
            nvgText(vg, x + spots[from].x, cy, run.c_str(), nullptr);
            continue;
        }
        const auto& cell = cells[i];
        const auto& spot = spots[i++];
        const emotes::Image* img = emotes::get(cell.picture);
        if (!img || img->width <= 0) {
            nvgBeginPath(vg);  // still loading
            nvgRoundedRect(vg, x + spot.x + 4, cy - PICTURE / 2 + 2, PICTURE - 4, PICTURE - 4, 6);
            nvgFillColor(vg, a(theme::pill()));
            nvgFill(vg);
            continue;
        }
        float scale = PICTURE / std::max(img->width, img->height), w = img->width * scale, h = img->height * scale;
        float ix = x + spot.x + (spot.w - w) / 2, iy = cy - h / 2;
        nvgBeginPath(vg);
        nvgRect(vg, ix, iy, w, h);
        nvgFillPaint(vg, emotes::paint(vg, *img, true, ix, iy, w, h, getAlpha()));
        nvgFill(vg);
    }
}

void TextField::drawHandle(NVGcontext* vg, float x, float y) {
    handle = Point(x, y + DROP_TIP);
    if (getCPUTimeUsec() >= handleUntil) return;
    float side = NVG_PI / 2 - std::acos(DROP / DROP_TIP);  // where the straight sides touch the round part
    nvgBeginPath(vg);
    nvgMoveTo(vg, x, y);
    nvgLineTo(vg, x + DROP * std::cos(side), handle.y - DROP * std::sin(side));
    nvgArc(vg, x, handle.y, DROP, -side, NVG_PI + side, NVG_CW);
    nvgClosePath(vg);
    nvgFillColor(vg, a(theme::accentLight()));
    nvgFill(vg);
}

void TextField::draw(NVGcontext* vg, float x, float y, float width, float height, Style, FrameContext*) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + 1, y + 1, width - 2, height - 2, 10);
    nvgFillColor(vg, a(theme::surface()));
    nvgFill(vg);
    nvgStrokeColor(vg, a(theme::accent()));
    nvgStrokeWidth(vg, 2);
    nvgStroke(vg);

    nvgSave(vg);
    useFont(vg);
    inner = Rect(x + PAD_X, y + PAD_Y, width - PAD_X * 2, height - PAD_Y * 2);
    layout(vg, inner.getWidth());
    Spot spot = cursorSpot();
    // The cursor's row stays inside the field.
    float top = spot.row * LINE;
    scroll = std::clamp(scroll, top + LINE - inner.getHeight(), top);
    scroll = std::clamp(scroll, 0.0f, std::max(0.0f, rowCount * LINE - inner.getHeight()));

    // The drop under the cursor needs its place too, while it is shown.
    float textEnd = rowCount * LINE + (getCPUTimeUsec() < handleUntil && spot.row + 1 == rowCount ? DROP_TIP + DROP : 0);
    if (buttonHints && hint_strip::on() && textEnd <= inner.getHeight() - hint_strip::HEIGHT + PAD_Y) {
        hint_strip::drawRow(vg, buttonHints(), inner.getMinX(), x + width - hintsRoom, y + height - hint_strip::HEIGHT / 2 - 4, true,
                            a(theme::faint()), a(theme::surface()));
        useFont(vg);
    }

    nvgIntersectScissor(vg, inner.getMinX() - 2, inner.getMinY(), inner.getWidth() + 4, inner.getHeight());
    if (buffer->empty() && !hint.empty()) {
        nvgFillColor(vg, a(theme::faint()));
        nvgTextLineHeight(vg, LINE / FONT);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
        nvgTextBox(vg, inner.getMinX() + 4, inner.getMinY() + (LINE - FONT) / 2, inner.getWidth() - 4, hint.c_str(), nullptr);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    }
    drawText(vg, inner.getMinX(), rowTop(0));

    float cx = inner.getMinX() + spot.x, cy = rowTop(spot.row) + LINE / 2;
    Time now = getCPUTimeUsec();
    int phase = (int)((now - blinkFrom) / 1000 % BLINK_MS);
    Application::requestFrameAt(now + ((phase < BLINK_ON_MS ? BLINK_ON_MS : BLINK_MS) - phase) * 1000);
    if (phase < BLINK_ON_MS || now < handleUntil) {
        nvgBeginPath(vg);
        nvgRect(vg, cx - 1, cy - PICTURE / 2, 2.5f, PICTURE);
        nvgFillColor(vg, a(theme::accentLight()));
        nvgFill(vg);
    }
    nvgRestore(vg);
    drawHandle(vg, cx, cy + PICTURE / 2 + 4);
}

}  // namespace twns
