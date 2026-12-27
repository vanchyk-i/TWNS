// Hermes, Twitch's event socket (a WebSocket), for channel rewards and raids. It runs in
// the chat's thread, beside the chat connection (chat.cpp).
#include "core/http.hpp"
#include "core/i18n.hpp"
#include "core/random.hpp"
#include "twitch/chat.hpp"
#include "twitch/demo.hpp"
#include "twitch/send_all.hpp"

#include <borealis/core/logger.hpp>
#include <borealis/extern/nlohmann/json.hpp>
#include <curl/curl.h>

#include <algorithm>
#include <chrono>

namespace twns::twitch {

void ChatClient::hermesClose() {
    if (hermes) curl_easy_cleanup((CURL*)hermes);
    hermes = nullptr;
    hermesOpen = false;
    hermesBuffer.clear();
}

bool ChatClient::hermesSend(const std::string& text, int opcode) {
    // A client frame: FIN + opcode, masked payload.
    std::string frame;
    frame += (char)(0x80 | opcode);
    size_t n = text.size();
    if (n < 126) {
        frame += (char)(0x80 | n);
    } else {
        frame += (char)(0x80 | 126);
        frame += (char)((n >> 8) & 0xff);
        frame += (char)(n & 0xff);
    }
    unsigned char mask[4];
    for (auto& m : mask) m = (unsigned char)(std::rand() & 0xff);
    frame.append((const char*)mask, 4);
    for (size_t i = 0; i < n; i++) frame += (char)(text[i] ^ mask[i % 4]);
    return sendAll((CURL*)hermes, frame);
}

void ChatClient::hermesPoll() {
    using clock = std::chrono::steady_clock;
    auto now = clock::now();
    if (!hermes) {
        // Only once the channel's id is known, and not more than once a minute.
        // After a failed try wait longer each time (1, 2, 4… up to 10 minutes): the
        // connect blocks this thread for up to 4 s.
        if (roomId.empty() || demo::enabled() || now - hermesTried < std::chrono::seconds(hermesWait)) return;
        hermesTried = now;
        hermesWait = std::min(hermesWait * 2, 600);
        CURL* h = curl_easy_init();
        curl_easy_setopt(h, CURLOPT_URL, "https://hermes.twitch.tv");
        curl_easy_setopt(h, CURLOPT_CONNECT_ONLY, 1L);
        // The upgrade below is HTTP/1.1 text: HTTP/2 must not be agreed on in the TLS handshake.
        curl_easy_setopt(h, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, 4000L);
        curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
#ifdef __SWITCH__
        curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 0L);
#endif
        CURLcode rc = CURLE_OK;
        {
            http::InFlight request("https://hermes.twitch.tv");
            rc = curl_easy_perform(h);
            request.ended(h, rc);
        }
        if (rc != CURLE_OK) {
            brls::Logger::warning("rewards feed: connect failed: {}", curl_easy_strerror(rc));
            curl_easy_cleanup(h);
            return;
        }
        hermes = h;
        hermesData = now;
        // The key must be 16 random bytes in base64 (RFC 6455); the old fixed key
        // was 17 bytes, and servers that check it answer 400 Bad Request.
        static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string key;
        for (int i = 0; i < 21; i++) key += b64[randomBits() % 64];
        key += b64[(randomBits() % 4) * 16];  // the last 4 bits of 16 bytes are zero
        key += "==";
        std::string upgrade =
            "GET /v1?clientId=kimne78kx3ncx6brgo4mv6wki5h1ko HTTP/1.1\r\nHost: hermes.twitch.tv\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\n"
            "Origin: https://www.twitch.tv\r\nUser-Agent: Mozilla/5.0\r\n\r\n";
        if (!sendAll(h, upgrade)) hermesClose();
        return;
    }
    char chunk[8192];
    size_t n = 0;
    CURLcode rc = curl_easy_recv((CURL*)hermes, chunk, sizeof(chunk), &n);
    if (rc == CURLE_AGAIN) {
        // Hermes sends a keepalive every ~10 s: a minute of silence is a dead socket.
        if (now - hermesData > std::chrono::seconds(60)) {
            brls::Logger::warning("rewards feed: silent, reconnecting");
            hermesClose();
        }
        return;
    }
    if (rc != CURLE_OK || n == 0) {
        brls::Logger::warning("rewards feed: closed ({})", rc == CURLE_OK ? "by server" : curl_easy_strerror(rc));
        hermesClose();
        return;
    }
    hermesData = now;
    hermesBuffer.append(chunk, n);
    if (!hermesOpen) {
        auto end = hermesBuffer.find("\r\n\r\n");
        if (end == std::string::npos) return;
        if (hermesBuffer.find(" 101") == std::string::npos || hermesBuffer.find(" 101") > hermesBuffer.find("\r\n")) {
            // The status line and the body (the server's reason), on one line.
            std::string body = hermesBuffer.substr(end + 4, 200);
            for (char& ch : body)
                if (ch == '\r' || ch == '\n') ch = ' ';
            brls::Logger::warning("rewards feed: refused: {} | {}", hermesBuffer.substr(0, hermesBuffer.find("\r\n")), body);
            hermesClose();
            return;
        }
        hermesBuffer.erase(0, end + 4);
        hermesOpen = true;
        hermesWait = 60;
        for (const std::string& topic : {"community-points-channel-v1." + roomId, "raid." + roomId}) {
            std::string id = std::to_string(std::rand()) + std::to_string(std::rand());
            hermesSend("{\"type\":\"subscribe\",\"id\":\"s" + id + "\",\"subscribe\":{\"id\":\"t" + id +
                       "\",\"type\":\"pubsub\",\"pubsub\":{\"topic\":\"" + topic + "\"}}}");
            brls::Logger::info("rewards feed: connected, listening to {}", topic);
        }
    }
    // Server frames (not masked): FIN/opcode, length (7, 16 or 64 bits), payload.
    while (hermesBuffer.size() >= 2) {
        unsigned char b0 = hermesBuffer[0], b1 = hermesBuffer[1];
        size_t len = b1 & 0x7f, off = 2;
        if (len == 126) {
            if (hermesBuffer.size() < 4) return;
            len = ((unsigned char)hermesBuffer[2] << 8) | (unsigned char)hermesBuffer[3];
            off = 4;
        } else if (len == 127) {
            if (hermesBuffer.size() < 10) return;
            len = 0;
            for (int i = 2; i < 10; i++) len = (len << 8) | (unsigned char)hermesBuffer[i];
            off = 10;
        }
        if (len > (1u << 20)) {  // nonsense: start over
            hermesClose();
            return;
        }
        if (hermesBuffer.size() < off + len) return;
        std::string payload = hermesBuffer.substr(off, len);
        hermesBuffer.erase(0, off + len);
        int opcode = b0 & 0x0f;
        if (opcode == 1) hermesHandle(payload);
        else if (opcode == 9) hermesSend(payload, 10);  // ping -> pong
        else if (opcode == 8) {
            hermesClose();
            return;
        }
    }
}

