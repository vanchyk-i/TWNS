#pragma once

#include <borealis.hpp>

#include <functional>
#include <string>

namespace twns {

/// Something that acts only after being held (A, a finger or `anyFocus`): it fills up from the left
/// while held and empties again when let go early. For steps that should not happen by
/// accident. The owner gives its look: draw() paints the plate and the fill.
class HoldBox : public brls::Box {
public:
    HoldBox(float seconds, std::function<void()> done);
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style style, brls::FrameContext* ctx) override;
    /// Let go early.
    std::function<void()> onEarly;

protected:
    float radius = 8;
    /// A button that holds it too, wherever the focus is.
    brls::ControllerButton anyFocus = brls::_BUTTON_MAX;

private:
    float seconds;
    std::function<void()> done;
    bool touching = false, fired = false, was = false, armed = false, armedAny = false;
    float progress = 0;
    double last = 0;
};

/// The red button of an alert; «+» holds it too.
class HoldButton : public HoldBox {
public:
    HoldButton(const std::string& text, std::function<void()> done, float seconds = 2);
};

/// A finger held still on a view for `seconds` (with a short buzz); its tap is then not
/// one any more. Beside a TapGestureRecognizer.
brls::GestureRecognizer* makeHold(std::function<void()> held, float seconds = 0.5f);

}  // namespace twns
