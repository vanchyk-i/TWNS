#pragma once

#include "ui/hint_strip.hpp"
#include "ui/keyboard/edit_buffer.hpp"

#include <borealis.hpp>

#include <functional>
#include <vector>

namespace twns {

/// Shows an EditBuffer: wrapped text with emote and emoji pictures, a blinking cursor and,
/// after a touch, a drop under it to drag the cursor by. Touching the text places the cursor,
/// touching a word twice selects it, three times all of the text; a selection has a drop at
/// each end for as long as it is there.
class TextField : public brls::View {
public:
    explicit TextField(EditBuffer* buffer);
    /// Grey text while the field is empty.
    void setHint(const std::string& text) { hint = text; }
    /// Kept free of text at the field's right side.
    void setRightRoom(float room) { rightRoom = room; }
    /// The buttons' hints in the field's last line, up to `room` px from its right
    /// side; gone while the text needs that line. Asked in every drawing, may be empty.
    void setButtonHints(std::function<std::vector<hint_strip::Hint>()> hints, float room) {
        buttonHints = std::move(hints);
        hintsRoom = room;
    }
    /// A touch has begun or ended: the cursor or the selection may be another one.
    std::function<void()> onTouched;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override;
    brls::View* hitTest(brls::Point point) override;

private:
    friend class FieldTouch;
    struct Spot {
        float x = 0, w = 0;
        int row = 0;
    };
    void layout(NVGcontext* vg, float width);
    /// The place under the finger: between two cells, or the cell itself.
    size_t placeAt(brls::Point point) const;
    size_t cellAt(brls::Point point) const;
    int rowAt(float y) const;
    Spot cursorSpot() const;
    Spot edgeSpot(bool end) const;  // of the selection
    void drawText(NVGcontext* vg, float x, float top);
    void drawSelection(NVGcontext* vg, float x, float top);
    void drawLine(NVGcontext* vg, const Spot& spot);
    void drawDrop(NVGcontext* vg, const Spot& spot, int which);
    bool dropsShown() const;
    int takenDrop(brls::Point point) const;
    void touch(brls::Point point, brls::TouchPhase phase);
    void touchBegins(brls::Point point);
    bool selectByTaps(brls::Point point);
    void showHandle();
    float rowTop(int row) const;

    EditBuffer* buffer;
    std::string hint;
    std::function<std::vector<hint_strip::Hint>()> buttonHints;
    float hintsRoom = 0;
    float rightRoom = 0;
    std::vector<Spot> spots;  // of the cells
    int rowCount = 1;
    int laidVersion = -1;
    float laidWidth = -1;
    float scroll = 0;
    brls::Rect inner;       // the text's place on screen, as last drawn
    struct Drop {
        brls::Point middle;
        bool shown = false;
    };
    Drop drops[2];          // as last drawn: the cursor's, or those of the selection's two ends
    brls::Point grab;       // from the finger to the cursor's line, while a drop is dragged
    enum class Drag { Cursor, Edge, Nothing } drag = Drag::Nothing;
    int taps = 0;           // in quick succession at one place
    brls::Time tapAt = 0;
    brls::Point tapPoint;
    brls::Time handleUntil = 0;
    brls::Time blinkFrom = 0;
};

}  // namespace twns
