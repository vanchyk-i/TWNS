#include "twitch/helix.hpp"

#include "core/http.hpp"
#include "core/tag_filter.hpp"
#include "twitch/auth.hpp"
#include "twitch/demo.hpp"

#include <borealis/core/logger.hpp>
#include <borealis/extern/nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <stdexcept>

using json = nlohmann::json;

namespace twns::twitch::helix {

namespace {

json request(const std::string& path) {
    if (demo::enabled()) return demo::helix(path);
    const std::string url = "https://api.twitch.tv/helix/" + path;
    for (int attempt = 0; attempt < 2; attempt++) {
        std::string token = Auth::instance().accessToken();
        if (token.empty()) throw std::runtime_error("not logged in");
        auto r = http::get(url, {"Client-Id: " + std::string(CLIENT_ID), "Authorization: Bearer " + token});
        if (r.status == 401 && attempt == 0 && Auth::instance().refresh()) continue;
        if (!r.ok()) {
            brls::Logger::warning("helix {} -> HTTP {} {}", path, r.status, r.body.substr(0, 200));
            throw std::runtime_error("Twitch API HTTP " + std::to_string(r.status));
        }
        return json::parse(r.body);
    }
    throw std::runtime_error("Twitch API unauthorized");
}

std::string str(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

std::vector<std::string> tagsOf(const json& s) {
    std::vector<std::string> out;
    if (s.contains("tags") && s["tags"].is_array())
        for (auto& t : s["tags"])
            if (t.is_string()) out.push_back(t.get<std::string>());
    return out;
}

Stream parseStream(const json& s) {
    Stream st;
    st.id = str(s, "id");
    st.userId = str(s, "user_id");
    st.userLogin = str(s, "user_login");
    st.userName = str(s, "user_name");
    st.gameId = str(s, "game_id");
    st.gameName = str(s, "game_name");
    st.title = str(s, "title");
    st.language = str(s, "language");
    st.thumbnailUrl = str(s, "thumbnail_url");
    st.startedAt = str(s, "started_at");
    st.viewers = s.value("viewer_count", 0L);
    st.tags = tagsOf(s);
    return st;
}

std::vector<Stream> parseStreams(const json& j) {
    std::vector<Stream> out;
    if (j.contains("data"))
        for (auto& s : j["data"]) out.push_back(parseStream(s));
    return out;
}

// Streams with a tag or a category of the filter. `inCategory`: on the page of a category, opened
// on purpose (found by searching), its own streams stay.
void dropHidden(std::vector<Stream>& streams, bool inCategory = false) {
    const auto hidden = [&](const Stream& s) { return tag_filter::hides(s.tags) || (!inCategory && tag_filter::hidesCategory(s.gameId)); };
    streams.erase(std::remove_if(streams.begin(), streams.end(), hidden), streams.end());
}

std::string me() { return Auth::instance().session().userId; }

// Where the next portion begins; Twitch repeats the cursor when nothing more came.
std::string nextPage(const json& j, const std::string& after) {
    std::string next = j.contains("pagination") ? str(j["pagination"], "cursor") : "";
    return next == after || !j.contains("data") || j["data"].empty() ? "" : next;
}
std::string from(const std::string& after) { return after.empty() ? "" : "&after=" + http::encode(after); }

constexpr int MOST_AT_ONCE = 100;  // Twitch gives no more in one answer

// The next portion of a list. One that fails after others came is empty: those are shown.
json portion(const std::string& path, bool first) {
    try {
        return request(path);
    } catch (const std::exception& e) {
        if (first) throw;
        brls::Logger::warning("helix: the list stops here: {}", e.what());
        return nullptr;
    }
}

}  // namespace

std::vector<Stream> followedStreams() {
    constexpr int PORTIONS = 10;  // a thousand followed channels live at once
    std::vector<Stream> all;
    std::set<std::string> seen;  // the order moves between two portions, so one stream can come twice
    std::string after;
    for (int n = 0; n < PORTIONS; n++) {
        auto j = portion("streams/followed?first=" + std::to_string(MOST_AT_ONCE) + "&user_id=" + me() + from(after), n == 0);
        if (j.is_null()) break;
        for (auto& s : parseStreams(j))
            if (seen.insert(s.userId).second) all.push_back(s);
        after = nextPage(j, after);
        if (after.empty()) break;
    }
    dropHidden(all);
    attachProfileImages(all);
    return all;
}

Found<Stream> topStreams(int count, const std::string& gameId, const std::string& language, const std::string& after) {
    constexpr int PORTIONS = 10;
    std::string query;
    if (!gameId.empty()) query += "&game_id=" + gameId;
    if (!language.empty()) query += "&language=" + language;
    Found<Stream> found;
    found.next = after;
    for (int n = 0; n < PORTIONS; n++) {
        // Few came through the filter: the rest is looked for in bigger portions.
        auto j = portion("streams?first=" + std::to_string(n == 0 ? count : MOST_AT_ONCE) + query + from(found.next), found.list.empty());
        if (j.is_null()) break;  // `next` stays, to go on from there
        auto streams = parseStreams(j);
        dropHidden(streams, !gameId.empty());
        found.list.insert(found.list.end(), streams.begin(), streams.end());
        found.next = nextPage(j, found.next);
        if (found.next.empty() || (int)found.list.size() * 2 >= count) break;
    }
    if (found.list.empty()) found.next.clear();
    attachProfileImages(found.list);
    return found;
}

Found<Game> topGames(int count, const std::string& after) {
    auto j = request("games/top?first=" + std::to_string(count) + from(after));
    Found<Game> found;
    for (auto& g : j["data"])
        if (!tag_filter::hidesCategory(str(g, "id"))) found.list.push_back({str(g, "id"), str(g, "name"), str(g, "box_art_url"), -1});
    found.next = nextPage(j, after);
    return found;
}

std::vector<User> users(const std::vector<std::string>& ids, const std::vector<std::string>& logins) {
    std::vector<User> out;
    std::string query;
    size_t n = 0;
    auto flush = [&]() {
        if (query.empty()) return;
        auto j = request("users?" + query);
        for (auto& u : j["data"]) {
            User user;
            user.id = str(u, "id");
            user.login = str(u, "login");
            user.displayName = str(u, "display_name");
            user.description = str(u, "description");
            user.profileImageUrl = str(u, "profile_image_url");
            user.offlineImageUrl = str(u, "offline_image_url");
            user.broadcasterType = str(u, "broadcaster_type");
            out.push_back(user);
        }
        query.clear();
        n = 0;
    };
    for (auto& id : ids) {
        query += (query.empty() ? "" : "&") + std::string("id=") + id;
        if (++n == 100) flush();
    }
    for (auto& login : logins) {
        query += (query.empty() ? "" : "&") + std::string("login=") + http::encode(login);
        if (++n == 100) flush();
    }
    flush();
    return out;
}

namespace {
void addEmotes(const json& j, EmoteList& out) {
    if (!j.contains("data") || !j["data"].is_array()) return;
    for (auto& e : j["data"]) {
        std::string name = str(e, "name"), id = str(e, "id");
        if (!name.empty() && !id.empty()) out.push_back({name, id});
    }
}
}  // namespace

EmoteList channelEmotes(const std::string& broadcasterId) {
    EmoteList out;
    addEmotes(request("chat/emotes?broadcaster_id=" + broadcasterId), out);
    return out;
}

std::vector<std::pair<std::string, std::string>> chatBadges(const std::string& broadcasterId) {
    std::vector<std::pair<std::string, std::string>> out;
    auto j = request(broadcasterId.empty() ? "chat/badges/global" : "chat/badges?broadcaster_id=" + broadcasterId);
    if (!j.contains("data") || !j["data"].is_array()) return out;
    for (auto& set : j["data"]) {
        std::string setId = str(set, "set_id");
        if (setId.empty() || !set.contains("versions") || !set["versions"].is_array()) continue;
        for (auto& v : set["versions"]) {
            std::string url = str(v, "image_url_2x");
            if (url.empty()) url = str(v, "image_url_1x");
            if (!url.empty()) out.push_back({setId + "/" + str(v, "id"), url});
        }
    }
    return out;
}

std::vector<Cheermote> cheermotes(const std::string& broadcasterId) {
    std::vector<Cheermote> out;
    auto j = request("bits/cheermotes" + (broadcasterId.empty() ? std::string() : "?broadcaster_id=" + broadcasterId));
    if (!j.contains("data") || !j["data"].is_array()) return out;
    for (auto& c : j["data"]) {
        Cheermote m;
        m.prefix = str(c, "prefix");
        if (m.prefix.empty() || !c.contains("tiers") || !c["tiers"].is_array()) continue;
        for (auto& t : c["tiers"]) {
            CheerTier tier;
            tier.minBits = t.value("min_bits", 0);
            tier.color = str(t, "color");
            try {
                tier.url = t["images"]["dark"]["animated"]["2"].get<std::string>();
            } catch (...) {
            }
            if (tier.minBits > 0 && !tier.url.empty()) m.tiers.push_back(tier);
        }
        std::sort(m.tiers.begin(), m.tiers.end(), [](const CheerTier& a, const CheerTier& b) { return a.minBits < b.minBits; });
        if (!m.tiers.empty()) out.push_back(std::move(m));
    }
    return out;
}

std::vector<EmoteGroup> userEmoteGroups() {
    // Grouped by the channel that owns them; Twitch's own (owner "0"/"twitch") last.
    std::map<std::string, EmoteList> byOwner;
    EmoteList global;
    try {
        std::string after;
        int pages = 0;
        do {
            auto j = request("chat/emotes/user?user_id=" + me() + (after.empty() ? "" : "&after=" + after));
            if (j.contains("data") && j["data"].is_array())
                for (auto& e : j["data"]) {
                    std::string name = str(e, "name"), id = str(e, "id"), owner = str(e, "owner_id");
                    if (name.empty() || id.empty()) continue;
                    if (owner.empty() || owner == "0" || owner == "twitch") global.push_back({name, id});
                    else byOwner[owner].push_back({name, id});
                }
            after = j.contains("pagination") ? str(j["pagination"], "cursor") : "";
        } while (!after.empty() && ++pages < 40);
    } catch (const std::exception& e) {
        // Without the scope (logged in before 0.7.0) Twitch refuses: global set only.
        // No connection is another matter: a list cut short must not pass for the whole.
        if (std::string(e.what()).rfind("Twitch API", 0) != 0) throw;
    }
    std::vector<EmoteGroup> out;
    if (!byOwner.empty()) {
        std::vector<std::string> ids;
        for (auto& [owner, list] : byOwner) ids.push_back(owner);
        std::map<std::string, std::string> names;
        try {
            for (auto& u : users(ids)) names[u.id] = u.displayName.empty() ? u.login : u.displayName;
        } catch (...) {
        }
        for (auto& [owner, list] : byOwner) {
            auto it = names.find(owner);
            out.push_back({it != names.end() ? it->second : owner, std::move(list)});
        }
        std::sort(out.begin(), out.end(), [](const EmoteGroup& a, const EmoteGroup& b) {
            std::string x = a.title, y = b.title;
            for (auto& c : x) c = (char)std::tolower((unsigned char)c);
            for (auto& c : y) c = (char)std::tolower((unsigned char)c);
            return x < y;
        });
    }
    if (global.empty() && byOwner.empty()) addEmotes(request("chat/emotes/global"), global);
    if (!global.empty()) out.push_back({"", std::move(global)});
    return out;
}

void attachProfileImages(std::vector<Stream>& streams) {
    std::vector<std::string> ids;
    for (auto& s : streams) ids.push_back(s.userId);
    if (ids.empty()) return;
    try {
        std::map<std::string, User> byId;
        for (auto& u : users(ids)) byId[u.id] = u;
        for (auto& s : streams) {
            auto u = byId.find(s.userId);
            if (u == byId.end()) continue;
            s.profileImageUrl = u->second.profileImageUrl;
            s.partner = u->second.broadcasterType == "partner";
        }
    } catch (...) {
    }
}

Found<Channel> followedChannels(int count, const std::string& after) {
    auto j = request("channels/followed?first=" + std::to_string(count) + "&user_id=" + me() + from(after));
    Found<Channel> found;
    auto& out = found.list;
    std::vector<std::string> ids;
    for (auto& c : j["data"]) {
        Channel ch;
        ch.id = str(c, "broadcaster_id");
        ch.login = str(c, "broadcaster_login");
        ch.displayName = str(c, "broadcaster_name");
        out.push_back(ch);
        ids.push_back(ch.id);
    }
    if (!ids.empty()) {
        auto list = users(ids);
        for (auto& ch : out)
            for (auto& u : list)
                if (u.id == ch.id) ch.thumbnailUrl = u.profileImageUrl;
    }
    found.next = nextPage(j, after);
    return found;
}

namespace {
std::string searchPath(const char* what, const std::string& query, int count, const std::string& after) {
    return std::string("search/") + what + "?first=" + std::to_string(count) + "&query=" + http::encode(query) + from(after);
}
}  // namespace

Found<Channel> searchChannels(const std::string& query, int count, const std::string& after) {
    constexpr int PORTIONS = 10;  // at most, when the filter hides most of what comes
    Found<Channel> found;
    found.next = after;
    for (int n = 0; n < PORTIONS; n++) {
        auto j = request(searchPath("channels", query, count, found.next));
        for (auto& c : j["data"]) {
            Channel ch;
            ch.id = str(c, "id");
            ch.login = str(c, "broadcaster_login");
            ch.displayName = str(c, "display_name");
            ch.gameName = str(c, "game_name");
            ch.title = str(c, "title");
            ch.thumbnailUrl = str(c, "thumbnail_url");
            ch.isLive = c.value("is_live", false);
            if (ch.isLive && (tag_filter::hides(tagsOf(c)) || tag_filter::hidesCategory(str(c, "game_id")))) continue;
            found.list.push_back(ch);
        }
        found.next = nextPage(j, found.next);
        if (found.next.empty() || (int)found.list.size() * 2 >= count) break;
    }
    if (found.list.empty()) found.next.clear();
    return found;
}

Found<Game> searchCategories(const std::string& query, int count, const std::string& after) {
    auto j = request(searchPath("categories", query, count, after));
    Found<Game> found;
    for (auto& g : j["data"]) found.list.push_back({str(g, "id"), str(g, "name"), anySize(str(g, "box_art_url")), -1});
    found.next = nextPage(j, after);
    return found;
}

Found<Video> videos(const std::string& userId, int count, const std::string& after) {
    auto j = request("videos?type=archive&first=" + std::to_string(count) + "&user_id=" + userId + from(after));
    Found<Video> found;
    for (auto& v : j["data"]) {
        Video video;
        video.id = str(v, "id");
        video.userLogin = str(v, "user_login");
        video.userName = str(v, "user_name");
        video.title = str(v, "title");
        video.thumbnailUrl = str(v, "thumbnail_url");
        video.duration = str(v, "duration");
        video.createdAt = str(v, "created_at");
        video.streamId = str(v, "stream_id");
        video.views = v.value("view_count", 0L);
        found.list.push_back(video);
    }
    found.next = nextPage(j, after);
    return found;
}

Found<Video> clips(const std::string& broadcasterId, int count, const std::string& after) {
    auto j = request("clips?first=" + std::to_string(count) + "&broadcaster_id=" + broadcasterId + from(after));
    Found<Video> found;
    for (auto& v : j["data"]) {
        Video video;
        video.id = str(v, "id");
        video.userName = str(v, "broadcaster_name");
        video.title = str(v, "title");
        video.thumbnailUrl = str(v, "thumbnail_url");
        double seconds = v.value("duration", 0.0);
        video.duration = std::to_string(static_cast<long>(seconds)) + "s";
        video.createdAt = str(v, "created_at");
        video.views = v.value("view_count", 0L);
        video.isClip = true;
        video.clipUrl = str(v, "url");
        found.list.push_back(video);
    }
    found.next = nextPage(j, after);
    return found;
}

long followerCount(const std::string& broadcasterId) {
    auto j = request("channels/followers?first=1&broadcaster_id=" + broadcasterId);
    return j.value("total", 0L);
}

bool isFollowing(const std::string& broadcasterId) {
    auto j = request("channels/followed?user_id=" + me() + "&broadcaster_id=" + broadcasterId);
    return j.contains("data") && !j["data"].empty();
}

std::vector<Stream> streamsByUser(const std::vector<std::string>& userIds) {
    if (userIds.empty()) return {};
    std::string path = "streams?first=100";
    for (auto& id : userIds) path += "&user_id=" + id;
    return parseStreams(request(path));
}

std::vector<Stream> streamsByLogin(const std::vector<std::string>& logins) {
    if (logins.empty()) return {};
    std::string path = "streams?first=100";
    for (auto& l : logins) path += "&user_login=" + l;
    auto list = parseStreams(request(path));
    dropHidden(list);
    attachProfileImages(list);
    return list;
}

}  // namespace twns::twitch::helix
