#pragma once

#include "twitch/points.hpp"
#include "ui/image_loader.hpp"

#include <borealis.hpp>

#include <functional>
#include <string>
#include <vector>

namespace twns {
class PillButton;

/// Twitch's own rewards come without names: these are in the interface's language.
std::string rewardTitle(const twitch::points::Reward& reward);
std::string rewardAbout(const twitch::points::Reward& reward);
/// What Twitch's refusal means, in a few words.
std::string rewardError(const std::string& code);

/// The channel's rewards, opened by the button left of the chat field, in the
/// same side panel as the chat settings. On top the channel points with their
/// bonus, the watch streak with «Поділитися в чаті», then square tiles two to a row,
/// cheapest first (no tabs, no Bits). A reward opens its own screen in the
/// panel (as on the web); back returns to the same place in the list.
class RewardsView : public brls::Box {
public:
    explicit RewardsView(const std::string& channelLogin);
    ~RewardsView() override;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;
    /// Back from a reward's screen to the list (true), or nothing to do here (false).
    bool back();
    void onLayout() override;
    /// The header's title while a reward's screen is open ("" = the panel's own).
    std::function<void(const std::string&)> onTitle;
    /// A reward that takes the viewer's text: the owner asks for it and takes the reward.
    std::function<void(const twitch::points::Reward&)> onWrite;

private:
    void load();
    void showLoaded();
    void showBalances();
    void showList();
    void showStreak();
    Box* pointsLine(const std::string& text, int points, const char* after);
    void ask(const twitch::points::Reward& reward, size_t index);
    void take(const twitch::points::Reward& reward);
    void closeAsk();
    brls::View* tile(const twitch::points::Reward& reward, size_t index);
    brls::Box* takeButton(const twitch::points::Reward& reward, bool enabled = true);
    double cooldownLeft(const twitch::points::Reward& reward);
    std::string timeLeft(double seconds);
    void watchCooldown(brls::Label* left);
    void reloadAsked();
    void askAgain();
    brls::ScrollingFrame* scroller();

    std::string login;
    AliveToken alive = makeAlive();
    twitch::points::Channel channel;
    bool loggedIn;
    bool busy = false;     // a reward is being taken: no second tap
    brls::Box* page = nullptr;       // the list: everything but the reward's screen
    brls::Label* status = nullptr;
    brls::Box* balances = nullptr;
    PillButton* loginButton = nullptr;
    brls::Box* streak = nullptr;
    brls::Box* grid = nullptr;
    brls::Box* confirm = nullptr;    // a reward's own screen (as on the web), in place of the list
    std::vector<brls::View*> tiles;
    size_t askedIndex = 0;
    std::string askedId;   // the reward whose screen is open ("" when none)
    int askGeneration = 0;  // grows with each reward screen; an old countdown stops
    float askedScroll = 0;
    float side = 12;  // the space around and between the tiles
};

}  // namespace twns
