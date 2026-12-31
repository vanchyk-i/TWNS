#include "ui/emote_catalog.hpp"

#include "core/disk_cache.hpp"
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "twitch/helix.hpp"
#include "ui/emotes.hpp"
#include "ui/fetch.hpp"

#include <algorithm>
#include <unordered_set>

namespace twns {

namespace {

constexpr int CHANNEL = 0, TWITCH = 1;
constexpr int MAX_FAILURES = 5, RETRY_MS = 3000;

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}

// Those people write in chats: feelings, gestures, hearts and the like, not all of Unicode.
const char* const EMOJI[] = {
            "😀", "😃", "😄", "😁", "😆", "😅", "🤣", "😂", "🙂", "🙃", "🫠", "😉", "😊", "😇", "🥰", "😍", "🤩", "😘", "😗",
            "☺️", "😚", "😙", "🥲", "😋", "😛", "😜", "🤪", "😝", "🤑", "🤗", "🤭", "🫢", "🫣", "🤫", "🤔", "🫡", "🤐", "🤨",
            "😐", "😑", "😶", "🫥", "😶‍🌫️", "😏", "😒", "🙄", "😬", "😮‍💨", "🤥", "🫨", "😌", "😔", "😪", "🤤", "😴", "🤢",
            "🤮", "🥵", "🥶", "🥴", "😵", "😵‍💫", "🤯", "🤠", "🥳", "🥸", "😎", "🤓", "🧐", "😕", "🫤", "😟", "🙁", "☹️", "😮",
            "😯", "😲", "😳", "🥺", "🥹", "😦", "😧", "😨", "😰", "😥", "😢", "😭", "😱", "😖", "😣", "😞", "😓", "😩", "😫",
            "🥱", "😤", "😡", "😠", "🤬", "😈", "👿", "💀", "☠️", "💩", "🤡", "👹", "👺", "👻", "👽", "👾", "🤖",
            "😺", "😸", "😹", "😻", "😼", "😽", "🙀", "😿", "😾", "🙈", "🙉", "🙊",
            "👍", "👎", "👊", "✊", "🤛", "🤜", "👏", "🙌", "🫶", "👐", "🤲", "🤝", "🙏", "👋", "🤚", "✋", "🖖", "👌", "🤌",
            "🤏", "✌️", "🤞", "🫰", "🤟", "🤘", "🤙", "👈", "👉", "👆", "👇", "☝️", "🫵", "🖕", "✍️", "💪", "👀", "👁️", "👅",
            "👄", "🫦", "🧠",
            "🤦", "🤦‍♂️", "🤦‍♀️", "🤷", "🤷‍♂️", "🤷‍♀️", "🙋", "🙅", "🙆", "🙇", "💁", "🧑‍💻", "🏃", "💃", "🕺", "🧘",
            "❤️", "🧡", "💛", "💚", "💙", "🩵", "💜", "🖤", "🩶", "🤍", "🤎", "🩷", "💔", "❤️‍🔥", "❤️‍🩹", "❣️", "💕", "💞",
            "💓", "💗", "💖", "💘", "💝", "💋",
            "🔥", "✨", "⭐", "🌟", "💫", "⚡", "💥", "💯", "💢", "💦", "💨", "💤", "💬", "❗", "❓", "‼️", "⁉️", "✅", "❌",
            "⛔", "🚫", "⚠️", "🆘", "🆒", "🔴", "🟢",
            "🎉", "🎊", "🎁", "🎂", "🎈", "🏆", "🥇", "🥈", "🥉", "👑", "💎", "💰", "💸", "🚀", "💣", "🎮", "🕹️", "🎲", "🎯",
            "🎵", "🎶", "🎤", "🎧", "🎸", "📢", "🍿", "🍕", "🍔", "🍪", "☕", "🍺", "🍻", "🥂", "🍷",
            "🐶", "🐱", "🐭", "🐰", "🦊", "🐻", "🐼", "🐸", "🐷", "🐵", "🐔", "🦄", "🐍", "🐢", "🦖", "🐝", "🐐", "🐳", "🌹",
            "🌸", "🌈", "☀️", "🌙", "❄️", "🍀", "🍑", "🍆", "🇺🇦",
};

const std::vector<EmoteCatalog::Emote>& emoji() {
    static const std::vector<EmoteCatalog::Emote> list = [] {
        std::vector<EmoteCatalog::Emote> out;
        for (const char* e : EMOJI) {
            std::string url;
            emotes::emojiAt(e, 0, url);
            out.push_back({e, url, "", true});
        }
        return out;
    }();
    return list;
}

// The favourites in the order they were added, each by its key.
std::vector<std::string>& favourites() {
    static auto list = Settings::instance().get<std::vector<std::string>>(key::EMOTE_FAVOURITES, {});
    return list;
}

// The same, to look one up for every cell drawn.
std::unordered_set<std::string>& favouriteSet() {
    static std::unordered_set<std::string> set(favourites().begin(), favourites().end());
    return set;
}

// 7TV by address: another channel may have another picture under the same name.
std::string keyOf(const EmoteCatalog::Emote& e) { return e.emoji ? "emoji:" + e.name : !e.id.empty() ? "twitch:" + e.id : "7tv:" + e.url; }

// A list on the card: "#\t<title>" begins a group, then a "<name>\t<Twitch id>" line each.
std::vector<EmoteCatalog::Group> fromText(const std::string& text) {
    std::vector<EmoteCatalog::Group> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = std::min(text.find('\n', pos), text.size());
        size_t tab = text.find('\t', pos);
        if (tab < end) {
            std::string first = text.substr(pos, tab - pos), second = text.substr(tab + 1, end - tab - 1);
            if (first == "#") {
                out.push_back({second, {}});
            } else {
                if (out.empty()) out.emplace_back();
                out.back().emotes.push_back({first, emotes::twitchUrl(second), second});
            }
        }
        pos = end + 1;
    }
    return out;
}

