#include "ui/seventv_cosmetics.hpp"

#include "core/http.hpp"
#include "core/tasks.hpp"
#include "ui/emotes.hpp"

#include <borealis.hpp>
#include <borealis/extern/nlohmann/json.hpp>

#include <algorithm>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace twns::seventv {

namespace {
using nlohmann::json;

constexpr size_t MAX_USERS = 3000;  // chatters remembered; the oldest are dropped past this
constexpr long TIMEOUT_MS = 8000;

struct UserStyle {
    std::string paintId, badgeId;
};

std::mutex mutex;
std::unordered_map<std::string, UserStyle> users;  // by Twitch user id; present = asked
std::deque<std::string> waiting;                    // still to ask 7TV about
std::deque<std::string> order;                      // when each user was added
bool draining = false;
std::unordered_map<std::string, std::unique_ptr<Paint>> paints;  // by 7TV paint id, never removed
std::unordered_map<std::string, std::string> badges;             // by 7TV badge id: picture URL

uint32_t colorOf(const json& v) { return v.is_number() ? (uint32_t)v.get<int64_t>() : 0; }

// Paints and badges this lookup needs and TWNS has not got yet, in one request.
void loadCosmetics(const std::string& paintId, const std::string& badgeId) {
    json list = json::array();
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!paintId.empty() && !paints.count(paintId)) list.push_back(paintId);
        if (!badgeId.empty() && !badges.count(badgeId)) list.push_back(badgeId);
    }
    if (list.empty()) return;
    json body = {{"query",
                  "query($l: [ObjectID!]) { cosmetics(list: $l) { paints { id function color stops { at color } } "
                  "badges { id host { url } } } }"},
                 {"variables", {{"l", list}}}};
    auto r = http::post("https://7tv.io/v3/gql", body.dump(), {"Content-Type: application/json"});
    if (!r.ok()) {
        brls::Logger::warning("7tv cosmetics: HTTP {}", r.status);
        return;
    }
    auto j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || !j["data"].is_object() || !j["data"]["cosmetics"].is_object()) return;
    auto& c = j["data"]["cosmetics"];
    std::lock_guard<std::mutex> lock(mutex);
    if (c["paints"].is_array())
        for (auto& p : c["paints"]) {
            if (!p.is_object() || !p["id"].is_string()) continue;
            auto paint = std::make_unique<Paint>();
            if (p["stops"].is_array())
                for (auto& s : p["stops"])
                    if (s.is_object() && s["at"].is_number()) paint->stops.push_back({s["at"].get<float>(), colorOf(s["color"])});
            // A plain colour, or a picture paint TWNS cannot draw: its colour, if any.
            std::sort(paint->stops.begin(), paint->stops.end());
            if (paint->stops.empty() && p["color"].is_number()) paint->stops.push_back({0.0f, colorOf(p["color"])});
            paints[p["id"].get<std::string>()] = std::move(paint);
        }
    if (c["badges"].is_array())
        for (auto& b : c["badges"])
            if (b.is_object() && b["id"].is_string() && b["host"].is_object() && b["host"]["url"].is_string())
                badges[b["id"].get<std::string>()] = "https:" + b["host"]["url"].get<std::string>() + "/1x.webp";
}

// True when the user has a paint or badge (chat lines then look again).
bool lookUp(const std::string& userId) {
    UserStyle style;
    auto r = http::get("https://7tv.io/v3/users/twitch/" + userId, {}, TIMEOUT_MS);
    if (r.ok()) {
        auto j = json::parse(r.body, nullptr, false);
        if (j.is_object() && j["user"].is_object() && j["user"]["style"].is_object()) {
            auto& s = j["user"]["style"];
            if (s["paint_id"].is_string()) style.paintId = s["paint_id"].get<std::string>();
            if (s["badge_id"].is_string()) style.badgeId = s["badge_id"].get<std::string>();
        }
    }
    if (!style.paintId.empty() || !style.badgeId.empty()) loadCosmetics(style.paintId, style.badgeId);
    std::lock_guard<std::mutex> lock(mutex);
    auto it = users.find(userId);
    if (it != users.end()) it->second = style;
    return !style.paintId.empty() || !style.badgeId.empty();
}

// One request at a time, so a busy chat does not flood 7TV or the console; a few per
// turn, so the shared background workers stay free for pictures.
constexpr int PER_TURN = 6;
void drain() {
    for (int n = 0;; n++) {
        if (n == PER_TURN) {
            runAsync(drain);
            return;
        }
        std::string id;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (waiting.empty()) {
                draining = false;
                return;
            }
            id = waiting.front();
            waiting.pop_front();
        }
        try {
            if (lookUp(id)) emotes::markLookup();
        } catch (const std::exception& e) {
            brls::Logger::warning("7tv cosmetics: {}", e.what());
        }
    }
}

// Under the lock: the user's style, asking 7TV the first time.
const UserStyle* find(const std::string& userId) {
    if (userId.empty()) return nullptr;
    auto it = users.find(userId);
    if (it != users.end()) return &it->second;
    if (users.size() >= MAX_USERS && !order.empty()) {
        users.erase(order.front());
        order.pop_front();
    }
    users[userId];
    order.push_back(userId);
    waiting.push_back(userId);
    if (!draining) {
        draining = true;
        runAsync(drain);
    }
    return nullptr;
}
}  // namespace

const Paint* paint(const std::string& twitchUserId) {
    std::lock_guard<std::mutex> lock(mutex);
    const UserStyle* s = find(twitchUserId);
    if (!s || s->paintId.empty()) return nullptr;
    auto it = paints.find(s->paintId);
    return it == paints.end() || it->second->stops.empty() ? nullptr : it->second.get();
}

std::string badgeUrl(const std::string& twitchUserId) {
    std::lock_guard<std::mutex> lock(mutex);
    const UserStyle* s = find(twitchUserId);
    if (!s || s->badgeId.empty()) return "";
    auto it = badges.find(s->badgeId);
    return it == badges.end() ? "" : it->second;
}

}  // namespace twns::seventv
