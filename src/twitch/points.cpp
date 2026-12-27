#include "twitch/points.hpp"

#include "core/random.hpp"
#include "twitch/auth.hpp"
#include "twitch/demo.hpp"
#include "twitch/gql.hpp"
#include "twitch/types.hpp"

#include <borealis/core/logger.hpp>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

using json = nlohmann::json;

namespace twns::twitch::points {

using gql::at;
using gql::flag;
using gql::num;
using gql::text;

namespace {

std::string imageOf(const json& j, const char* key) { return text(at(j, key), "url2x"); }

// A limit such as {"isEnabled":true,"maxPerStream":3}: its number, 0 when off.
int setting(const json& j, const char* name, const char* value) {
    auto& s = at(j, name);
    return flag(s, "isEnabled") ? (int)num(s, value) : 0;
}

std::string transactionId() {
    // Never one used before, or Twitch refuses the reward as a repeated one.
    return fmt::format("{:016x}{:016x}", randomBits(), randomBits());
}

// A change («mutation»): `name` with its input type; asks for the error code and `fields`.
// Returns the mutation's own object.
json change(const char* op, const std::string& name, const std::string& type, const json& input, const std::string& fields) {
    return at(gql::query(op, "mutation($input: " + type + "!) { " + name + "(input: $input) { " + fields + " } }", {{"input", input}}),
              name.c_str());
}

// "" when a change went through, otherwise Twitch's error code.
std::string failure(const json& result) {
    if (!result.is_object()) return "FAILED";
    auto& e = at(result, "error");
    if (!e.is_object()) return "";
    std::string code = text(e, "code");
    return code.empty() ? "FAILED" : code;
}

// The rewards Twitch refused because of a limit, each with the stream it was on.
struct Refusals {
    std::mutex mutex;
    std::map<std::string, std::string> streams;  // channel id, its stream when it was last loaded
    std::set<std::pair<std::string, std::string>> rewards;  // reward id, stream id
};
Refusals& refusals() {
    static Refusals r;
    return r;
}

bool isLimit(const std::string& code) { return code.find("MAX_PER") != std::string::npos; }

Reward customReward(const json& r) {
    Reward w;
    w.id = text(r, "id");
    w.title = text(r, "title");
    w.prompt = text(r, "prompt");
    w.color = text(r, "backgroundColor");
    w.image = imageOf(r, "image");
    if (w.image.empty()) w.image = imageOf(r, "defaultImage");
    w.bits = text(r, "pricingType") == "BITS";
    w.cost = (int)num(r, w.bits ? "bitsCost" : "cost");
    w.needsText = flag(r, "isUserInputRequired");
    w.paused = flag(r, "isPaused");
    w.inStock = flag(r, "isInStock", true);
    w.available = !w.paused && w.inStock;
    std::string until = text(r, "cooldownExpiresAt");
    w.cooldownUntil = parseIsoTime(until);
    w.cooldownSeconds = setting(r, "globalCooldownSetting", "globalCooldownSeconds");
    w.maxPerStream = setting(r, "maxPerStreamSetting", "maxPerStream");
    w.maxPerUser = setting(r, "maxPerUserPerStreamSetting", "maxPerUserPerStream");
    w.takenThisStream = (int)num(r, "redemptionsRedeemedCurrentStream");
    // The state Twitch gives, for rewards that can't be taken now.
    if (!w.available || !until.empty())
        brls::Logger::info("points: «{}» paused {}, in stock {}, cooldown {} s until {}, per stream {}, per viewer {}, taken this stream {}",
                           w.title, w.paused, w.inStock, w.cooldownSeconds, until.empty() ? "(none)" : until, w.maxPerStream,
                           w.maxPerUser, num(r, "redemptionsRedeemedCurrentStream", -1));
    return w;
}

// Of Twitch's own rewards only those paid with points that send a text.
bool ownReward(const json& r, Reward& w) {
    std::string type = text(r, "type");
    if (type == "SEND_HIGHLIGHTED_MESSAGE") w.kind = Reward::Kind::Highlight;
    else if (type == "SINGLE_MESSAGE_BYPASS_SUB_MODE") w.kind = Reward::Kind::BypassSubMode;
    else return false;
    if (!flag(r, "isEnabled") || text(r, "pricingType") == "BITS") return false;
    w.id = type;
    w.cost = (int)num(r, "cost");
    if (w.cost <= 0) w.cost = (int)num(r, "defaultCost");  // the channel kept Twitch's price
    w.color = text(r, "backgroundColor");
    if (w.color.empty()) w.color = text(r, "defaultBackgroundColor");
    w.image = imageOf(r, "image");
    if (w.image.empty()) w.image = imageOf(r, "defaultImage");
    w.needsText = true;
    return w.cost > 0;
}

}  // namespace

HighlightPrice highlightPrice(const std::string& login) {
    HighlightPrice out;
    if (demo::enabled()) return {"file:///tmp/points.png", 500};
    const json d = gql::query("highlight price",
                              "query($login: String!) { channel(name: $login) { communityPointsSettings { image { url2x } defaultImage { url2x } "
                              "automaticRewards { type cost defaultCost } } } }",
                              {{"login", login}});
    auto& settings = at(at(d, "channel"), "communityPointsSettings");
    out.icon = imageOf(settings, "image");
    if (out.icon.empty()) out.icon = imageOf(settings, "defaultImage");
    for (auto& r : at(settings, "automaticRewards"))
        if (text(r, "type") == "SEND_HIGHLIGHTED_MESSAGE") {
            out.cost = (int)num(r, "cost");
            if (out.cost <= 0) out.cost = (int)num(r, "defaultCost");
        }
    return out;
}

Channel load(const std::string& login) {
    if (demo::enabled()) {
        Channel c;
        c.id = "5";
        c.points = 12340;
        for (int i = 0; i < 7; i++) {
            Reward r;
            r.id = std::to_string(i);
            r.title = "Нагорода " + std::to_string(i + 1);
            r.cost = 100 * (i + 1);
            c.rewards.push_back(r);
        }
        return c;
    }
    std::string query =
        "query($login: String!) { user(login: $login) { stream { id } } channel(name: $login) { id communityPointsSettings { name image { url2x } "
        "customRewards { id title prompt cost bitsCost pricingType isEnabled isPaused isInStock isUserInputRequired cooldownExpiresAt "
        "globalCooldownSetting { isEnabled globalCooldownSeconds } maxPerStreamSetting { isEnabled maxPerStream } "
        "maxPerUserPerStreamSetting { isEnabled maxPerUserPerStream } redemptionsRedeemedCurrentStream "
        "backgroundColor image { url2x } defaultImage { url2x } } "
        "automaticRewards { type cost defaultCost pricingType isEnabled backgroundColor defaultBackgroundColor image { url2x } defaultImage { url2x } } "
        "earning { watchStreakPoints { streakLength points } } }";
    if (Auth::twitchApp().loggedIn())
        query += " self { communityPoints { balance activeMultipliers { factor } userRedemptions { reward { id } userRedemptionsCurrentStream } } viewerMilestones { id category value shareStatus } }";
    query += " } }";
    const json d = gql::query("load", query, {{"login", login}});
    Channel out;
    auto& c = at(d, "channel");
    if (!c.is_object()) throw std::runtime_error("no channel");
    out.id = text(c, "id");
    auto& settings = at(c, "communityPointsSettings");
    out.pointsName = text(settings, "name");
    out.pointsIcon = imageOf(settings, "image");
    // The bonus for each streak length the channel set (2 to 5 streams).
    for (auto& t : at(at(settings, "earning"), "watchStreakPoints"))
        if (int length = (int)num(t, "streakLength"), bonus = (int)num(t, "points"); length > 0) out.streakTiers.push_back({length, bonus});
    for (auto& r : at(settings, "automaticRewards"))
        if (Reward w; ownReward(r, w)) out.rewards.push_back(w);
    for (auto& r : at(settings, "customRewards"))
        if (flag(r, "isEnabled", true) && !text(r, "id").empty()) out.rewards.push_back(customReward(r));
    auto& self = at(c, "self");
    auto& cp = at(self, "communityPoints");
    out.points = num(cp, "balance", -1);
    // Subscriptions and the like add to the points earned: x1.2 on the web.
    for (auto& m : at(cp, "activeMultipliers"))
        if (auto& factor = at(m, "factor"); factor.is_number()) out.multiplier += factor.get<float>();
    for (auto& mine : at(cp, "userRedemptions"))
        for (auto& w : out.rewards)
            if (w.id == text(at(mine, "reward"), "id")) w.takenByMe = (int)num(mine, "userRedemptionsCurrentStream");
    const std::string stream = text(at(at(d, "user"), "stream"), "id");
    {
        auto& r = refusals();
        std::lock_guard<std::mutex> lock(r.mutex);
        r.streams[out.id] = stream;
        for (auto& w : out.rewards) w.refused = !stream.empty() && r.rewards.count({w.id, stream});
    }
    for (auto& w : out.rewards) w.available = w.available && !w.limitReached();
    for (auto& m : at(self, "viewerMilestones")) {
        if (text(m, "category") != "WATCH_STREAK") continue;
        out.streak = std::atoi(text(m, "value").c_str());
        out.streakId = text(m, "id");
        // Twitch lets the streak be shared only at its milestones. The values
        // of shareStatus are not public: the console log showed "CAN_SHARE" at one; a value with a
        // negation in front never counts.
        std::string st = text(m, "shareStatus");
        bool negated = false;
        for (const char* p : {"NOT", "UN", "NON", "IN", "CANNOT", "CANT", "CAN_NOT"}) negated |= st.rfind(p, 0) == 0;
        out.streakShareable = !negated && (st == "CAN_SHARE" || st.find("SHAREABLE") != std::string::npos);
        out.streakShared = !negated && !out.streakShareable && st.find("SHARED") != std::string::npos;
        brls::Logger::info("points: streak {} share status {}", out.streak, st.empty() ? "(none)" : st);
    }
    nextStreakMilestone(out);
    brls::Logger::info("points: {} rewards, balance {}, streak {} (next {})", out.rewards.size(), out.points, out.streak,
                       out.streakNext);
    return out;
}

// Twitch gives the streak bonus at 2, 3, 4 and 5 streams, then (as its web
// page shows, «67 / 70») at every fifth stream with the last bonus.
void nextStreakMilestone(Channel& c) {
    if (c.streak <= 0) return;
    std::sort(c.streakTiers.begin(), c.streakTiers.end());
    // The bonus of the milestone the streak is on (past the tiers: every 5th).
    c.streakPoints = 0;
    for (auto& [length, points] : c.streakTiers)
        if (length == c.streak) c.streakPoints = points;
    if (!c.streakTiers.empty() && c.streak > c.streakTiers.back().first && c.streak % 5 == 0)
        c.streakPoints = c.streakTiers.back().second;
    for (auto& [length, points] : c.streakTiers)
        if (length > c.streak) {
            c.streakNext = length;
            c.streakNextPoints = points;
            return;
        }
    c.streakNext = (c.streak / 5 + 1) * 5;
    c.streakNextPoints = c.streakTiers.empty() ? 0 : c.streakTiers.back().second;
}

std::string redeem(const std::string& channelId, const Reward& reward, const std::string& message) {
    json input = {{"channelID", channelId}, {"cost", reward.cost}, {"transactionID", transactionId()}};
    std::string code;
    if (reward.kind != Reward::Kind::Custom) {
        input["message"] = message;
        bool highlight = reward.kind == Reward::Kind::Highlight;
        code = failure(highlight ? change("highlight", "sendHighlightedChatMessage", "SendHighlightedChatMessageInput", input, "error { code }")
                                 : change("bypass sub mode", "sendChatMessageThroughSubscriberMode",
                                          "SendChatMessageThroughSubscriberModeInput", input, "error { code }"));
    } else {
        input["rewardID"] = reward.id;
        input["title"] = reward.title;
        input["prompt"] = reward.prompt.empty() ? json() : json(reward.prompt);
        if (!message.empty()) input["textInput"] = message;
        code = failure(change("redeem", "redeemCommunityPointsCustomReward", "RedeemCommunityPointsCustomRewardInput", input,
                              "error { code } redemption { id }"));
    }
    if (isLimit(code)) {
        auto& r = refusals();
        std::lock_guard<std::mutex> lock(r.mutex);
        r.rewards.insert({reward.id, r.streams[channelId]});
    }
    brls::Logger::info("points: reward «{}» {}", reward.kind == Reward::Kind::Custom ? reward.title : reward.id,
                       code.empty() ? "taken" : "refused: " + code);
    return code;
}

std::string shareStreak(const std::string& channelId, const std::string& milestoneId) {
    std::string code = failure(change("share streak", "shareViewerMilestone", "ShareViewerMilestoneInput",
                                      {{"channelID", channelId}, {"milestoneID", milestoneId}}, "error { code }"));
    if (code.empty()) brls::Logger::info("points: watch streak shared");
    return code;
}

Status status(const std::string& login) {
    const json d = gql::query("status",
                              "query($login: String!) { channel(name: $login) { id self { communityPoints { balance availableClaim { id } } } } }",
                              {{"login", login}});
    auto& c = at(d, "channel");
    auto& cp = at(at(c, "self"), "communityPoints");
    Status out;
    out.channelId = text(c, "id");
    out.points = num(cp, "balance", -1);
    out.claimId = text(at(cp, "availableClaim"), "id");
    return out;
}

long long claim(const std::string& channelId, const std::string& claimId) {
    const json r = change("claim", "claimCommunityPoints", "ClaimCommunityPointsInput", {{"channelID", channelId}, {"claimID", claimId}},
                          "currentPoints error { code }");
    if (std::string code = failure(r); !code.empty()) {
        brls::Logger::warning("points: bonus not taken ({})", code);
        return -1;
    }
    long long now = num(r, "currentPoints", -1);
    brls::Logger::info("points: bonus taken, balance {}", now);
    return now;
}

Resub resub(const std::string& login) {
    const json d = gql::query("resub",
                              "query($login: String!) { user(login: $login) { self { resubNotification { id cumulativeTenureMonths "
                              "streakTenureMonths token } } } }",
                              {{"login", login}});
    auto& n = at(at(at(d, "user"), "self"), "resubNotification");
    Resub out;
    out.token = text(n, "token");
    if (out.token.empty()) out.token = text(n, "id");
    out.months = (int)num(n, "cumulativeTenureMonths");
    out.streak = (int)num(n, "streakTenureMonths");
    return out;
}

std::string shareResub(const std::string& login, const std::string& token) {
    const json r = change("share resub", "useChatNotificationToken", "UseChatNotificationTokenInput",
                          {{"channelLogin", login}, {"includeStreak", false}, {"tokenID", token}, {"message", ""}}, "isSuccess");
    if (!flag(r, "isSuccess")) return "FAILED";
    brls::Logger::info("points: subscription shared");
    return "";
}

}  // namespace twns::twitch::points
