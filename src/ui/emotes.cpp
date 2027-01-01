#include "ui/emotes.hpp"

#include "core/disk_cache.hpp"
#include "core/http.hpp"
#include "core/settings.hpp"
#include "core/sysstats.hpp"
#include "core/tasks.hpp"
#include "player/mpv_player.hpp"
#include "twitch/demo.hpp"
#include "twitch/helix.hpp"
#include "twitch/playback.hpp"

#include <borealis.hpp>
#include <borealis/extern/nanovg/stb_image.h>
#include <borealis/extern/nlohmann/json.hpp>
#include <webp/demux.h>

#include <algorithm>
#include <unordered_set>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace twns::emotes {

namespace {

// Animated emotes decode at most this many frames, and keep at most KEEP_FRAMES of
// them: longer ones keep every other frame (same length, half the frame rate), which
// halves their graphics memory.
constexpr int MAX_FRAMES = 60;
constexpr int KEEP_FRAMES = 30;
// How long gentle decoding rests between two frames of an animated picture.
constexpr auto FRAME_REST = std::chrono::milliseconds(2);
// Emotes kept in graphics memory before the least recently used ones are dropped:
// at most this many, and at most this many bytes (a big 7TV set filled 150 MB and
// stalled the whole console).
constexpr size_t MAX_EMOTES = 300;
constexpr uint64_t TEXTURE_BUDGET = 48ull << 20;

struct Decoded {
    int width = 0, height = 0;
    std::vector<std::vector<unsigned char>> frames;  // RGBA
    std::vector<int> delays;
    bool more = false;  // it has frames that were not asked for
    // All frames in one grid picture (built on the worker thread), see Image.
    std::vector<unsigned char> sheet;
    int cols = 1, rows = 1;
};

// Frames side by side in rows, a transparent pixel between them so a scaled frame
// does not pick up its neighbour's edge.
constexpr int SHEET_GAP = 2;
std::atomic<int> textures{0};
std::atomic<uint64_t> texBytes{0};
uint64_t sheetBytes(const Image& i) {
    return (uint64_t)i.cols * (uint64_t)(i.width + SHEET_GAP) * i.rows * (uint64_t)(i.height + SHEET_GAP) * 4;
}
// Bigger pictures (GIFs in the chat, as wide as it is) are shrunk to the biggest
// size whose frames take no more than GIF_BYTES, between these two sides. Emotes and
// badges are smaller, so they stay as they are.
constexpr int MIN_GIF_SIDE = 160, MAX_GIF_SIDE = 320;
constexpr float GIF_BYTES = 6 << 20;
constexpr size_t MAX_GIF_BYTES = 6u << 20;  // a longer GIF is not shown (memory)
constexpr size_t GIF_DECODE_BUDGET = 24u << 20;  // frames × width × height × 4 given to stbi
void shrink(Decoded& d) {
    int side = std::max(d.width, d.height);
    if (side <= MIN_GIF_SIDE || d.width <= 0 || d.height <= 0) return;
    float bytes = 4.0f * d.width * d.height * d.frames.size();
    int to = std::clamp((int)(side * std::sqrt(GIF_BYTES / bytes)), MIN_GIF_SIDE, MAX_GIF_SIDE);
    if (to >= side) return;
    int w = std::max(1, d.width * to / side), h = std::max(1, d.height * to / side);
    for (auto& f : d.frames) {
        std::vector<unsigned char> out((size_t)w * h * 4);
        for (int y = 0; y < h; y++) {
            int y0 = y * d.height / h, y1 = std::max(y0 + 1, (y + 1) * d.height / h);
            for (int x = 0; x < w; x++) {
                int x0 = x * d.width / w, x1 = std::max(x0 + 1, (x + 1) * d.width / w);
                unsigned sum[4] = {0, 0, 0, 0}, n = 0;
                for (int sy = y0; sy < y1; sy++)
                    for (int sx = x0; sx < x1; sx++, n++)
                        for (int c = 0; c < 4; c++) sum[c] += f[((size_t)sy * d.width + sx) * 4 + c];
                for (int c = 0; c < 4; c++) out[((size_t)y * w + x) * 4 + c] = (unsigned char)(sum[c] / n);
            }
        }
        f.swap(out);
    }
    d.width = w;
    d.height = h;
}

void pack(Decoded& d) {
    while ((int)d.frames.size() > KEEP_FRAMES) {
        size_t kept = 0;
        for (size_t i = 0; i < d.frames.size(); i += 2, kept++) {
            int delay = d.delays[i] + (i + 1 < d.delays.size() ? d.delays[i + 1] : 0);
            if (kept != i) d.frames[kept] = std::move(d.frames[i]);  // moving onto itself empties it
            d.delays[kept] = delay;
        }
        d.frames.resize(kept);
        d.delays.resize(kept);
    }
    shrink(d);
    int n = (int)d.frames.size();
    d.cols = std::max(1, (int)std::ceil(std::sqrt((double)n)));
    d.rows = (n + d.cols - 1) / d.cols;
    int cellW = d.width + SHEET_GAP, cellH = d.height + SHEET_GAP;
    int sheetW = d.cols * cellW, sheetH = d.rows * cellH;
    d.sheet.assign((size_t)sheetW * sheetH * 4, 0);
    for (int i = 0; i < n; i++) {
        int ox = (i % d.cols) * cellW, oy = (i / d.cols) * cellH;
        for (int y = 0; y < d.height; y++)
            std::memcpy(&d.sheet[((size_t)(oy + y) * sheetW + ox) * 4], &d.frames[i][(size_t)y * d.width * 4],
                        (size_t)d.width * 4);
    }
    d.frames.clear();
    d.frames.shrink_to_fit();
}

// `most`: frames to unpack.
bool decodeWebp(const std::string& data, Decoded& out, int most, bool gently) {
    WebPData webp{reinterpret_cast<const uint8_t*>(data.data()), data.size()};
    WebPAnimDecoderOptions options;
    if (!WebPAnimDecoderOptionsInit(&options)) return false;
    options.color_mode = MODE_RGBA;
    options.use_threads = 0;
    WebPAnimDecoder* decoder = WebPAnimDecoderNew(&webp, &options);
    if (!decoder) return false;
    WebPAnimInfo info;
    WebPAnimDecoderGetInfo(decoder, &info);
    out.width = (int)info.canvas_width;
    out.height = (int)info.canvas_height;
    if (out.width > 1024 || out.height > 1024) {
        brls::Logger::warning("webp: refused, {}x{} px", out.width, out.height);
        WebPAnimDecoderDelete(decoder);
        return false;
    }
    int previous = 0;
    size_t size = (size_t)out.width * out.height * 4;
    while (WebPAnimDecoderHasMoreFrames(decoder) && (int)out.frames.size() < most) {
        uint8_t* pixels = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(decoder, &pixels, &timestamp)) break;
        out.frames.emplace_back(pixels, pixels + size);
        out.delays.push_back(std::max(20, timestamp - previous));
        previous = timestamp;
        if (gently) std::this_thread::sleep_for(FRAME_REST);
    }
    out.more = WebPAnimDecoderHasMoreFrames(decoder);
    WebPAnimDecoderDelete(decoder);
    return !out.frames.empty();
}

