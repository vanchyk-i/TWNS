#include "core/i18n.hpp"

#include "core/app_place.hpp"

#include "core/settings.hpp"

#include <atomic>
#include <cstdio>

namespace twns {

std::string appName() { return tr(place::TEST ? "common/app_test" : "common/app"); }

static std::atomic<bool> isEnglish{false};  // workers ask too

void setLanguage(const std::string& code) {
    isEnglish = code != "uk";
    Settings::instance().set<std::string>(key::LANGUAGE, code);
    brls::setTranslations(code);
}

bool english() { return isEnglish; }

std::string fullNumber(long value) {
    std::string digits = std::to_string(value < 0 ? -value : value), out, mark = tr("common/group_mark");
    for (size_t i = 0; i < digits.size(); i++) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += mark;
        out += digits[i];
    }
    return value < 0 ? "-" + out : out;
}

std::string compactNumber(long value) {
    if (value < 1000) return std::to_string(value);
    bool millions = value >= 1000000;
    std::string s = decimal(value / (millions ? 1000000.0 : 1000.0));
    // «12 тис.», not «12,0 тис.»; millions keep theirs.
    if (!millions && s.back() == '0') s.resize(s.size() - 1 - tr("common/decimal_point").size());
    return tr(millions ? "num/million" : "num/thousand", s);
}

std::string decimal(double value, int digits) {
    char text[24];
    std::snprintf(text, sizeof text, "%.*f", digits, value);
    std::string v = text;
    auto dot = v.find('.');
    if (dot != std::string::npos) v.replace(dot, 1, tr("common/decimal_point"));
    return v;
}

std::string lengthText(long long seconds) {
    constexpr struct { long long seconds; const char* key; } UNITS[] = {
        {86400, "event/days"}, {3600, "event/hours"}, {60, "event/minutes"}, {1, "event/seconds"}};
    std::string out;
    for (int said = 0; auto& unit : UNITS) {
        const long long n = seconds / unit.seconds;
        if (n == 0) continue;
        seconds %= unit.seconds;
        if (!out.empty()) out += " ";
        out += tr(unit.key, n);
        if (++said == 2) break;
    }
    return out;
}

}  // namespace twns
