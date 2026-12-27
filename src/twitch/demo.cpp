#include "twitch/demo.hpp"

#include <algorithm>
#include <cstdlib>

namespace twns::twitch::demo {

using json = nlohmann::json;

bool enabled() {
#ifdef __SWITCH__
    return false;
#else
    return std::getenv("TWNS_DEMO") != nullptr;
#endif
}

const char* mockBackground() {
#ifdef __SWITCH__
    return nullptr;
#else
    return std::getenv("TWNS_MOCK_BG");
#endif
}

static json stream(int i) {
    static const char* names[] = {"KyivSpeedrun", "ZhytomyrPlays", "DniproChill", "OdesaRetro", "KharkivFPS",
                                  "LvivGames", "PoltavaArt", "ChernihivMusic"};
    static const char* games[] = {"Celeste", "Dota 2", "Просто спілкування", "Ретро-ігри", "Counter-Strike 2",
                                  "Minecraft", "Творчість", "Музика"};
    static const char* titles[] = {"Спідран Celeste 100% — спроба світового рекорду", "Рейтингові ігри до ранку",
                                   "Вечірні розмови про все", "Проходимо класику 90-х", "Турнір із друзями",
                                   "Будуємо величезне місто з нуля", "Малюємо разом", "Живий звук"};
    int k = i % 8;
    return {{"id", std::to_string(1000 + i)}, {"user_id", std::to_string(i)}, {"user_login", names[k]},
            {"user_name", names[k]}, {"game_id", std::to_string(k)}, {"game_name", games[k]},
            {"title", titles[k]}, {"language", "uk"}, {"thumbnail_url", ""},
            {"viewer_count", 12400 / (i + 1)}, {"tags", {"Українська", "Спідран", "IRL", "Україна"}}};
}

json helix(const std::string& path) {
    json data = json::array();
    if (path.rfind("streams?", 0) == 0) {
        // A list in portions: TWNS_DEMO_STREAMS of them (300), the cursor is the number of the next one.
        const char* set = std::getenv("TWNS_DEMO_STREAMS");
        const int total = set ? std::atoi(set) : 300;
        auto number = [&](const std::string& name, int otherwise) {
            const size_t at = path.find(name);
            return at == std::string::npos ? otherwise : std::atoi(path.c_str() + at + name.size());
        };
        const int begin = number("&after=", 0), end = std::min(total, begin + number("first=", 20));
        for (int i = begin; i < end; i++) data.push_back(stream(i));
        json out = {{"data", data}, {"pagination", json::object()}};
        if (end < total) out["pagination"]["cursor"] = std::to_string(end);
        return out;
    } else if (path.rfind("streams", 0) == 0) {
        for (int i = 0; i < 8; i++) data.push_back(stream(i));
    } else if (path.rfind("games/top", 0) == 0 || path.rfind("search/categories", 0) == 0) {
        const char* g[] = {"Просто спілкування", "Counter-Strike 2", "Minecraft", "Dota 2", "GTA V", "Valorant",
                           "Музика", "Fortnite", "Ретро-ігри", "Celeste", "Шахи", "Творчість", "Спорт", "Кулінарія"};
        for (int i = 0; i < 14; i++) data.push_back({{"id", std::to_string(i)}, {"name", g[i]}, {"box_art_url", ""}});
    } else if (path.rfind("users?id=0", 0) == 0) {
        // Stream cards: every other channel is a partner (verified mark).
        for (int i = 0; i < 8; i++)
            data.push_back({{"id", std::to_string(i)}, {"login", "u"}, {"display_name", "u"},
                            {"profile_image_url", ""}, {"broadcaster_type", i % 2 ? "" : "partner"}});
    } else if (path.rfind("chat/emotes", 0) == 0) {
        // Emote picker: a few channels' emotes plus Twitch's own.
        bool user = path.rfind("chat/emotes/user", 0) == 0;
        for (int i = 0; i < (user ? 60 : 30); i++)
            data.push_back({{"id", std::to_string(i)}, {"name", "demo" + std::to_string(i)},
                            {"owner_id", !user ? "5" : i < 20 ? "0" : std::to_string(40 + i / 15)}});
    } else if (path.rfind("users", 0) == 0) {
        data.push_back({{"id", "5"}, {"login", "lvivgames"}, {"display_name", "LvivGames"},
                        {"description", "Будуємо міста в Minecraft щовечора."}, {"profile_image_url", ""},
                        {"offline_image_url", ""}});
    } else if (path.rfind("channels/followers", 0) == 0) {
        return {{"total", 286000}, {"data", data}};
    } else if (path.rfind("channels/followed", 0) == 0) {
        if (path.find("broadcaster_id") != std::string::npos) data.push_back({{"broadcaster_id", "5"}});
        else
            for (int i = 0; i < 9; i++)
                data.push_back({{"broadcaster_id", std::to_string(50 + i)},
                                {"broadcaster_login", "chan" + std::to_string(i)},
                                {"broadcaster_name", "Канал " + std::to_string(i + 1)}});
    } else if (path.rfind("search/channels", 0) == 0) {
        for (int i = 0; i < 6; i++)
            data.push_back({{"id", std::to_string(i)}, {"broadcaster_login", "lviv" + std::to_string(i)},
                            {"display_name", "Lviv " + std::to_string(i)}, {"game_name", "Minecraft"},
                            {"is_live", i % 2 == 0}, {"thumbnail_url", ""}});
    } else if (path.rfind("videos", 0) == 0 || path.rfind("clips", 0) == 0) {
        const char* t[] = {"Будуємо місто — день 12", "Хардкор: виживання без смертей", "Відповіді на питання",
                           "Перший стрім у новому світі"};
        for (int i = 0; i < 6; i++)
            data.push_back({{"id", std::to_string(i)}, {"user_login", "lvivgames"}, {"user_name", "LvivGames"},
                            {"title", t[i % 4]}, {"thumbnail_url", ""}, {"duration", "3h41m7s"},
                            {"created_at", "2026-12-07T18:00:00Z"}, {"view_count", 1520 * (i + 1)},
                            {"stream_id", i == 0 ? "1000" : ""}});
    }
    return {{"data", data}};
}

}  // namespace twns::twitch::demo
