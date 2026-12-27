#pragma once

#include <borealis/extern/nlohmann/json.hpp>

#include <cstdlib>
#include <optional>
#include <string>

namespace twns::twitch {

/// The streamer being watched takes the viewers to another channel. Twitch tells it
/// about once a second while the raid gathers, then several times that it starts.
struct Raid {
    enum class Step { Gathering, Start, Cancelled };
    Step step = Step::Gathering;
    std::string id;
    // Of the channel raided; the last three may be empty (0) when it is not live yet.
    std::string login, name, image, title, category;
    long viewers = 0;
};

/// An event of the topic `raid.<channel id>`; nothing for other events, or for a raid that
/// `channelId` does not make itself.
inline std::optional<Raid> parseRaid(const nlohmann::json& event, const std::string& channelId) {
    auto text = [](const nlohmann::json& from, const char* key) {
        auto it = from.find(key);
        return it != from.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (!event.is_object()) return {};
    auto body = event.find("raid");
    if (body == event.end() || !body->is_object()) return {};
    const std::string type = text(event, "type");
    Raid raid;
    if (type.rfind("raid_update", 0) == 0) raid.step = Raid::Step::Gathering;
    else if (type.rfind("raid_go", 0) == 0) raid.step = Raid::Step::Start;
    else if (type.rfind("raid_cancel", 0) == 0) raid.step = Raid::Step::Cancelled;
    else return {};
    const std::string source = text(*body, "source_id");
    raid.id = text(*body, "id");
    raid.login = text(*body, "target_login");
    raid.name = text(*body, "target_display_name");
    raid.image = text(*body, "target_profile_image");
    raid.title = text(*body, "target_stream_name");
    raid.category = text(*body, "target_stream_category");
    // Twitch writes this number as text.
    if (auto count = body->find("target_viewer_count"); count != body->end())
        raid.viewers = count->is_number() ? count->get<long>() : std::strtol(text(*body, "target_viewer_count").c_str(), nullptr, 10);
    if (raid.name.empty()) raid.name = raid.login;
    // Twitch gives the 70 px picture; the player shows it bigger.
    if (auto size = raid.image.find("-70x70."); size != std::string::npos) raid.image.replace(size, 7, "-300x300.");
    if (raid.id.empty() || raid.login.empty() || (!source.empty() && source != channelId)) return {};
    return raid;
}

}  // namespace twns::twitch
