#pragma once

#include <borealis/core/i18n.hpp>

#include <string>

namespace twns {

/// Returns the translated UI string for key "section/name" from i18n/<lang>/twns.json.
inline std::string tr(const std::string& key) { return brls::getStr("twns/" + key); }

template <typename... Args>
inline std::string tr(const std::string& key, Args&&... args) {
    return brls::getStr("twns/" + key, std::forward<Args>(args)...);
}

/// «TWNS», or «TWNS тест» for the test app.
std::string appName();

/// The interface language: "uk" or "en-US". Kept in the settings; what is already on the
/// screen has to be built again by the caller.
void setLanguage(const std::string& code);
bool english();

/// "12 345" -> "12,3 тис." style compact numbers.
std::string compactNumber(long value);
/// 1527 -> "1 527" (groups of three; "1,527" in English).
std::string fullNumber(long value);
/// 1.84 -> "1,8" (the language's decimal mark).
std::string decimal(double value, int digits = 1);

/// «10 хв», «1 год 30 хв»: the two largest units that are not zero.
std::string lengthText(long long seconds);

}  // namespace twns
