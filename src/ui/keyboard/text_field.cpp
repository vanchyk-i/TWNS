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
constexpr Time TAP_AGAIN = 400000;    // a touch this soon after the last one and this near to it
constexpr float TAP_NEAR = 30;        // is the second or the third of a row
constexpr float TAP_STILL = 12;       // a touch that moves further is a drag, not a tap
constexpr int BLINK_ON_MS = 550, BLINK_MS = 1000;

void useFont(NVGcontext* vg) {
    nvgFontSize(vg, FONT);
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
}

}  // namespace

/// Every touch of the field moves the cursor under the finger; a drop is dragged from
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
        field->touch(touch.position, touch.phase);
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

int TextField::rowAt(float y) const { return std::clamp((int)std::floor((y - rowTop(0)) / LINE), 0, rowCount - 1); }

size_t TextField::placeAt(Point point) const {
    const float x = point.x - inner.getMinX();
    const int row = rowAt(point.y);
    size_t best = 0;
    // Behind the last cell of that row whose middle is left of the finger.
    for (size_t i = 0; i < spots.size(); i++) {
        if (spots[i].row > row) break;
        if (spots[i].row < row || spots[i].x + spots[i].w / 2 <= x) best = i + 1;
    }
    return best;  // not at the end of the row above: before the row's first cell
}

size_t TextField::cellAt(Point point) const {
    const float x = point.x - inner.getMinX();
    const int row = rowAt(point.y);
    size_t best = 0;
    for (size_t i = 0; i < spots.size() && spots[i].row <= row; i++)
        if (spots[i].row == row && (spots[i].x <= x || spots[best].row < row)) best = i;
    return best;
}

bool TextField::dropsShown() const { return buffer->hasSelection() || getCPUTimeUsec() < handleUntil; }

// The drop under the finger, the nearer one of two; -1: none.
int TextField::takenDrop(Point point) const {
    int best = -1;
    float nearest = DROP * 2;
    for (int i : {0, 1}) {
        const float distance = std::hypot(point.x - drops[i].middle.x, point.y - drops[i].middle.y);
        if (!drops[i].shown || distance >= nearest) continue;
        nearest = distance;
        best = i;
    }
    return best;
}

// The second touch in a row selects the word, the third all of the text.
bool TextField::selectByTaps(Point point) {
    const Time now = getCPUTimeUsec();
    const bool again = now - tapAt < TAP_AGAIN && std::hypot(point.x - tapPoint.x, point.y - tapPoint.y) < TAP_NEAR;
    taps = again ? taps % 3 + 1 : 1;
    tapAt = now;
    tapPoint = point;
    if (buffer->empty() || taps == 1) return false;
    if (taps == 2) return buffer->selectWord(cellAt(point));
    buffer->selectAll();
    return true;
}

void TextField::touchBegins(Point point) {
    // Before the next drawing the text may have changed: the drops and places are older.
    if (laidVersion != buffer->version()) for (auto& drop : drops) drop.shown = false;
    if (selectByTaps(point)) {
        drag = Drag::Nothing;
        return;
    }
    drag = Drag::Cursor;
    grab = Point(0, 0);
    const int taken = takenDrop(point);
    if (taken < 0) return;
    if (taps == 1) tapAt = 0;  // taking a drop is no tap
    // Dragged by a drop its line stays as far above the finger as it was.
    if (buffer->hasSelection()) {
        drag = Drag::Edge;
        const size_t from = buffer->selectionFrom(), to = buffer->selectionTo();
        if (taken == 0) buffer->select(to, from);
        else buffer->select(from, to);
    }
    const Spot line = drag == Drag::Edge ? edgeSpot(taken == 1) : cursorSpot();
    grab = Point(inner.getMinX() + line.x - point.x, rowTop(line.row) + LINE / 2 - point.y);
}

