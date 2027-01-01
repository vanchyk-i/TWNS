#include "twitch/social.hpp"

#include "core/tag_filter.hpp"
#include "twitch/auth.hpp"
#include "twitch/gql.hpp"
#include "twitch/types.hpp"

#include <borealis/core/logger.hpp>

#include <algorithm>
#include <set>
#include <stdexcept>

using json = nlohmann::json;

namespace twns::twitch::social {

using gql::at;
using gql::flag;
using gql::num;
using gql::text;

namespace {

/// Requests after which one «load more» stops going further back: enough for the 200
/// messages of the largest setting; a person's messages are searched in steps of so many.
constexpr int ENOUGH_REQUESTS = 12;
/// All messages of a chat one window should hold while searching for one person's: some
/// nine requests, so little is lost on the pages that reach over its ends.
constexpr size_t SEARCH_WINDOW = 500;
/// Never more than this, should a chat suddenly be far busier than expected.
constexpr int MAX_REQUESTS = 40;

size_t codePoints(const std::string& s) {
    return std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; });
}

// The next part of a message; with an emote its place is noted, as the live chat does.
void append(ChatMessage& m, size_t& length, const std::string& part, const std::string& emoteId) {
    size_t n = codePoints(part);
    if (!emoteId.empty() && n > 0) m.emotes.push_back({emoteId, length, length + n - 1});
    m.text += part;
    length += n;
}

void readBadges(ChatMessage& m, const json& list) {
    for (auto& b : list) m.badges.push_back(text(b, "setID") + "/" + text(b, "version"));
}

void readPerson(ChatMessage& m, const json& who) {
    m.userId = text(who, "id");
    m.login = text(who, "login");
    m.user = text(who, "displayName");
    if (m.user.empty()) m.user = m.login;
}

// A message as Twitch keeps it for reply threads and the recent messages.
constexpr const char* MESSAGE_FIELDS =
    "id sentAt deletedAt content { text fragments { text content { ... on Emote { id } } } } "
    "sender { id login displayName chatColor displayBadges { setID version } } ";

bool readMessage(const json& j, ChatMessage& m) {
    if (!j.is_object() || !text(j, "deletedAt").empty()) return false;
    m.id = text(j, "id");
    m.time = parseIsoTime(text(j, "sentAt"));
    auto& sender = at(j, "sender");
    readPerson(m, sender);
    m.color = text(sender, "chatColor");
    readBadges(m, at(sender, "displayBadges"));
    size_t length = 0;
    for (auto& f : at(at(j, "content"), "fragments")) append(m, length, text(f, "text"), text(at(f, "content"), "id"));
    return !m.text.empty();
}

// The last messages Twitch still holds itself, for channels without recordings. Works
// only with the second login.
std::vector<ChatMessage> recent(const std::string& channelLogin) {
    const json d = gql::query("recent messages",
                              std::string("query($login: String!) { channel(name: $login) { recentChatMessages { ") + MESSAGE_FIELDS + "} } }",
                              {{"login", channelLogin}});
    std::vector<ChatMessage> out;
    for (auto& j : at(at(d, "channel"), "recentChatMessages"))
        if (ChatMessage m; readMessage(j, m)) out.push_back(std::move(m));
    std::stable_sort(out.begin(), out.end(), [](const ChatMessage& a, const ChatMessage& b) { return a.time < b.time; });
    return out;
}

}  // namespace

