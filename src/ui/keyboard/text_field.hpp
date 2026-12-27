#pragma once

#include "ui/hint_strip.hpp"
#include "ui/keyboard/edit_buffer.hpp"

#include <borealis.hpp>

#include <functional>
#include <vector>

namespace twns {

/// Shows an EditBuffer: wrapped text with emote and emoji pictures, a blinking cursor and,
/// after a touch, a drop under it to drag the cursor by. Touching the text places the cursor.
class TextField : public brls::View {
public:
    explicit TextField(EditBuffer* buffer);
    /// Grey text while the field is empty.
    void setHint(const std::string& text) { hint = text; }
    /// The buttons' hints in the field's last line, up to `room` px from its right
    /// side; gone while the text needs that line. Asked in every drawing, may be empty.
    void setButtonHints(std::function<std::vector<hint_strip::Hint>()> hints, float room) {
        buttonHints = std::move(hints);
        hintsRoom = room;
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override;
    brls::View* hitTest(brls::Point point) override;

private:
    friend class FieldTouch;
    struct Spot {
        float x = 0, w = 0;
        int row = 0;
    };
    void layout(NVGcontext* vg, float width);
    Spot cursorSpot() const;
    void drawText(NVGcontext* vg, float x, float top);
    void drawHandle(NVGcontext* vg, float x, float y);
    void touch(brls::Point point, bool begins);
    void showHandle();
    float rowTop(int row) const;

    EditBuffer* buffer;
    std::string hint;
    std::function<std::vector<hint_strip::Hint>()> buttonHints;
    float hintsRoom = 0;
    std::vector<Spot> spots;  // of the cells
    int rowCount = 1;
    int laidVersion = -1;
    float laidWidth = -1;
    float scroll = 0;
    brls::Rect inner;       // the text's place on screen, as last drawn
    brls::Point handle;     // the drop's middle, as last drawn
    brls::Point grab;       // from the finger to the cursor's line, while the drop is dragged
    brls::Time handleUntil = 0;
    brls::Time blinkFrom = 0;
};

}  // namespace twns
