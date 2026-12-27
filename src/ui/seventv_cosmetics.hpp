#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/// 7TV's look for a chatter, as its web extension shows it: a colour gradient
/// ("paint") on the nick and a 7TV badge. Looked up once per chatter in the background
/// (one request at a time); emotes::lookupsVersion() grows when one arrives.
namespace twns::seventv {

struct Paint {
    std::vector<std::pair<float, uint32_t>> stops;  // position 0..1, colour 0xRRGGBBAA
};

/// The chatter's paint, or nullptr (none, or not known yet: the lookup starts). Main
/// thread. The pointer stays valid while TWNS runs.
const Paint* paint(const std::string& twitchUserId);
/// The chatter's 7TV badge picture, or "" (none, or not known yet).
std::string badgeUrl(const std::string& twitchUserId);

}  // namespace twns::seventv
