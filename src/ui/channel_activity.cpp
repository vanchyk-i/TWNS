#include "ui/channel_activity.hpp"
#include "ui/hint_strip.hpp"

#include "core/i18n.hpp"
#include "core/performance.hpp"
#include "twitch/auth.hpp"
#include "twitch/helix.hpp"
#include "twitch/social.hpp"
#include "ui/fetch.hpp"
#include "ui/login_activity.hpp"
#include "ui/navigation.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <optional>

namespace twns {

using namespace brls;

struct ChannelInfo {
    twitch::User user;
    bool live = false;
    twitch::Stream stream;
    long followers = 0;
    std::optional<bool> following;  // unknown when Twitch did not say, or on one's own channel
};

class ChannelActivity::Header : public Box {
public:
    Header() : Box(Axis::COLUMN) {
        auto* bannerWrap = new Box(Axis::COLUMN);
        bannerWrap->setHeight(190);
        banner = new RemoteImage(1280, 190, 0);
        banner->setWidthPercentage(100);
        bannerWrap->addView(banner);
        addView(bannerWrap);

        // Under the banner (not over it), so nothing covers the picture or the buttons.
        auto* row = new Box(Axis::ROW);
        row->setAlignItems(AlignItems::CENTER);
        row->setPadding(0, 40, 0, 40);
        row->setMarginTop(18);
        avatar = new RemoteImage(96, 96, 48);
        row->addView(avatar);

        auto* names = vbox();
        names->setGrow(1);
        names->setShrink(1);
        names->setMarginLeft(20);
        name = makeLabel("", 32, theme::text());
        meta = makeLabel(tr("common/loading"), 16, theme::muted());
        meta->setMarginTop(4);
        names->addView(name);
        names->addView(meta);
        row->addView(names);

        auto* buttons = hbox();
        buttons->setShrink(0);
        buttons->setMarginLeft(16);
        watch = new PillButton(tr("channel/watch_live"), true, "play");
        follow = new PillButton(tr("channel/follow"), true, "heart");
        follow->setMarginLeft(12);
        watch->setVisibility(Visibility::GONE);
        follow->setVisibility(Visibility::GONE);
        buttons->addView(watch);
        buttons->addView(follow);
        row->addView(buttons);
        addView(row);

        title = makeLabel("", 20, theme::text());
        title->setMarginTop(14);
        title->setMarginLeft(40);
        title->setMarginRight(40);
        addView(title);
    }

    void fill(const ChannelInfo& info) {
        avatar->setPlaceholder(info.user.displayName);
        avatar->load(info.user.profileImageUrl);
        if (!info.user.offlineImageUrl.empty()) banner->load(info.user.offlineImageUrl);
        else if (info.live) banner->load(twitch::imageUrl(info.stream.thumbnailUrl, 1280, 720));
        name->setText(info.user.displayName);
        std::string m = tr("channel/followers", compactNumber(info.followers));
        if (info.live) m += " · " + tr("channel/live_now") + (info.stream.gameName.empty() ? "" : " · " + info.stream.gameName);
        else m += " · " + tr("channel/offline");
        meta->setText(m);
        title->setText(info.live ? info.stream.title : "");
        title->setVisibility(info.live ? Visibility::VISIBLE : Visibility::GONE);
        watch->setVisibility(info.live ? Visibility::VISIBLE : Visibility::GONE);
        if (info.following) showFollowing(*info.following);
        follow->setVisibility(info.following ? Visibility::VISIBLE : Visibility::GONE);
    }

    /// As on Twitch: a purple «Стежити», or a quiet button with a filled heart.
    void showFollowing(bool on) {
        following = on;
        follow->setText(tr(on ? "channel/following" : "channel/follow"));
        follow->setIcon(on ? "heart_filled" : "heart");
        follow->setPrimary(!on);
    }
    void setFollowBusy(bool on) {
        followBusy = on;
        follow->setAlpha(on ? 0.5f : 1.0f);
    }

    bool following = false;
    bool followBusy = false;  // waiting for Twitch's answer

    RemoteImage* banner;
    RemoteImage* avatar;
    Label* name;
    Label* meta;
    Label* title;
    PillButton* watch;
    PillButton* follow;
};

ChannelActivity::ChannelActivity(const std::string& login) : login(login) {}
ChannelActivity::~ChannelActivity() { *alive = false; }

View* ChannelActivity::createContentView() {
    auto* root = new Box(Axis::COLUMN);
    root->setBackgroundColor(theme::background());
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);

