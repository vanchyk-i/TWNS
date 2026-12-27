#pragma once

#include <string>
#include <vector>

namespace twns::twitch::playback {

struct Variant {
    std::string name;   // "1080p60 (джерело)", "720p60", "audio_only"
    std::string group;  // "chunked", "720p60", "audio_only"
    int height = 0;       // the smaller side
    bool vertical = false;
    int fps = 0;
    long bandwidth = 0;
    bool source = false;
    bool audioOnly = false;
    std::string url;
    std::string format;  // size and codecs as Twitch gives them, for the log
};

struct Playlist {
    std::vector<Variant> variants;  // best first
    std::string transcode;          // how Twitch makes the qualities (TRANSCODESTACK), for the log
};

// Blocking; throw std::runtime_error on failure.
Playlist live(const std::string& login);
Playlist vod(const std::string& videoId);
Playlist clip(const std::string& slug);

/// Chat badges from Twitch's own (GQL) list, "set/version" -> picture: all global
/// ones (channelId empty) or the channel's. Has badges the public list lacks, such as
/// Recap ones. Blocking; throws on failure.
std::vector<std::pair<std::string, std::string>> badges(const std::string& channelId);

/// Picks a variant for a quality setting: "source", "1080", "720", "480", "360", "160", "audio".
const Variant* pick(const Playlist& playlist, const std::string& quality);

}  // namespace twns::twitch::playback
