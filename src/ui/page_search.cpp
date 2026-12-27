#include "core/i18n.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/search_panel.hpp"
#include "twitch/helix.hpp"
#include "ui/navigation.hpp"
#include "ui/pages.hpp"
#include "ui/portions.hpp"
#include "ui/sorting.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <map>

namespace twns {

using namespace brls;

namespace {

constexpr int CHANNELS = 20, CATEGORIES = 20;  // asked for at a time

class SearchField : public Box {
public:
    SearchField() : Box(Axis::ROW) {
        setFocusable(true);
        setBackgroundColor(theme::pill());
        setCornerRadius(8);
        setHighlightCornerRadius(10);
        setHideHighlightBackground(true);
        setPadding(14, 18, 14, 18);
        setAlignItems(AlignItems::CENTER);
        setMarginRight(32);
        auto* icon = new Image();
        icon->setImageFromRes("icons/search.png");
        icon->setWidth(22);
        icon->setHeight(22);
        icon->setMarginRight(12);
        addView(icon);
        text = makeLabel(tr("search/hint"), 20, theme::faint());
        addView(text);
        registerClickAction([this](View*) {
            openKeyboard();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    std::function<void(const std::string&)> onSearch;

    void openKeyboard() {
        auto done = [this](const std::string& value) {
            query = value;
            text->setText(value.empty() ? tr("search/hint") : value);
            text->setTextColor(value.empty() ? theme::faint() : theme::text());
            if (onSearch && !value.empty()) onSearch(value);
        };
        if (useSystemKeyboard()) return openSystemKeyboard(tr("search/keyboard_title"), query, MAX_QUERY, done);
        auto* results = new SearchPanel();
        // Set once the keyboard exists; nothing is picked or sent before.
        auto screen = std::make_shared<KeyboardActivity*>(nullptr);
        KeyboardPane::Options options;
        options.title = tr("nav/search");
        options.hint = tr("search/keyboard_title");
        options.text = query;
        options.maxLength = MAX_QUERY;
        options.submitIcon = KeyGrid::SubmitIcon::Search;
        options.onChange = [results](const std::string& typed) { results->search(typed); };
        options.onSubmit = [screen, done](const std::string& value) { (*screen)->close([done, value]() { done(value); }); };
        results->onPick = [screen, done](const twitch::social::Suggestion& s) {
            (*screen)->close([done, s]() {
                using Kind = twitch::social::Suggestion::Kind;
                if (s.kind == Kind::Text) done(s.name);
                else if (s.kind == Kind::Channel) nav::openChannel(s.login);
                else nav::openCategory({s.id, s.name, s.imageUrl, (long)s.viewers});
            });
        };
        *screen = new KeyboardActivity(std::move(options), results);
        Application::pushActivity(*screen);
    }

private:
    static constexpr size_t MAX_QUERY = 40;

    Label* text;
    std::string query;
};

class SearchPage : public Page {
public:
    SearchPage() {
        heading(tr("nav/search"));
        field = new SearchField();
        field->setMarginTop(12);
        content->addView(field);
        status = makeLabel("", 16, theme::muted());
        status->setMarginTop(16);
        content->addView(status);
        // Above the channels: those go on downwards without an end.
        categories = new CardRow(tr("search/categories"));
        categories->onNearEnd = [this]() { categoryPortions.more(); };
        content->addView(categories);
        auto* title = makeLabel(tr("search/channels"), 25, theme::text());
        sort = new SortButton("sort_search_channels",
                              {{"twitch", tr("sort/twitch"), "", SortIcon::Default},
                               {"live_first", tr("sort/live_first"), "", SortIcon::Live},
                               {"followers_desc", tr("sort/followers_desc"), "", SortIcon::Descending},
                               {"followers_asc", tr("sort/followers_asc"), "", SortIcon::Ascending}},
                              "twitch", [this](const std::string&) {
                                  followersRefused = false;  // chosen again: another try
                                  showChannels();
                              });
        channelsTitle = headingWithSort(title, sort);
        channelsTitle->setMarginTop(22);
        channelsTitle->setMarginBottom(12);
        content->addView(channelsTitle);
        channels = new CardGrid(5, CHANNEL_GAP);
        content->addView(channels);
        sort->attach(channels);
        channels->onNearEnd = [this]() {
            if (!fetchingFollowers && !placeLater) channelPortions.more();  // until then the end stays where it was
        };
        setResultsVisible(false);
        field->onSearch = [this](const std::string& q) { search(q); };
    }

    void refresh() override { loaded = true; }
    // What was found stays; Y writes a new query.
    bool reloads() const override { return false; }
    std::string hintY() const override { return tr("search/action"); }
    void frame(FrameContext* ctx) override {
        if (placeLater && onTop()) {
            placeLater = false;
            brls::sync([this, still = alive]() {
                if (*still) showChannels();
            });
        }
        Page::frame(ctx);
    }
    bool pressedY() override {
        field->openKeyboard();
        return true;
    }

private:
    bool onTop() { return Application::getActivitiesStack().back() == getParentActivity(); }

    void setResultsVisible(bool visible) {
        auto v = visible ? Visibility::VISIBLE : Visibility::GONE;
        channelsTitle->setVisibility(v);
        channels->setVisibility(v);
        categories->setVisibility(v);
    }

    void search(const std::string& q) {
        status->setText(tr("common/loading"));
        // What was found before goes, and the focus with it (Y searches again from anywhere).
        for (View* v = Application::getCurrentFocus(); v; v = v->getParent())
            if (v == content) {
                Application::giveFocus(field);
                break;
            }
        setResultsVisible(false);
        answers = 0;
        nothing = true;
        channelPortions.start(
            alive, [q](const std::string& after) { return twitch::helix::searchChannels(q, CHANNELS, after); },
            [this](const std::vector<twitch::Channel>& fresh, const std::string& error, bool first) { showChannelPortion(fresh, error, first); });
        categoryPortions.start(
            alive, [q](const std::string& after) { return twitch::helix::searchCategories(q, CATEGORIES, after); },
            [this](const std::vector<twitch::Game>& fresh, const std::string& error, bool first) { showCategoryPortion(fresh, error, first); });
    }

    void showChannelPortion(const std::vector<twitch::Channel>& fresh, const std::string& error, bool first) {
        if (first) {
            if (!answered(channelsTitle, fresh.empty(), error)) return;
            channels->setVisibility(Visibility::VISIBLE);
            found.clear();
            followers.clear();
            followersRefused = false;
        }
        found.insert(found.end(), fresh.begin(), fresh.end());
        // Twitch's order: the new ones just follow. Another one goes over everything loaded.
        if (!first && sort->value() == "twitch") addChannels(fresh);
        else showChannels();
    }

    void showCategoryPortion(const std::vector<twitch::Game>& fresh, const std::string& error, bool first) {
        if (first) {
            if (!answered(categories, fresh.empty(), error)) return;
            categories->clear();
            if (fresh.empty()) categories->setMessage(tr("common/empty"));
        }
        std::vector<View*> cards;
        for (auto& g : fresh) {
            auto* c = new CategoryCard(g);
            c->onOpen = [](const twitch::Game& game) { nav::openCategory(game); };
            cards.push_back(c);
        }
        categories->add(cards);
    }

    // The first answer for channels or for categories: its part of the page appears. Nothing in
    // either of them is said once, in place of both.
    bool answered(View* part, bool empty, const std::string& error) {
        answers++;
        nothing = nothing && empty && error.empty();
        if (!error.empty()) {
            status->setText(tr("common/error", error));
            return false;
        }
        if (answers == 2 && nothing) {
            setResultsVisible(false);
            status->setText(tr("search/nothing"));
            return false;
        }
        if (status->getFullText() == tr("common/loading")) status->setText("");
        part->setVisibility(Visibility::VISIBLE);
        return true;
    }

    // The channels in the chosen order. Follower counts are asked for once per channel,
    // only when an order by followers is chosen (one request per channel).
    void showChannels() {
        std::string order = sort->value();
        bool byFollowers = order == "followers_desc" || order == "followers_asc";
        std::vector<std::string> ids;  // not asked for yet
        for (auto& c : found)
            if (!followers.count(c.id)) ids.push_back(c.id);
        if (byFollowers && !ids.empty() && !followersRefused) {
            if (fetchingFollowers) return;
            fetchingFollowers = true;
            fetch<std::map<std::string, long>>(
                alive,
                [ids]() {
                    std::map<std::string, long> counts;
                    for (auto& id : ids) counts[id] = twitch::helix::followerCount(id);
                    return counts;
                },
                [this](const std::map<std::string, long>& counts, const std::string& error) {
                    fetchingFollowers = false;
                    if (!error.empty()) {
                        // Old logins lack the permission: Twitch's order meanwhile.
                        const bool noRight = error.find("HTTP 401") != std::string::npos || error.find("HTTP 403") != std::string::npos;
                        followersRefused = true;
                        toast(noRight ? tr("sort/followers_relogin") : tr("common/error", error));
                        return place(found);
                    }
                    followers.insert(counts.begin(), counts.end());
                    showChannels();
                });
            return;
        }
        auto list = found;
        if (order == "live_first") {
            std::stable_partition(list.begin(), list.end(), [](const twitch::Channel& c) { return c.isLive; });
        } else if (byFollowers && !followersRefused) {
            bool desc = order == "followers_desc";
            std::stable_sort(list.begin(), list.end(), [&](const twitch::Channel& a, const twitch::Channel& b) {
                long fa = followers[a.id], fb = followers[b.id];
                return desc ? fa > fb : fa < fb;
            });
        }
        place(list);
    }

    void place(const std::vector<twitch::Channel>& list) {
        // Under another screen the cards stay: the focus comes back to one of them.
        if (!onTop()) {
            placeLater = true;
            return;
        }
        // The card with the focus is made anew: the focus waits on the sort button meanwhile.
        auto* card = dynamic_cast<ChannelCard*>(Application::getCurrentFocus());
        std::string focused = card ? card->channelId() : "";
        if (card) Application::giveFocus(sort);
        channels->clear();
        addChannels(list, focused);
        if (list.empty()) channels->setMessage(tr("common/empty"));
    }

    void addChannels(const std::vector<twitch::Channel>& list, const std::string& focused = "") {
        std::vector<View*> cards;
        View* focus = nullptr;
        for (auto& ch : list) {
            auto* c = new ChannelCard(ch, channelCardWidth());
            c->onOpen = [](const twitch::Channel& channel) { nav::openChannel(channel.login); };
            cards.push_back(c);
            if (ch.id == focused) focus = c;
        }
        channels->add(cards);
        if (focus) Application::giveFocus(focus);
    }

    std::vector<twitch::Channel> found;
    std::map<std::string, long> followers;
    bool fetchingFollowers = false;
    bool followersRefused = false;
    bool placeLater = false;  // the order changed under another screen
    Portions<twitch::Channel> channelPortions;
    Portions<twitch::Game> categoryPortions;
    int answers = 0;  // first portions that came, of the two
    bool nothing = true;
    SortButton* sort;
    SearchField* field;
    Label* status;
    Box* channelsTitle;
    CardGrid* channels;
    CardRow* categories;
};

}  // namespace

Page* createSearchPage() { return new SearchPage(); }

}  // namespace twns
