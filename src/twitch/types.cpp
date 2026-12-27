#include "twitch/types.hpp"

#include <cstdio>

namespace twns::twitch {

static void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::string anySize(std::string url) {
    replaceAll(url, "-52x72.", "-{width}x{height}.");
    return url;
}

std::string imageUrl(std::string url, int width, int height) {
    replaceAll(url, "%{width}", std::to_string(width));
    replaceAll(url, "%{height}", std::to_string(height));
    replaceAll(url, "{width}", std::to_string(width));
    replaceAll(url, "{height}", std::to_string(height));
    return url;
}

std::string formatSeconds(double seconds) {
    long total = static_cast<long>(seconds);
    if (total < 0) total = 0;
    char buf[32];
    if (total >= 3600)
        std::snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", total / 3600, (total / 60) % 60, total % 60);
    else
        std::snprintf(buf, sizeof(buf), "%ld:%02ld", total / 60, total % 60);
    return buf;
}

double parseIsoTime(const std::string& t) {
    int y, mo, d, h, mi;
    double sec;
    if (std::sscanf(t.c_str(), "%d-%d-%dT%d:%d:%lf", &y, &mo, &d, &h, &mi, &sec) != 6) return 0;
    // Days since 1970-01-01 (proleptic Gregorian, H. Hinnant's days_from_civil), no
    // time zone tables needed.
    y -= mo <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long days = era * 146097 + doe - 719468;
    double out = days * 86400.0 + h * 3600.0 + mi * 60.0 + sec;
    size_t zone = t.find_first_of("+-", 19);  // "+02:00" style offsets (Twitch uses Z)
    if (zone != std::string::npos) {
        int zh = 0, zm = 0;
        if (std::sscanf(t.c_str() + zone + 1, "%d:%d", &zh, &zm) >= 1)
            out -= (t[zone] == '+' ? 1 : -1) * (zh * 3600.0 + zm * 60.0);
    }
    return out;
}

std::string formatDuration(const std::string& d) {
    long h = 0, m = 0, s = 0, cur = 0;
    for (char c : d) {
        if (c >= '0' && c <= '9') {
            cur = cur * 10 + (c - '0');
        } else {
            if (c == 'h') h = cur;
            else if (c == 'm') m = cur;
            else if (c == 's') s = cur;
            cur = 0;
        }
    }
    return formatSeconds(static_cast<double>(h * 3600 + m * 60 + s));
}

}  // namespace twns::twitch
