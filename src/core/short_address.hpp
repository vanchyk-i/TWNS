#pragma once

#include <algorithm>
#include <string>

namespace twns {

/// An address for the log: no scheme, nothing after «?», and long parts of the path cut, for
/// Twitch puts the key to a stream in them.
inline std::string shortAddress(const std::string& url) {
    constexpr size_t LONGEST_PART = 20, KEPT = 6, LONGEST = 60;
    size_t from = url.find("://");
    from = from == std::string::npos ? 0 : from + 3;
    const size_t end = std::min(url.find_first_of("?#", from), url.size());
    size_t slash = std::min(url.find('/', from), end);
    std::string out = url.substr(from, slash - from);  // the host, whole
    while (slash < end) {
        const size_t next = std::min(url.find('/', slash + 1), end);
        const std::string part = url.substr(slash + 1, next - slash - 1);
        out += "/" + (part.size() > LONGEST_PART ? part.substr(0, KEPT) + "…" : part);
        slash = next;
    }
    return out.size() > LONGEST ? out.substr(0, out.find('/')) + "/…" : out;
}

}  // namespace twns
