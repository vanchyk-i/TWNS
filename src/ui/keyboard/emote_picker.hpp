#pragma once

#include "ui/emote_catalog.hpp"

#include <borealis.hpp>

#include <functional>
#include <memory>

namespace twns {

/// The emotes of the keyboard: tabs (the channel's, Twitch, 7TV, emoji) over a scrolled
/// list of groups that open and close. One view that draws only the rows on screen, so a
/// set of a thousand emotes costs nothing until it is scrolled to.
class EmotePicker : public brls::View {
public:
    using Emote = EmoteCatalog::Emote;

    EmotePicker(std::shared_ptr<EmoteCatalog> catalog, std::function<void(const Emote&)> onPick);
    ~EmotePicker() override;

    /// Moving on up from the tabs; `x` on screen. True if something else took the focus.
    std::function<bool(float x)> onLeave;
    /// Moving on from the last tab (or back round from the first) to the keys beside.
    std::function<void(bool toRight)> onBeside;
    /// The focus comes to the tabs (from above) or to the last row on screen.
    void enter(bool fromAbove, float x);
    /// The focus comes to the first or the last tab from the keys beside.
    void enterTab(bool last);
    /// Shows the tab last used, with what has loaded since.
    void open();
    /// Hidden: nothing more is loaded for it.
    void close();

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override;
    void frame(brls::FrameContext* ctx) override;
    brls::View* hitTest(brls::Point point) override;
    bool isPointable() override { return true; }
    bool onPointer(brls::Point point) override;
    bool stickScroll(float dx, float dy) override;

private:
    friend class PickerTouch;
    struct Row {
        float y = 0;
        int group = 0;
        bool title = false;            // a group's strip
        size_t first = 0, count = 0;   // else these emotes of the group
    };
    static constexpr int TABS = -1;    // the focus is on the tabs
    static constexpr int STAR = 0, NAME = 1;  // the parts of a group's strip

    void show(EmoteCatalog::Source source);
    void refresh();
    /// A row by what it shows, so that it is found again after the lists change.
    struct Mark {
        std::string group, emote;  // the emote's name; empty: the group's strip
    };
    Mark markOf(int row, int column) const;
    bool find(const Mark& mark, int& row, int& column) const;
    void layoutRows();
    void toggle(int group);
    void star(int group);
    void focusTitle(const std::string& key, int column);
    void activate(int row, int column);
    const Emote* emoteAt(int row, int column) const;  // null: not an emote
    void press(int row, int column, bool button);
    void pick(const Emote& emote);
    void followPress(brls::Time now);
    void touch(brls::TouchPhase phase, brls::Point point);
    void dropTouch();  // it picks nothing
    void tap(brls::Point point);
    bool cellAt(brls::Point point, int& row, int& column);
    void move(int rows, int columns);
    void focusRow(int row, float x);
    void scrollToFocus();
    void clampScroll();
    float listHeight();
    int columnsIn(int row);
    float columnX(int row, int column);  // the middle of a cell
    std::string groupKey(int group) const;
    int firstVisibleRow();

    void drawTabs(NVGcontext* vg, float x, float y);
    void drawTitle(NVGcontext* vg, float x, float y, const Row& row, bool focused);
    void drawCell(NVGcontext* vg, float x, float y, const Emote& emote, const std::string& url, bool focused);

    std::shared_ptr<EmoteCatalog> catalog;
    std::function<void(const Emote&)> onPick;
    std::vector<EmoteCatalog::Group> groups;
    std::vector<Row> rows;
    float contentHeight = 0;
    int shownLists = -1;  // emotes::listsVersion() when they were last taken
    bool stale = false;   // the catalog has changed since
    float scroll = 0, scrollTo = 0;
    bool gliding = false;     // towards scrollTo, after the focus
    float speed = 0;          // px/s after a flick
    brls::Time lastStep = 0;
    int focusedRow = TABS, focusedColumn = 0;

    // An emote under a finger or A: let go it is picked, held it goes to the favourites.
    brls::Time pressedAt = 0;  // 0: none
    int pressedRow = 0, pressedColumn = 0;
    Emote pressed;
    bool byButton = false;

    bool touching = false, dragging = false;
    brls::Point touchFrom;
    float lastY = 0;
    brls::Time lastTouch = 0;
};

}  // namespace twns