// Walks a GIF's blocks. Returns where frame number `keep` + 1 starts (or the
// end marker / the data's end when there are fewer frames), 0 when the blocks do not
// make sense. Every length is checked against the data.
size_t gifCut(const std::string& d, size_t keep) {
    const auto* p = reinterpret_cast<const unsigned char*>(d.data());
    size_t n = d.size(), i = 13;
    if (n < 13) return 0;
    if (p[10] & 0x80) i += 3u * (1u << ((p[10] & 7) + 1));  // global colour table
    auto skipSubBlocks = [&](size_t& at) {
        while (at < n) {
            size_t len = p[at++];
            if (len == 0) return true;
            at += len;
        }
        return false;
    };
    size_t frames = 0;
    while (i < n) {
        unsigned char kind = p[i];
        if (kind == 0x3B) return i;  // end
        if (kind == 0x21) {          // extension: label, then sub-blocks
            i += 2;
            if (!skipSubBlocks(i)) return n;
        } else if (kind == 0x2C) {   // a frame
            if (frames == keep) return i;
            if (i + 10 > n) return n;
            unsigned char flags = p[i + 9];
            i += 10;
            if (flags & 0x80) i += 3u * (1u << ((flags & 7) + 1));  // local colour table
            i += 1;                                                // LZW code size
            if (!skipSubBlocks(i)) return n;
            frames++;
        } else {
            return frames ? i : 0;  // stray bytes: what came before is kept
        }
    }
    return n;
}

bool decodeStb(const std::string& data, Decoded& out, int most) {
    const auto* bytes = reinterpret_cast<const stbi_uc*>(data.data());
    int len = (int)data.size(), comp = 0;
    if (data.size() > 4 && std::memcmp(data.data(), "GIF8", 4) == 0) {
        // Every refusal says why.
        if (data.size() > MAX_GIF_BYTES || data.size() < 10) {
            brls::Logger::warning("gif: refused, {} bytes", data.size());
            return false;
        }
        // stbi decodes every frame at full size: big pictures are refused from the header.
        int gw = (unsigned char)data[6] | ((unsigned char)data[7] << 8);
        int gh = (unsigned char)data[8] | ((unsigned char)data[9] << 8);
        if (gw <= 0 || gh <= 0 || gw > 640 || gh > 640) {
            brls::Logger::warning("gif: refused, {}x{} px", gw, gh);
            return false;
        }
        // stbi keeps every frame at full size in one block: only the frames that are
        // shown and fit the budget are given to it.
        size_t frameBytes = (size_t)gw * gh * 4;
        size_t keep = std::min<size_t>(most, std::max<size_t>(1, GIF_DECODE_BUDGET / frameBytes));
        size_t cut = gifCut(data, keep);
        if (cut == 0) {
            brls::Logger::warning("gif: refused, its blocks do not make sense ({} bytes)", data.size());
            return false;
        }
        constexpr char FRAME = 0x2C;
        out.more = cut < data.size() && data[cut] == FRAME;
        std::string trimmed;
        if (cut < data.size()) {
            trimmed.assign(data, 0, cut);
            trimmed.push_back(0x3B);  // the GIF's end marker
            bytes = reinterpret_cast<const stbi_uc*>(trimmed.data());
            len = (int)trimmed.size();
        }
        int* delays = nullptr;
        int frames = 0;
        stbi_uc* pixels = stbi_load_gif_from_memory(bytes, len, &delays, &out.width, &out.height, &frames, &comp, 4);
        if (!pixels) {
            brls::Logger::warning("gif: not decoded ({}x{}, {} bytes): {}", gw, gh, data.size(), stbi_failure_reason());
            return false;
        }
        size_t size = (size_t)out.width * out.height * 4;
        for (int i = 0; i < frames && i < most; i++) {
            out.frames.emplace_back(pixels + size * i, pixels + size * (i + 1));
            out.delays.push_back(delays && delays[i] > 0 ? std::max(20, delays[i]) : 100);
        }
        stbi_image_free(pixels);
        if (delays) stbi_image_free(delays);
        return !out.frames.empty();
    }
    stbi_uc* pixels = stbi_load_from_memory(bytes, len, &out.width, &out.height, &comp, 4);
    if (!pixels) return false;
    out.frames.emplace_back(pixels, pixels + (size_t)out.width * out.height * 4);
    out.delays.push_back(0);
    stbi_image_free(pixels);
    return true;
}

bool decode(const std::string& data, Decoded& out, int most, bool gently) {
    if (data.size() > 12 && std::memcmp(data.data(), "RIFF", 4) == 0 && std::memcmp(data.data() + 8, "WEBP", 4) == 0)
        return decodeWebp(data, out, most, gently);
    return decodeStb(data, out, most);
}

struct Entry {
    Image image;
    bool ready = false;
    bool failed = false;
    bool firstOnly = false;   // the first frame of an animated picture
    bool wholeAsked = false;  // all of its frames are on their way or here
    uint64_t lastUsed = 0;  // ms (steady clock)
    uint64_t failedAt = 0;  // ms; a failed picture is tried again after a while
};

uint64_t nowMs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::unordered_map<std::string, Entry>& entries() {
    static std::unordered_map<std::string, Entry> map;
    return map;
}

void dropTexture(Entry& e) {
    if (e.image.texture <= 0) return;
    brls::Application::forgetLayer();  // the kept interface may still draw it
    nvgDeleteImage(brls::Application::getNVGContext(), e.image.texture);
    textures--;
    texBytes -= sheetBytes(e.image);
    e.image = {};
}