ReplayPage comments(const std::string& videoId, double offsetSeconds, const std::string& cursor) {
    json variables = {{"id", videoId}};
    if (cursor.empty()) variables["offset"] = std::max(0, (int)offsetSeconds);
    else variables["cursor"] = cursor;
    bool failed = false;
    const json d = gql::query(
        "recording chat",
        "query($id: ID!, $offset: Int, $cursor: Cursor) { video(id: $id) { comments(contentOffsetSeconds: $offset, after: $cursor) { "
        "edges { cursor node { id createdAt contentOffsetSeconds commenter { id login displayName } "
        "message { userColor userBadges { setID version } fragments { text emote { emoteID } } } } } pageInfo { hasNextPage } } } }",
        variables, &failed);
    auto& video = at(d, "video");
    if (!video.is_object()) throw std::runtime_error("no video");
    auto& list = at(video, "comments");
    // An error in this part alone comes with the rest of the answer and looked
    // like a recording without messages.
    if (failed && !list.is_object()) throw std::runtime_error("no comments in the answer");
    ReplayPage page;
    for (auto& edge : at(list, "edges")) {
        auto& node = at(edge, "node");
        auto& message = at(node, "message");
        ReplayMessage r;
        r.offset = (double)num(node, "contentOffsetSeconds");
        r.message.id = text(node, "id");
        r.message.time = parseIsoTime(text(node, "createdAt"));
        r.message.color = text(message, "userColor");
        readPerson(r.message, at(node, "commenter"));
        readBadges(r.message, at(message, "userBadges"));
        size_t length = 0;
        for (auto& f : at(message, "fragments")) append(r.message, length, text(f, "text"), text(at(f, "emote"), "emoteID"));
        if (r.message.text.empty()) continue;
        page.messages.push_back(std::move(r));
        if (std::string c = text(edge, "cursor"); !c.empty()) page.cursor = c;
    }
    if (!flag(at(list, "pageInfo"), "hasNextPage")) page.cursor.clear();
    return page;
}

