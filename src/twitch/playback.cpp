#include "twitch/playback.hpp"

#include "core/http.hpp"
#include "core/random.hpp"

#include <borealis/core/logger.hpp>
#include <borealis/extern/nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <sstream>
#include <stdexcept>

using json = nlohmann::json;

namespace twns::twitch::playback {

namespace {

// Persisted GraphQL queries: Twitch accepts these (by hash) from third-party players,
// while free-form query text is rejected with HTTP 400.
const char* GQL_CLIENT_ID = "kd1unb4b3q4t58fwlpcbzcbnm76a8fp";
const char* PLAYBACK_TOKEN_HASH = "ed230aa1e33e07eebb8928504583da78a5173989fadfb1ac94be06a04f3cdbe9";
const char* CLIP_TOKEN_HASH = "36b89d2507fce29e5ca551df756d27c1cfe079e2609642b4390aa4c35796eb11";

json gql(const std::string& operation, const char* hash, const json& variables) {
    json body = json::array({{{"operationName", operation},
                              {"variables", variables},
                              {"extensions", {{"persistedQuery", {{"version", 1}, {"sha256Hash", hash}}}}}}});
    auto r = http::post("https://gql.twitch.tv/gql", body.dump(),
                        {"Client-ID: " + std::string(GQL_CLIENT_ID), "Content-Type: application/json",
                         "Accept: application/json", "Origin: https://www.twitch.tv", "Referer: https://www.twitch.tv/"});
    if (!r.ok()) {
        brls::Logger::warning("GQL {} -> HTTP {} {}", operation, r.status, r.body.substr(0, 300));
        throw std::runtime_error("GQL HTTP " + std::to_string(r.status));
    }
    auto j = json::parse(r.body);
    if (j.is_array() && !j.empty()) j = j[0];
    if (j.contains("errors") && j["errors"].is_array() && !j["errors"].empty()) {
        std::string message = j["errors"][0].value("message", "error");
        brls::Logger::warning("GQL {} error: {}", operation, message);
        throw std::runtime_error("GQL: " + message);
    }
    return j;
}

// A query by its text (Twitch takes it for public data, e.g. badges).
json gqlText(const std::string& query) {
    json body = {{"query", query}};
    auto r = http::post("https://gql.twitch.tv/gql", body.dump(),
                        {"Client-ID: " + std::string(GQL_CLIENT_ID), "Content-Type: application/json",
                         "Accept: application/json"});
    if (!r.ok()) throw std::runtime_error("GQL HTTP " + std::to_string(r.status));
    return json::parse(r.body);
}
}  // namespace

std::vector<std::pair<std::string, std::string>> badges(const std::string& channelId) {
    std::string query = channelId.empty()
                            ? "{ badges { setID version imageURL(size: DOUBLE) } }"
                            : "{ user(id: \"" + channelId + "\") { broadcastBadges { setID version imageURL(size: DOUBLE) } } }";
    auto j = gqlText(query);
    std::vector<std::pair<std::string, std::string>> out;
    const json* list = nullptr;
    if (j.contains("data") && j["data"].is_object()) {
        auto& d = j["data"];
        if (channelId.empty() && d.contains("badges")) list = &d["badges"];
        else if (d.contains("user") && d["user"].is_object() && d["user"].contains("broadcastBadges")) list = &d["user"]["broadcastBadges"];
    }
    if (list && list->is_array())
        for (auto& b : *list) {
            if (!b.is_object() || !b["setID"].is_string() || !b["version"].is_string() || !b["imageURL"].is_string()) continue;
            out.push_back({b["setID"].get<std::string>() + "/" + b["version"].get<std::string>(), b["imageURL"].get<std::string>()});
        }
    return out;
}

namespace {

std::pair<std::string, std::string> token(bool live, const std::string& id) {
    json variables = {{"isLive", live}, {"login", live ? id : ""},      {"isVod", !live},
                      {"vodID", live ? "" : id}, {"playerType", "embed"}, {"platform", "site"}};
    auto j = gql("PlaybackAccessToken", PLAYBACK_TOKEN_HASH, variables);
    const char* field = live ? "streamPlaybackAccessToken" : "videoPlaybackAccessToken";
    if (!j.contains("data") || !j["data"].contains(field) || j["data"][field].is_null())
        throw std::runtime_error("offline");
    auto& t = j["data"][field];
    return {t.value("value", ""), t.value("signature", "")};
}

http::Response usher(const std::string& url) {
    return http::get(url, {"Referer: https://player.twitch.tv", "Origin: https://player.twitch.tv",
                           "Accept: application/vnd.apple.mpegurl, application/x-mpegURL, */*"});
}

std::string randomNumber() { return std::to_string(randomBits() % 9999999); }

std::string attribute(const std::string& line, const std::string& key) {
    auto pos = line.find(key + "=");
    if (pos == std::string::npos) return "";
    pos += key.size() + 1;
    if (pos < line.size() && line[pos] == '"') {
        auto end = line.find('"', pos + 1);
        return line.substr(pos + 1, end - pos - 1);
    }
    auto end = line.find(',', pos);
    return line.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
}

Playlist parseMaster(const std::string& text) {
    Playlist playlist;
    std::istringstream in(text);
    std::string line, media, stream;
    std::map<std::string, std::string> names;  // group -> NAME
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("#EXT-X-MEDIA:", 0) == 0) {
            names[attribute(line, "GROUP-ID")] = attribute(line, "NAME");
        } else if (line.rfind("#EXT-X-TWITCH-INFO:", 0) == 0) {
            playlist.transcode = attribute(line, "TRANSCODESTACK");
        } else if (line.rfind("#EXT-X-STREAM-INF:", 0) == 0) {
            stream = line;
        } else if (!line.empty() && line[0] != '#' && !stream.empty()) {
            Variant v;
            v.url = line;
            v.group = attribute(stream, "VIDEO");
            v.name = names.count(v.group) ? names[v.group] : v.group;
            v.bandwidth = std::atol(attribute(stream, "BANDWIDTH").c_str());
            std::string res = attribute(stream, "RESOLUTION");
            auto x = res.find('x');
            if (x != std::string::npos) {
                int across = std::atoi(res.c_str()), down = std::atoi(res.c_str() + x + 1);
                // The smaller side: a vertical 720x1280 stream is 720p too.
                v.height = std::min(across, down);
                v.vertical = down > across;
            }
            v.fps = static_cast<int>(std::atof(attribute(stream, "FRAME-RATE").c_str()) + 0.5);
            v.source = v.group == "chunked" || v.name.find("source") != std::string::npos;
            v.audioOnly = v.group == "audio_only" || res.empty();
            std::string codecs = attribute(stream, "CODECS");
            v.format = res + " " + codecs;
            // The Switch hardware decoder only handles H.264: skip HEVC/AV1 renditions.
            bool h264 = codecs.empty() || codecs.find("avc1") != std::string::npos || v.audioOnly;
            if (h264) playlist.variants.push_back(v);
            stream.clear();
        }
    }
    // The vertical version for phones only when there is no other.
    auto& all = playlist.variants;
    if (std::any_of(all.begin(), all.end(), [](const Variant& v) { return !v.audioOnly && !v.vertical; }))
        all.erase(std::remove_if(all.begin(), all.end(), [](const Variant& v) { return v.vertical; }), all.end());
    std::stable_sort(playlist.variants.begin(), playlist.variants.end(), [](const Variant& a, const Variant& b) {
        if (a.audioOnly != b.audioOnly) return !a.audioOnly;
        if (a.height != b.height) return a.height > b.height;
        return a.fps > b.fps;
    });
    if (playlist.variants.empty()) throw std::runtime_error("no playable variants");
    return playlist;
}

}  // namespace

