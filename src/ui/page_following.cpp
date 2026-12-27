#include "core/i18n.hpp"
#include "core/performance.hpp"
#include "twitch/helix.hpp"
#include "ui/navigation.hpp"
#include "ui/pages.hpp"
#include "ui/portions.hpp"
#include "ui/sorting.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <set>

namespace twns {

using namespace brls;

namespace {

class FollowingPage : public Page {
public:
    FollowingPage() {
        heading(tr("nav/following"));
        // Live channels: one row like on Home (the row keeps its place); offline: a grid.
        live = new CardRow(tr("following/live"));
        sort = new SortButton("sort_following_live", liveSortChoices(), "recommended",
                              [this](const std::string&) { showLive(); });
        live->setAccessory(sort);
        sort->attach(live);
        content->addView(live);
        auto* offTitle = makeLabel(tr("following/offline"), 25, theme::text());
        offTitle->setMarginTop(28);
        offTitle->setMarginBottom(12);
        content->addView(offTitle);
        offline = new CardGrid(5, CHANNEL_GAP);
        offline->setMessage(tr("common/loading"));
        offline->onNearEnd = [this]() { offlineChannels.more(); };
        content->addView(offline);
    }

    void refresh() override {
        loaded = true;
        fetch<std::vector<twitch::Stream>>(
            alive, []() { return twitch::helix::followedStreams(); },
            [this](const std::vector<twitch::Stream>& list, const std::string& error) {
                if (!error.empty()) {
                    perf::pageReady();
                    offlineChannels.stop();
                    live->clear();
                    live->setMessage(tr("common/error", error));
                    offline->clear();
                    return;
                }
                liveStreams = list;
                showLive();
                loadOffline();
            });
    }

private:
    // The followed channels that are not in the row above.
    void loadOffline() {
        std::set<std::string> on;
        for (auto& s : liveStreams) on.insert(s.userId);
        offlineChannels.start(
            alive,
            [on](const std::string& after) {
                auto found = twitch::helix::followedChannels(100, after);
                auto& l = found.list;
                l.erase(std::remove_if(l.begin(), l.end(), [&](const twitch::Channel& c) { return on.count(c.id) > 0; }), l.end());
                return found;
            },
            [this](const std::vector<twitch::Channel>& list, const std::string& error, bool first) {
                if (first) {
                    perf::pageReady();
                    offline->clear();
                    if (!error.empty()) return offline->setMessage(tr("common/error", error));
                }
                std::vector<View*> cards;
                for (auto& ch : list) {
                    auto* c = new ChannelCard(ch, channelCardWidth());
                    c->onOpen = [](const twitch::Channel& channel) { nav::openChannel(channel.login); };
                    cards.push_back(c);
                }
                offline->add(cards);
                if (first && list.empty()) offline->setMessage(tr("common/empty"));
            });
    }

    void showLive() {
        sortStreams(liveStreams, sort->value());
        live->clear();
        if (liveStreams.empty()) live->setMessage(tr("home/no_followed_live"));
        std::vector<View*> cards;
        for (auto& s : liveStreams) {
            auto* c = new StreamCard(s);
            c->onOpen = [](const twitch::Stream& st) { nav::playLive(st); };
            cards.push_back(c);
        }
        live->add(cards);
    }

    std::vector<twitch::Stream> liveStreams;
    Portions<twitch::Channel> offlineChannels;
    SortButton* sort;
    CardRow* live;
    CardGrid* offline;
};

}  // namespace

Page* createFollowingPage() { return new FollowingPage(); }

}  // namespace twns