std::string toText(const std::vector<EmoteCatalog::Group>& groups) {
    std::string out;
    for (auto& g : groups) {
        out += "#\t" + g.title + "\n";
        for (auto& e : g.emotes) out += e.name + "\t" + e.id + "\n";
    }
    return out;
}

}  // namespace

EmoteCatalog::EmoteCatalog(std::string channel) : channelId(std::move(channel)) {}

void EmoteCatalog::load() {
    failures[CHANNEL] = failures[TWITCH] = 0;
    request(CHANNEL);
    request(TWITCH);
}

void EmoteCatalog::request(int list) {
    if (loading[list] || fresh[list] || (list == CHANNEL && channelId.empty())) return;
    loading[list] = true;
    std::string id = channelId, cacheName = list == CHANNEL ? "twitch-" + id + ".txt" : "twitch-groups.txt";
    if (lists[list].empty()) {
        lists[list] = fromText(disk_cache::text(cacheName));
        index();
    }
    using Groups = std::vector<twitch::helix::EmoteGroup>;
    fetch<Groups>(
        alive,
        [list, id]() {
            return list == TWITCH ? twitch::helix::userEmoteGroups() : Groups{{"", twitch::helix::channelEmotes(id)}};
        },
        [this, list, cacheName](const Groups& groups, const std::string& error) {
            loading[list] = false;
            if (!error.empty()) {
                // No connection: the saved list stays, asked for again later.
                if (++failures[list] >= MAX_FAILURES) return;
                brls::delay(failures[list] * RETRY_MS, [this, list, weak = std::weak_ptr<bool>(alive)]() {
                    if (weak.lock()) request(list);
                });
                return;
            }
            failures[list] = 0;
            size_t total = 0;
            for (auto& g : groups) total += g.emotes.size();
            brls::Logger::info("emotes: {} {} Twitch emotes in {} groups", total, list == CHANNEL ? "channel" : "user/global", groups.size());
            fresh[list] = true;
            if (total == 0) return;
            lists[list].clear();
            for (auto& g : groups) {
                Group group{g.title.empty() && list == TWITCH ? tr("keyboard/emotes_global") : g.title, {}};
                for (auto& [name, emoteId] : g.emotes) group.emotes.push_back({name, emotes::twitchUrl(emoteId), emoteId});
                lists[list].push_back(std::move(group));
            }
            index();
            runAsync([cacheName, text = toText(lists[list])]() { disk_cache::saveText(cacheName, text); });
            if (onChanged) onChanged(list == CHANNEL ? Source::Channel : Source::Twitch);
        });
}

