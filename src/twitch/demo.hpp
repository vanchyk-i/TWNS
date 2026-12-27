#pragma once

#include <borealis/extern/nlohmann/json.hpp>

#include <string>

namespace twns::twitch::demo {

/// Desktop-only offline mode (TWNS_DEMO=1) used to check screens without a network.
bool enabled();
nlohmann::json helix(const std::string& path);

/// Desktop mockups (TWNS_MOCK_BG=picture.png): the picture stands in for the video, the
/// chat input is shown and playback errors are not. Always null on the Switch.
const char* mockBackground();

}  // namespace twns::twitch::demo
