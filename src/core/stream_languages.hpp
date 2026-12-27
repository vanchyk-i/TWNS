#pragma once

#include <string>
#include <vector>

/// The languages a stream can have at Twitch, by Twitch's codes.
namespace twns::stream_languages {

/// The one chosen in the settings; until then that of the interface.
std::string current();
/// All of them, sorted by their names in the language of the interface; «another» comes last.
std::vector<std::string> byName();
std::string name(const std::string& code);
/// The title of a row of such streams: «Українською наживо».
std::string liveTitle(const std::string& code);

}  // namespace twns::stream_languages
