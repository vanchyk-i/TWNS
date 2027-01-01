#include "twitch/chat.hpp"

#include "core/http.hpp"
#include "core/i18n.hpp"
#include "twitch/auth.hpp"
#include "twitch/chat_notice.hpp"
#include "twitch/demo.hpp"
#include "twitch/send_all.hpp"

#include <borealis/core/logger.hpp>
#include <curl/curl.h>
#include <strings.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <functional>
#include <sstream>
#include <vector>

namespace twns::twitch {

namespace {
// The login as a word of its own (with or without @), any letter case.
bool mentions(const std::string& text, const std::string& login) {
    auto lower = [](std::string v) {
        for (auto& c : v) c = (char)std::tolower((unsigned char)c);
        return v;
    };
    std::string t = lower(text), l = lower(login);
    auto wordChar = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
    for (size_t at = t.find(l); at != std::string::npos; at = t.find(l, at + 1)) {
        bool before = at == 0 || !wordChar(t[at - 1]);
        bool after = at + l.size() >= t.size() || !wordChar(t[at + l.size()]);
        if (before && after) return true;
    }
    return false;
}

std::string unescapeTag(const std::string& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            char n = v[++i];
            if (n == 's') out += ' ';
            else if (n == ':') out += ';';
            else if (n == 'n') out += '\n';
            else if (n == 'r') {}
            else out += n;
        } else {
            out += v[i];
        }
    }
    return out;
}

// Calls `part` for each piece of `list` between the separators.
template <typename F>
void split(const std::string& list, char separator, F part) {
    for (size_t at = 0; at < list.size();) {
        size_t end = std::min(list.find(separator, at), list.size());
        if (end > at) part(list.substr(at, end - at));
        at = end + 1;
    }
}

// "6-10" -> 6, 10 (code points, the last one included).
bool readRange(const std::string& range, size_t& start, size_t& end) {
    size_t dash = range.find('-');
    if (dash == std::string::npos) return false;
    start = (size_t)std::atol(range.c_str());
    end = (size_t)std::atol(range.c_str() + dash + 1);
    return end >= start;
}

// badges=broadcaster/1,subscriber/12
std::vector<std::string> readBadges(const std::string& tag) {
    std::vector<std::string> out;
    split(tag, ',', [&](const std::string& badge) { out.push_back(badge); });
    return out;
}

// emotes=25:0-4,12-16/1902:6-10
std::vector<ChatEmote> readEmotes(const std::string& tag) {
    std::vector<ChatEmote> out;
    split(tag, '/', [&](const std::string& group) {
        size_t colon = group.find(':');
        if (colon == std::string::npos) return;
        std::string id = group.substr(0, colon);
        split(group.substr(colon + 1), ',', [&](const std::string& range) {
            ChatEmote e{id};
            if (readRange(range, e.start, e.end)) out.push_back(e);
        });
    });
    return out;
}

// Gifs=0-22|YnGAt5S2TYrqXhUJlb|https://media4.giphy.com/… (the console's log,
// 20.12); several are taken to be separated like emotes. Only the id is used.
std::vector<ChatGif> readGifs(const std::string& tag) {
    std::vector<ChatGif> out;
    size_t bar = tag.find('|'), end = bar == std::string::npos ? bar : tag.find('|', bar + 1);
    ChatGif g;
    if (bar == std::string::npos || !readRange(tag, g.start, g.end)) return out;
    g.id = tag.substr(bar + 1, end == std::string::npos ? end : end - bar - 1);
    bool clean = !g.id.empty();
    for (char c : g.id) clean &= std::isalnum((unsigned char)c) != 0;
    if (clean) out.push_back(g);
    return out;
}