void evictIfNeeded() {
    // Only finished pictures count and go; nothing drawn in the last 3 s goes (the
    // picker and chat on screen keep theirs), the oldest unused first.
    auto& map = entries();
    std::vector<std::pair<uint64_t, std::string>> done;
    for (auto& [url, e] : map)
        if (e.ready || e.failed) done.emplace_back(e.lastUsed, url);
    if (done.size() <= MAX_EMOTES && texBytes <= TEXTURE_BUDGET) return;
    std::sort(done.begin(), done.end());
    uint64_t now = nowMs();
    // Down to 7/8 of the limits, so this does not run for every new picture.
    size_t count = done.size();
    for (size_t i = 0; i < done.size(); i++) {
        if (count <= MAX_EMOTES * 7 / 8 && texBytes <= TEXTURE_BUDGET / 8 * 7) break;
        if (now - done[i].first < 3000) break;
        dropTexture(map[done[i].second]);
        map.erase(done[i].second);
        count--;
    }
}

std::mutex sevenMutex;
std::atomic<int> lists{0};  // listsVersion()
std::unordered_map<std::string, std::string> sevenGlobal, sevenChannel;
std::string sevenGlobalTitle, sevenChannelTitle;  // set names as 7TV calls them
std::string sevenChannelId;                       // whose list sevenChannel is (or will be)
// The other global sets of 7TV's own account (e.g. «Global Emotes», «Halloween Global
// Emotes» while «Christmas Global Emotes» is the active one): offered in the picker.
std::vector<std::pair<std::string, std::unordered_map<std::string, std::string>>> sevenExtra;

std::string setName(const nlohmann::json& set) {
    try {
        return set.value("name", std::string());
    } catch (...) {
        return "";
    }
}

void parse7tvEmotes(const nlohmann::json& list, std::unordered_map<std::string, std::string>& out) {
    if (!list.is_array()) return;
    for (auto& e : list) {
        try {
            std::string name = e.at("name").get<std::string>();
            std::string url = e.at("data").at("host").at("url").get<std::string>();
            if (name.empty() || url.empty()) continue;
            if (url.rfind("//", 0) == 0) url = "https:" + url;
            out[name] = url + "/1x.webp";
        } catch (...) {
        }
    }
}


}  // namespace

// ---- colour emoji -------------------------------------------------------------------
namespace {

// Decodes one UTF-8 code point at `pos` (its length in `len`); 0 on bad input.
uint32_t decodeAt(const std::string& s, size_t pos, size_t& len) {
    unsigned char c = (unsigned char)s[pos];
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (n == 0 || pos + n > s.size()) {
        len = 1;
        return 0;
    }
    uint32_t cp = n == 1 ? c : c & (0x7F >> n);
    for (int i = 1; i < n; i++) cp = (cp << 6) | ((unsigned char)s[pos + i] & 0x3F);
    len = (size_t)n;
    return cp;
}

bool isEmojiBase(uint32_t cp) {
    return (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0x2300 && cp <= 0x23FF) ||
           (cp >= 0x2B00 && cp <= 0x2BFF) || cp == 0x203C || cp == 0x2049 || cp == 0x3030 || cp == 0x303D ||
           cp == 0x3297 || cp == 0x3299;
}

bool isRegional(uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }

}  // namespace

size_t emojiAt(const std::string& text, size_t pos, std::string& url) {
    size_t len;
    uint32_t cp = decodeAt(text, pos, len);
    std::vector<uint32_t> cps;
    size_t at = pos;
    bool keycap = false;
    if ((cp >= '0' && cp <= '9') || cp == '#' || cp == '*') {
        // Keycap: digit, FE0F, 20E3.
        size_t l2, l3;
        if (pos + len < text.size() && decodeAt(text, pos + len, l2) == 0xFE0F && pos + len + l2 < text.size() &&
            decodeAt(text, pos + len + l2, l3) == 0x20E3) {
            keycap = true;
        } else {
            return 0;
        }
    } else if (!isEmojiBase(cp)) {
        return 0;
    }
    cps.push_back(cp);
    at += len;
    bool zwj = false;
    if (isRegional(cp)) {  // a flag: two regional letters
        size_t l2;
        uint32_t next = at < text.size() ? decodeAt(text, at, l2) : 0;
        if (!isRegional(next)) return 0;
        cps.push_back(next);
        at += l2;
    } else {
        while (at < text.size()) {
            size_t l2;
            uint32_t next = decodeAt(text, at, l2);
            if (next == 0xFE0F || next == 0x20E3 || (next >= 0x1F3FB && next <= 0x1F3FF) || (next >= 0xE0020 && next <= 0xE007F)) {
                cps.push_back(next);
                at += l2;
            } else if (next == 0x200D && at + l2 < text.size()) {
                size_t l3;
                uint32_t joined = decodeAt(text, at + l2, l3);
                if (!isEmojiBase(joined)) break;
                cps.push_back(next);
                cps.push_back(joined);
                zwj = true;
                at += l2 + l3;
            } else {
                break;
            }
        }
    }
    (void)keycap;
    // Twemoji file names: code points in hex joined by "-", without FE0F unless the
    // emoji is a ZWJ sequence.
    std::string name;
    char buf[12];
    for (uint32_t c : cps) {
        if (c == 0xFE0F && !zwj) continue;
        std::snprintf(buf, sizeof(buf), "%x", c);
        if (!name.empty()) name += "-";
        name += buf;
    }
    url = "https://cdn.jsdelivr.net/gh/jdecked/twemoji@latest/assets/72x72/" + name + ".png";
    return at - pos;
}

const Image* ready(const std::string& url) {
    auto it = entries().find(url);
    return it != entries().end() && it->second.ready ? &it->second.image : nullptr;
}

