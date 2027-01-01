#pragma once

#include <cctype>
#include <cstdlib>
#include <map>
#include <string>

namespace twns::twitch {

/// A NOTICE of Twitch's chat in the app's own words: the key of its text in the translations,
/// empty for a kind not known here, which keeps Twitch's (English) text.
struct Notice {
    std::string key;
    long long seconds = 0;  // what the text tells, when it has a place for a length of time
};

/// `id`: the tag msg-id; the list is at https://dev.twitch.tv/docs/irc/msg-id.
inline Notice readNotice(const std::string& id, const std::string& text) {
    enum Tells { Nothing, Seconds };
    static const std::map<std::string, Tells> KNOWN = {
        {"emote_only_on", Nothing}, {"emote_only_off", Nothing}, {"subs_on", Nothing}, {"subs_off", Nothing},
        {"slow_on", Seconds}, {"slow_off", Nothing}, {"followers_on", Nothing}, {"followers_on_zero", Nothing},
        {"followers_off", Nothing}, {"r9k_on", Nothing}, {"r9k_off", Nothing},
        {"msg_emoteonly", Nothing}, {"msg_subsonly", Nothing}, {"msg_slowmode", Seconds}, {"msg_r9k", Nothing},
        {"msg_followersonly", Nothing}, {"msg_followersonly_zero", Nothing}, {"msg_followersonly_followed", Nothing},
        {"msg_duplicate", Nothing}, {"msg_ratelimit", Nothing}, {"msg_rejected", Nothing}, {"msg_rejected_mandatory", Nothing},
        {"msg_bad_characters", Nothing}, {"msg_channel_blocked", Nothing}, {"msg_channel_suspended", Nothing},
        {"msg_banned", Nothing}, {"msg_timedout", Seconds}, {"msg_suspended", Nothing}, {"tos_ban", Nothing},
        {"msg_requires_verified_phone_number", Nothing}, {"msg_verified_email", Nothing}, {"unrecognized_cmd", Nothing}};
    const auto known = KNOWN.find(id);
    if (known == KNOWN.end()) return {};
    Notice out{"notice/" + id};
    if (known->second == Nothing) return out;
    size_t digit = 0;
    while (digit < text.size() && !std::isdigit((unsigned char)text[digit])) digit++;
    out.seconds = std::atoll(text.c_str() + digit);
    return out.seconds > 0 ? out : Notice{};
}

}  // namespace twns::twitch
