#pragma once

#include "twitch/chat.hpp"
#include "ui/image_loader.hpp"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace twns {

/// The emotes one can write in a channel: the channel's own, the viewer's Twitch emotes
/// by the channels they belong to, 7TV and emoji. Main thread.
class EmoteCatalog {
public:
    struct Emote {
        std::string name;
        std::string url;
        std::string id;  // Twitch's id ("" for 7TV and emoji)
    };
    struct Group {
        std::string title;  // "" = the list's only group
        std::vector<Emote> emotes;
    };
    enum class Source { Channel, Twitch, SevenTv, Emoji };

    explicit EmoteCatalog(std::string channelId);

    /// Loads the Twitch lists that are still empty: those saved on the card at once, fresh
    /// ones when they arrive (`onChanged`). A failed request is repeated a few times by itself.
    void load();
    std::function<void(Source)> onChanged;

    std::vector<Group> groups(Source source) const;
    /// The emote with this exact name (null: none). With `anyCase` also one that differs
    /// only in capitals.
    const Emote* find(const std::string& name, bool anyCase = false) const;
    /// Emotes for a name being typed: those that begin with it first, then those that
    /// contain it.
    std::vector<Emote> similar(const std::string& typed, size_t count) const;
    /// Where the viewer's Twitch emotes are in a message of theirs: Twitch does not send
    /// one's own messages back.
    std::vector<twitch::ChatEmote> places(const std::string& text) const;

private:
    void request(int list);
    void index();

    std::string channelId;
    std::vector<Group> lists[2];  // Channel, Twitch
    bool loading[2] = {false, false};
    bool fresh[2] = {false, false};
    int failures[2] = {0, 0};  // requests in a row without an answer
    std::unordered_map<std::string, const Emote*> byName;  // both lists
    mutable Emote lastFound;  // what find() returned from outside the lists
    AliveToken alive = makeAlive();
};

}  // namespace twns