// Twitch's notices (USERNOTICE) told in the interface language, like the web chat, from the
// notice's own values. A kind not known here keeps Twitch's own text (system-msg).
std::string eventText(const std::function<std::string(const std::string&)>& tag) {
    std::string name = tag("display-name");
    if (name.empty()) name = tag("login");
    std::string id = tag("msg-id");
    auto param = [&](const char* k) { return tag(std::string("msg-param-") + k); };
    std::string plan = param("sub-plan");
    std::string tier = plan.size() == 4 && plan[0] >= '1' && plan[0] <= '3' ? plan.substr(0, 1) : "";
    std::string sub = plan == "Prime" ? tr("event/sub_prime") : tier.empty() ? tr("event/sub_plain") : tr("event/sub_tier", tier);
    if (id == "sub") return tr("event/sub", name, sub);
    if (id == "resub") {
        std::string months = param("cumulative-months");
        std::string text = tr("event/resub", name, sub);
        if (!months.empty() && months != "0") text += tr("event/months", months);
        std::string streak = param("streak-months");
        if (param("should-share-streak") == "1" && !streak.empty() && streak != "0") text += tr("event/streak", streak);
        return text;
    }
    if (id == "subgift") {
        std::string to = param("recipient-display-name");
        if (to.empty()) to = param("recipient-user-name");
        return tr("event/gift", name, to, sub);
    }
    if (id == "submysterygift")
        return tier.empty() ? tr("event/gifts", name, param("mass-gift-count")) : tr("event/gifts_tier", name, tier, param("mass-gift-count"));
    if (id == "giftpaidupgrade") return tr("event/gift_kept_from", name, param("sender-name"));
    if (id == "anongiftpaidupgrade") return tr("event/gift_kept", name);
    if (id == "primepaidupgrade") return tr("event/prime_paid", name);
    if (id == "communitypayforward" || id == "standardpayforward") return tr("event/gift_forward", name);
    if (id == "raid") return tr("event/raid", param("displayName"), param("viewerCount"));
    if (id == "unraid") return tr("event/unraid");
    if (id == "announcement") return tr("event/announcement", name);
    if (id == "bitsbadgetier") return tr("event/bits_badge", name, param("threshold"));
    if (id == "viewermilestone" && param("category") == "watch-streak") {
        std::string text = tr("event/watch_streak", name, param("value"));
        std::string reward = param("copoReward");
        if (!reward.empty() && reward != "0") text += tr("event/watch_points", reward);
        return text;
    }
    std::string sys = tag("system-msg");
    return sys.empty() ? "" : "ℹ️ " + sys;
}

}  // namespace

