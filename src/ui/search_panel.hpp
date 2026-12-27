#pragma once

#include "twitch/social.hpp"
#include "ui/image_loader.hpp"
#include "ui/side_list.hpp"

namespace twns {

/// Live search beside the keyboard: channels and categories for what has been typed so far.
class SearchPanel : public SideList {
public:
    SearchPanel();
    std::function<void(const twitch::social::Suggestion&)> onPick;
    void search(const std::string& typed);

private:
    void request();
    void show(const std::vector<twitch::social::Suggestion>& found);
    std::string wanted;
    bool busy = false;
    AliveToken alive = makeAlive();
};

}  // namespace twns
