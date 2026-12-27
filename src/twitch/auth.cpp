#include "twitch/auth.hpp"

#include "core/http.hpp"
#include "core/secret_box.hpp"
#include "core/settings.hpp"
#include "core/tasks.hpp"
#include "twitch/demo.hpp"

#include <borealis/core/logger.hpp>
#include <borealis/extern/nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>

using json = nlohmann::json;

namespace twns::twitch {

namespace {

int64_t now() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

}  // namespace

Auth& Auth::instance() {
    static Auth auth(CLIENT_ID, SCOPES, "login.json");
    return auth;
}

Auth& Auth::twitchApp() {
    static Auth auth(TWITCH_TV_CLIENT_ID, "", "login-twitch.json");
    return auth;
}

std::string Auth::path() const { return configDir() + "/" + file; }

void Auth::load() {
    if (demo::enabled() && this == &instance()) {
        current.accessToken = "demo";
        current.userId = "1";
        current.login = "ivan";
        current.displayName = "Lviv";
        return;
    }
    std::ifstream in(path());
    if (!in) return;
    std::string text{std::istreambuf_iterator<char>(in), {}};
    in.close();
    const bool sealed = secret_box::isSealed(text);
    if (sealed && (text = secret_box::open(text)).empty()) {
        brls::Logger::warning("auth: {} is not for this console or is damaged", file);
        return;  // signed out; the file stays until the next sign-in
    }
    try {
        const json j = json::parse(text);
        std::lock_guard<std::mutex> lock(mutex);
        current.accessToken = j.value("access_token", "");
        current.refreshToken = j.value("refresh_token", "");
        current.expiresAt = j.value("expires_at", (int64_t)0);
        current.userId = j.value("user_id", "");
        current.login = j.value("login", "");
        current.displayName = j.value("display_name", "");
        current.profileImageUrl = j.value("profile_image_url", "");
        if (!sealed && current.valid()) save();  // a file from before 0.11.18
    } catch (const std::exception& e) {
        brls::Logger::error("auth load: {}", e.what());
    }
}

void Auth::save() {
    json j;
    {
        j["access_token"] = current.accessToken;
        j["refresh_token"] = current.refreshToken;
        j["expires_at"] = current.expiresAt;
        j["user_id"] = current.userId;
        j["login"] = current.login;
        j["display_name"] = current.displayName;
        j["profile_image_url"] = current.profileImageUrl;
    }
    std::error_code ec;
    std::filesystem::create_directories(configDir(), ec);
    const std::string text = j.dump(2), sealed = secret_box::seal(text);
    std::ofstream out(path(), std::ios::trunc);
    out << (sealed.empty() ? text : sealed);
}

bool Auth::loggedIn() {
    std::lock_guard<std::mutex> lock(mutex);
    return current.valid();
}

Session Auth::session() {
    std::lock_guard<std::mutex> lock(mutex);
    return current;
}

std::string Auth::accessToken() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!current.valid()) return "";
        if (current.expiresAt == 0 || current.expiresAt > now() + 120) return current.accessToken;
        // Twitch's TV app login can't be renewed by its refresh token (Twitch
        // wants that app's secret), and its token keeps working past expires_in.
        if (this == &twitchApp()) return current.accessToken;
    }
    refresh();
    std::lock_guard<std::mutex> lock(mutex);
    return current.accessToken;
}

bool Auth::refresh() {
    std::string seen;  // the token the caller's request failed with
    {
        std::lock_guard<std::mutex> lock(mutex);
        seen = current.refreshToken;
    }
    // Several requests can find the login expired at once. Only one may refresh: a
    // refresh token works once, so a second refresh with it fails ("Invalid refresh
    // token") and must not be taken for a revoked login.
    std::lock_guard<std::mutex> one(refreshMutex);
    std::string refreshToken;
    {
        std::lock_guard<std::mutex> lock(mutex);
        refreshToken = current.refreshToken;
    }
    if (refreshToken.empty()) return false;
    if (refreshToken != seen) return true;  // another request has just refreshed it
    if (this == &twitchApp()) return checkTvLogin();
    try {
        auto r = http::post("https://id.twitch.tv/oauth2/token",
                            http::form({{"client_id", client},
                                        {"grant_type", "refresh_token"},
                                        {"refresh_token", refreshToken}}),
                            {"Content-Type: application/x-www-form-urlencoded"});
        if (!r.ok()) {
            brls::Logger::error("auth refresh failed: {} {}", r.status, r.body);
            if (r.status == 400 || r.status == 401) {
                // The login was revoked: forget it so the user can sign in again
                // (unless it was renewed in the meantime).
                bool same;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    same = current.refreshToken == refreshToken;
                }
                if (same) {
                    brls::Logger::warning("auth: signing out of {}, Twitch refused to renew the login", file);
                    forget();
                }
            }
            return false;
        }
        auto j = json::parse(r.body);
        std::lock_guard<std::mutex> lock(mutex);
        if (current.refreshToken != refreshToken) return false;  // signed out meanwhile: it stays so
        current.accessToken = j.value("access_token", "");
        current.refreshToken = j.value("refresh_token", current.refreshToken);
        current.expiresAt = now() + j.value("expires_in", 3600);
        save();
        return true;
    } catch (const std::exception& e) {
        brls::Logger::error("auth refresh: {}", e.what());
        return false;
    }
}

