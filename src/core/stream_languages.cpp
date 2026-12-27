#include "core/stream_languages.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"

#include <algorithm>

namespace twns::stream_languages {

namespace {

const char* OTHER = "other";
// The `Language` list of Twitch, asked of its API in December 2026.
const std::vector<std::string> CODES = {
    "uk", "en", "ar", "bg", "ca", "cs", "da", "de", "el", "es", "fi", "fr", "hi", "hu", "id", "it", "ja", "ko",
    "ms", "nl", "no", "pl", "pt", "ro", "ru", "sk", "sv", "th", "tl", "tr", "vi", "zh", "zh-hk", "asl", OTHER};

// Bytes put «І» and «і» elsewhere; in the alphabet they follow «И».
std::string alphabetic(std::string text) {
    static const std::pair<std::string, std::string> LETTERS[] = {{"І", "И\x7f"}, {"і", "и\x7f"}};
    for (auto& [letter, instead] : LETTERS)
        for (size_t at = 0; (at = text.find(letter, at)) != std::string::npos; at += instead.size()) text.replace(at, letter.size(), instead);
    return text;
}

}  // namespace

std::string current() {
    const std::string chosen = Settings::instance().get<std::string>(key::STREAM_LANGUAGE, "");
    if (std::find(CODES.begin(), CODES.end(), chosen) != CODES.end()) return chosen;
    return english() ? "en" : "uk";
}

std::vector<std::string> byName() {
    std::vector<std::string> codes = CODES;
    std::sort(codes.begin(), codes.end(), [](const std::string& a, const std::string& b) {
        if ((a == OTHER) != (b == OTHER)) return b == OTHER;
        return alphabetic(name(a)) < alphabetic(name(b));
    });
    return codes;
}

std::string name(const std::string& code) { return tr("languages/" + code); }
std::string liveTitle(const std::string& code) { return tr("live_in/" + code); }

}  // namespace twns::stream_languages
