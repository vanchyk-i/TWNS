#pragma once

#include <borealis.hpp>

#include "twitch/types.hpp"

#include <functional>
#include <string>
#include <vector>

namespace twns {

/// The small pictures of the sort menu (drawn, no image files).
enum class SortIcon { Sparkle, Ascending, Descending, Live, Default };

struct SortChoice {
    std::string value;  // stored in the settings
    std::string label;
    std::string note;   // optional second line
    SortIcon icon;
    std::string picture = "";  // or a file of resources/icons instead of `icon`
};

/// A menu of rows over the dimmed screen; the row of `current` has a tick. `chosen` gets the
/// row's index once the menu is closed.
void openChoices(const std::vector<SortChoice>& choices, const std::string& current, std::function<void(int)> chosen);

/// A small button next to a heading: the current order's icon and name. A tap opens
/// a menu with the orders; the choice is remembered under `settingsKey`. The cursor
/// skips the button: while it is in the sorted row or grid (`area`, see attach()),
/// a «Натисніть X» note shows next to the button and X opens the menu.
class SortButton : public brls::Box {
public:
    SortButton(std::string settingsKey, std::vector<SortChoice> choices, std::string fallback,
               std::function<void(const std::string&)> changed);
    ~SortButton() override;
    std::string value() const { return current; }
    /// The row or grid this button sorts: X there opens the menu.
    void attach(brls::View* area);
    void open();

private:
    void show();
    void focusMoved(brls::View* focus);
    void showHint();
    std::string key, current;
    std::vector<SortChoice> choices;
    std::function<void(const std::string&)> changed;
    brls::Box* pill;
    brls::Label* label;
    brls::Label* hint;
    brls::View* icon;
    brls::View* area = nullptr;
    brls::GenericEvent::Subscription focusWatch;
    brls::Event<brls::InputType>::Subscription inputWatch;
    bool watching = false;
    bool focusInside = false;
};

/// The orders for followed live channels (Home and Підписки).
std::vector<SortChoice> liveSortChoices();
/// Sorts followed live streams: "recommended" (TWNS's own guess from viewing time),
/// "viewers_asc", "viewers_desc".
void sortStreams(std::vector<twitch::Stream>& streams, const std::string& order);

/// A heading with a sort button on its right.
brls::Box* headingWithSort(brls::Label* title, SortButton* button);

}  // namespace twns