namespace {

// ---- preparing the pictures: read or download, decode, hand to the graphics ----------
// The chat has a few different pictures at once: each is loaded whole, animation and
// all, and the pool of the pictures takes the newest first. The keyboard's emote window has up to
// fifty: first the still pictures of all that is on the screen, from the top, and only then their
// animation, one at a time and gently, so that the video does not stand.

constexpr int WINDOW_AT_ONCE = 2;      // of the pool's three threads: one stays free for the chat
constexpr double VIDEO_SPARE = 0.7;    // s of video in the buffer; with less no animation is begun
constexpr uint64_t SPARE_WAIT = 3000;  // ms; but the buffer of some streams is always that small
constexpr int ASK_AGAIN = 100;         // ms
constexpr uint64_t RETRY_AFTER = 20000;  // ms, of a picture that failed

enum class Part { Whole, FirstFrame };

struct Prepared {
    Decoded picture;
    bool ok = false, fromCard = false;
    long long readMs = 0, decodeMs = 0;
};

std::unordered_set<std::string> offCard;  // GIFs of links in the chat

// Main thread only, all of it.
int chatWaiting = 0;  // asked for and not shown yet
struct Wanted {
    std::string url;
    uint64_t since;  // on the screen, ms
};
std::vector<Wanted> window;  // what the emote window shows, from the top
int windowLoading = 0, windowAnimating = 0;
uint64_t heldSince = 0;  // the next animation waits for the video, 0: it does not
bool askingAgain = false;

/// What was prepared since the last line in the log.
struct Tally {
    int fromCard = 0, fromNet = 0, failed = 0, mostWaiting = 0;
    long long readMs = 0, decodeMs = 0, longestMs = 0;
    uint64_t slowestMs = 0;  // from the asking to the screen
    std::string longest;
    uint64_t since = 0;

    int all() const { return fromCard + fromNet + failed; }
    void add(const std::string& url, const Prepared& p, uint64_t askedAt) {
        if (!since) since = nowMs();
        (!p.ok ? failed : p.fromCard ? fromCard : fromNet)++;
        readMs += p.readMs;
        decodeMs += p.decodeMs;
        slowestMs = std::max(slowestMs, nowMs() - askedAt);
        if (p.readMs + p.decodeMs <= longestMs) return;
        longestMs = p.readMs + p.decodeMs;
        longest = url;
    }
    void tell(const char* what, const std::string& more = "") {
        brls::Logger::info("emotes: {}: {} from the card, {} from the network, {} failed; up to {} waiting, the slowest shown after {} ms; "
                           "read in {} ms, decoded in {} ms, the longest {} ms ({}){}",
                           what, fromCard, fromNet, failed, mostWaiting, slowestMs, readMs, decodeMs, longestMs, longest.substr(0, 90), more);
        *this = {};
    }
};
Tally chatTally, stillTally, animationTally;
uint64_t heldMs = 0;  // in all, since the last line about the animations

bool videoRuns() {
    const auto state = MpvPlayer::instance().state();
    return state == MpvPlayer::State::Playing || state == MpvPlayer::State::Loading;
}

Prepared prepare(const std::string& url, bool keepOnCard, Part part, bool gently) {
    Prepared p;
    std::string data;
    const uint64_t began = nowMs();
    auto unpack = [&]() {
        const uint64_t from = nowMs();
        p.picture = Decoded{};
        p.ok = decode(data, p.picture, part == Part::FirstFrame ? 1 : MAX_FRAMES, gently);
        p.decodeMs += (long long)(nowMs() - from);
        return p.ok;
    };
    int status = 0;
    if (url.rfind("file://", 0) == 0) {  // test pictures (desktop demo mode)
        std::ifstream file(url.substr(7), std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(file), {});
        unpack();
    } else if (keepOnCard && disk_cache::picture(disk_cache::Group::Emotes, url, 0, data) && unpack()) {
        p.fromCard = true;
    } else {
        // At most MAX_GIF_BYTES: a chat GIF link must not fill the memory.
        data.clear();
        bool tooBig = false;
        status = (int)http::stream(url, {}, 15000, 8000, [&](long, const char* bytes, size_t size) {
            tooBig = data.size() + size > MAX_GIF_BYTES;
            if (!tooBig) data.append(bytes, size);
            return !tooBig;
        });
        if (!tooBig && status >= 200 && status < 300 && unpack() && keepOnCard) disk_cache::savePicture(disk_cache::Group::Emotes, url, data);
    }
    if (p.ok) {
        const uint64_t from = nowMs();
        pack(p.picture);
        p.decodeMs += (long long)(nowMs() - from);
    } else {
        brls::Logger::warning("emote: could not load {} (HTTP {})", url, status);
    }
    p.readMs = std::max(0LL, (long long)(nowMs() - began) - p.decodeMs);
    return p;
}

// A still picture stays when its animation did not come, which is asked for again after a while.
void noteFailure(Entry& e, Part part) {
    e.failed = !e.ready;
    e.failedAt = nowMs();
    if (part == Part::Whole) e.wholeAsked = false;
}

bool lacksAnimation(const Entry& e) {
    return e.firstOnly && !e.wholeAsked && (!e.failedAt || nowMs() - e.failedAt > RETRY_AFTER);
}

void show(const std::string& url, const Prepared& p, Part part) {
    auto found = entries().find(url);
    if (found == entries().end()) return;
    Entry& e = found->second;
    if (part == Part::FirstFrame && e.ready) return;  // the whole one was faster
    if (!p.ok) return noteFailure(e, part);
    const Decoded& d = p.picture;
    Image image;
    image.texture = nvgCreateImageRGBA(brls::Application::getNVGContext(), d.cols * (d.width + SHEET_GAP), d.rows * (d.height + SHEET_GAP), 0, d.sheet.data());
    image.count = (int)d.delays.size();
    image.cols = d.cols;
    image.rows = d.rows;
    image.delaysMs = d.delays;
    for (int delay : d.delays) image.totalMs += delay;
    image.width = (float)d.width;
    image.height = (float)d.height;
    if (image.texture <= 0) return noteFailure(e, part);
    dropTexture(e);  // the still one
    e.image = image;
    e.ready = true;
    e.failed = false;
    e.failedAt = 0;
    e.firstOnly = part == Part::FirstFrame && d.more;
    textures++;
    texBytes += sheetBytes(e.image);
    sysstats::pictureUploaded(sheetBytes(e.image));
}

/// `done` runs on the main thread once the picture is on the screen or has failed.
void load(const std::string& url, Part part, bool gently, std::function<void(const Prepared&)> done) {
    evictIfNeeded();
    Entry& e = entries()[url];
    e.lastUsed = nowMs();
    if (part == Part::Whole) e.wholeAsked = true;
    runImageAsync([url, part, gently, keep = !offCard.count(url), done = std::move(done)]() {
        auto p = std::make_shared<Prepared>();
        try {
            *p = prepare(url, keep, part, gently);
        } catch (const std::exception& error) {
            p->ok = false;
            brls::Logger::warning("emote: could not load {} ({})", url, error.what());
        }
        syncPaced([url, part, p, done]() {
            show(url, *p, part);
            done(*p);
        });
    });
}

void loadForChat(const std::string& url) {
    constexpr int MANY = 8, TELL_ANYWAY = 40;
    constexpr uint64_t PERIOD = 60000;
    chatTally.mostWaiting = std::max(chatTally.mostWaiting, ++chatWaiting);
    load(url, Part::Whole, false, [url, asked = nowMs()](const Prepared& p) {
        chatWaiting--;
        chatTally.add(url, p, asked);
        const int all = chatTally.all();
        if (all >= TELL_ANYWAY || (!chatWaiting && (all >= MANY || nowMs() - chatTally.since >= PERIOD))) chatTally.tell("chat");
    });
}

/// With little video in the buffer the animations wait, but not for ever. True: ask again later.
bool waitsForVideo() {
    if (!videoRuns() || MpvPlayer::instance().bufferedAhead() >= VIDEO_SPARE) {
        if (heldSince) heldMs += nowMs() - heldSince;
        heldSince = 0;
        return false;
    }
    if (!heldSince) heldSince = nowMs();
    return nowMs() - heldSince < SPARE_WAIT;
}

void feedWindow() {
    auto& map = entries();
    const Wanted* animate = nullptr;
    bool allHere = true;
    for (const auto& w : window) {
        auto it = map.find(w.url);
        if (it != map.end() && it->second.failed && nowMs() - it->second.failedAt > RETRY_AFTER) it = (map.erase(it), map.end());
        if (it == map.end()) {
            if (windowLoading + windowAnimating >= WINDOW_AT_ONCE) return;
            windowLoading++;
            load(w.url, Part::FirstFrame, false, [w](const Prepared& p) {
                windowLoading--;
                stillTally.add(w.url, p, w.since);
                feedWindow();
            });
            allHere = false;
        } else if (!it->second.ready && !it->second.failed) {
            allHere = false;
        } else if (!animate && lacksAnimation(it->second)) {
            animate = &w;
        }
    }
    if (!allHere || windowLoading) return;
    if (stillTally.all()) stillTally.tell("window, first pictures");
    if (windowAnimating) return;
    if (!animate) {
        heldSince = 0;
        if (animationTally.all()) animationTally.tell("window, animations", ", waited for the video " + std::to_string(heldMs) + " ms");
        heldMs = 0;
        return;
    }
    if (waitsForVideo()) {
        if (askingAgain) return;
        askingAgain = true;
        brls::delay(ASK_AGAIN, []() {
            askingAgain = false;
            feedWindow();
        });
        return;
    }
    windowAnimating++;
    load(animate->url, Part::Whole, videoRuns(), [w = *animate](const Prepared& p) {
        windowAnimating--;
        animationTally.add(w.url, p, w.since);
        feedWindow();
    });
}

}  // namespace

