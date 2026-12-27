#pragma once

#include "twitch/types.hpp"

#include <map>
#include <string>
#include <vector>

namespace twns::twitch::helix {

// All functions are blocking: call them from brls::async and hand results to brls::sync.
// They throw std::runtime_error on network/API failure.

/// One portion of a list and where the next one begins (empty: no more).
template <typename T>
struct Found {
    std::vector<T> list;
    std::string next;
};

/// All the followed channels that are live.
std::vector<Stream> followedStreams();
/// The most watched streams. What the tag filter hides is made up for from further on, so the list
/// is empty only when a long stretch of it is hidden; then `next` is empty too.
Found<Stream> topStreams(int count, const std::string& gameId = "", const std::string& language = "", const std::string& after = "");
Found<Game> topGames(int count, const std::string& after = "");
std::vector<User> users(const std::vector<std::string>& ids, const std::vector<std::string>& logins = {});
Found<Channel> followedChannels(int count, const std::string& after = "");
Found<Channel> searchChannels(const std::string& query, int count, const std::string& after = "");
Found<Game> searchCategories(const std::string& query, int count, const std::string& after = "");
Found<Video> videos(const std::string& userId, int count, const std::string& after = "");
Found<Video> clips(const std::string& broadcasterId, int count, const std::string& after = "");
long followerCount(const std::string& broadcasterId);
bool isFollowing(const std::string& broadcasterId);
std::vector<Stream> streamsByUser(const std::vector<std::string>& userIds);
/// Live streams of these channels (by login), with profile pictures.
std::vector<Stream> streamsByLogin(const std::vector<std::string>& logins);

/// Chat emotes as (name, emote id) pairs: the channel's own, Twitch's global ones, and
/// the emotes the user can use (needs the user:read:emotes scope; else falls back to global).
using EmoteList = std::vector<std::pair<std::string, std::string>>;
EmoteList channelEmotes(const std::string& broadcasterId);
/// The user's emotes grouped by the channel that owns them (sorted by name), Twitch's
/// global ones last with an empty title. Without the scope: only the global group.
struct EmoteGroup {
    std::string title;
    EmoteList emotes;
};
std::vector<EmoteGroup> userEmoteGroups();

/// Chat badges as "set/version" -> picture URL (2x, 36 px): Twitch's global ones, or a
/// channel's own (subscriber months, bits) with a broadcaster id.
std::vector<std::pair<std::string, std::string>> chatBadges(const std::string& broadcasterId = "");
/// Bits cheermotes: "Cheer" etc. with one animated picture per tier.
struct CheerTier {
    int minBits = 0;
    std::string url;    // animated, dark theme
    std::string color;  // "#RRGGBB"
};
struct Cheermote {
    std::string prefix;
    std::vector<CheerTier> tiers;  // by min_bits, smallest first
};
std::vector<Cheermote> cheermotes(const std::string& broadcasterId);

/// Adds profile pictures to the streams (one batched request).
void attachProfileImages(std::vector<Stream>& streams);

}  // namespace twns::twitch::helix
