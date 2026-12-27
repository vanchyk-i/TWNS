#pragma once

#include <borealis.hpp>

#include <string>
#include <vector>

namespace twns {

namespace hint_strip {
struct Hint {
    std::string letter;  // as on the right Joy-Con ("A", "+", "stick ud", "stick press")
    std::string label;
    std::string alsoLetter = "";  // a second button that does the same
    float full = 0;   // width of the whole label
    float shown = 0;  // and of the part there is room for
};
}  // namespace hint_strip

/// What a screen tells the strip of button hints.
struct HintZone {
    float left = 0, right = 1280;  // where it may lie, not over the menu or the chat
    float alpha = 1;               // 0: no strip on this screen now
};

/// An activity with its own place for the strip; others get the whole width.
class HintedScreen {
public:
    virtual ~HintedScreen() = default;
    virtual HintZone hintZone() = 0;
    /// What the stick that scrolls does here now, if not a page.
    virtual std::vector<hint_strip::Hint> stickHints() { return {}; }
};

/// A thin see-through line at the bottom of a screen: what the buttons do on it. It is only
/// drawn, never a view, so fingers and the pointer pass through it. Pages and lists run on
/// under it and count its height only at their end. A window over the screen lies
/// over the strip as well.
namespace hint_strip {

constexpr float HEIGHT = 34;

/// Turned on in the settings: other hints beside buttons are not shown then.
bool on();
/// How solid the plate under the hints is, and the buttons with their labels (0..1).
float plateAlpha();
float buttonsAlpha();

/// The buttons in one line round `middle`, from the left end or up to the right one; labels
/// without enough room run. `under` is the colour of the letters in the discs.
void drawRow(NVGcontext* vg, std::vector<Hint> hints, float left, float right, float middle, bool atLeft, NVGcolor color, NVGcolor under);

/// What the stick that scrolls does on the upper screen now; no action tells it.
std::vector<Hint> stickHints();

/// After the interface; reads the hints of the focused view and its parents.
void draw(NVGcontext* vg);
/// The strip of a screen under a window: what it showed before the window came.
void drawCovered(NVGcontext* vg, brls::Activity* screen);

/// Lets the page run on under the strip and end above it.
void coversEndOf(brls::ScrollingFrame* page);

}  // namespace hint_strip
}  // namespace twns
