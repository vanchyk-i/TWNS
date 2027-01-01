// Twitch's notices in the app's words (twitch/chat_notice.hpp) and who may not write at all
// (twitch/chat_access.hpp). Run in the repository's folder: the texts are looked up too.
// g++ -std=c++17 -I src -I library/borealis/library/include tests/chat_notice_test.cpp -o notice && ./notice
#include "twitch/chat_access.hpp"
#include "twitch/chat_notice.hpp"

#include <borealis/extern/nlohmann/json.hpp>

#include <cstdio>
#include <fstream>

using namespace twns::twitch;

static int failed = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failed += !ok;
}

int main() {
    check(readNotice("msg_slowmode", "You are sending messages too quickly. You will be able to talk again in 27 seconds.").seconds == 27, "slow mode: the seconds left");
    check(readNotice("msg_timedout", "You are timed out for 600 more seconds.").seconds == 600, "timeout: the seconds left");
    check(readNotice("msg_timedout", "You are timed out.").key.empty(), "no number where one is needed: Twitch's own text");
    check(readNotice("brand_new_id", "Something 5").key.empty(), "unknown kind: Twitch's own text");

    for (const char* language : {"uk", "en-US"}) {
        std::ifstream file(std::string("resources/i18n/") + language + "/twns.json");
        const auto texts = nlohmann::json::parse(file).at("notice");
        for (auto& [id, text] : texts.items()) {
            const Notice n = readNotice(id, "in 5 seconds");
            const bool place = text.get<std::string>().find("{}") != std::string::npos;
            check(n.key == "notice/" + id && place == (n.seconds > 0), std::string(language) + ": " + id);
        }
        for (const char* id : {"msg_emoteonly", "msg_subsonly", "msg_slowmode", "msg_r9k", "msg_followersonly", "msg_followersonly_zero", "msg_followersonly_followed",
                               "msg_duplicate", "msg_ratelimit", "msg_rejected", "msg_rejected_mandatory", "msg_bad_characters", "msg_channel_blocked",
                               "msg_channel_suspended", "msg_banned", "msg_timedout", "msg_suspended", "tos_ban", "msg_requires_verified_phone_number",
                               "msg_verified_email", "unrecognized_cmd", "emote_only_on", "emote_only_off", "subs_on", "subs_off", "slow_on", "slow_off",
                               "followers_on", "followers_on_zero", "followers_off", "r9k_on", "r9k_off"})
            check(texts.contains(id), std::string(language) + " has " + id);
    }

    ChatAccess a;
    check(a.barrier({}) == Barrier::None, "nothing known: not stopped");
    a.needsPhone = a.needsEmail = a.known = true;
    check(a.barrier({}) == Barrier::Phone, "both wanted: the phone first");
    a.phoneVerified = true;
    check(a.barrier({}) == Barrier::Email, "then the email");
    a.subscriberExempt = true;
    check(a.barrier({true, false, false}) == Barrier::None, "an exempt subscriber");
    check(a.barrier({false, true, false}) == Barrier::Email, "a VIP is not exempt as a subscriber");
    ChatAccess b;
    b.refusedBanned = b.refusedPhone = true;
    check(b.barrier({}) == Barrier::Banned, "refused: banned");
    ChatAccess unknown = b;
    unknown.update({});
    check(unknown.barrier({}) == Barrier::None, "no answer from Twitch: the next message is sent");
    ChatAccess answer;
    answer.known = true;
    b.update(answer);
    check(b.barrier({}) == Barrier::Phone, "no longer banned, the phone is still not verified");
    answer.phoneVerified = true;
    b.update(answer);
    check(b.barrier({}) == Barrier::None, "verified meanwhile");
    return failed != 0;
}