void windowShows(const std::vector<std::string>& urls) {
    const uint64_t now = nowMs();
    for (const auto& url : urls)
        if (auto it = entries().find(url); it != entries().end()) it->second.lastUsed = now;
    auto same = [](const Wanted& w, const std::string& url) { return w.url == url; };
    if (!std::equal(window.begin(), window.end(), urls.begin(), urls.end(), same)) {
        std::vector<Wanted> next;
        int missing = 0;
        for (const auto& url : urls) {
            auto before = std::find_if(window.begin(), window.end(), [&](const Wanted& w) { return w.url == url; });
            next.push_back({url, before == window.end() ? now : before->since});
            missing += !ready(url);
        }
        window = std::move(next);
        stillTally.mostWaiting = std::max(stillTally.mostWaiting, missing);
    }
    feedWindow();
}

const Image* get(const std::string& url) {
    if (url.empty()) return nullptr;
    auto& map = entries();
    auto it = map.find(url);
    if (it != map.end()) {
        Entry& e = it->second;
        e.lastUsed = nowMs();
        if (!e.failed || e.lastUsed - e.failedAt <= RETRY_AFTER) {
            if (lacksAnimation(e)) loadForChat(url);  // the window has only its first frame
            return e.ready ? &e.image : nullptr;
        }
        map.erase(it);  // try again
    }
    loadForChat(url);
    return nullptr;
}

NVGpaint paint(NVGcontext* vg, const Image& image, bool animate, float x, float y, float w, float h, float alpha) {
    int frame = 0;
    if (animate && image.count > 1 && image.totalMs > 0) {
        brls::Time nowUs = brls::getCPUTimeUsec();
        int t = (int)(nowUs / 1000 % image.totalMs);
        frame = image.count - 1;
        int left = 0;  // ms until this frame ends
        for (int i = 0; i < image.count; i++) {
            if (t < image.delaysMs[i]) {
                frame = i;
                left = image.delaysMs[i] - t;
                break;
            }
            t -= image.delaysMs[i];
        }
        // The screen is redrawn only when needed: ask for the moment the next frame shows.
        // Over the kept picture of the interface only the emote is drawn again.
        brls::Time at = nowUs + std::max(left, 10) * 1000;
        if (brls::Application::isDrawingOverlays()) brls::Application::requestMovedFrameAt(at);
        else brls::Application::requestFrameAt(at);
    }
    // Scale the whole grid so one frame fills the rectangle, shifted to this frame.
    float sx = w / image.width, sy = h / image.height;
    float cellW = (image.width + SHEET_GAP) * sx, cellH = (image.height + SHEET_GAP) * sy;
    float ox = x - (frame % image.cols) * cellW, oy = y - (frame / image.cols) * cellH;
    return nvgImagePattern(vg, ox, oy, cellW * image.cols, cellH * image.rows, 0, image.texture, alpha);
}

std::string twitchUrl(const std::string& id) {
    if (twitch::demo::enabled()) return "file:///tmp/kappa.png";
    return "https://static-cdn.jtvnw.net/emoticons/v2/" + id + "/default/dark/1.0";
}