Playlist live(const std::string& login) {
    auto [value, sig] = token(true, login);
    std::string url = "https://usher.ttvnw.net/api/channel/hls/" + login + ".m3u8?" +
                      http::form({{"player", "twitchweb"},
                                  {"token", value},
                                  {"sig", sig},
                                  {"allow_audio_only", "true"},
                                  {"allow_source", "true"},
                                  {"type", "any"},
                                  {"fast_bread", "true"},
                                  {"playlist_include_framerate", "true"},
                                  {"p", randomNumber()}});
    auto r = usher(url);
    if (r.status == 404) throw std::runtime_error("offline");
    if (!r.ok()) {
        brls::Logger::warning("usher live -> HTTP {} {}", r.status, r.body.substr(0, 200));
        throw std::runtime_error("usher HTTP " + std::to_string(r.status));
    }
    return parseMaster(r.body);
}

Playlist vod(const std::string& videoId) {
    auto [value, sig] = token(false, videoId);
    std::string url = "https://usher.ttvnw.net/vod/" + videoId + ".m3u8?" +
                      http::form({{"player", "twitchweb"},
                                  {"nauth", value},
                                  {"nauthsig", sig},
                                  {"allow_audio_only", "true"},
                                  {"allow_source", "true"},
                                  {"playlist_include_framerate", "true"},
                                  {"p", randomNumber()}});
    auto r = usher(url);
    if (!r.ok()) {
        brls::Logger::warning("usher vod -> HTTP {} {}", r.status, r.body.substr(0, 200));
        throw std::runtime_error("usher HTTP " + std::to_string(r.status));
    }
    return parseMaster(r.body);
}

Playlist clip(const std::string& slug) {
    auto j = gql("VideoAccessToken_Clip", CLIP_TOKEN_HASH, {{"slug", slug}});
    if (!j.contains("data") || j["data"]["clip"].is_null()) throw std::runtime_error("clip not found");
    auto& c = j["data"]["clip"];
    std::string sig = c["playbackAccessToken"].value("signature", "");
    std::string value = c["playbackAccessToken"].value("value", "");
    Playlist playlist;
    for (auto& q : c["videoQualities"]) {
        Variant v;
        v.height = std::atoi(q.value("quality", "0").c_str());
        double fps = q["frameRate"].is_number() ? q["frameRate"].get<double>() : 30.0;
        v.fps = static_cast<int>(fps + 0.5);
        v.name = std::to_string(v.height) + "p" + (v.fps > 30 ? std::to_string(v.fps) : "");
        v.group = v.name;
        v.url = q.value("sourceURL", "") + "?" + http::form({{"sig", sig}, {"token", value}});
        playlist.variants.push_back(v);
    }
    if (playlist.variants.empty()) throw std::runtime_error("no clip qualities");
    std::sort(playlist.variants.begin(), playlist.variants.end(),
              [](const Variant& a, const Variant& b) { return a.height > b.height; });
    playlist.variants.front().source = true;
    return playlist;
}

const Variant* pick(const Playlist& playlist, const std::string& quality) {
    if (playlist.variants.empty()) return nullptr;
    // A quality chosen in the player ("720p60"): the same one when the list has it.
    for (auto& v : playlist.variants)
        if (!v.audioOnly && v.name == quality) return &v;
    if (quality == "audio") {
        for (auto& v : playlist.variants)
            if (v.audioOnly) return &v;
    }
    int limit = std::atoi(quality.c_str());
    if (quality == "source" || limit <= 0) return &playlist.variants.front();
    for (auto& v : playlist.variants)
        if (!v.audioOnly && v.height <= limit) return &v;
    return &playlist.variants.front();
}

}  // namespace twns::twitch::playback