void EmoteCatalog::index() {
    byName.clear();
    for (auto& list : lists)
        for (auto& group : list)
            for (auto& e : group.emotes) byName[e.name] = &e;
}

std::vector<EmoteCatalog::Group> EmoteCatalog::groups(Source source) const {
    switch (source) {
        case Source::Channel: return lists[CHANNEL];
        case Source::Twitch: return lists[TWITCH];
        case Source::Emoji: return {{"", emoji()}};
        case Source::Favourites: {
            std::unordered_map<std::string, Emote> here;
            for (auto from : {Source::Channel, Source::Twitch, Source::SevenTv, Source::Emoji})
                for (auto& group : groups(from))
                    for (auto& e : group.emotes)
                        if (isFavourite(e)) here.emplace(keyOf(e), e);
            Group chosen;
            for (auto& k : favourites())
                if (auto it = here.find(k); it != here.end()) chosen.emotes.push_back(it->second);
            return {chosen};
        }
        case Source::SevenTv: break;
    }
    std::vector<Group> out;
    for (auto& set : emotes::sets7tv()) {
        Group group{set.title.empty() ? tr("keyboard/emotes_7tv_channel") : set.title, {}};
        for (auto& [name, url] : set.emotes) group.emotes.push_back({name, url, ""});
        out.push_back(std::move(group));
    }
    return out;
}

bool EmoteCatalog::hasFavourites() { return !favourites().empty(); }

bool EmoteCatalog::isFavourite(const Emote& emote) { return favouriteSet().count(keyOf(emote)) > 0; }

void EmoteCatalog::toggleFavourite(const Emote& emote) {
    const std::string k = keyOf(emote);
    auto& list = favourites();
    if (favouriteSet().erase(k)) {
        list.erase(std::remove(list.begin(), list.end(), k), list.end());
    } else {
        favouriteSet().insert(k);
        list.push_back(k);
    }
    Settings::instance().set<std::vector<std::string>>(key::EMOTE_FAVOURITES, list);
}

const EmoteCatalog::Emote* EmoteCatalog::find(const std::string& name, bool anyCase) const {
    if (auto it = byName.find(name); it != byName.end()) return it->second;
    if (std::string url = emotes::find7tv(name); !url.empty()) {
        lastFound = {name, url, ""};
        return &lastFound;
    }
    if (!anyCase) return nullptr;
    auto similarOnes = similar(name, 1);
    if (similarOnes.empty() || lower(similarOnes[0].name) != lower(name)) return nullptr;
    lastFound = similarOnes[0];
    return &lastFound;
}

std::vector<EmoteCatalog::Emote> EmoteCatalog::similar(const std::string& typed, size_t count) const {
    std::string wanted = lower(typed);
    struct Found {
        int rank;
        Emote emote;
    };
    std::vector<Found> found;
    std::unordered_map<std::string, bool> seen;
    for (auto source : {Source::Channel, Source::SevenTv, Source::Twitch})
        for (auto& group : groups(source))
            for (auto& e : group.emotes) {
                std::string name = lower(e.name);
                size_t where = name.find(wanted);
                if (where == std::string::npos || !seen.emplace(e.name, true).second) continue;
                found.push_back({name == wanted ? 0 : where == 0 ? 1 : 2, e});
            }
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.emote.name.size() < b.emote.name.size();
    });
    std::vector<Emote> out;
    for (size_t i = 0; i < found.size() && i < count; i++) out.push_back(std::move(found[i].emote));
    return out;
}

std::vector<twitch::ChatEmote> EmoteCatalog::places(const std::string& text) const {
    std::vector<twitch::ChatEmote> out;
    std::unordered_map<std::string, std::string> usable;
    for (auto& group : lists[TWITCH])
        for (auto& e : group.emotes) usable[e.name] = e.id;
    size_t codePoint = 0, wordAt = 0;
    std::string word;
    for (size_t i = 0; i <= text.size(); i++) {
        bool end = i == text.size() || text[i] == ' ';
        if (!end) {
            if (word.empty()) wordAt = codePoint;
            word += text[i];
        } else if (auto it = usable.find(word); it != usable.end()) {
            out.push_back({it->second, wordAt, codePoint - 1});
        }
        if (end) word.clear();
        if (i < text.size() && (text[i] & 0xC0) != 0x80) codePoint++;
    }
    return out;
}

}  // namespace twns