namespace {
// 7TV's own account owns the active global set and the seasonal ones. Its list of sets
// is asked each start, so new seasonal sets show up without an app update; each set's
// emotes are kept on disk and refreshed in the background.
void loadOtherGlobalSets(const std::string& globalBody) {
    std::string ownerId, activeId;
    try {
        auto j = nlohmann::json::parse(globalBody);
        activeId = j.value("id", std::string());
        ownerId = j.at("owner").value("id", std::string());
    } catch (...) {
    }
    if (ownerId.empty()) {
        brls::Logger::info("7tv: global set has no owner, no other global sets");
        return;
    }
    std::vector<std::pair<std::string, std::string>> sets;  // id, name
    auto r = http::get("https://7tv.io/v3/users/" + ownerId);
    std::string body = r.ok() ? r.body : disk_cache::text("7tv-owner.json");
    if (r.ok()) disk_cache::saveText("7tv-owner.json", r.body);
    try {
        auto j = nlohmann::json::parse(body);
        for (auto& set : j.value("emote_sets", nlohmann::json::array())) {
            std::string id = set.value("id", std::string()), name = set.value("name", std::string());
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
            // Seasonal / regular global sets only: 7TV's spare copies ("… backup") are left out.
            if (!id.empty() && id != activeId && lower.find("global") != std::string::npos &&
                lower.find("backup") == std::string::npos)
                sets.push_back({id, name});
        }
    } catch (...) {
    }
    std::string names;
    for (auto& s : sets) names += (names.empty() ? "" : ", ") + s.second;
    brls::Logger::info("7tv: other global sets ({}): {} (HTTP {})", sets.size(), names, r.status);
    if (sets.size() > 8) sets.resize(8);
    std::vector<std::pair<std::string, std::unordered_map<std::string, std::string>>> found;
    for (auto& [id, name] : sets) {
        std::string file = "7tv-set-" + id + ".json";
        auto rs = http::get("https://7tv.io/v3/emote-sets/" + id);
        std::string text = rs.ok() ? rs.body : disk_cache::text(file);
        if (rs.ok()) disk_cache::saveText(file, rs.body);
        std::unordered_map<std::string, std::string> map;
        try {
            parse7tvEmotes(nlohmann::json::parse(text).value("emotes", nlohmann::json::array()), map);
        } catch (...) {
        }
        if (!map.empty()) found.push_back({name, std::move(map)});
    }
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::lock_guard<std::mutex> lock(sevenMutex);
    sevenExtra = std::move(found);
    lists++;
}
}  // namespace

namespace {
// A list that did not arrive for want of a connection is asked for again, a few
// times with growing pauses; nothing is remembered as empty meanwhile.
constexpr int LIST_TRIES = 5, LIST_RETRY_MS = 3000;

void withRetries(std::function<void()> load, std::function<bool()> stillWanted, std::function<void()> gaveUp = nullptr,
                 int attempt = 1) {
    runAsync([load, stillWanted, gaveUp, attempt]() {
        try {
            load();
        } catch (const std::exception& e) {
            brls::Logger::warning("7tv: list not loaded ({}), try {}", e.what(), attempt);
            if (attempt >= LIST_TRIES) {
                if (gaveUp) gaveUp();
                return;
            }
            brls::sync([load, stillWanted, gaveUp, attempt]() {
                brls::delay(attempt * LIST_RETRY_MS, [load, stillWanted, gaveUp, attempt]() {
                    if (stillWanted()) withRetries(load, stillWanted, gaveUp, attempt + 1);
                });
            });
        }
    });
}

http::Response getList(const std::string& url) {
    auto r = http::get(url);
    if (r.status >= 500) throw std::runtime_error("HTTP " + std::to_string(r.status));
    return r;
}
}  // namespace

namespace {
// Under sevenMutex.
void takeList(std::unordered_map<std::string, std::string>& list, std::unordered_map<std::string, std::string> map) {
    if (list == map) return;
    list = std::move(map);
    lists++;
}
}  // namespace
int listsVersion() { return lists; }

void load7tvGlobal() {
    static std::atomic<bool> started{false};
    if (started.exchange(true)) return;
    if (twitch::demo::enabled()) {
        std::lock_guard<std::mutex> lock(sevenMutex);
        takeList(sevenGlobal, {{"KEKW", "file:///tmp/kekw.webp"}, {"Pog", "file:///tmp/pog.gif"}});
        return;
    }
    auto load = []() {
        // The list saved last time first (at once), then the fresh one.
        auto parse = [](const std::string& body, std::unordered_map<std::string, std::string>& map, std::string& title) {
            try {
                auto j = nlohmann::json::parse(body);
                parse7tvEmotes(j.value("emotes", nlohmann::json::array()), map);
                title = setName(j);
            } catch (...) {
            }
        };
        std::string saved = disk_cache::text("7tv-global.json");
        if (!saved.empty()) {
            std::unordered_map<std::string, std::string> map;
            std::string title;
            parse(saved, map, title);
            std::lock_guard<std::mutex> lock(sevenMutex);
            takeList(sevenGlobal, std::move(map));
            sevenGlobalTitle = title;
        }
        auto r = getList("https://7tv.io/v3/emote-sets/global");
        std::unordered_map<std::string, std::string> map;
        std::string title;
        if (r.ok()) parse(r.body, map, title);
        if (!map.empty()) disk_cache::saveText("7tv-global.json", r.body);
        else if (!saved.empty()) {  // offline: keep the saved lists
            loadOtherGlobalSets(saved);
            return;
        }
        brls::Logger::info("7tv: {} global emotes, set \"{}\" (HTTP {})", map.size(), title, r.status);
        {
            std::lock_guard<std::mutex> lock(sevenMutex);
            takeList(sevenGlobal, std::move(map));
            sevenGlobalTitle = title;
        }
        loadOtherGlobalSets(r.ok() ? r.body : saved);
    };
    // After the last failed try the next opened chat asks again.
    withRetries(load, []() { return true; }, []() { started = false; });
}

