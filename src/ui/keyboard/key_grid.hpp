#pragma once

#include "ui/keyboard/key_layout.hpp"

#include <borealis.hpp>

#include <functional>
#include <map>

namespace twns {

/// The keys of the on-screen keyboard in one view: it draws them, finds the key under
/// each finger (several may type at once) and moves its own focus with the D-pad and the
/// left stick. What a key does to the text is up to `Actions`.
class KeyGrid : public brls::View {
public:
    enum class SubmitIcon { Send, Search, Add };
    struct Actions {
        std::function<void(const std::string&)> type;
        std::function<void()> erase;
        std::function<void()> submit;
        /// The submit key (or its button) was held; null: it acts at once, held or not.
        std::function<void()> submitHeld;
        std::function<void(bool open)> emotes;
        /// Moving on from the edge row in direction `down`: true if something else took the focus.
        std::function<bool(bool down, float x)> leave;
        /// Beside the emotes: moving on left (-1) or right (1) from the edge key.
        std::function<bool(int way)> aside;
    };

    KeyGrid(Actions actions, SubmitIcon icon, bool withEmotes);

    void showEmotes(bool on);
    bool emotesShown() const { return page == keys::Page::Emotes; }
    bool rowShown() const { return row.open; }
    /// Closes the row of extra symbols; false if there was none (B).
    bool closeSymbolRow();
    /// The focus comes in from above or below, next to `x` (screen).
    void enter(bool fromAbove, float x);
    /// The emotes page: the focus comes in from the tabs beside.
    void enterBeside(bool fromLeft);
    /// Another button erases as the key does, also while held (Y).
    void holdErase(brls::ControllerButton button);
    /// A button on the submit key or in its place: acts when it is let go or has been held.
    void holdSubmit(brls::ControllerButton button);

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override;
    void frame(brls::FrameContext* ctx) override;
    brls::View* hitTest(brls::Point point) override;
    bool isPointable() override { return true; }
    bool onPointer(brls::Point point) override;
    void onFocusGained() override;
    void onFocusLost() override;

private:
    friend class GridTouch;
    struct Place {
        int row = -1, column = -1;
        bool operator==(const Place& o) const { return row == o.row && column == o.column; }
        explicit operator bool() const { return row >= 0; }
    };
    /// A finger on the keys, or the A button (its place never moves).
    struct Press {
        Place from, over;
        brls::Time since = 0;
        bool done = false;   // typed already: letting go types nothing
        bool moved = false;  // left the first key: no extra symbols any more
        bool capital = false;
        bool ownsRow = false;
        std::string typed;  // what the press has typed already
    };
    /// The open row of extra symbols.
    struct SymbolRow {
        bool open = false, replaces = false;
        Place key;  // the one it has risen from
        std::vector<std::string> symbols;
        int selected = 0;
        float fingerAt = -1;       // where the finger was when the row opened; -1: not known yet
        bool fingerMoved = false;  // since then
        brls::Rect frame;  // within the grid
    };
    static constexpr int MOUSE = -1, BUTTON_A_PRESS = -2;

    void rebuild();
    const keys::Key& at(Place place) const { return all[place.row][place.column]; }
    Place placeAt(brls::Point point);
    void touch(int finger, brls::TouchPhase phase, brls::Point point);
    void dropTouches();
    void release(Press& press);
    void hold(Press& press);
    void run(Place place, bool capital, bool touched = false);
    void pressShift();
    void typeSymbol(const std::string& text, bool replace);
    void openRow(Press& press, std::vector<std::string> symbols, bool replaces);
    void selectAt(float x);
    int cellAt(float x) const;
    void flash(Place place, bool touched = false);
    bool capitals() const { return shifted || capsLock; }

    void move(int rows, int columns);
    void setFocus(Place place);
    int nearest(int row, float x) const;

    // Erasing goes on while the key (or Y) is held, faster after a while.
    void startErasing(std::function<bool()> held);
    void eraseStep();
    void submitStep();
    std::function<bool()> eraseHeld;
    brls::Time eraseSince = 0;
    int erased = 0;
    brls::ControllerButton submitButton = brls::_BUTTON_MAX;  // holdSubmit(); _BUTTON_MAX: none
    brls::Time submitSince = 0;

    void drawFace(NVGcontext* vg, float x, float y, const keys::Key& key);
    void drawIcon(NVGcontext* vg, const keys::Key& key, float cx, float cy, NVGcolor color);
    void drawRow(NVGcontext* vg, float x, float y);
    void drawRisen(NVGcontext* vg, float x, float y, const brls::Rect& top, const keys::Key& key);
    void drawBubble(NVGcontext* vg, float x, float y, const keys::Key& key, const std::string& sign);
    void drawGrown(NVGcontext* vg, float x, float y, const keys::Key& key, const std::string& sign);
    std::string face(const keys::Key& key) const { return capitals() ? keys::upper(key.text) : key.text; }

    Actions actions;
    SubmitIcon submitIcon;
    bool withEmotes;
    keys::Page page;
    std::vector<std::vector<keys::Key>> all;
    std::map<int, Press> presses;
    SymbolRow row;
    Place focus{2, 4};    // a middle letter: every key is near
    bool rightStickBefore = false;
    Place flashed;
    std::string flashedSign;     // what the flashed key has typed
    bool flashedByTouch = false;
    brls::Time flashUntil = 0;
    bool shifted = false, capsLock = false;
    brls::Time shiftAt = 0;
};

}  // namespace twns