bool sendAll(CURL* curl, const std::string& data) {
    size_t sent = 0;
    int spins = 0;
    while (sent < data.size()) {
        size_t n = 0;
        CURLcode rc = curl_easy_send(curl, data.data() + sent, data.size() - sent, &n);
        if (rc == CURLE_AGAIN) {
            if (++spins > 200) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        if (rc != CURLE_OK) return false;
        sent += n;
    }
    return true;
}

ChatClient::ChatClient() = default;

ChatClient::~ChatClient() { stop(); }

void ChatClient::start(const std::string& channelLogin, MessageCallback onMessage, RaidCallback onRaid) {
    stop();
    channel = channelLogin;
    callback = std::move(onMessage);
    raidCallback = std::move(onRaid);
    running = true;
    finished = false;
    worker = std::thread([this]() {
        run();
        // stopLater() checks this to know the thread can be joined at once.
        std::lock_guard<std::mutex> lock(lifeMutex);
        finished = true;
    });
}

void ChatClient::stop() {
    running = false;
    if (worker.joinable()) worker.join();
    authenticated = false;
}

namespace {
// Clients whose chat thread is still finishing. std::thread::detach is not available
// on the console (it throws "Function not implemented" and the app stopped, 0.7.14),
// and joining would hold the screen while the thread waits on the network: they wait
// here and are joined once done (later calls, which run often, sweep the list).
std::mutex graveMutex;
std::vector<std::shared_ptr<ChatClient>> graveyard;
}  // namespace

bool ChatClient::isFinished() {
    std::lock_guard<std::mutex> lock(lifeMutex);
    return finished;
}

void ChatClient::stopLater(std::shared_ptr<ChatClient> self) {
    std::vector<std::shared_ptr<ChatClient>> done;
    {
        std::lock_guard<std::mutex> lock(graveMutex);
        for (auto it = graveyard.begin(); it != graveyard.end();) {
            if ((*it)->isFinished()) {
                done.push_back(std::move(*it));
                it = graveyard.erase(it);
            } else {
                ++it;
            }
        }
        if (self) {
            self->running = false;
            self->authenticated = false;
            if (self->worker.joinable() && !self->isFinished()) graveyard.push_back(self);
        }
    }
    // Finished threads: join returns at once, then the clients go.
    for (auto& c : done)
        if (c->worker.joinable()) c->worker.join();
    if (self && self->worker.joinable() && self->isFinished()) self->worker.join();
}

bool ChatClient::send(const std::string& text, const ChatMessage* answers, std::vector<ChatEmote> emotes) {
    if (!authenticated || text.empty()) return false;
    // A message id holds only letters, digits and dashes: anything else is dropped.
    std::string parent;
    if (answers)
        for (char c : answers->id)
            if (std::isalnum((unsigned char)c) || c == '-') parent += c;
    // Twitch does not echo our own messages: show it locally.
    ChatMessage own;
    {
        std::lock_guard<std::mutex> lock(outMutex);
        std::string tags = parent.empty() ? "" : "@reply-parent-msg-id=" + parent + " ";
        outbox.push_back(tags + "PRIVMSG #" + channel + " :" + text + "\r\n");
        own.badges = ownBadges;
        own.color = ownColor;
        own.userId = ownId;
    }
    own.user = ownName;
    own.login = ownLogin;
    own.text = text;
    own.emotes = std::move(emotes);
    own.time = (double)std::time(nullptr);
    // My own reply shows what it answers, like everyone else's.
    if (!parent.empty()) {
        own.replyUser = answers->user;
        own.replyText = answers->text;
        own.threadId = answers->threadId.empty() ? answers->id : answers->threadId;
    }
    if (callback) callback(own);
    return true;
}

void ChatClient::run() {
    if (demo::enabled()) {
        // Offline test feed: short and long (wrapping) messages, with emoji.
        const char* texts[] = {"привіт усім 👋", "шуба за 2.6 ляма", "Купа синтетичних курток краща, ніж одна шуба, яку треба доглядати 😂🔥",
                               "Kappa GG KEKW", "MYplay — магазин для дорослих дітей 🎁 Обирай свої бажанки зі знижкою 10% на неакційні товари"};
        const char* users[] = {"bodlan7", "masterYodlya", "Radius_UA", "kvaiko", "StreamElements"};
        ChatMessage hello;
        hello.kind = ChatMessage::Kind::System;
        hello.text = "connected";
        if (callback) callback(hello);
        // TWNS_DEMO_IRC: lines as Twitch sends them (modes, notices), one under the other.
        if (const char* raw = std::getenv("TWNS_DEMO_IRC")) {
            std::stringstream given(raw);
            for (std::string line; std::getline(given, line);) handleLine(line);
        }
        for (int i = 0; running; i++) {
            ChatMessage m;
            m.user = users[i % 5];
            m.login = users[i % 5];
            m.id = m.threadId = "demo" + std::to_string(i);
            m.text = texts[(i * 3) % 5];
            if (m.text.rfind("Kappa", 0) == 0) m.emotes.push_back({"25", 0, 4});
            if (i % 4 == 0) m.text += " Pog Pog";
            // A first message (also as a reply), a highlighted one, Twitch's own line with words.
            if (i % 9 == 3 || i % 9 == 7) m.first = true;
            if (i % 9 == 5) m.highlighted = true;
            if (i % 9 == 1 || i % 9 == 7) {
                m.replyUser = "kvaiko";
                m.replyText = i % 2 ? "Kappa GG KEKW 😂 це так" : "Kappa та довга відповідь, яка не вміщується в один рядок чату KEKW 🔥 і біжить";
            }
            if (i % 9 == 8) {
                m.kind = ChatMessage::Kind::Event;
                m.event = tr("event/resub", m.user, tr("event/sub_prime"));
                m.text = "Kappa дякую за стрими KEKW 🔥";
                m.emotes = {{"25", 0, 4}};
            }
            if (callback) callback(m);
            if (i == 12 || i == 16) {
                ChatMessage gone;
                gone.kind = ChatMessage::Kind::Removed;
                gone.login = "Radius_UA";
                if (i == 12) gone.id = "demo11";
                else gone.muteSeconds = 600;
                if (callback) callback(gone);
            }
            // TWNS_DEMO_RAID=1: a raid from the 4th to the 20th second.
            static const bool raids = std::getenv("TWNS_DEMO_RAID");
            if (raids && raidCallback && i >= 20 && i % 5 == 0)
                raidCallback({i < 100 ? Raid::Step::Gathering : Raid::Step::Start, "demo", "steez", "Steez", "", "Проходимо все", "Minecraft", 374});
            for (int k = 0; k < 2 && running; k++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return;
    }
    int backoff = 1;
    while (running) {
        CURL* curl = curl_easy_init();
        curl_easy_setopt(curl, CURLOPT_URL, "https://irc.chat.twitch.tv:6697");
        curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 1L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#ifdef __SWITCH__
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
#endif
        CURLcode connectRc = CURLE_OK;
        {
            http::InFlight request("https://irc.chat.twitch.tv:6697");
            connectRc = curl_easy_perform(curl);
            request.ended(curl, connectRc);
        }
        if (connectRc != CURLE_OK) {
            brls::Logger::warning("chat: connect failed: {}", curl_easy_strerror(connectRc));
            curl_easy_cleanup(curl);
            for (int i = 0; i < backoff * 10 && running; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            backoff = std::min(backoff * 2, 30);
            continue;
        }

        std::string token = Auth::instance().accessToken();
        auto session = Auth::instance().session();
        std::string hello = "CAP REQ :twitch.tv/tags twitch.tv/commands\r\n";
        if (!token.empty()) {
            hello += "PASS oauth:" + token + "\r\n";
            hello += "NICK " + session.login + "\r\n";
            ownLogin = session.login;
            ownName = session.displayName;
            std::lock_guard<std::mutex> lock(outMutex);
            ownId = session.userId;
        } else {
            hello += "NICK justinfan" + std::to_string(10000 + (std::rand() % 80000)) + "\r\n";
        }
        hello += "JOIN #" + channel + "\r\n";
        bool alive = sendAll(curl, hello);
        brls::Logger::info("chat: connected to #{} ({})", channel, token.empty() ? "read-only" : "can write");
        authenticated = alive && !token.empty();
        backoff = 1;
        reconnectRequested = false;
        receivedBytes = 0;
        loggedLines = 0;

        std::string buffer;
        char chunk[4096];
        auto lastActivity = std::chrono::steady_clock::now();
        bool pinged = false;
        while (running && alive && !reconnectRequested) {
            // Outgoing
            std::deque<std::string> pending;
            {
                std::lock_guard<std::mutex> lock(outMutex);
                pending.swap(outbox);
            }
            for (auto& line : pending)
                if (!sendAll(curl, line)) alive = false;

            hermesPoll();
            size_t n = 0;
            CURLcode rc = curl_easy_recv(curl, chunk, sizeof(chunk), &n);
            if (rc == CURLE_AGAIN) {
                auto idle = std::chrono::steady_clock::now() - lastActivity;
                if (idle > std::chrono::seconds(240) && !pinged) {
                    pinged = sendAll(curl, "PING :tmi.twitch.tv\r\n");
                } else if (idle > std::chrono::seconds(300)) {
                    alive = false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
                continue;
            }
            if (rc != CURLE_OK || n == 0) {
                brls::Logger::warning("chat: receive stopped: {}", rc == CURLE_OK ? "closed by server" : curl_easy_strerror(rc));
                alive = false;
                break;
            }
            if (receivedBytes == 0) brls::Logger::info("chat: first data from server ({} bytes)", n);
            receivedBytes += n;
            lastActivity = std::chrono::steady_clock::now();
            pinged = false;
            buffer.append(chunk, n);
            size_t pos;
            while ((pos = buffer.find("\r\n")) != std::string::npos) {
                std::string line = buffer.substr(0, pos);
                buffer.erase(0, pos + 2);
                if (line.rfind("PING", 0) == 0) {
                    sendAll(curl, "PONG" + line.substr(4) + "\r\n");
                    continue;
                }
                handleLine(line);
            }
        }
        curl_easy_cleanup(curl);
        hermesClose();
        authenticated = false;
        if (running) brls::Logger::warning("chat: disconnected, reconnecting");
        if (running) std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }
}

std::string ChatModes::caption() const {
    std::string out;
    auto line = [&out](const std::string& text) { out += (out.empty() ? "" : "\n") + text; };
    if (subscribers) line(tr("player/chat_subs_only"));
    if (emotes) line(tr("player/chat_emotes_only"));
    if (followers >= 0) line(followers ? tr("player/chat_followers_for", lengthText(followers * 60LL)) : tr("player/chat_followers_only"));
    if (unique) line(tr("player/chat_unique"));
    if (slow > 0) line(tr("player/chat_slow", lengthText(slow)));
    return out;
}

Standing ChatClient::standing() const {
    std::lock_guard<std::mutex> lock(outMutex);
    return me;
}

ChatModes ChatClient::modes() const {
    std::lock_guard<std::mutex> lock(outMutex);
    if (me.free()) return {};
    ChatModes mine = roomModes;
    if (me.subscriber) {
        mine.subscribers = false;
        mine.followers = -1;
    }
    return mine;
}

void ChatClient::setModes(const ChatModes& all, const Standing& mine) {
    const ChatModes before = modes();
    {
        std::lock_guard<std::mutex> lock(outMutex);
        roomModes = all;
        me = mine;
    }
    const ChatModes now = modes();
    if (now == before) return;
    brls::Logger::info("chat: modes for me: subscribers {}, emotes {}, unique {}, followers {} min, slow {} s", now.subscribers, now.emotes, now.unique,
                       now.followers, now.slow);
    ChatMessage m;
    m.kind = ChatMessage::Kind::Modes;
    if (callback) callback(m);
}

void ChatClient::handleLine(const std::string& raw) {
    std::string line = raw;
    std::vector<std::pair<std::string, std::string>> tags;
    if (!line.empty() && line[0] == '@') {
        auto space = line.find(' ');
        std::string tagText = line.substr(1, space - 1);
        line = line.substr(space + 1);
        size_t start = 0;
        while (start <= tagText.size()) {
            auto end = tagText.find(';', start);
            std::string item = tagText.substr(start, end == std::string::npos ? std::string::npos : end - start);
            auto eq = item.find('=');
            if (eq != std::string::npos) tags.emplace_back(item.substr(0, eq), unescapeTag(item.substr(eq + 1)));
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    auto tag = [&](const std::string& k) -> std::string {
        for (auto& [key, value] : tags)
            if (key == k) return value;
        return "";
    };

    std::string prefix;
    if (!line.empty() && line[0] == ':') {
        auto space = line.find(' ');
        prefix = line.substr(1, space - 1);
        line = line.substr(space + 1);
    }
    auto space = line.find(' ');
    std::string command = line.substr(0, space);
    std::string rest = space == std::string::npos ? "" : line.substr(space + 1);
    std::string trailing;
    auto colon = rest.find(" :");
    if (colon != std::string::npos) trailing = rest.substr(colon + 2);
    else if (!rest.empty() && rest[0] == ':') trailing = rest.substr(1);

    if (command != "PRIVMSG" && loggedLines < 12) {
        loggedLines++;
        brls::Logger::info("chat <- {} {}", command, trailing.substr(0, 120));
    }

    if (command == "001") {
        ChatMessage m;
        m.kind = ChatMessage::Kind::System;
        m.text = "connected";
        if (callback) callback(m);
    } else if (command == "ROOMSTATE") {
        std::string room = tag("room-id");
        if (!room.empty() && room != roomId) {
            roomId = room;
            ChatMessage m;
            m.kind = ChatMessage::Kind::Room;
            m.id = room;
            if (callback) callback(m);
        }
        // Sent whole on joining, then only what changed.
        ChatModes all;
        Standing mine;
        {
            std::lock_guard<std::mutex> lock(outMutex);
            all = roomModes;
            mine = me;
        }
        if (std::string v = tag("subs-only"); !v.empty()) all.subscribers = v == "1";
        if (std::string v = tag("emote-only"); !v.empty()) all.emotes = v == "1";
        if (std::string v = tag("r9k"); !v.empty()) all.unique = v == "1";
        if (std::string v = tag("followers-only"); !v.empty()) all.followers = std::atoi(v.c_str());
        if (std::string v = tag("slow"); !v.empty()) all.slow = std::atoi(v.c_str());
        setModes(all, mine);
    } else if (command == "USERSTATE" || command == "GLOBALUSERSTATE") {
        // GLOBALUSERSTATE (on login) has only the badges worn everywhere.
        auto badges = readBadges(tag("badges"));
        auto worn = [&badges](std::initializer_list<const char*> sets) {
            return std::any_of(badges.begin(), badges.end(), [&](const std::string& b) {
                return std::any_of(sets.begin(), sets.end(), [&](const char* set) { return b.rfind(set, 0) == 0; });
            });
        };
        Standing mine;
        mine.subscriber = tag("subscriber") == "1" || worn({"subscriber/", "founder/"});
        mine.vip = tag("vip") == "1" || worn({"vip/"});
        mine.moderator = tag("mod") == "1" || !tag("user-type").empty() || worn({"moderator/", "lead_moderator/", "broadcaster/", "staff/"});
        ChatModes all;
        {
            std::lock_guard<std::mutex> lock(outMutex);
            ownBadges = badges;
            ownColor = tag("color");
            all = roomModes;
        }
        if (command == "USERSTATE") setModes(all, mine);
    } else if (command == "RECONNECT") {
        reconnectRequested = true;
    } else if (command == "PRIVMSG" || command == "USERNOTICE") {
        ChatMessage m;
        if (command == "USERNOTICE") {
            m.kind = ChatMessage::Kind::Event;
            m.event = eventText(tag);
            // A kind not known here with no text of Twitch's own: the viewer's words still show.
            if (m.event.empty() && !trailing.empty()) m.event = "ℹ️ " + (tag("display-name").empty() ? tag("login") : tag("display-name"));
            // Every notice that came, and whether it is shown.
            brls::Logger::info("chat: event {} ({})", tag("msg-id"), m.event.empty() ? "not shown" : "shown");
            if (m.event.empty()) return;
        }
        m.id = tag("id");
        m.login = command == "USERNOTICE" ? tag("login") : prefix.substr(0, prefix.find('!'));
        m.user = tag("display-name");
        if (m.user.empty()) m.user = m.login;
        m.userId = tag("user-id");
        m.color = tag("color");
        m.cheer = !tag("bits").empty();
        m.first = command == "PRIVMSG" && tag("first-msg") == "1";
        m.highlighted = command == "PRIVMSG" && tag("msg-id") == "highlighted-message";
        m.text = trailing;
        m.badges = readBadges(tag("badges"));
        m.emotes = readEmotes(tag("emotes"));
        m.gifs = readGifs(tag("gifs"));
        if (std::string sent = tag("tmi-sent-ts"); !sent.empty()) m.time = std::atof(sent.c_str()) / 1000;
        const std::string actionStart = "\x01" "ACTION ";
        if (m.text.rfind(actionStart, 0) == 0) {
            m.action = true;
            m.text = m.text.substr(actionStart.size());
            if (!m.text.empty() && m.text.back() == '\x01') m.text.pop_back();
        }
        // A reply. Twitch starts its text with "@nick ": the marker above says it.
        m.replyUser = tag("reply-parent-display-name");
        if (!m.replyUser.empty()) {
            m.replyText = tag("reply-parent-msg-body");
            m.threadId = tag("reply-thread-parent-msg-id");
            std::string at = "@" + tag("reply-parent-user-login") + " ";
            if (m.text.size() > at.size() && strncasecmp(m.text.c_str(), at.c_str(), at.size()) == 0 && m.emotes.empty() && m.gifs.empty())
                m.text = m.text.substr(at.size());
        }
        m.forMe = !ownLogin.empty() && m.login != ownLogin &&
                  (tag("reply-parent-user-login") == ownLogin || mentions(m.text, ownLogin));
        if (callback) callback(m);
    } else if (command == "CLEARMSG" || command == "CLEARCHAT") {
        ChatMessage m;
        m.kind = ChatMessage::Kind::Removed;
        if (command == "CLEARMSG") {
            m.id = tag("target-msg-id");
            m.login = tag("login");
            m.text = trailing;  // my own messages have no id here
            if (m.id.empty()) return;  // nothing says which one
        } else if (!trailing.empty()) {
            m.login = trailing;
            m.userId = tag("target-user-id");
            const std::string seconds = tag("ban-duration");
            m.muteSeconds = seconds.empty() ? ChatMessage::BANNED : std::atoll(seconds.c_str());
        }
        if (callback) callback(m);
    } else if (command == "NOTICE") {
        ChatMessage m;
        m.kind = ChatMessage::Kind::System;
        m.notice = tag("msg-id");
        const Notice known = readNotice(m.notice, trailing);
        m.text = known.key.empty() ? trailing : known.seconds ? tr(known.key, lengthText(known.seconds)) : tr(known.key);
        brls::Logger::warning("chat notice: {} ({})", trailing, m.notice);
        if (callback) callback(m);
    }
}

}  // namespace twns::twitch
