#pragma once

#include <borealis/extern/nlohmann/json.hpp>

#include <stdexcept>
#include <string>

namespace twns::twitch::gql {

/// A query by its text to Twitch's internal API, as Twitch's TV app with its login
/// (Auth::twitchApp; public data needs none). Not an official API: Twitch may change it.
/// `op` names the request in the log. Returns "data"; blocking, throws on failure.
/// `partial` becomes true when some part of the answer is missing for an error.
nlohmann::json query(const char* op, const std::string& text, const nlohmann::json& variables = nlohmann::json::object(),
                     bool* partial = nullptr);

/// Twitch answered and said no (its answer, not a lost connection or its own trouble).
struct Refused : std::runtime_error {
    using std::runtime_error::runtime_error;
};
/// The same for a mutation that must go through whole: any error in the answer throws,
/// Refused when it is Twitch's «no».
nlohmann::json change(const char* op, const std::string& text, const nlohmann::json& variables);

// Fields of an answer that may be missing or null.
std::string text(const nlohmann::json& j, const char* key);
long long num(const nlohmann::json& j, const char* key, long long fallback = 0);
bool flag(const nlohmann::json& j, const char* key, bool fallback = false);
/// A nested object or list; a shared null value when it is not there.
const nlohmann::json& at(const nlohmann::json& j, const char* key);

}  // namespace twns::twitch::gql