void load7tvChannel(const std::string& twitchUserId) {
    {
        std::lock_guard<std::mutex> lock(sevenMutex);
        sevenChannel.clear();
        sevenChannelTitle.clear();
        sevenChannelId = twitchUserId;
    }
    if (twitchUserId.empty()) return;
    auto load = [twitchUserId]() {
        auto parse = [](const std::string& body, std::unordered_map<std::string, std::string>& map, std::string& title) {
            try {
                auto j = nlohmann::json::parse(body);
                auto set = j.value("emote_set", nlohmann::json::object());
                if (set.is_object()) {
                    parse7tvEmotes(set.value("emotes", nlohmann::json::array()), map);
                    title = setName(set);
                }
                return j.contains("emote_set");  // else something is wrong there, it is not about this channel
            } catch (...) {
                return false;
            }
        };
        std::string name = "7tv-" + twitchUserId + ".json";
        std::string saved = disk_cache::text(name);
        if (!saved.empty()) {
            std::unordered_map<std::string, std::string> map;
            std::string title;
            parse(saved, map, title);
            std::lock_guard<std::mutex> lock(sevenMutex);
            if (sevenChannelId != twitchUserId) return;  // another channel opened meanwhile
            takeList(sevenChannel, std::move(map));
            sevenChannelTitle = title;
        }
        auto r = getList("https://7tv.io/v3/users/twitch/" + twitchUserId);
        std::unordered_map<std::string, std::string> map;
        std::string title;
        // An answer without emotes is an answer too (the channel took them all away);
        // the saved ones stay only when none came that can be read.
        if (r.ok() && parse(r.body, map, title)) disk_cache::saveText(name, r.body);
        else if (!saved.empty()) return;
        brls::Logger::info("7tv: {} channel emotes, set \"{}\" (HTTP {})", map.size(), title, r.status);
        std::lock_guard<std::mutex> lock(sevenMutex);
        if (sevenChannelId != twitchUserId) return;
        takeList(sevenChannel, std::move(map));
        sevenChannelTitle = title;
    };
    withRetries(load, [twitchUserId]() {
        std::lock_guard<std::mutex> lock(sevenMutex);
        return sevenChannelId == twitchUserId;
    });
}

namespace {
std::mutex gifMutex;
std::unordered_map<std::string, std::string> gifPages;  // Tenor page -> its GIF ("" while looking)

std::string lowerAscii(std::string v) {
    for (auto& c : v) c = (char)std::tolower((unsigned char)c);
    return v;
}
// Tenor's small GIF (~220 px) instead of the full one: "...AAAAC/name.gif" -> "AAAAM".
std::string tenorSmall(std::string url) {
    auto at = url.find("AAAAC/");
    if (at != std::string::npos) url.replace(at, 6, "AAAAM/");
    return url;
}
}  // namespace

// Only Giphy and Tenor over https: a link to any other server
// would make every viewer's console ask that server (their address, the home network).
namespace {
std::atomic<int> lookups{0};
}  // namespace
int lookupsVersion() { return lookups; }
void markLookup() { lookups++; }

bool isGifLink(const std::string& word) {
    std::string w = lowerAscii(word);
    if (w.rfind("https://", 0) != 0) return false;
    std::string host = w.substr(8, w.find('/', 8) == std::string::npos ? std::string::npos : w.find('/', 8) - 8);
    auto endsWith = [&](const std::string& tail) {
        return host == tail || (host.size() > tail.size() && host.compare(host.size() - tail.size() - 1, tail.size() + 1, "." + tail) == 0);
    };
    if (endsWith("giphy.com")) return w.find("/gifs/") != std::string::npos || w.find("/media/") != std::string::npos ||
                                      (host == "i.giphy.com" && w.find(".gif") != std::string::npos);
    if (host == "tenor.com" || host == "www.tenor.com") return w.find("/view/") != std::string::npos;
    if (endsWith("tenor.com") && host.rfind("media", 0) == 0) return w.find(".gif") != std::string::npos;
    return false;
}

static std::string findGif(const std::string& link) {
    std::string w = lowerAscii(link);
    std::string path = link.substr(0, link.find_first_of("?#"));
    // Giphy: the 200 px tall copy as WebP (smaller than the same GIF), by the GIF's id.
    if (w.find("giphy.com/") != std::string::npos) {
        std::string id;
        auto media = path.find("/media/");
        if (media != std::string::npos) {
            // /media/<id>/giphy.gif, or /media/<version token>/<id>/giphy.gif: the id is
            // the folder right before the file name.
            std::string rest = path.substr(media + 7);
            auto slash = rest.rfind('/');
            if (slash != std::string::npos) {
                rest = rest.substr(0, slash);
                auto prev = rest.rfind('/');
                id = prev == std::string::npos ? rest : rest.substr(prev + 1);
            }
        } else if (path.find("/gifs/") != std::string::npos) {
            id = path.substr(path.find("/gifs/") + 6);
            id = id.substr(0, id.find('/'));
            auto dash = id.rfind('-');
            if (dash != std::string::npos) id = id.substr(dash + 1);
        } else if (path.size() > 4 && lowerAscii(path).compare(path.size() - 4, 4, ".gif") == 0) {
            id = path.substr(path.rfind('/') + 1);
            id = id.substr(0, id.size() - 4);
        }
        return id.empty() ? "" : "https://media.giphy.com/media/" + id + "/200.webp";
    }
    bool tenorPage = w.find("://tenor.com/") != std::string::npos || w.find("://www.tenor.com/") != std::string::npos;
    if (tenorPage) {
        // A Tenor page: its GIF's address is found in the page (once, in the background).
        std::lock_guard<std::mutex> lock(gifMutex);
        auto it = gifPages.find(link);
        if (it != gifPages.end()) return it->second;
        gifPages[link] = "";
        runAsync([link]() {
            std::string found;
            try {
                auto r = http::get(link, {}, 15000);
                if (r.ok()) {
                    for (size_t at = r.body.find("https://media"); at != std::string::npos;
                         at = r.body.find("https://media", at + 1)) {
                        size_t end = r.body.find_first_of("\\\"' <>", at);
                        std::string url = r.body.substr(at, end == std::string::npos ? std::string::npos : end - at);
                        if (isGifLink(url) && url.size() > 4 && url.compare(url.size() - 4, 4, ".gif") == 0) {
                            found = tenorSmall(url);
                            break;
                        }
                    }
                }
            } catch (...) {
            }
            if (found.empty()) brls::Logger::warning("chat gif: no GIF found on {}", link);
            std::lock_guard<std::mutex> lock(gifMutex);
            gifPages[link] = found;
            lookups++;
        });
        return "";
    }
    return isGifLink(link) ? tenorSmall(link) : "";
}

