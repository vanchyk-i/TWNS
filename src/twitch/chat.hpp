#pragma once

#include "twitch/chat_access.hpp"
#include "twitch/raid.hpp"

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace twns::twitch {

struct ChatEmote {
    std::string id;
    size_t start = 0;  // code point offsets into text (inclusive)
    size_t end = 0;
};

/// A GIF picked in Twitch's own list: it stands for this part of the text.
struct ChatGif {
    std::string id;  // Giphy's
    size_t start = 0, end = 0;  // as in ChatEmote
};

struct ChatMessage {
    // Room: id = channel's Twitch user id. Event: Twitch's own line about a sub, gift,
    // raid, watch streak… (USERNOTICE): `event` says what happened, `text`
    // is the viewer's own words with it (may be empty). Modes: modes() changed.
    // Removed: a moderator deleted the message `id`, or banned or muted `userId`
    // (`login`) for `muteSeconds`; with neither, the whole chat was cleared.
    enum class Kind { Message, Notice, System, Room, Modes, Event, Removed };
    static constexpr long long BANNED = -1;
    Kind kind = Kind::Message;
    std::string id;
    std::string user;      // display name
    std::string login;
    std::string userId;    // Twitch user id (7TV paint and badge)
    std::string color;     // "#RRGGBB" or empty
    std::string text;
    bool action = false;   // /me
    std::vector<ChatEmote> emotes;
    std::vector<ChatGif> gifs;
    double time = 0;       // when it was sent (Unix seconds); 0 = now
    std::vector<std::string> badges;  // "set/version", as Twitch lists them
    bool forMe = false;    // mentions the logged-in user or replies to them
    bool cheer = false;    // carries Bits: "Cheer100"-like words are cheermotes
    bool reward = false;   // Kind::Event: someone took a channel reward, hidden by a switch
    bool first = false;       // the person's first message ever in this chat
    bool highlighted = false; // «Highlight My Message», taken for points
    std::string replyUser; // a reply: to whom, and the start of their message
    std::string replyText;
    std::string threadId;  // a reply: the id of the message its thread began with
    bool removed = false;  // a moderator deleted it
    long long muteSeconds = 0;  // how long the person is muted, or BANNED; also of a removed message, 0: only deleted
    std::string notice;    // Kind::System: Twitch's name of a refusal or a change (msg-id)
    std::string event;     // Kind::Event: what happened, in Ukrainian, starting with an emoji
};

/// How a streamer limits the chat.
struct ChatModes {
    bool subscribers = false, emotes = false, unique = false;
    int followers = -1;  // minutes one has to have followed the channel; -1: anybody writes
    int slow = 0;        // seconds between two messages of one viewer
    bool operator==(const ChatModes& o) const {
        return subscribers == o.subscribers && emotes == o.emotes && unique == o.unique && followers == o.followers && slow == o.slow;
    }
    /// The modes in words, a line for each.
    std::string caption() const;
};

/// Twitch chat over IRC (TLS). Callbacks run on the chat thread.
class ChatClient {
public:
    using MessageCallback = std::function<void(const ChatMessage&)>;
    using RaidCallback = std::function<void(const Raid&)>;

    ChatClient();
    ~ChatClient();

    void start(const std::string& channelLogin, MessageCallback onMessage, RaidCallback onRaid = {});
    void stop();
    /// Stops without waiting: the connection may be stuck in a slow network call
    /// (the console froze on leaving the player). `self` keeps the client alive until
    /// its thread has finished.
    static void stopLater(std::shared_ptr<ChatClient> self);
    /// `answers`: the message this replies to (a real Twitch reply). `emotes`:
    /// where Twitch emotes are in the text, for my own line in the chat.
    bool send(const std::string& text, const ChatMessage* answers = nullptr, std::vector<ChatEmote> emotes = {});
    bool canSend() const { return authenticated; }
    /// The modes that hold for this viewer: none for a moderator, VIP or the streamer, fewer
    /// for a subscriber.
    ChatModes modes() const;
    Standing standing() const;

private:
    void run();
    void handleLine(const std::string& line);
    void setModes(const ChatModes& all, const Standing& mine);
    // Twitch's own event socket (Hermes) for rewards taken without a message,
    // which never come through the chat, and for raids. Polled in the chat thread.
    void* hermes = nullptr;  // CURL*
    std::string hermesBuffer;
    bool hermesOpen = false;
    std::chrono::steady_clock::time_point hermesTried{}, hermesData{};
    void hermesPoll();
    void hermesClose();
    void hermesHandle(const std::string& text);
    void hermesEvent(const std::string& text);
    int hermesWait = 60;  // seconds before the next try
    bool hermesSend(const std::string& text, int opcode = 1);

    std::string channel;
    std::string roomId;
    MessageCallback callback;
    RaidCallback raidCallback;
    std::thread worker;
    std::mutex lifeMutex;
    bool finished = false;
    bool isFinished();
    std::atomic<bool> running{false};
    std::atomic<bool> authenticated{false};
    mutable std::mutex outMutex;  // the outbox, own badges and colour, the two below
    ChatModes roomModes;
    Standing me;
    std::deque<std::string> outbox;
    // Twitch does not send my own messages back; it tells my badges and name
    // colour on its own (USERSTATE on joining and after each message).
    std::vector<std::string> ownBadges;
    std::string ownColor, ownId;
    std::string ownLogin, ownName;
    bool reconnectRequested = false;
    size_t receivedBytes = 0;
    int loggedLines = 0;
};

}  // namespace twns::twitch
