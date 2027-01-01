#pragma once

#include "twitch/social.hpp"

#include <functional>
#include <string>

/// Windows before writing in a channel's chat: its rules, before the first message and again after
/// a week, or what keeps this viewer from writing at all, every time.
namespace twns::chat_rules {

/// They were accepted within the last week.
bool seen(const std::string& channelLogin);
/// `onAccept` runs after «Гаразд, зрозуміло!»; closing the window otherwise does nothing.
void show(const std::string& channelLogin, const twitch::social::Rules& rules, std::function<void()> onAccept);
/// In place of the rules: why this viewer cannot write here and what can be done about it.
void showBarrier(const std::string& channelLogin, const twitch::social::Rules& rules, twitch::Barrier barrier);

}  // namespace twns::chat_rules
