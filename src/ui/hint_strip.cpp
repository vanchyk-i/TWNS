#include "ui/hint_strip.hpp"

#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/button_sign.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace twns::hint_strip {

using namespace brls;

namespace {

constexpr float EDGE = 20, BETWEEN = 20;  // free space at the ends and between two hints
constexpr float DISC = 9.5f, TO_LABEL = 7;
constexpr float TRIGGER = 26, TRIGGER_CORNER = 6, TO_TRIGGER = 4;  // ZR is wider than a round button
constexpr float LABEL_SIZE = 15;
constexpr float GLYPH_RADIUS = 0.45f, GLYPH_MIDDLE = 0.357f;  // scripts/font/button_glyphs.py, in sizes of the font
constexpr float RUN_SPEED = 40;     // a long label runs, px a second
constexpr Time RUN_PAUSE = 1500000;  // standing at its start
constexpr Time RUN_FRAME = 33000;

struct Button {
    ControllerButton button;
    const char* letter;
};
constexpr Button BUTTONS[] = {{BUTTON_A, "A"}, {BUTTON_X, "X"}, {BUTTON_Y, "Y"}, {BUTTON_START, "+"}, {BUTTON_B, "B"}};

// The screen the strip belongs to: the upper one with a place for it, or the one that hides
// all others.
Activity* owner() {
    auto stack = Application::getActivitiesStack();
    for (auto it = stack.rbegin(); it != stack.rend(); ++it)
        if (dynamic_cast<HintedScreen*>(*it) || !(*it)->isTranslucent()) return *it;
    return nullptr;
}

// What was shown last and where, for the time a window lies over it.
std::vector<Hint> shownHints;
Activity* shownOn = nullptr;  // only compared, never used
bool covered = false;         // drawing under a window now: nothing moves

// As a press finds its action: from the focus up, the first one of each button. A is always
// «Вибрати», wherever the focus is.
std::vector<Hint> collect() {
    View* from = Application::getCurrentFocus();
    if (!from) {
        auto stack = Application::getActivitiesStack();
        if (!stack.empty()) from = stack.back()->getContentView();
    }
    std::vector<Hint> hints;
    for (auto& b : BUTTONS) {
        for (View* v = from; v; v = v->getParent()) {
            const Action* found = nullptr;
            for (auto& action : v->getActions())
                if (action->getType() == ACTION_GAMEPAD && action->getButton() == b.button && action->isAvailable()) found = action.get();
            if (!found) continue;
            if (b.button == BUTTON_A) hints.push_back({b.letter, tr("common/choose")});
            else if (!found->isHidden() && !found->getHintText().empty()) hints.push_back({b.letter, found->getHintText()});
            break;
        }
        // A pointing Joy-Con presses what lies under the pointer, with A and the trigger alike.
        if (b.button == BUTTON_A && pointerLeads) hints = {{b.letter, tr("common/choose"), leftHandLeads ? "ZL" : "ZR"}};
    }
    for (auto& h : stickHints()) hints.push_back(h);
    return hints;
}

// Something on the screen that the stick of a pointing Joy-Con can scroll up and down.
bool scrolls(View* view) {
    if (!view || view->getVisibility() != Visibility::VISIBLE || view->getAlpha() == 0) return false;
    if (auto* frame = dynamic_cast<ScrollingFrame*>(view); frame && frame->canScroll()) return true;
    auto* box = dynamic_cast<Box*>(view);
    return box && std::any_of(box->getChildren().begin(), box->getChildren().end(), scrolls);
}

bool isStick(const Hint& h) { return h.letter.rfind("stick", 0) == 0; }

// Width of a hint's buttons.
float alsoWidth(const Hint& h) { return h.alsoLetter.size() == 1 ? DISC * 2 : TRIGGER; }
float buttonsWidth(const Hint& h) { return DISC * 2 + (h.alsoLetter.empty() ? 0 : TO_TRIGGER + alsoWidth(h)); }

// The room for the labels is shared: short ones whole, the long ones get what is left.
void fit(std::vector<Hint>& hints, float room) {
    std::vector<Hint*> byWidth;
    for (auto& h : hints) byWidth.push_back(&h);
    std::sort(byWidth.begin(), byWidth.end(), [](Hint* a, Hint* b) { return a->full < b->full; });
    size_t left = byWidth.size();
    for (Hint* h : byWidth) {
        h->shown = std::min(h->full, room / left--);
        room -= h->shown;
    }
}

void drawRunning(NVGcontext* vg, const Hint& h, float x, float y, float top, Time since) {
    float cycle = h.full + LABEL_SIZE * 2.5f;
    Time now = getCPUTimeUsec(), slide = (Time)(cycle / RUN_SPEED * 1e6f);
    Time t = (now - since) % (RUN_PAUSE + slide);
    float offset = t < RUN_PAUSE ? 0 : (t - RUN_PAUSE) / 1e6f * RUN_SPEED;
    Time next = t < RUN_PAUSE ? now + RUN_PAUSE - t : now + RUN_FRAME;
    if (Application::isDrawingOverlays()) Application::requestMovedFrameAt(next);
    else Application::requestFrameAt(next);
    nvgSave(vg);
    nvgIntersectScissor(vg, x, top, h.shown, HEIGHT);
    nvgText(vg, x - offset, y, h.label.c_str(), nullptr);
    if (offset > 0) nvgText(vg, x - offset + cycle, y, h.label.c_str(), nullptr);
    nvgRestore(vg);
}

}  // namespace

