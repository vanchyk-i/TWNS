#include "ui/hold_button.hpp"

#include "ui/haptics.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <cmath>

namespace twns {

namespace {

/// Tells when a finger is down, wherever it goes meanwhile: only lifting it lets
/// go. A finger that moves at once scrolls the page; one that rested a moment holds, and
/// the page stays where it is.
class HoldTouch : public brls::GestureRecognizer {
public:
    explicit HoldTouch(std::function<void(bool)> changed) : changed(std::move(changed)) {}
    brls::GestureState recognitionLoop(brls::TouchState touch, brls::MouseState mouse, brls::View*, brls::Sound*) override {
        constexpr brls::Time REST = 200000;
        constexpr float DRIFT = 5;  // under what the page takes for scrolling
        if (touch.phase == brls::TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
        }
        if (!enabled || touch.phase == brls::TouchPhase::NONE) return brls::GestureState::FAILED;
        if (touch.phase == brls::TouchPhase::START) {
            start = touch.position;
            since = brls::getCPUTimeUsec();
            set(true);
            return state = brls::GestureState::UNSURE;
        }
        if (touch.phase == brls::TouchPhase::END) {
            set(false);
            return state = brls::GestureState::FAILED;
        }
        if (!down || state == brls::GestureState::STAY) return state;
        if (std::hypot(touch.position.x - start.x, touch.position.y - start.y) > DRIFT) {
            set(false);
            return state = brls::GestureState::FAILED;
        }
        if (brls::getCPUTimeUsec() - since < REST) return state = brls::GestureState::UNSURE;
        state = brls::GestureState::STAY;
        return brls::GestureState::START;  // interrupts the page's scrolling
    }

private:
    void set(bool on) {
        if (down != on) changed(down = on);
    }
    std::function<void(bool)> changed;
    brls::Point start;
    brls::Time since = 0;
    bool down = false;
};

class HoldRecognizer : public brls::GestureRecognizer {
public:
    HoldRecognizer(std::function<void()> held, float seconds) : held(std::move(held)), wait((brls::Time)(seconds * 1e6f)) {}
    brls::GestureState recognitionLoop(brls::TouchState touch, brls::MouseState mouse, brls::View*, brls::Sound*) override {
        constexpr float DRIFT = 14;
        if (touch.phase == brls::TouchPhase::NONE) {
            touch.phase = mouse.leftButton;
            touch.position = mouse.position;
        }
        if (!enabled || touch.phase == brls::TouchPhase::NONE) return brls::GestureState::FAILED;
        if (touch.phase == brls::TouchPhase::START) {
            start = touch.position;
            since = brls::getCPUTimeUsec();
            return state = brls::GestureState::UNSURE;
        }
        // Interrupted: the page scrolls with this finger.
        if (state != brls::GestureState::UNSURE) return brls::GestureState::FAILED;
        if (touch.phase == brls::TouchPhase::END || std::hypot(touch.position.x - start.x, touch.position.y - start.y) > DRIFT)
            return state = brls::GestureState::FAILED;
        brls::Application::requestFrame();
        if (brls::getCPUTimeUsec() - since < wait) return state;
        state = brls::GestureState::END;
        haptics::pulse();
        brls::sync(held);
        return brls::GestureState::START;  // interrupts the tap and the scrolling
    }

private:
    std::function<void()> held;
    brls::Time wait, since = 0;
    brls::Point start;
};

}  // namespace

brls::GestureRecognizer* makeHold(std::function<void()> held, float seconds) { return new HoldRecognizer(std::move(held), seconds); }

HoldBox::HoldBox(float seconds, std::function<void()> done) : Box(brls::Axis::ROW), seconds(seconds), done(std::move(done)) {
    setFocusable(true);
    setHideHighlightBackground(true);
    setAlignItems(brls::AlignItems::CENTER);
    addGestureRecognizer(new HoldTouch([this](bool down) {
        touching = down;
        brls::Application::requestFrame();
    }));
}

void HoldBox::draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style style, brls::FrameContext* ctx) {
    constexpr float EMPTY_SECONDS = 0.3f;
    double now = brls::getCPUTimeUsec() / 1e6;
    float dt = last > 0 ? (float)std::min(0.1, now - last) : 0.0f;
    last = now;
    // An A held since before the focus came here does not count.
    bool aDown = brls::Application::getControllerState().buttons[brls::BUTTON_A];
    bool focused = brls::Application::getCurrentFocus() == this;
    armed = focused && (armed || !aDown);
    bool pressA = armed && aDown;
    // Not under another window, and not the press that opened this one.
    const bool onTop = brls::Application::getActivitiesStack().back() == getParentActivity();
    const bool anyDown = anyFocus != brls::_BUTTON_MAX && brls::Application::getControllerState().buttons[anyFocus];
    armedAny = onTop && (armedAny || !anyDown);
    bool holding = (touching || pressA || (armedAny && anyDown)) && !fired;
    progress = holding ? std::min(1.0f, progress + dt / seconds) : std::max(0.0f, progress - dt / EMPTY_SECONDS);
    if (was && !holding && !fired && onEarly) brls::sync(onEarly);
    was = holding;
    if (holding || progress > 0) brls::Application::requestFrame();  // the fill moves
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, radius);
    nvgFillColor(vg, a(theme::pill()));
    nvgFill(vg);
    if (progress > 0) {
        nvgSave(vg);
        nvgIntersectScissor(vg, x, y, w * progress, h);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, radius);
        nvgFillColor(vg, a(nvgRGB(196, 43, 43)));
        nvgFill(vg);
        nvgRestore(vg);
    }
    Box::draw(vg, x, y, w, h, style, ctx);
    if (progress >= 1 && !fired) {
        fired = true;
        brls::sync([cb = done]() { cb(); });
    }
}

HoldButton::HoldButton(const std::string& text, std::function<void()> done, float seconds) : HoldBox(seconds, std::move(done)) {
    setCornerRadius(radius);
    setHighlightCornerRadius(radius + 2);
    setPadding(15, 22, 15, 22);
    setJustifyContent(brls::JustifyContent::CENTER);
    anyFocus = brls::BUTTON_START;
    addView(makeLabel(plusLabel(text), 20, nvgRGB(255, 105, 97)));  // destructive: red text
}

}  // namespace twns
