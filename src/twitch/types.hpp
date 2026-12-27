#pragma once

#include <string>
#include <vector>

namespace twns::twitch {

struct Stream {
    std::string id;
    std::string userId;
    std::string userLogin;
    std::string userName;
    std::string gameId;
    std::string gameName;
    std::string title;
    std::string language;
    std::string thumbnailUrl;  // contains {width}x{height}
    std::string startedAt;
    std::vector<std::string> tags;
    long viewers = 0;
    std::string profileImageUrl;  // filled separately
    bool partner = false;         // Twitch partner (verified mark); filled with the image
};

struct Game {
    std::string id;
    std::string name;
    std::string boxArtUrl;  // contains {width}x{height}
    long viewers = -1;      // unknown unless computed
};

struct User {
    std::string id;
    std::string login;
    std::string displayName;
    std::string description;
    std::string profileImageUrl;
    std::string offlineImageUrl;
    std::string broadcasterType;
};

struct Channel {
    std::string id;
    std::string login;
    std::string displayName;
    std::string gameName;
    std::string title;
    std::string thumbnailUrl;  // profile picture from search
    bool isLive = false;
};

struct Video {
    std::string id;
    std::string userLogin;
    std::string userName;
    std::string title;
    std::string thumbnailUrl;  // contains %{width}x%{height}
    std::string duration;      // "3h41m7s"
    std::string createdAt;
    std::string streamId;      // archives: the broadcast they record
    long views = 0;
    bool isClip = false;
    std::string clipUrl;       // for clips: page url
};

/// An address of a category's picture in one size only (search gives 52x72) made to fit any size.
std::string anySize(std::string url);
/// Replaces {width}/{height} (and %{width}/%{height}) placeholders in Twitch image URLs.
std::string imageUrl(std::string url, int width, int height);

/// "3h41m7s" -> "3:41:07"
std::string formatDuration(const std::string& twitchDuration);
std::string formatSeconds(double seconds);
/// "2024-01-02T03:04:05.678Z" (or with a "+02:00" offset) -> Unix time with fractions
/// of a second (0 if unreadable).
double parseIsoTime(const std::string& text);

}  // namespace twns::twitch
