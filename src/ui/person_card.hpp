#pragma once

#include "twitch/chat.hpp"

#include <string>
#include <vector>

/// Who a chatter is and what they wrote here.
namespace twns::person_card {

struct Request {
    std::string login;
    std::string channelId, channelLogin;
    std::vector<twitch::ChatMessage> messages;  // theirs already in the chat, oldest first
    double searchedTo = 0;     // the chat has been looked through back to then (Unix seconds)
    bool canLoadOlder = false;
};
void show(Request request);

}  // namespace twns::person_card