History history(const std::string& channelLogin, double before, size_t count, const std::string& user) {
    History out;
    // With a sign-in Twitch may answer «server error» for the stream's own
    // recording; the channel's newest one, while it is being recorded, is the same.
    bool failed = false;
    const json d = gql::query("chat history",
                              "query($login: String!) { user(login: $login) { stream { archiveVideo { id createdAt lengthSeconds } } "
                              "videos(first: 1, type: ARCHIVE, sort: TIME) { edges { node { id createdAt lengthSeconds status } } } } }",
                              {{"login", channelLogin}}, &failed);
    const json* found = &at(at(at(d, "user"), "stream"), "archiveVideo");
    if (!found->is_object())
        for (auto& edge : at(at(at(d, "user"), "videos"), "edges"))
            if (auto& node = at(edge, "node"); text(node, "status") == "RECORDING") found = &node;
    const json& video = *found;
    std::string id = text(video, "id");
    double start = parseIsoTime(text(video, "createdAt"));
    auto wanted = [&](const ChatMessage& m) { return (user.empty() || m.login == user) && (before <= 0 || m.time <= before); };
    if (id.empty() || start <= 0) {
        // Whether there is a recording is not known: older messages may be asked for again.
        if (failed && before > 0) throw std::runtime_error("the stream's recording is not known");
        out.more = failed;
        for (auto& m : recent(channelLogin))
            if (wanted(m)) out.messages.push_back(m);
        brls::Logger::info("chat history: no recording, {} recent messages", out.messages.size());
        return out;
    }
    // Twitch gives pages only forwards, so windows that end where the loaded part begins:
    // each as long as the chat's pace needs for what is still missing.
    double end = (double)num(video, "lengthSeconds");
    if (before > 0) end = std::min(end, before - start + 1);
    int requests = 0;
    double window = 30;
    size_t seen = 0;
    bool newest = before <= 0;  // the first window goes to the newest message there is
    while (end > 0 && out.messages.size() < count && requests < ENOUGH_REQUESTS) {
        double from = std::max(0.0, end - window);
        std::vector<ChatMessage> part;
        size_t inWindow = 0;
        std::string cursor;
        bool past = false;  // a page went beyond the window
        do {
            ReplayPage page = comments(id, from, cursor);
            requests++;
            cursor = page.cursor;
            for (auto& r : page.messages) {
                past = !newest && r.offset >= end;
                if (r.offset < from || past) continue;
                inWindow++;
                if (wanted(r.message)) part.push_back(std::move(r.message));
            }
        } while (!past && !cursor.empty() && requests < MAX_REQUESTS);
        out.messages.insert(out.messages.begin(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
        seen += inWindow;
        newest = false;
        double pace = inWindow / std::max(1.0, end - from);
        end = from;
        size_t missing = user.empty() ? count - std::min(count, out.messages.size()) : SEARCH_WINDOW;
        window = pace > 0 ? std::clamp(missing / pace * 1.1, 5.0, 3600.0) : std::min(3600.0, window * 4);
    }
    out.reached = start + end;
    out.more = end > 0;
    if (user.empty() && out.messages.size() > count) {
        // The last window brought more than asked: exactly as many as the setting says.
        out.messages.erase(out.messages.begin(), out.messages.end() - (std::ptrdiff_t)count);
        out.reached = out.messages.front().time;
        out.more = true;
    }
    brls::Logger::info("chat history: {} of {} messages in {} requests, back to {:.0f} s of the recording", out.messages.size(), seen,
                       requests, end);
    return out;
}

std::vector<ChatMessage> thread(const std::string& rootId) {
    const json d = gql::query("reply thread",
                              std::string("query($id: ID!) { message(id: $id) { ") + MESSAGE_FIELDS + "replies { nodes { " + MESSAGE_FIELDS +
                                  "} } } }",
                              {{"id", rootId}});
    std::vector<ChatMessage> out;
    auto& root = at(d, "message");
    if (ChatMessage m; readMessage(root, m)) out.push_back(std::move(m));
    for (auto& j : at(at(root, "replies"), "nodes"))
        if (ChatMessage m; readMessage(j, m)) out.push_back(std::move(m));
    std::stable_sort(out.begin(), out.end(), [](const ChatMessage& a, const ChatMessage& b) { return a.time < b.time; });
    return out;
}

Person person(const std::string& login, const std::string& channelId) {
    const json d = gql::query("person",
                              "query($login: String!, $channel: ID!) { user(login: $login) { id login displayName description createdAt "
                              "profileImageURL(width: 300) displayBadges(channelID: $channel) { setID version title imageURL(size: DOUBLE) } "
                              "relationship(targetUserID: $channel) { followedAt cumulativeTenure: subscriptionTenure(tenureMethod: CUMULATIVE) "
                              "{ months } subscriptionBenefit { tier } } } }",
                              {{"login", login}, {"channel", channelId}});
    auto& u = at(d, "user");
    if (!u.is_object()) throw std::runtime_error("no user");
    Person p;
    p.id = text(u, "id");
    p.login = text(u, "login");
    p.name = text(u, "displayName");
    p.about = text(u, "description");
    p.avatarUrl = text(u, "profileImageURL");
    p.createdAt = parseIsoTime(text(u, "createdAt"));
    auto& rel = at(u, "relationship");
    p.followedAt = parseIsoTime(text(rel, "followedAt"));
    p.months = (int)num(at(rel, "cumulativeTenure"), "months");
    p.tier = std::atoi(text(at(rel, "subscriptionBenefit"), "tier").c_str()) / 1000;
    for (auto& b : at(u, "displayBadges")) p.badges.push_back({text(b, "setID"), text(b, "version"), text(b, "title"), text(b, "imageURL")});
    return p;
}

Rules rules(const std::string& channelLogin) {
    const json d = gql::query("chat rules",
                              "query($login: String!) { user(login: $login) { displayName profileImageURL(width: 150) chatSettings { rules } } }",
                              {{"login", channelLogin}});
    auto& u = at(d, "user");
    Rules out{text(u, "displayName"), text(u, "profileImageURL"), {}};
    for (auto& line : at(at(u, "chatSettings"), "rules"))
        if (line.is_string() && !line.get<std::string>().empty()) out.lines.push_back(line.get<std::string>());
    return out;
}

ChatAccess chatAccess(const std::string& channelLogin) {
    if (!Auth::twitchApp().loggedIn()) return {};
    bool partial = false;
    const json d = gql::query("chat access",
                              "query($login: String!) { currentUser { login isEmailVerified isPhoneNumberVerified } "
                              "user(login: $login) { self { banStatus { isPermanent } } chatSettings { accountVerificationOptions { "
                              "isSubscriberExempt isVIPExempt isModeratorExempt emailVerificationMode phoneVerificationMode } } } }",
                              {{"login", channelLogin}}, &partial);
    if (partial) return {};  // a missing "verified" must not stop anyone
    auto& me = at(d, "currentUser");
    if (text(me, "login").empty() || text(me, "login") != Auth::instance().session().login) return {};
    auto yes = [](const json& j, const char* key) {
        auto& v = at(j, key);
        return v.is_boolean() && v.get<bool>();
    };
    auto& channel = at(d, "user");
    auto& wants = at(at(channel, "chatSettings"), "accountVerificationOptions");
    ChatAccess out;
    out.known = true;
    out.banned = yes(at(at(channel, "self"), "banStatus"), "isPermanent");
    out.emailVerified = yes(me, "isEmailVerified");
    out.phoneVerified = yes(me, "isPhoneNumberVerified");
    out.needsEmail = text(wants, "emailVerificationMode") == "ALL";
    out.needsPhone = text(wants, "phoneVerificationMode") == "ALL";
    out.subscriberExempt = yes(wants, "isSubscriberExempt");
    out.vipExempt = yes(wants, "isVIPExempt");
    out.moderatorExempt = yes(wants, "isModeratorExempt");
    return out;
}

double streamFps(const std::string& channelLogin) {
    const json d = gql::query("stream fps", "query($login: String!) { user(login: $login) { stream { averageFPS } } }",
                              {{"login", channelLogin}});
    return num(at(at(d, "user"), "stream"), "averageFPS");
}

std::vector<Suggestion> suggest(const std::string& typed) {
    const json d = gql::query(
        "search suggestions",
        "query($typed: String!) { searchSuggestions(queryFragment: $typed) { edges { node { text content { "
        "... on SearchSuggestionChannel { id login profileImageURL(width: 50) user { displayName stream { viewersCount game { id displayName } freeformTags { name } } } } "
        "... on SearchSuggestionCategory { boxArtURL(width: 52, height: 72) game { id displayName viewersCount } } } } } } }",
        {{"typed", typed}});
    std::vector<Suggestion> out;
    for (auto& edge : at(at(d, "searchSuggestions"), "edges")) {
        auto& node = at(edge, "node");
        auto& content = at(node, "content");
        Suggestion s;
        s.name = text(node, "text");
        if (auto& game = at(content, "game"); game.is_object()) {
            s.kind = Suggestion::Kind::Category;
            s.id = text(game, "id");
            s.name = text(game, "displayName");
            s.viewers = num(game, "viewersCount", -1);
            // {width}x{height} as in Helix, so any size can be asked for.
            s.imageUrl = anySize(text(content, "boxArtURL"));
        } else if (std::string login = text(content, "login"); !login.empty()) {
            s.kind = Suggestion::Kind::Channel;
            s.id = text(content, "id");
            s.login = login;
            auto& u = at(content, "user");
            if (std::string name = text(u, "displayName"); !name.empty()) s.name = name;
            auto& stream = at(u, "stream");
            std::vector<std::string> tags;
            for (auto& t : at(stream, "freeformTags")) tags.push_back(text(t, "name"));
            if (tag_filter::hides(tags) || tag_filter::hidesCategory(text(at(stream, "game"), "id"))) continue;
            s.viewers = num(stream, "viewersCount", -1);
            s.game = text(at(stream, "game"), "displayName");
            s.imageUrl = text(content, "profileImageURL");
        }
        if (!s.name.empty()) out.push_back(std::move(s));
    }
    return out;
}

bool setFollowing(const std::string& channelId, bool on) {
    // The official API cannot do this at all. `unfollowUser` has no `error` in its answer.
    static const char* const FOLLOW =
        "mutation($input: FollowUserInput!) { followUser(input: $input) { error { code } follow { followedAt user { id } } } }";
    static const char* const UNFOLLOW =
        "mutation($input: UnfollowUserInput!) { unfollowUser(input: $input) { follow { user { id } } } }";
    json input{{"targetID", channelId}};
    if (on) input["disableNotifications"] = false;
    try {
        const json d = gql::change(on ? "follow" : "unfollow", on ? FOLLOW : UNFOLLOW, {{"input", input}});
        const json& result = at(d, on ? "followUser" : "unfollowUser");
        const json& error = at(result, "error");
        bool done = result.is_object() && !error.is_object() && (!on || at(result, "follow").is_object());
        brls::Logger::info("follow: {} {}{}", on ? "follow" : "unfollow", done ? "confirmed" : "refused ",
                           error.is_object() ? text(error, "code") : "");
        return done;
    } catch (const gql::Refused& e) {
        brls::Logger::warning("follow: {} refused: {}", on ? "follow" : "unfollow", e.what());
        return false;
    }
}

}  // namespace twns::twitch::social
