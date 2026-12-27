#pragma once

#include <borealis.hpp>

#include <functional>
#include <memory>
#include <string>
#include <deque>
#include <vector>

namespace twns {

struct SettingOption {
    std::string value;  // stored as string or int (see SettingItem::intValue)
    std::string label;
};

struct SettingItem {
    enum class Kind { Toggle, Choice, Action, Info, Group, Custom };
    Kind kind = Kind::Info;
    std::string title;
    std::string icon;  // for groups
    std::string description;  // small grey line under the title
    // Toggle / Choice
    std::string key;
    bool boolDefault = false;
    std::string stringDefault;
    int intDefault = 0;
    bool intValue = false;
    std::vector<SettingOption> options;
    std::string optionsNote;  // under the last option of the list
    // Custom value access (overrides key)
    std::function<std::string()> getValue;
    std::function<void(const std::string&)> setValue;
    std::function<void()> onChanged;
    // Other items show or hide after a change, or their sliders have other values.
    bool relayout = false;
    // Slider: the value the reset arrow goes back to (when the value comes from
    // getValue; otherwise intDefault / stringDefault).
    std::function<std::string()> resetTo;
    // Action
    std::function<void()> action;
    // Info / group summary
    std::function<std::string()> detail;
    // Group
    std::function<std::vector<SettingItem>()> children;
    // Custom: a view placed under the title (it handles focus and storage itself)
    std::function<brls::View*()> makeView;
    // Choice shown as a slider (graded values, options from low to high): the value
    // is written next to the title and changes while the slider moves.
    bool slider = false;
    // On the settings page a thin line parts this row from the ones above it.
    bool startsGroup = false;
    // Shown only while this returns true (the level is rebuilt after each choice)
    std::function<bool()> visible;
};

/// A list of settings with sub-menus (B goes back one level).
class SettingsList : public brls::Box {
public:
    SettingsList(const std::string& title, std::vector<SettingItem> root, bool compact);
    ~SettingsList() override;
    /// Returns false when already at the root (so the owner can close).
    bool back();
    /// Opens the group at index of the current level (no animation, for rebuilds).
    void openGroup(size_t index, size_t focusItem = 0);
    std::function<void()> onCloseRequested;
    /// Asked first on back (B, the header's arrow): a custom view with a screen of its
    /// own returns true when it went back inside itself.
    std::function<bool()> onBack;
    /// Makes the first level again after the console went into the dock or out of
    /// it. Without it the list has nothing of its own for the dock (the rewards panel).
    void setRebuild(std::function<std::vector<SettingItem>()> rebuild);
    /// Something outside the list changed what its rows say or which are shown: the open page is
    /// made again. Needs setRebuild().
    static brls::VoidEvent& changedElsewhere();
    /// The same for a value that became known by itself: a list of choices stays open, and the
    /// page under it asks for its values anyway when it comes back.
    static brls::VoidEvent& valueKnown();
    /// Shows another title in the header; "" brings back the level's own.
    void setHeader(const std::string& title);

private:
    brls::View *backButton, *closeButton;
    brls::Box* header;
    struct Level {
        std::string title;
        std::vector<SettingItem> items;
        size_t focus = 0;
        float scrollY = 0;  // where the list was scrolled when a submenu opened
    };
    void show(size_t focusIndex, bool takeFocus = true);
    void makeAgain();
    bool showsChoices() const;
    bool holdsFocus();
    std::function<std::vector<SettingItem>()> rebuild;
    brls::VoidEvent::Subscription dockSub, elsewhereSub, knownSub;
    brls::Label* dockLabel;  // whose values these are, only in the dock
    // A switch that shows or hides rows: only their visibility changes, the list is not
    // built again, so the cursor and the scroll stay as they are.
    void updateVisibility();
    std::vector<brls::View*> rows;  // of the shown level, by item index
    std::vector<brls::View*> linesAbove;  // the same: a group's line, null for most
    std::vector<std::function<void()>> readAgain;  // the sliders of the shown level
    void push(const std::string& title, std::vector<SettingItem> items);
    brls::Box* makeRow(SettingItem& item, size_t index);
    std::string valueText(const SettingItem& item);
    void setChoice(SettingItem& item, const std::string& value);

    void later(std::function<void()> fn);

    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    bool compact;
    std::deque<Level> stack;  // deque: item references stay valid on push
    brls::Label* titleLabel;
    brls::ScrollingFrame* scroll;
    brls::Box* list;
};

}  // namespace twns
