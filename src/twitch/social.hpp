#pragma once

#include "twitch/chat.hpp"

#include <string>
#include <vector>

/// People, messages and search through Twitch's internal API (twitch/gql.hpp).
/// Everything here blocks and throws std::runtime_error on failure.
namespace twns::twitch::social {

/// Chat of a recording: messages from `offsetSeconds` on, or the next page after
/// `cursor` when it is not empty.
struct ReplayMessage {
    double offset = 0;  // seconds into the recording
    ChatMessage message;
};
struct ReplayPage {
    std::vector<ReplayMessage> messages;
    std::string cursor;  // empty = no more pages
};
ReplayPage comments(const std::string& videoId, double offsetSeconds, const std::string& cursor);

/// Earlier messages of a live channel. Twitch keeps them with the stream's recording, up
/// to a few seconds ago; with recordings off only the last few it still holds.
struct History {
    std::vector<ChatMessage> messages;  // oldest first
    double reached = 0;  // everything since then (Unix seconds) has been looked at
    bool more = false;   // there is something older
};
/// About `count` messages sent up to `before` (Unix seconds, 0: up to now), the last of
/// which may be the one the caller has. With `user` (login) only theirs, however many a
/// limited number of requests finds.
History history(const std::string& channelLogin, double before, size_t count, const std::string& user = "");

/// A message with all replies to it, oldest first (empty when Twitch no longer has it).
std::vector<ChatMessage> thread(const std::string& rootId);

/// What the card about a chatter shows.
struct Badge {
    std::string set, version;  // Twitch's name of the badge and which one of it
    std::string title, imageUrl;
};
struct Person {
    std::string id, login, name, about, avatarUrl;
    double createdAt = 0;
    double followedAt = 0;  // 0: does not follow the channel
    int months = 0;         // subscription to the channel, all together
    int tier = 0;           // 1..3, 0: not subscribed now
    std::vector<Badge> badges;
};
Person person(const std::string& login, const std::string& channelId);

/// The channel's chat rules (empty when it has none).
struct Rules {
    std::string name, avatarUrl;
    std::vector<std::string> lines;
};
Rules rules(const std::string& channelLogin);
/// Whether the signed-in viewer may write in the channel's chat at all. Needs the login for
/// points, of the same account as the chat's; `known` is false without it.
ChatAccess chatAccess(const std::string& channelLogin);
/// How many pictures a second the channel's stream really sends; the list of qualities says 60
/// for 120. 0 while unknown. Blocking.
double streamFps(const std::string& channelLogin);

/// Live search: channels and categories for what has been typed so far.
struct Suggestion {
    enum class Kind { Text, Channel, Category };
    Kind kind = Kind::Text;
    std::string id, login, name, imageUrl;
    std::string game;      // a live channel's category
    long long viewers = -1;  // -1: not live / not known
};
std::vector<Suggestion> suggest(const std::string& typed);

/// Starts or stops following a channel, as the account of the TV login. True only
/// when Twitch confirmed it, false when Twitch refused; throws when there was no answer.
bool setFollowing(const std::string& channelId, bool on);

}  // namespace twns::twitch::social