bool Auth::checkTvLogin() {
    std::string token;
    {
        std::lock_guard<std::mutex> lock(mutex);
        token = current.accessToken;
    }
    try {
        auto r = http::get("https://id.twitch.tv/oauth2/validate", {"Authorization: OAuth " + token});
        if (r.status == 401) {
            brls::Logger::warning("auth: signing out of {}, Twitch says the login is no longer valid", file);
            std::lock_guard<std::mutex> lock(mutex);
            if (current.accessToken == token) {
                current = Session{};
                std::error_code ec;
                std::filesystem::remove(path(), ec);
            }
            return false;
        }
        brls::Logger::info("auth: {} still valid (validate {}), keeping it", file, r.status);
    } catch (const std::exception& e) {
        brls::Logger::warning("auth: could not check {}: {}", file, e.what());
    }
    return false;  // nothing new to retry with
}

DeviceCode Auth::startDeviceLogin() {
    auto r = http::post("https://id.twitch.tv/oauth2/device",
                        http::form({{"client_id", client}, {"scopes", scopes}}),
                        {"Content-Type: application/x-www-form-urlencoded"});
    if (!r.ok()) throw std::runtime_error("HTTP " + std::to_string(r.status));
    auto j = json::parse(r.body);
    DeviceCode code;
    code.deviceCode = j.value("device_code", "");
    code.userCode = j.value("user_code", "");
    code.verificationUri = j.value("verification_uri", "https://www.twitch.tv/activate");
    code.interval = j.value("interval", 5);
    code.expiresAt = now() + j.value("expires_in", 1800);
    if (code.deviceCode.empty() || code.userCode.empty()) throw std::runtime_error("empty device code");
    return code;
}

bool Auth::fetchIdentity(Session& s) {
    if (this == &twitchApp()) {
        // Twitch's TV app login: who it is, from the internal API it is for.
        json body = {{"query", "{ currentUser { id login displayName } }"}};
        auto r = http::post("https://gql.twitch.tv/gql", body.dump(),
                            {"Client-Id: " + client, "Authorization: OAuth " + s.accessToken, "Content-Type: application/json"});
        if (!r.ok()) return false;
        auto j = json::parse(r.body, nullptr, false);
        if (!j.is_object() || !j.contains("data") || !j["data"].is_object() || !j["data"]["currentUser"].is_object()) return false;
        auto& u = j["data"]["currentUser"];
        s.userId = u.value("id", "");
        s.login = u.value("login", "");
        s.displayName = u.value("displayName", s.login);
        return !s.userId.empty();
    }
    auto r = http::get("https://api.twitch.tv/helix/users",
                       {"Client-Id: " + client, "Authorization: Bearer " + s.accessToken});
    if (!r.ok()) return false;
    auto j = json::parse(r.body);
    if (!j.contains("data") || j["data"].empty()) return false;
    auto& u = j["data"][0];
    s.userId = u.value("id", "");
    s.login = u.value("login", "");
    s.displayName = u.value("display_name", s.login);
    s.profileImageUrl = u.value("profile_image_url", "");
    return !s.userId.empty();
}

PollResult Auth::pollDeviceLogin(const DeviceCode& code) {
    if (now() > code.expiresAt) return PollResult::Expired;
    try {
        auto r = http::post("https://id.twitch.tv/oauth2/token",
                            http::form({{"client_id", client},
                                        {"scopes", scopes},
                                        {"device_code", code.deviceCode},
                                        {"grant_type", "urn:ietf:params:oauth:grant-type:device_code"}}),
                            {"Content-Type: application/x-www-form-urlencoded"});
        if (r.status == 400) {
            auto j = json::parse(r.body, nullptr, false);
            std::string message = j.is_object() ? j.value("message", "") : "";
            if (message == "authorization_pending" || message == "slow_down") return PollResult::Pending;
            if (message == "expired_token") return PollResult::Expired;
            return PollResult::Failed;
        }
        if (!r.ok()) return PollResult::Pending;
        auto j = json::parse(r.body);
        Session s;
        s.accessToken = j.value("access_token", "");
        s.refreshToken = j.value("refresh_token", "");
        s.expiresAt = now() + j.value("expires_in", 3600);
        if (!fetchIdentity(s)) return PollResult::Failed;
        std::lock_guard<std::mutex> lock(mutex);
        current = s;
        save();
        return PollResult::Done;
    } catch (const std::exception& e) {
        brls::Logger::error("auth poll: {}", e.what());
        return PollResult::Pending;
    }
}

std::string Auth::forget() {
    brls::Logger::info("auth: signed out of {}", file);
    std::lock_guard<std::mutex> lock(mutex);
    const std::string token = current.accessToken;
    current = Session{};
    std::error_code ec;
    std::filesystem::remove(path(), ec);
    return token;
}

void Auth::logout() {
    const std::string token = forget();
    runAsync([token, client = client, file = file]() {
        constexpr long PATIENCE_MS = 5000;
        if (!token.empty() && !demo::enabled()) try {
            const auto r = http::post("https://id.twitch.tv/oauth2/revoke", http::form({{"client_id", client}, {"token", token}}),
                                      {"Content-Type: application/x-www-form-urlencoded"}, PATIENCE_MS);
            brls::Logger::info("auth: Twitch asked to cancel the key of {}: {}", file, r.status);
        } catch (const std::exception& e) {
            brls::Logger::warning("auth: the key of {} is not cancelled: {}", file, e.what());
        }
    });
}

}  // namespace twns::twitch
