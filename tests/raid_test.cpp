// The events of a raid (twitch/raid.hpp): recorded from Twitch on 23.12, names changed.
// g++ -std=c++17 -I src -I library/borealis/library/include tests/raid_test.cpp -o raid && ./raid
#include "twitch/raid.hpp"

#include <cstdio>

using twns::twitch::parseRaid;
using twns::twitch::Raid;

static int failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

static nlohmann::json event(const char* type) {
    return {{"type", type},
            {"raid", {{"id", "5b2e"}, {"source_id", "15"}, {"target_id", "11"}, {"target_login", "steez"}, {"target_display_name", "Steez"},
                      {"target_profile_image", "https://static-cdn.jtvnw.net/jtv_user_pictures/a-profile_image-70x70.png"},
                      {"target_viewer_count", "83"}, {"target_stream_name", "top 100"}, {"target_stream_category", "Deadlock"}, {"viewer_count", 374}, {"force_raid_now_seconds", 90}}}};
}

int main() {
    auto raid = parseRaid(event("raid_update_v2"), "15");
    check(raid && raid->step == Raid::Step::Gathering && raid->id == "5b2e" && raid->login == "steez" && raid->name == "Steez", "a raid that gathers");
    check(raid && raid->image == "https://static-cdn.jtvnw.net/jtv_user_pictures/a-profile_image-300x300.png", "the bigger picture");
    check(raid && raid->title == "top 100" && raid->category == "Deadlock" && raid->viewers == 83, "what is on there");
    raid = parseRaid(event("raid_go_v2"), "15");
    check(raid && raid->step == Raid::Step::Start, "it starts");
    raid = parseRaid(event("raid_cancel_v2"), "15");
    check(raid && raid->step == Raid::Step::Cancelled, "it is cancelled");
    check(!parseRaid(event("raid_update_v2"), "11"), "a raid coming to this channel is not followed");
    check(!parseRaid(event("reward-redeemed"), "15"), "another event");
    auto odd = event("raid_go_v2");
    odd["raid"]["target_login"] = nullptr;
    check(!parseRaid(odd, "15"), "no channel to go to");
    check(!parseRaid({{"type", "raid_go_v2"}}, "15") && !parseRaid(nlohmann::json::array(), "15"), "nonsense");
    return failed;
}
