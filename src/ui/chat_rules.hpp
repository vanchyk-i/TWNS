#pragma once

#include "twitch/social.hpp"

#include <functional>
#include <string>

/// A channel's chat rules, shown before the first message, and again after a week.
namespace twns::chat_rules {

/// They were accepted within the last week.
bool seen(const std::string& channelLogin);
/// `onAccept` runs after «Гаразд, зрозуміло!»; closing the window otherwise does nothing.
void show(const std::string& channelLogin, const twitch::social::Rules& rules, std::function<void()> onAccept);

}  // namespace twns::chat_rules
