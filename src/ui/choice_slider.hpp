#pragma once

#include "core/settings.hpp"
#include "ui/theme.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

namespace twns {

// A finger on a slider. Touching does nothing yet (the touch may start a page
// scroll): a short touch without moving sets the value when the finger is lifted;
// moving sideways drags the knob; moving up or down ~5 mm leaves it to the scroll.
// A finger that lands on the knob drags after ~1 mm and the knob follows it; one that
// lands elsewhere drags after ~5 mm and the knob moves from where it is by as much as
// the finger moves, without a jump (on the equalizer, with stops 1.5 mm
// apart, the 5 mm wait made the knob jump three stops at once).
class SliderTouch : public brls::GestureRecognizer {
public:
    struct Handlers {
        std::function<bool(brls::Point)> onKnob;     // does this point touch the knob?
        std::function<void(brls::Point)> tap;        // short touch: value under the finger
        std::function<void()> dragBegin;       // a drag starts from the current value
        std::function<void(float)> dragBy;     // the finger is this far (px) from where the drag counts from
    };
    explicit SliderTouch(Handlers h) : h(std::move(h)) {}
    brls::GestureState recognitionLoop(brls::TouchState t, brls::MouseState mouse, brls::View*, brls::Sound*) override {
        if (t.phase == brls::TouchPhase::NONE && mouse.leftButton != brls::TouchPhase::NONE) {  // desktop
            t.phase = mouse.leftButton;
            t.position = mouse.position;
        }
        constexpr float DRAG = 40, KNOB_DRAG = 8, SLOP = 14;  // ~5 mm, ~1 mm; a tap may wobble ~2 mm
        switch (t.phase) {
            case brls::TouchPhase::START:
                start = t.position;
                startUs = brls::getCPUTimeUsec();
                moved = false;
                onKnob = h.onKnob && h.onKnob(t.position);
                state = brls::GestureState::UNSURE;
                break;
            case brls::TouchPhase::STAY: {
                float dx = t.position.x - start.x, dy = t.position.y - start.y;
                if (state == brls::GestureState::START || state == brls::GestureState::STAY) {
                    state = brls::GestureState::STAY;
                    h.dragBy(t.position.x - anchor);
                } else if (state == brls::GestureState::UNSURE) {
                    if (dx * dx + dy * dy > SLOP * SLOP) moved = true;
                    float need = onKnob ? KNOB_DRAG : DRAG;
                    if (std::abs(dx) >= need && std::abs(dx) > std::abs(dy)) {
                        state = brls::GestureState::START;
                        // On the knob it follows the finger from where it touched;
                        // elsewhere it starts moving only from here.
                        anchor = onKnob ? start.x : t.position.x;
                        h.dragBegin();
                        h.dragBy(t.position.x - anchor);
                    } else if (std::abs(dy) >= DRAG) {
                        state = brls::GestureState::FAILED;  // a page scroll
                    }
                }
                break;
            }
            case brls::TouchPhase::END:
                if (state == brls::GestureState::START || state == brls::GestureState::STAY) {
                    state = brls::GestureState::END;
                } else if (state == brls::GestureState::UNSURE) {
                    float limit = Settings::instance().get<int>(key::SLIDER_TAP, 4) / 10.0f;
                    if (!moved && (brls::getCPUTimeUsec() - startUs) / 1e6 <= limit) h.tap(t.position);
                    state = brls::GestureState::END;
                }
                break;
            default:
                break;
        }
        return state;
    }

private:
    Handlers h;
    brls::Point start;
    float anchor = 0;
    bool onKnob = false;
    brls::Time startUs = 0;
    bool moved = false;
};

// Slider for a choice: one stop per option. Left / right while focused, or a finger
// (see SliderTouch). Every move is applied right away.
class ChoiceSlider : public brls::Box {
public:
    ChoiceSlider(int count, int index, std::function<void(int)> moved)
        : count(std::max(1, count)), index(index), moved(std::move(moved)) {
        setFocusable(true);
        setHeight(40);
        setCornerRadius(8);
        setHighlightCornerRadius(10);
        setHideHighlightBackground(true);
        for (auto button : {brls::BUTTON_NAV_LEFT, brls::BUTTON_NAV_RIGHT}) {
            int dir = button == brls::BUTTON_NAV_LEFT ? -1 : 1;
            registerAction("", button, [this, dir](brls::View*) {
                if (!set(this->index + dir)) shakeHighlight(dir < 0 ? brls::FocusDirection::LEFT : brls::FocusDirection::RIGHT);
                return true;
            }, true, true);
        }
        SliderTouch::Handlers h;
        h.onKnob = [this](brls::Point p) {
            float kx = this->count > 1 ? trackX + trackW * this->index / (float)(this->count - 1) : trackX;
            return std::abs(p.x - kx) <= 24;  // the knob plus ~2 mm around it
        };
        h.tap = [this](brls::Point p) {
            float t = (p.x - trackX) / std::max(1.0f, trackW);
            set((int)std::lround(std::clamp(t, 0.0f, 1.0f) * (this->count - 1)));
        };
        h.dragBegin = [this]() { dragFrom = this->index; };
        h.dragBy = [this](float dx) {
            float step = this->count > 1 ? trackW / (this->count - 1) : trackW;
            set(dragFrom + (int)std::lround(dx / std::max(1.0f, step)));
        };
        addGestureRecognizer(new SliderTouch(std::move(h)));
    }

    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style, brls::FrameContext*) override {
        trackX = x + 14;
        trackW = w - 28;
        // Borealis skips only leaf views out of sight; this is a box, so a slider
        // scrolled out of the list was still drawn every frame.
        for (brls::View* v = getParent(); v; v = v->hasParent() ? v->getParent() : nullptr)
            if (dynamic_cast<brls::ScrollingFrame*>(v) && (y + h < v->getY() || y > v->getY() + v->getHeight())) return;
        float cy = y + h / 2;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, trackX, cy - 3, trackW, 6, 3);
        nvgFillColor(vg, a(onVideo ? theme::faint() : theme::track()));
        nvgFill(vg);
        float kx = count > 1 ? trackX + trackW * index / (float)(count - 1) : trackX;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, trackX, cy - 3, kx - trackX, 6, 3);
        nvgFillColor(vg, a(theme::accent()));
        nvgFill(vg);
        // The step dots in two batches (passed / ahead), not one fill each.
        for (int passed = 1; passed >= 0; passed--) {
            nvgBeginPath(vg);
            for (int i = passed ? 0 : index + 1; i < (passed ? std::min(index + 1, count) : count); i++)
                nvgCircle(vg, trackX + (count > 1 ? trackW * i / (float)(count - 1) : 0), cy, 2.5f);
            nvgFillColor(vg, a(passed ? nvgRGBA(255, 255, 255, 150) : onVideo ? theme::muted() : theme::faint()));
            nvgFill(vg);
        }
        nvgBeginPath(vg);
        nvgCircle(vg, kx, cy, 11);
        nvgFillColor(vg, a(theme::text()));
        nvgFill(vg);
    }

    int count, index;

    /// Lies on the video, not on a panel: the track is seen on any picture.
    bool onVideo = false;

    bool set(int i) {
        i = std::clamp(i, 0, count - 1);
        if (i == index) return false;
        index = i;
        if (moved) moved(i);
        return true;
    }

    /// What it shows has another value now: the knob goes there, nothing is set.
    void showAt(int i) { index = std::clamp(i, 0, count - 1); }

private:
    std::function<void(int)> moved;
    float trackX = 0, trackW = 1;
    int dragFrom = 0;  // the value when the drag started
};

}  // namespace twns