void ChatClient::hermesHandle(const std::string& text) {
    // An odd field must not stop the chat thread (an exception there ends the app).
    try {
        hermesEvent(text);
    } catch (const std::exception& e) {
        brls::Logger::warning("rewards feed: odd event ({})", e.what());
    }
}

void ChatClient::hermesEvent(const std::string& text) {
    auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return;
    std::string type = j.value("type", "");
    if (type == "reconnect") {
        hermesClose();
        hermesTried = {};
        return;
    }
    if (type == "subscribeResponse") {
        auto& r = j["subscribeResponse"];
        brls::Logger::info("rewards feed: subscribe {}", r.is_object() ? r.value("result", "?") : "?");
        return;
    }
    if (type != "notification" || !j["notification"].is_object() || !j["notification"]["pubsub"].is_string()) return;
    auto p = nlohmann::json::parse(j["notification"]["pubsub"].get<std::string>(), nullptr, false);
    if (!p.is_object()) return;
    if (auto raid = parseRaid(p, roomId)) {
        if (raidCallback) raidCallback(*raid);
        return;
    }
    std::string kind = p.value("type", "");
    if (kind != "reward-redeemed") {
        static int logged = 0;
        if (logged++ < 10) brls::Logger::info("rewards feed: event {}", kind);
        return;
    }
    auto& d = p["data"];
    if (!d.is_object() || !d["redemption"].is_object()) return;
    auto& red = d["redemption"];
    // With the viewer's text it also comes through the chat as their message.
    if (red.contains("user_input") && red["user_input"].is_string() && !red["user_input"].get<std::string>().empty()) return;
    auto& user = red["user"];
    auto& reward = red["reward"];
    if (!user.is_object() || !reward.is_object()) return;
    std::string name = user.value("display_name", user.value("login", ""));
    std::string title = reward.value("title", "");
    // Bits rewards (Посилення) are paid in Bits, the rest in the channel's points.
    std::string pricing = reward.contains("pricing_type") && reward["pricing_type"].is_string() ? reward["pricing_type"].get<std::string>() : "";
    int bitsCost = reward.contains("bits_cost") && reward["bits_cost"].is_number() ? reward["bits_cost"].get<int>() : 0;
    bool bits = pricing == "BITS" || bitsCost > 0;
    int cost = bits ? bitsCost : (reward.contains("cost") && reward["cost"].is_number() ? reward["cost"].get<int>() : 0);
    ChatMessage m;
    m.kind = ChatMessage::Kind::Event;
    m.reward = true;
    m.login = user.value("login", "");
    m.event = tr(bits ? "event/reward_bits" : "event/reward_points", name, title, cost);
    m.color = bits ? "#4FD1E8" : "";
    if (callback) callback(m);
}

}  // namespace twns::twitch