void drawRow(NVGcontext* vg, std::vector<Hint> hints, float left, float right, float middle, bool atLeft, NVGcolor color, NVGcolor under) {
    if (hints.empty()) return;
    // A label that runs starts from its beginning on another screen or focus.
    static std::string shownBefore;
    static Time since = 0;
    std::string all;
    for (auto& h : hints) all += h.letter + h.label + "\n";
    if (all != shownBefore) {
        shownBefore = all;
        since = getCPUTimeUsec();
    }
    if (brls::leftHandLeads)
        for (auto& h : hints) h.letter = onLeftJoyCon(h.letter);

    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, LABEL_SIZE);
    for (auto& h : hints) h.full = nvgTextBounds(vg, 0, 0, h.label.c_str(), nullptr, nullptr);
    float fixed = hints.size() * TO_LABEL + (hints.size() - 1) * BETWEEN;
    for (auto& h : hints) fixed += buttonsWidth(h);
    fit(hints, std::max(0.0f, right - left - fixed));

    // All discs in one drawing, then the letters, then the labels.
    float x = left;
    if (!atLeft) {
        x = right - fixed;
        for (auto& h : hints) x -= h.shown;
    }
    std::vector<float> starts;
    for (auto& h : hints) {
        starts.push_back(x);
        x += buttonsWidth(h) + TO_LABEL + h.shown + BETWEEN;
    }
    nvgBeginPath(vg);
    for (size_t i = 0; i < hints.size(); i++) {
        if (isStick(hints[i])) continue;
        nvgCircle(vg, starts[i] + DISC, middle, DISC);
        if (!hints[i].alsoLetter.empty()) nvgRoundedRect(vg, starts[i] + DISC * 2 + TO_TRIGGER, middle - DISC, alsoWidth(hints[i]), DISC * 2, hints[i].alsoLetter.size() == 1 ? DISC : TRIGGER_CORNER);
    }
    nvgFillColor(vg, color);
    nvgFill(vg);
    std::vector<button_sign::Sign> signs;
    for (size_t i = 0; i < hints.size(); i++) {
        if (isStick(hints[i])) continue;
        signs.push_back({hints[i].letter, starts[i] + DISC, middle, button_sign::heightIn(DISC)});
        if (!hints[i].alsoLetter.empty()) signs.push_back({hints[i].alsoLetter, starts[i] + DISC * 2 + TO_TRIGGER + alsoWidth(hints[i]) / 2, middle, button_sign::heightIn(DISC)});
    }
    button_sign::draw(vg, signs, under);
    nvgFillColor(vg, color);
    // The sticks are glyphs, their ring as large as a disc.
    nvgFontSize(vg, DISC / GLYPH_RADIUS);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE);
    for (size_t i = 0; i < hints.size(); i++)
        if (isStick(hints[i])) nvgText(vg, starts[i] + DISC, middle + DISC / GLYPH_RADIUS * GLYPH_MIDDLE, withButtons("[" + hints[i].letter + "]").c_str(), nullptr);
    nvgFontSize(vg, LABEL_SIZE);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    for (size_t i = 0; i < hints.size(); i++) {
        float labelX = starts[i] + buttonsWidth(hints[i]) + TO_LABEL;
        bool runs = hints[i].shown < hints[i].full - 0.5f;
        if (runs && covered) {
            nvgSave(vg);
            nvgIntersectScissor(vg, labelX, middle - HEIGHT / 2, hints[i].shown, HEIGHT);
            nvgText(vg, labelX, middle, hints[i].label.c_str(), nullptr);
            nvgRestore(vg);
        } else if (runs) drawRunning(vg, hints[i], labelX, middle, middle - HEIGHT / 2, since);
        else nvgText(vg, labelX, middle, hints[i].label.c_str(), nullptr);
    }
}

