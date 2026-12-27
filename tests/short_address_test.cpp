// Addresses in the log carry no key to a stream (core/short_address.hpp).
// g++ -std=c++17 -I src tests/short_address_test.cpp -o address && ./address
#include "core/short_address.hpp"

#include <cstdio>

static int failed = 0;
static void check(const char* url, const std::string& wanted) {
    const std::string got = twns::shortAddress(url);
    std::printf("%s  %s\n", got == wanted ? "ok  " : "FAIL", got.c_str());
    failed += got != wanted;
}

int main() {
    check("https://gql.twitch.tv/gql", "gql.twitch.tv/gql");
    check("https://usher.ttvnw.net/api/channel/hls/steez.m3u8?token=secret&sig=secret", "usher.ttvnw.net/api/channel/hls/steez.m3u8");
    check("https://playlist.ttvnw.net/v1/playlist/CpEFabcdefghijklmnopqrstuvwxyz0123456789.m3u8", "playlist.ttvnw.net/v1/playlist/CpEFab…");
    check("https://irc.chat.twitch.tv:6697", "irc.chat.twitch.tv:6697");
    check("https://irc.chat.twitch.tv?a=/b", "irc.chat.twitch.tv");
    check("https://static-cdn.jtvnw.net/a-long-part-of-it/another-long-part/and-one-more/x", "static-cdn.jtvnw.net/…");
    check("", "");
    return failed != 0;
}
