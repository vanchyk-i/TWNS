#pragma once

#include <string>
#include <utility>
#include <vector>

namespace twns::twitch::points {

/// Channel points and Bits rewards through Twitch's internal API, with the second
/// login (Auth::twitchApp). Not an official API: Twitch may change it.
struct Reward {
    std::string id;
    std::string title;
    std::string prompt;  // the streamer's note, may be empty
    std::string image;   // picture URL
    std::string color;   // "#RRGGBB" background
    int cost = 0;        // points, or Bits for a Bits reward
    bool bits = false;   // paid with Bits («Посилення»)
    bool needsText = false;
    bool available = true;  // enabled, not paused, in stock
    bool paused = false;    // why it is not available, for the reward's screen
    bool inStock = true;    // false: this stream's limit is used up
    double cooldownUntil = 0;  // seconds since 1970 when it can be taken again (0: no wait)
    int cooldownSeconds = 0;   // the wait Twitch starts after each redemption (0: none)
    int maxPerStream = 0;      // the streamer's limits per stream (0: none)
    int maxPerUser = 0;
    int takenThisStream = 0;   // by everybody
    int takenByMe = 0;         // by this viewer, during this stream
    bool refused = false;      // Twitch answered during this stream that a limit is reached
    /// Nothing left of it until the next stream.
    bool limitReached() const {
        return refused || (maxPerUser > 0 && takenByMe >= maxPerUser) || (maxPerStream > 0 && takenThisStream >= maxPerStream);
    }
    // Twitch's own rewards that send a message with the viewer's text.
    enum class Kind { Custom, Highlight, BypassSubMode };
    Kind kind = Kind::Custom;
    /// Not in stock with no limit set means the cooldown is running, only its
    /// end is not told.
    bool coolingUnknown() const { return !inStock && !maxPerStream && !maxPerUser && cooldownSeconds > 0; }
};

struct Channel {
    std::string id;
    long long points = -1;  // -1: unknown (not logged in with the second login)
    float multiplier = 1;   // points earned per point: 1 + active bonuses
    std::string pointsIcon;  // the channel's points picture
    std::string pointsName;  // the channel's name for its points
    int streak = -1;         // watch streak (streams in a row), -1: none
    std::string streakId;    // the milestone to share
    bool streakShareable = false;  // Twitch offers «Поділитися» for it now
    bool streakShared = false;     // already shared at this milestone
    int streakPoints = 0;          // the bonus this milestone gave (0: not a milestone)
    std::vector<std::pair<int, int>> streakTiers;  // streak length, bonus points
    int streakNext = 0;        // the next milestone (0: unknown)
    int streakNextPoints = 0;  // its bonus
    std::vector<Reward> rewards;
};

/// Blocking; throws on failure.
Channel load(const std::string& login);
/// The channel's points picture and what a highlighted message costs there.
struct HighlightPrice {
    std::string icon;
    int cost = 0;
};
HighlightPrice highlightPrice(const std::string& login);
/// Fills streakNext and streakNextPoints from the streak and the tiers.
void nextStreakMilestone(Channel& c);
/// Spends points on a reward (Twitch's own ones send `text` as a chat message).
/// Returns "" when done, otherwise Twitch's error code.
std::string redeem(const std::string& channelId, const Reward& reward, const std::string& text);
/// Posts the watch streak in the chat («Поділитися серією»). "" when done.
std::string shareStreak(const std::string& channelId, const std::string& milestoneId);

/// The balance and the bonus chest that can be taken now ("" when none).
struct Status {
    std::string channelId;
    long long points = -1;
    std::string claimId;
};
Status status(const std::string& login);
/// Takes the bonus chest. Returns the new balance, -1 when Twitch refused.
long long claim(const std::string& channelId, const std::string& claimId);

/// A subscription anniversary that can be shared in the chat.
struct Resub {
    std::string token;  // "" when there is nothing to share
    int months = 0;
    int streak = 0;
};
Resub resub(const std::string& login);
/// Posts it in the chat, as the web's «Поділитися». "" when done.
std::string shareResub(const std::string& login, const std::string& token);

}  // namespace twns::twitch::points