std::string gifUrl(const std::string& link) {
    std::string url = findGif(link);
    if (!url.empty()) offCard.insert(url);
    return url;
}

namespace {
std::mutex badgeMutex;
std::unordered_map<std::string, std::string> badgesGlobal, badgesChannel;
std::vector<twitch::helix::Cheermote> cheers;  // Bits cheermotes of the channel
}  // namespace

void loadBadges(const std::string& twitchUserId) {
    static std::atomic<int> generation{0};
    static std::atomic<bool> globalLoaded{false};
    int mine;
    {
        std::lock_guard<std::mutex> lock(badgeMutex);
        badgesChannel.clear();
        mine = ++generation;
    }
    if (twitch::demo::enabled()) return;
    runAsync([twitchUserId, mine]() {
        auto fetch = [](const std::string& id) {
            std::unordered_map<std::string, std::string> map;
            try {
                for (auto& [key, url] : twitch::helix::chatBadges(id)) map[key] = url;
            } catch (const std::exception& e) {
                brls::Logger::warning("badges: {} not loaded ({})", id.empty() ? "global" : "channel", e.what());
            }
            return map;
        };
        // Global ones until they once arrive (a failed try is repeated with the next channel).
        if (!globalLoaded) {
            auto map = fetch("");
            if (!map.empty()) {
                globalLoaded = true;
                std::lock_guard<std::mutex> lock(badgeMutex);
                for (auto& [key, url] : map) badgesGlobal[key] = url;
                lookups++;
            }
        }
        if (!twitchUserId.empty()) {
            auto map = fetch(twitchUserId);
            std::lock_guard<std::mutex> lock(badgeMutex);
            if (mine != generation) return;  // another channel opened meanwhile
            badgesChannel = std::move(map);
            lookups++;
        }
        // Twitch's own list has badges the public one lacks (Recap and other
        // new ones): those fill in what is missing, the global ones once.
        static std::atomic<bool> gqlGlobalLoaded{false};
        if (!gqlGlobalLoaded) {
            try {
                auto more = twitch::playback::badges("");
                std::lock_guard<std::mutex> lock(badgeMutex);
                for (auto& [key, url] : more) badgesGlobal.emplace(key, url);
                gqlGlobalLoaded = !more.empty();
                lookups++;
            } catch (const std::exception& e) {
                brls::Logger::warning("badges: Twitch's own global list not loaded ({})", e.what());
            }
        }
        if (!twitchUserId.empty()) {
            try {
                auto more = twitch::playback::badges(twitchUserId);
                std::lock_guard<std::mutex> lock(badgeMutex);
                if (mine != generation) return;
                for (auto& [key, url] : more) badgesChannel.emplace(key, url);
                lookups++;
            } catch (const std::exception& e) {
                brls::Logger::warning("badges: Twitch's own channel list not loaded ({})", e.what());
            }
        }
        if (!twitchUserId.empty()) {
            std::vector<twitch::helix::Cheermote> list;
            try {
                list = twitch::helix::cheermotes(twitchUserId);
            } catch (const std::exception& e) {
                brls::Logger::warning("cheermotes: not loaded ({})", e.what());
            }
            std::lock_guard<std::mutex> lock(badgeMutex);
            if (mine != generation) return;
            cheers = std::move(list);
            lookups++;
        }
        std::lock_guard<std::mutex> lock(badgeMutex);
        brls::Logger::info("badges: {} global, {} channel", badgesGlobal.size(), badgesChannel.size());
    });
}

std::string cheerUrl(const std::string& word, int* amount, std::string* color) {
    size_t digits = word.size();
    while (digits > 0 && std::isdigit((unsigned char)word[digits - 1])) digits--;
    if (digits == 0 || digits == word.size() || word.size() - digits > 7) return "";
    std::string prefix = lowerAscii(word.substr(0, digits));
    int bits = std::atoi(word.c_str() + digits);
    if (bits <= 0) return "";
    std::lock_guard<std::mutex> lock(badgeMutex);
    for (auto& c : cheers) {
        if (lowerAscii(c.prefix) != prefix) continue;
        const twitch::helix::CheerTier* best = nullptr;
        for (auto& t : c.tiers)
            if (t.minBits <= bits) best = &t;
        if (!best) return "";
        if (amount) *amount = bits;
        if (color) *color = best->color;
        return best->url;
    }
    return "";
}

std::string badgeUrl(const std::string& badge) {
    std::lock_guard<std::mutex> lock(badgeMutex);
    auto it = badgesChannel.find(badge);
    if (it != badgesChannel.end()) return it->second;
    it = badgesGlobal.find(badge);
    if (it != badgesGlobal.end()) return it->second;
    // Which badges still have no picture once the lists are in (once each).
    static std::unordered_set<std::string> told;
    if (!badgesGlobal.empty() && told.size() < 50 && told.insert(badge).second)
        brls::Logger::info("badges: no picture for {}", badge);
    return "";
}

std::string find7tv(const std::string& word) {
    std::lock_guard<std::mutex> lock(sevenMutex);
    auto it = sevenChannel.find(word);
    if (it != sevenChannel.end()) return it->second;
    it = sevenGlobal.find(word);
    return it != sevenGlobal.end() ? it->second : "";
}

std::vector<EmoteSet> sets7tv() {
    std::lock_guard<std::mutex> lock(sevenMutex);
    std::vector<EmoteSet> out;
    auto add = [&](const std::unordered_map<std::string, std::string>& map, const std::string& title) {
        if (map.empty()) return;
        EmoteSet set{title, {map.begin(), map.end()}};
        std::sort(set.emotes.begin(), set.emotes.end());
        out.push_back(std::move(set));
    };
    add(sevenChannel, sevenChannelTitle);
    add(sevenGlobal, sevenGlobalTitle.empty() ? "Global Emotes" : sevenGlobalTitle);
    for (auto& [title, map] : sevenExtra) add(map, title);
    return out;
}

void releaseTextures() {
    auto& map = entries();
    for (auto it = map.begin(); it != map.end();) {
        if (!it->second.ready && !it->second.failed) {  // still loading: kept, it finishes by itself
            ++it;
            continue;
        }
        dropTexture(it->second);
        it = map.erase(it);
    }
}

int textureCount() { return textures.load(); }
uint64_t textureBytes() { return texBytes.load(); }

}  // namespace twns::emotes
