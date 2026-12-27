#pragma once

#include <curl/curl.h>

#include <string>

namespace twns::twitch {

/// Sends all of `data` on a connection opened with CURLOPT_CONNECT_ONLY.
bool sendAll(CURL* curl, const std::string& data);

}  // namespace twns::twitch