    scroll = new ScrollingFrame();
    scroll->setGrow(1);
    scroll->setScrollingIndicatorVisible(false);
    hint_strip::coversEndOf(scroll);
    auto* page = new Box(Axis::COLUMN);
    page->setPaddingBottom(40);
    header = new Header();
    page->addView(header);

    tabsBox = hbox();
    tabsBox->setMargins(20, 40, 0, 40);
    const char* names[] = {"channel/videos", "channel/clips", "channel/about"};
    for (int i = 0; i < 3; i++) {
        auto* tab = new PillButton(tr(names[i]), i == 0);
        if (i) tab->setMarginLeft(12);
        tab->onClick([this, i]() { showTab(i); });
        tabs.push_back(tab);
        tabsBox->addView(tab);
    }
    page->addView(tabsBox);

    body = new Box(Axis::COLUMN);
    body->setMargins(18, 40, 0, 40);
    page->addView(body);
    scroll->setContentView(page);
    root->addView(scroll);

    header->watch->onClick([this]() {
        if (live) nav::playLive(stream);
    });
    header->follow->onClick([this]() { pressFollow(); });
    root->registerAction(tr("common/back"), BUTTON_B, [](View*) {
        Logger::info("page: back");
        Application::popActivity();
        return true;
    });
    // Touch: a back arrow in the top-left corner (B does the same with buttons).
    auto* back = new BackButton(false);
    back->onTap([]() {
        Logger::info("page: back");
        brls::sync([]() { Application::popActivity(); });
    });
    root->addView(back);
    return root;
}

void ChannelActivity::onContentAvailable() {
    std::string l = login;
    fetch<ChannelInfo>(
        alive,
        [l]() {
            ChannelInfo info;
            auto users = twitch::helix::users({}, {l});
            if (users.empty()) throw std::runtime_error("not found");
            info.user = users.front();
            auto streams = twitch::helix::streamsByUser({info.user.id});
            if (!streams.empty()) {
                info.live = true;
                info.stream = streams.front();
                info.stream.profileImageUrl = info.user.profileImageUrl;
            }
            try {
                info.followers = twitch::helix::followerCount(info.user.id);
            } catch (const std::exception& e) {
                Logger::warning("channel: follower count: {}", e.what());
            }
            try {
                if (info.user.id != twitch::Auth::instance().session().userId)
                    info.following = twitch::helix::isFollowing(info.user.id);
            } catch (const std::exception& e) {
                Logger::warning("channel: following or not: {}", e.what());
            }
            return info;
        },
        [this](const ChannelInfo& info, const std::string& error) {
            if (!error.empty()) {
                header->meta->setText(tr("common/error", error));
                return;
            }
            user = info.user;
            live = info.live;
            stream = info.stream;
            header->fill(info);
            if (live) Application::giveFocus(header->watch);
            else Application::giveFocus(tabs[0]);
            showTab(0);
        });
}

// The official API cannot follow, so it goes with the TV login (the one for points).
void ChannelActivity::pressFollow() {
    if (header->followBusy) return;
    auto tv = twitch::Auth::twitchApp().session();
    if (!tv.valid()) {
        auto* alert = new Alert(tr("channel/follow_login_title"), tr("channel/follow_login"));
        alert->addAction(tr("rewards/login"), []() { Application::pushActivity(new LoginActivity(true)); });
        alert->open();
        return;
    }
    // The heart shows the first login's account; the change would land on the other one.
    if (tv.userId != twitch::Auth::instance().session().userId) return toast(tr("channel/follow_other_account"));
    if (!header->following) return setFollowing(true);
    auto* alert = new Alert(tr("channel/unfollow_confirm", user.displayName));
    alert->addAction(tr("channel/unfollow"), [this, here = alive]() {
        if (*here) setFollowing(false);
    }, true);
    alert->open();
}

void ChannelActivity::setFollowing(bool on) {
    if (header->followBusy) return;
    header->setFollowBusy(true);
    std::string id = user.id;
    fetch<bool>(
        alive, [id, on]() { return twitch::social::setFollowing(id, on); },
        [this, on](const bool& confirmed, const std::string& error) {
            header->setFollowBusy(false);
            // The button changes only after Twitch's own «yes».
            if ((!error.empty() || !confirmed) && !twitch::Auth::twitchApp().loggedIn()) pressFollow();  // the login has run out: sign in again
            else if (!error.empty()) toast(tr("channel/follow_failed"));
            else if (!confirmed) toast(tr("channel/follow_refused"));
            else header->showFollowing(on);
        });
}

