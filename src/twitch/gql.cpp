#include "twitch/gql.hpp"

#include "core/http.hpp"
#include "core/i18n.hpp"
#include "twitch/auth.hpp"

#include <borealis/core/logger.hpp>

#include <stdexcept>

using json = nlohmann::json;

namespace twns::twitch::gql {

namespace {

http::Response send(const std::string& body, const std::string& token) {
    std::vector<std::string> headers{"Client-Id: " + std::string(TWITCH_TV_CLIENT_ID), "Content-Type: application/json",
                                     // Badge names and other texts in the interface language.
                                     std::string("Accept-Language: ") + (english() ? "en" : "uk")};
    if (!token.empty()) headers.push_back("Authorization: OAuth " + token);
    return http::post("https://gql.twitch.tv/gql", body, headers);
}

// Twitch's own trouble («service timeout», «service error», «server error»), not a refusal.
bool serverTrouble(const std::string& message) { return message.rfind("serv", 0) == 0; }

// The whole answer of a query; `problem` gets the first error's message when there is one.
json ask(const char* op, const std::string& text, const json& variables, std::string& problem) {
    auto& auth = Auth::twitchApp();
    const std::string body = json{{"query", text}, {"variables", variables}}.dump();
    std::string token = auth.accessToken();
    auto r = send(body, token);
    if (r.status == 401 && !token.empty() && auth.refresh()) r = send(body, auth.accessToken());
    if (!r.ok()) {
        std::string what = std::string(op) + ": GQL HTTP " + std::to_string(r.status);
        // 401 is about the login, not about what was asked; 408 and 429 pass by themselves.
        if (r.status >= 400 && r.status < 500 && r.status != 401 && r.status != 408 && r.status != 429) throw Refused(what);
        throw std::runtime_error(what);
    }
    auto j = json::parse(r.body);
    if (j.contains("errors") && j["errors"].is_array() && !j["errors"].empty()) {
        // Which request failed, and where in the answer (e.g. a part of the channel).
        auto& e = j["errors"][0];
        std::string message = e.is_object() ? e.value("message", "error") : "error";
        brls::Logger::warning("twitch: GQL error in {}: {} {}", op, message,
                              e.is_object() && e.contains("path") ? e["path"].dump() : "");
        problem = message.empty() ? "error" : message;
    }
    return j;
}

}  // namespace

json query(const char* op, const std::string& text, const json& variables, bool* partial) {
    std::string problem;
    json j = ask(op, text, variables, problem);
    if (!problem.empty()) {
        if (!j.contains("data") || j["data"].is_null()) throw std::runtime_error(problem);
        if (partial) *partial = true;
    }
    return j.value("data", json::object());
}

json change(const char* op, const std::string& text, const json& variables) {
    std::string problem;
    json j = ask(op, text, variables, problem);
    if (serverTrouble(problem)) throw std::runtime_error(problem);
    if (!problem.empty()) throw Refused(problem);
    return j.value("data", json::object());
}

const json& at(const json& j, const char* key) {
    static const json none;
    if (!j.is_object()) return none;
    auto it = j.find(key);
    return it == j.end() ? none : *it;
}

std::string text(const json& j, const char* key) {
    auto& v = at(j, key);
    return v.is_string() ? v.get<std::string>() : "";
}

long long num(const json& j, const char* key, long long fallback) {
    auto& v = at(j, key);
    return v.is_number() ? v.get<long long>() : fallback;
}

bool flag(const json& j, const char* key, bool fallback) {
    auto& v = at(j, key);
    return v.is_boolean() ? v.get<bool>() : fallback;
}

}  // namespace twns::twitch::gql