std::vector<Hint> stickHints() {
    auto stack = Application::getActivitiesStack();
    if (stack.empty()) return {};
    if (auto* hinted = dynamic_cast<HintedScreen*>(stack.back()))
        if (auto hints = hinted->stickHints(); !hints.empty()) return hints;
    // On a controller the right stick chooses here, as the left one.
    if (pointerLeads && rightStickNavigation && scrolls(stack.back()->getContentView())) return {{"stick ud", tr("hints/scroll")}};
    return {};
}

bool on() { return Settings::instance().get<bool>(key::BUTTON_HINTS, true); }

static float solid(const char* key, int clear) { return 1 - std::clamp(Settings::instance().get<int>(key, clear), 0, 100) / 100.0f; }
float plateAlpha() { return solid(key::HINTS_PLATE, 60); }
float buttonsAlpha() { return solid(key::HINTS_BUTTONS, 50); }

static void drawStrip(NVGcontext* vg, Activity* screen, const std::vector<Hint>& hints) {
    auto* hinted = dynamic_cast<HintedScreen*>(screen);
    HintZone zone = hinted ? hinted->hintZone() : HintZone{};
    if (hints.empty() || zone.alpha <= 0 || zone.right - zone.left < 200) return;
    nvgSave(vg);
    nvgGlobalAlpha(vg, zone.alpha);
    const float bottom = Application::contentHeight, top = bottom - HEIGHT;
    NVGcolor plate = theme::strip();
    plate.a = plateAlpha();
    nvgBeginPath(vg);
    nvgRect(vg, zone.left, top, zone.right - zone.left, HEIGHT);
    nvgFillColor(vg, plate);
    nvgFill(vg);
    // A pressed card is lit evenly down to its end, also where the plate lies over it.
    View::drawPressOver(vg, Rect(zone.left, top, zone.right - zone.left, HEIGHT), screen, plate.a);
    nvgGlobalAlpha(vg, zone.alpha * buttonsAlpha());
    drawRow(vg, hints, zone.left + EDGE, zone.right - EDGE, top + HEIGHT / 2, false, theme::text(), theme::strip());
    nvgRestore(vg);
}

void draw(NVGcontext* vg) {
    if (!on()) return;
    auto stack = Application::getActivitiesStack();
    Activity* screen = owner();
    if (!screen || screen != stack.back()) return;  // see drawCovered
    shownHints = collect();
    shownOn = screen;
    drawStrip(vg, screen, shownHints);
}

void drawCovered(NVGcontext* vg, Activity* screen) {
    if (!on() || screen != owner() || screen != shownOn) return;
    covered = true;
    drawStrip(vg, screen, shownHints);
    covered = false;
}

void coversEndOf(ScrollingFrame* page) {
    page->coveredBelow = []() { return on() ? HEIGHT : 0.0f; };
}

}  // namespace twns::hint_strip