void ChannelActivity::showTab(int tab) {
    currentTab = tab;
    for (int i = 0; i < (int)tabs.size(); i++) static_cast<PillButton*>(tabs[i])->setPrimary(i == tab);
    body->clearViews();
    videos.stop();  // its grid has just gone
    if (tab == 2) {
        auto* about = makeLabel(user.description.empty() ? tr("channel/no_description") : user.description, 20,
                                theme::text(), false);
        body->addView(about);
        return;
    }
    auto* grid = new CardGrid(4);
    grid->setMessage(tr("common/loading"));
    body->addView(grid);
    std::string id = user.id;
    bool clips = tab == 1;
    grid->onNearEnd = [this]() { videos.more(); };
    videos.start(
        alive,
        [id, clips](const std::string& after) { return clips ? twitch::helix::clips(id, 24, after) : twitch::helix::videos(id, 24, after); },
        [this, grid](const std::vector<twitch::Video>& list, const std::string& error, bool first) {
            if (first) {
                perf::pageReady();
                if (!error.empty()) return grid->setMessage(tr("common/error", error));
                grid->clear();
                if (list.empty()) return grid->setMessage(tr("common/empty"));
            }
            std::vector<View*> cards;
            for (auto& v : list) {
                auto* c = new VideoCard(v);
                // The one of the stream that is on now is still being written.
                c->onOpen = [this](const twitch::Video& video) {
                    if (live && !video.isClip && !video.streamId.empty() && video.streamId == stream.id) nav::playRecording(stream, video);
                    else nav::playVideo(video);
                };
                cards.push_back(c);
            }
            grid->add(cards);
        });
}

// ---------------------------------------------------------------- Category

CategoryActivity::CategoryActivity(const twitch::Game& game) : game(game) {}
CategoryActivity::~CategoryActivity() { *alive = false; }

View* CategoryActivity::createContentView() {
    auto* root = new Box(Axis::COLUMN);
    root->setBackgroundColor(theme::background());
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);
    auto* scroll = new ScrollingFrame();
    scroll->setGrow(1);
    scroll->setScrollingIndicatorVisible(false);
    hint_strip::coversEndOf(scroll);
    auto* page = new Box(Axis::COLUMN);
    page->setPadding(30, 40, 40, 40);
    auto* head = hbox();
    head->setAlignItems(AlignItems::CENTER);
    auto* art = new RemoteImage(72, 96, 6);
    art->setPlaceholder(game.name);
    art->load(twitch::imageUrl(game.boxArtUrl, 144, 192));
    art->setMarginRight(20);
    head->addView(art);
    auto* names = vbox();
    names->addView(makeLabel(game.name, 32, theme::text()));
    names->addView(makeLabel(tr("category/live_channels"), 16, theme::muted()));
    head->addView(names);
    page->addView(head);
    gridHolder = new Box(Axis::COLUMN);
    gridHolder->setMarginTop(24);
    auto* grid = new CardGrid(4);
    grid->setMessage(tr("common/loading"));
    gridHolder->addView(grid);
    page->addView(gridHolder);
    scroll->setContentView(page);
    root->addView(scroll);
    // While loading, and with no channels live, there is nothing to focus: the focus
    // stayed on the page underneath, so B went back there and this page stayed on the
    // screen. The page itself holds the focus until cards come.
    root->setFocusable(true);
    root->setHideHighlight(true);
    root->registerAction(tr("common/back"), BUTTON_B, [](View*) {
        Logger::info("page: back");
        Application::popActivity();
        return true;
    });
    // Touch: a back arrow in the top-left corner (B does the same with buttons).
    auto* back = new BackButton(false);
    back->onTap([]() {
        Logger::info("page: back");
        brls::sync([]() { Application::popActivity(); });
    });
    root->addView(back);
    return root;
}

void CategoryActivity::onContentAvailable() {
    std::string id = game.id;
    auto* grid = static_cast<CardGrid*>(gridHolder->getChildren()[0]);
    grid->onNearEnd = [this]() { streams.more(); };
    streams.start(
        alive, [id](const std::string& after) { return twitch::helix::topStreams(40, id, "", after); },
        [grid](const std::vector<twitch::Stream>& list, const std::string& error, bool first) {
            if (first) {
                perf::pageReady();
                if (!error.empty()) return grid->setMessage(tr("common/error", error));
                grid->clear();
                if (list.empty()) return grid->setMessage(tr("common/empty"));
            }
            std::vector<View*> cards;
            for (auto& s : list) {
                auto* c = new StreamCard(s, WIDE_CARD);
                c->onOpen = [](const twitch::Stream& st) { nav::playLive(st); };
                cards.push_back(c);
            }
            grid->add(cards);
            if (first)
                if (auto* f = grid->getDefaultFocus()) Application::giveFocus(f);
        });
}

}  // namespace twns