void TextField::touch(Point point, TouchPhase phase) {
    if (phase == TouchPhase::START) touchBegins(point);
    else if (std::hypot(point.x - tapPoint.x, point.y - tapPoint.y) > TAP_STILL) tapAt = 0;
    if (spots.size() == buffer->cells().size()) {  // else the text is newer than its drawing
        const size_t place = placeAt(Point(point.x + grab.x, point.y + grab.y));
        if (drag == Drag::Edge) buffer->extendTo(place);
        else if (drag == Drag::Cursor && (place != buffer->cursor() || buffer->hasSelection())) buffer->moveTo(place);
    }
    blinkFrom = getCPUTimeUsec();
    if (!buffer->empty()) showHandle();
    if (onTouched && (phase == TouchPhase::START || phase == TouchPhase::END)) onTouched();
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

// The selection's edges: before its first cell and behind its last one, each in that cell's row.
TextField::Spot TextField::edgeSpot(bool end) const {
    const size_t cell = end ? buffer->selectionTo() - 1 : buffer->selectionFrom();
    if (cell >= spots.size()) return {};
    return {std::min(spots[cell].x + (end ? spots[cell].w : 0), laidWidth), 0, spots[cell].row};
}

TextField::Spot TextField::cursorSpot() const {
    if (buffer->hasSelection()) return edgeSpot(buffer->cursor() == buffer->selectionTo());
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

void TextField::drawSelection(NVGcontext* vg, float x, float top) {
    NVGcolor color = theme::accent();
    color.a = 0.55f;
    const size_t to = std::min(buffer->selectionTo(), spots.size());
    nvgBeginPath(vg);
    for (size_t i = buffer->selectionFrom(); i < to;) {
        const Spot& first = spots[i];
        float end = first.x;
        for (; i < to && spots[i].row == first.row; i++) end = spots[i].x + spots[i].w;
        nvgRect(vg, x + first.x, top + first.row * LINE, std::min(end, laidWidth) - first.x, LINE);
    }
    nvgFillColor(vg, a(color));
    nvgFill(vg);
}

void TextField::drawLine(NVGcontext* vg, const Spot& spot) {
    nvgBeginPath(vg);
    nvgRect(vg, inner.getMinX() + spot.x - 1, rowTop(spot.row) + (LINE - PICTURE) / 2, 2.5f, PICTURE);
    nvgFillColor(vg, a(theme::accentLight()));
    nvgFill(vg);
}

// Under its line; none under a row that is scrolled away.
void TextField::drawDrop(NVGcontext* vg, const Spot& spot, int which) {
    const float x = inner.getMinX() + spot.x, top = rowTop(spot.row), y = top + (LINE + PICTURE) / 2 + 4;
    Drop& drop = drops[which];
    drop.middle = Point(x, y + DROP_TIP);
    drop.shown = top > inner.getMinY() - 1 && top + LINE < inner.getMaxY() + 1;
    if (!drop.shown) return;
    float side = NVG_PI / 2 - std::acos(DROP / DROP_TIP);  // where the straight sides touch the round part
    nvgBeginPath(vg);
    nvgMoveTo(vg, x, y);
    nvgLineTo(vg, x + DROP * std::cos(side), drop.middle.y - DROP * std::sin(side));
    nvgArc(vg, x, drop.middle.y, DROP, -side, NVG_PI + side, NVG_CW);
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
    inner = Rect(x + PAD_X, y + PAD_Y, width - PAD_X * 2 - rightRoom, height - PAD_Y * 2);
    layout(vg, inner.getWidth());
    Spot spot = cursorSpot();
    // The cursor's row stays inside the field.
    float top = spot.row * LINE;
    scroll = std::clamp(scroll, top + LINE - inner.getHeight(), top);
    scroll = std::clamp(scroll, 0.0f, std::max(0.0f, rowCount * LINE - inner.getHeight()));

    // The drop under the cursor needs its place too, while it is shown.
    const bool selection = buffer->hasSelection();
    const int lowest = selection ? edgeSpot(true).row : spot.row;
    float textEnd = rowCount * LINE + (dropsShown() && lowest + 1 == rowCount ? DROP_TIP + DROP : 0);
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
    if (selection) drawSelection(vg, inner.getMinX(), rowTop(0));
    drawText(vg, inner.getMinX(), rowTop(0));

    for (auto& drop : drops) drop.shown = false;
    if (selection) {
        for (bool end : {false, true}) drawLine(vg, edgeSpot(end));
        nvgRestore(vg);
        for (bool end : {false, true}) drawDrop(vg, edgeSpot(end), end);
        return;
    }
    Time now = getCPUTimeUsec();
    int phase = (int)((now - blinkFrom) / 1000 % BLINK_MS);
    Application::requestFrameAt(now + ((phase < BLINK_ON_MS ? BLINK_ON_MS : BLINK_MS) - phase) * 1000);
    if (phase < BLINK_ON_MS || dropsShown()) drawLine(vg, spot);
    nvgRestore(vg);
    if (dropsShown()) drawDrop(vg, spot, 0);
}

}  // namespace twns
