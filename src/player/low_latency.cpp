#include "player/low_latency.hpp"

#include "core/http.hpp"
#include "core/opening_trace.hpp"
#include "core/tasks.hpp"
#include "player/broadcast_clock.hpp"
#include "twitch/types.hpp"

#include <borealis/core/logger.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::low_latency {

namespace {

std::mutex mutex;
std::string upstream;  // the playlist being played (one live stream at a time)
bool prefetch = false; // low latency: add the pieces still being made
std::atomic<bool> namedAhead{false};  // the last list had such pieces
int generation = 0;    // part of the local address: a new stream gets a new one
std::atomic<int> port{0};
std::atomic<int> listener{-1};
std::string upstreamBefore;  // the previous address
int startFromEnd = 0;       // live_start_index (as a positive count) mpv was given
double startWall = 0;       // broadcast time of the piece playback started with (s since 1970)
std::string kind;           // of the pieces, see pieceKind()
bool startKnown = false;    // set from the first playlists of a generation
bool pieceAsked = false;    // mpv asked for a piece: the list before that was the one it starts by

// The broadcast time of the piece mpv starts on: the start_from_end-th piece from the
// end of the playlist mpv gets (pieces without a time follow the previous one).
double startTimeOf(const std::string& playlist, int fromEnd) {
    std::istringstream in(playlist);
    std::string line;
    std::vector<double> starts;
    double nextTime = 0, lastStart = 0, lastDuration = 0, duration = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("#EXT-X-PROGRAM-DATE-TIME:", 0) == 0) nextTime = twitch::parseIsoTime(line.substr(25));
        else if (line.rfind("#EXTINF:", 0) == 0) duration = std::atof(line.c_str() + 8);
        else if (!line.empty() && line[0] != '#') {
            double start = nextTime > 0 ? nextTime : lastStart > 0 ? lastStart + lastDuration : 0;
            starts.push_back(start);
            lastStart = start;
            lastDuration = duration;
            nextTime = 0;
        }
    }
    if (starts.empty()) return 0;
    int index = std::max(0, (int)starts.size() - fromEnd);
    return starts[index];
}

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

constexpr int READER_PATIENCE_S = 20;  // a reader that takes nothing for longer must not hold a worker

// The console refuses a buffer now and then («Bad address»: its memory cannot be
// handed over at that moment; probably a page shared with a picture of the video). That is not
// a player who has gone. So everything goes out of whole pages of our own, and a refused part
// is sent again.
constexpr size_t PAGE = 4096, SEND_BYTES = 64 * 1024;
constexpr int REFUSED_FOR_MS = 1000;

unsigned lastSocketResult() {
#ifdef __SWITCH__
    return socketGetLastResult();
#else
    return 0;
#endif
}

/// A connection to the player.
class Outlet {
public:
    explicit Outlet(char* pages) : pages(pages) {}

    void open(int socket) {
        fd = socket;
        refused = 0;
        refusedCode = 0;
    }
    void shut() {
        if (refused > 0)
            brls::Logger::info("local server: the console refused a buffer {} times (code {:#x}, pages at {}), {}", refused, refusedCode, (const void*)pages,
                               gaveUp ? "gave up" : "sent after all");
        gaveUp = false;
        close(fd);
        fd = -1;
    }
    bool send(const char* data, size_t size) {
        for (size_t from = 0; from < size; from += SEND_BYTES) {
            const size_t part = std::min(SEND_BYTES, size - from);
            std::memcpy(pages, data + from, part);
            if (!sendPages(part)) return false;
        }
        return true;
    }
    bool send(const std::string& data) { return send(data.data(), data.size()); }

    int socket() const { return fd; }
    /// The player has closed its end (it sends nothing after its request).
    bool abandoned() const {
        char byte;
        return recv(fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT) == 0;
    }

private:
    bool sendPages(size_t size) {
        size_t sent = 0;
        long long movedAt = nowMs(), refusedAt = 0;
        int waits = 0;
        while (sent < size) {
            ssize_t n = ::send(fd, pages + sent, size - sent, 0);
            if (n > 0) {
                sent += (size_t)n;
                movedAt = nowMs();
                refusedAt = 0;
                continue;
            }
            // Not every failure means that the player has gone. An interrupted call is made again
            // at once, a full socket after a moment, as long as the player may still read.
            const int reason = n < 0 ? errno : 0;
            const unsigned code = reason ? lastSocketResult() : 0;
            if (reason == EINTR) continue;
            const long long stuck = nowMs() - movedAt;
            if ((reason == EAGAIN || reason == EWOULDBLOCK) && stuck < READER_PATIENCE_S * 1000LL) {
                waits++;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            if (reason == EFAULT) {
                if (refused++ == 0) refusedCode = code;
                if (!refusedAt) refusedAt = nowMs();
                if (nowMs() - refusedAt < REFUSED_FOR_MS) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                gaveUp = true;
            }
            brls::Logger::info("local server: the player took {} of {} bytes: errno {} ({}), code {:#x}, {} ms since the last bytes, {} waits",
                               sent, size, reason, reason ? std::strerror(reason) : "closed", code, stuck, waits);
            return false;
        }
        return true;
    }

    char* pages;  // SEND_BYTES of whole pages, kept by the worker
    int fd = -1;
    int refused = 0;
    unsigned refusedCode = 0;
    bool gaveUp = false;
};

std::string decode(const std::string& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] == '%' && i + 2 < v.size()) {
            out += (char)std::stoi(v.substr(i + 1, 2), nullptr, 16);
            i += 2;
        } else out += v[i];
    }
    return out;
}

std::string reply(int status, const std::string& type, const std::string& body) {
    return "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Error") + "\r\nContent-Type: " + type +
           "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

// Ordinary pieces and lists are only counted and written as one line a
// minute; a piece or list that was slow, retried or cut still gets its own line.
struct Summary {
    std::mutex m;
    long long since = 0;
    int pieces = 0, notReady = 0, lists = 0;
    long long firstSum = 0, firstMax = 0, wholeMax = 0, kb = 0, gapMax = 0, answerMax = 0;
} summary;

void flushSummaryLocked(long long now) {
    if (summary.pieces || summary.lists)
        brls::Logger::info("live, last {} s: {} pieces ({} KB, first byte avg {} max {} ms, whole max {} ms, {} not ready "
                           "when asked), {} lists (gap max {} ms, answer max {} ms)",
                           (now - summary.since + 500) / 1000, summary.pieces, summary.kb,
                           summary.pieces ? summary.firstSum / summary.pieces : 0, summary.firstMax, summary.wholeMax,
                           summary.notReady, summary.lists, summary.gapMax, summary.answerMax);
    summary.since = now;
    summary.pieces = summary.notReady = summary.lists = 0;
    summary.firstSum = summary.firstMax = summary.wholeMax = summary.kb = summary.gapMax = summary.answerMax = 0;
}

void countPiece(long long firstByte, long long whole, long long kb, bool notReady) {
    std::lock_guard<std::mutex> lock(summary.m);
    long long now = nowMs();
    if (!summary.since) summary.since = now;
    summary.pieces++;
    summary.kb += kb;
    summary.firstSum += firstByte;
    summary.firstMax = std::max(summary.firstMax, firstByte);
    summary.wholeMax = std::max(summary.wholeMax, whole);
    if (notReady) summary.notReady++;
    if (now - summary.since >= 60000) flushSummaryLocked(now);
}

void countList(long long gap, long long answer) {
    std::lock_guard<std::mutex> lock(summary.m);
    long long now = nowMs();
    if (!summary.since) summary.since = now;
    summary.lists++;
    summary.gapMax = std::max(summary.gapMax, gap);
    summary.answerMax = std::max(summary.answerMax, answer);
    if (now - summary.since >= 60000) flushSummaryLocked(now);
}

// Twitch's "now" and lateness, from the lists.
std::mutex& nowMutex = *new std::mutex;
BroadcastClock& broadcastClock = *new BroadcastClock;
std::string broadcastBefore;  // whose lists the clock has seen

double steadySeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void observeList(const std::string& list, double asked) {
    std::istringstream in(list);
    std::string line, lastUrl;
    double nextTime = 0, lastStart = 0, lastDuration = 0, duration = 0;
    int recording = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("#EXT-X-PROGRAM-DATE-TIME:", 0) == 0) nextTime = twitch::parseIsoTime(line.substr(25));
        else if (line.rfind("#EXT-X-TWITCH-PREFETCH:", 0) == 0) recording++;
        else if (line.rfind("#EXTINF:", 0) == 0) duration = std::atof(line.c_str() + 8);
        else if (!line.empty() && line[0] != '#') {
            double start = nextTime > 0 ? nextTime : lastStart > 0 ? lastStart + lastDuration : 0;
            lastStart = start;
            lastDuration = duration;
            lastUrl = line;
            nextTime = 0;
        }
    }
    if (lastStart <= 0 || lastUrl.empty()) return;
    std::lock_guard<std::mutex> lock(nowMutex);
    broadcastClock.observe(lastUrl, lastStart, lastDuration, asked, steadySeconds(), recording,
                           list.find("#EXT-X-ENDLIST") != std::string::npos);
}

// Nothing of this address is watched any more: its lateness must not show on the next one.
void forgetLateness() {
    std::lock_guard<std::mutex> lock(nowMutex);
    broadcastClock.changeAddress(true);
}

// Low latency: a piece comes byte by byte as Twitch sends it, also while it is still
// being recorded, over a kept-open connection from the shared pool. If it
// breaks, the rest is asked for again from where it stopped (Range), see PIECE_TRIES.
// `sink` gets the bytes in order; it returns false to stop.
struct PieceResult {
    bool complete = false, stopped = false;
    long long firstByte = -1, whole = 0;
    size_t bytes = 0;
    int attempts = 0;
    std::string error;
};

// `startFrom`: bytes already handed on elsewhere (only the rest is fetched).
std::atomic<int> downloading{0};
std::atomic<long long> lastBytesAt{0};  // of any live piece

// How often a piece is asked for at least, and how long after its last byte tries go on
// when the connections break. After that the live edge is several pieces ahead.
constexpr int PIECE_TRIES = 3;
constexpr int PIECE_KEEPS_TRYING_MS = 6000, PIECE_PAUSE_MS = 250;

// `wanted` is asked before every try; `keepTrying`: ms, see PIECE_KEEPS_TRYING_MS.
PieceResult downloadPiece(const std::string& url, const std::function<bool(const char*, size_t)>& sink,
                          size_t startFrom = 0, const std::function<bool()>& wanted = nullptr,
                          long long keepTrying = PIECE_KEEPS_TRYING_MS) {
    PieceResult res;
    res.bytes = startFrom;
    const long long began = nowMs();
    if (downloading++ == 0) lastBytesAt = began;
    long long cameAt = began;  // the last byte
    bool answered = false;     // the last try got an answer that is not the piece: no use to repeat it for long
    auto again = [&] {
        if (res.complete || res.stopped) return false;
        if (wanted && !wanted()) {
            res.stopped = true;
            return false;
        }
        return res.attempts < PIECE_TRIES || (!answered && nowMs() - cameAt < keepTrying);
    };
    for (; again(); res.attempts++) {
        // Refused at once, over and over: a skipped piece costs its whole length, a pause does not.
        if (res.attempts >= PIECE_TRIES) std::this_thread::sleep_for(std::chrono::milliseconds(PIECE_PAUSE_MS));
        answered = false;
        size_t resumeFrom = res.bytes, seen = 0;
        http::Headers headers;
        if (resumeFrom > 0) headers.push_back("Range: bytes=" + std::to_string(resumeFrom) + "-");
        try {
            long status = http::stream(url, headers, 15000, 5000, [&](long code, const char* data, size_t size) {
                lastBytesAt = cameAt = nowMs();
                if (code != 200 && code != 206) return false;
                // A server that ignored Range sends the whole piece again: skip what we have.
                if (code == 200 && resumeFrom > 0) {
                    size_t skip = std::min(size, resumeFrom > seen ? resumeFrom - seen : 0);
                    seen += size;
                    data += skip;
                    size -= skip;
                    if (size == 0) return true;
                }
                if (res.firstByte < 0) res.firstByte = nowMs() - began;
                if (!sink(data, size)) {
                    res.stopped = true;
                    return false;
                }
                res.bytes += size;
                return true;
            });
            if (status == 200 || status == 206) res.complete = !res.stopped;
            else {
                res.error = "HTTP " + std::to_string(status);
                answered = true;
            }
        } catch (const std::exception& e) {
            res.error = e.what();
        }
    }
    downloading--;
    res.whole = nowMs() - began;
    return res;
}

bool sendChunk(Outlet& to, const char* data, size_t size) {
    char head[24];
    int n = std::snprintf(head, sizeof(head), "%zx\r\n", size);
    return to.send(head, (size_t)n) && to.send(data, size) && to.send("\r\n", 2);
}

const char* CHUNKED_HEADER =
    "HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";

// A piece straight from Twitch to mpv (when it was not downloaded ahead). The answer
// begins at once: Twitch sends nothing of a piece it has only announced, and without an
// answer ffmpeg gave the piece up. One that fails is cut short.
void streamPiece(Outlet& to, const std::string& url, long long keepTrying) {
    if (!to.send(CHUNKED_HEADER)) return;
    PieceResult r = downloadPiece(url, [&](const char* data, size_t size) { return sendChunk(to, data, size); }, 0, [&] { return !to.abandoned(); }, keepTrying);
    if (r.complete) {
        to.send("0\r\n\r\n");
        if (r.attempts > 1 || r.firstByte > 2000 || r.whole > 5000)
            brls::Logger::info("live piece: first byte {} ms, whole {} ms, {} KB{}", r.firstByte, r.whole, r.bytes / 1024,
                               r.attempts > 1 ? fmt::format(", {} tries", r.attempts) : "");
        else countPiece(r.firstByte, r.whole, (long long)(r.bytes / 1024), false);
    } else if (r.stopped) {
        brls::Logger::info("live piece: player stopped reading after {} KB", r.bytes / 1024);
    } else {
        brls::Logger::warning("live piece: {} after {} KB, {} tries", r.error, r.bytes / 1024, r.attempts);
    }
}

// ---- Downloading ahead (low latency, 0.10.8) ----
// ffmpeg works one piece at a time and asks for the list of pieces only after the
// current piece is complete, so the list was refreshed every 2.5–4 s and new pieces
// started late (log 17-39-03). Here the server itself asks Twitch for the list every
// 0.5 s and starts downloading each new piece (also those still being recorded) into
// memory at once; mpv then gets what is already there at once and the rest as it comes.
// Each piece is downloaded once. Stops when mpv has asked nothing for a few seconds
// (pause, leaving the player).
// The pieces are the biggest blocks that come and go, a megabyte every second or
// two. Taken from the heap each time, they left holes that small things settled in, and
// the heap kept growing. So their buffers are used again and again.
constexpr int PIECE_LOADERS = 3;
constexpr size_t KEEP_PIECES = 5;
constexpr size_t PIECE_BUFFER_STEP = 1u << 20, PIECE_RESERVE_MAX = 4u << 20;
std::mutex& spareMutex = *new std::mutex;
std::vector<std::string>& spareBuffers = *new std::vector<std::string>;

/// An empty string with room for `size` bytes.
std::string takeBuffer(size_t size) {
    std::string buffer;
    {
        std::lock_guard<std::mutex> lock(spareMutex);
        for (auto& spare : spareBuffers)
            if (spare.capacity() >= size) {
                buffer.swap(spare);
                spare.swap(spareBuffers.back());
                spareBuffers.pop_back();
                break;
            }
    }
    if (buffer.capacity() < size) {
        // Each block taken anew from the heap is told, to compare with its growth.
        size_t spares, largest = 0;
        {
            std::lock_guard<std::mutex> lock(spareMutex);
            spares = spareBuffers.size();
            for (auto& spare : spareBuffers) largest = std::max(largest, spare.capacity());
        }
        brls::Logger::info("live: a new piece buffer for {} KB; {} spare ones, the largest {} KB", size / 1024, spares, largest / 1024);
        buffer.reserve((size + PIECE_BUFFER_STEP - 1) / PIECE_BUFFER_STEP * PIECE_BUFFER_STEP);
    }
    buffer.clear();
    return buffer;
}

void giveBuffer(std::string&& buffer) {
    if (buffer.capacity() < PIECE_BUFFER_STEP) return;
    std::lock_guard<std::mutex> lock(spareMutex);
    if (spareBuffers.size() < KEEP_PIECES + PIECE_LOADERS) spareBuffers.push_back(std::move(buffer));
    else spareBuffers.front().swap(buffer);  // the older one goes: sizes follow the stream
}

struct Piece {
    ~Piece() { giveBuffer(std::move(data)); }
    std::string url;
    std::mutex m;
    std::condition_variable cv;
    std::string data;
    bool done = false, failed = false, cancelled = false;
    long long listedAt = 0;  // when it showed up in the list (ms)
    PieceResult result;
    std::function<void()> onDone;  // called by the loader once downloaded (warm())
};

std::atomic<size_t> lastPieceBytes{0};  // the size of the last whole piece
std::mutex& aheadMutex = *new std::mutex;
std::condition_variable& aheadReady = *new std::condition_variable;
std::deque<std::shared_ptr<Piece>>& pieces = *new std::deque<std::shared_ptr<Piece>>;  // newest last
std::deque<std::shared_ptr<Piece>>& toLoad = *new std::deque<std::shared_ptr<Piece>>;
std::string aheadList;          // newest list from Twitch (raw)
long long aheadListAt = 0;      // when it arrived (ms)
int aheadGeneration = -1;       // the stream it belongs to
std::string aheadUpstream;      // its address
std::atomic<long long> lastAsked{0};  // mpv's last request (ms)
std::atomic<bool> loadersRunning{false};

std::shared_ptr<Piece> findPiece(const std::string& url) {
    std::lock_guard<std::mutex> lock(aheadMutex);
    for (auto& p : pieces)
        if (p->url == url) return p;
    return nullptr;
}

// The first pieces of a stream that is opened again, downloaded while the
// old picture still plays (see warm()). Kept 30 s; mpv takes them like ahead pieces.
std::mutex& warmMutex = *new std::mutex;
std::vector<std::shared_ptr<Piece>>& warmPieces = *new std::vector<std::shared_ptr<Piece>>;

int warmLeft = 0;  // times a stream was left, under warmMutex: what was asked for before is not kept
constexpr long long WARM_MS = 30000;

std::shared_ptr<Piece> findWarm(const std::string& url) {
    std::lock_guard<std::mutex> lock(warmMutex);
    for (auto& p : warmPieces)
        if (p->url == url && nowMs() - p->listedAt < WARM_MS) return p;
    return nullptr;
}

// The buffers go back to the spare ones; whoever still reads a piece holds it.
void dropOldWarm() {
    std::lock_guard<std::mutex> lock(warmMutex);
    const auto old = [](const std::shared_ptr<Piece>& p) { return nowMs() - p->listedAt >= WARM_MS; };
    warmPieces.erase(std::remove_if(warmPieces.begin(), warmPieces.end(), old), warmPieces.end());
}

void downloadInto(const std::shared_ptr<Piece>& piece) {
    size_t reserved = 0;
    {
        // A little bigger than the last whole piece: most fit without growing.
        std::lock_guard<std::mutex> lock(piece->m);
        size_t last = lastPieceBytes.load();
        if (!piece->cancelled) piece->data = takeBuffer(std::min(PIECE_RESERVE_MAX, std::max(PIECE_BUFFER_STEP, last + last / 4)));
        reserved = piece->data.capacity();
    }
    PieceResult r = downloadPiece(piece->url, [&](const char* data, size_t size) {
        std::lock_guard<std::mutex> lock(piece->m);
        if (piece->cancelled) return false;
        piece->data.append(data, size);
        piece->cv.notify_all();
        return true;
    }, 0, [&] {
        std::lock_guard<std::mutex> lock(piece->m);
        return !piece->cancelled;
    });
    std::lock_guard<std::mutex> lock(piece->m);
    if (reserved > 0 && piece->data.capacity() > reserved)
        brls::Logger::info("live: a piece of {} KB outgrew its buffer of {} KB, now {} KB", piece->data.size() / 1024, reserved / 1024, piece->data.capacity() / 1024);
    if (r.complete) lastPieceBytes = piece->data.size();
    piece->result = r;
    piece->done = true;
    piece->failed = !r.complete;
    piece->cv.notify_all();
}

void loadPieces() {
    while (true) {
        std::shared_ptr<Piece> piece;
        {
            std::unique_lock<std::mutex> lock(aheadMutex);
            aheadReady.wait(lock, [] { return !toLoad.empty(); });
            piece = toLoad.front();
            toLoad.pop_front();
        }
        downloadInto(piece);
        if (piece->onDone) piece->onDone();
    }
}

// The piece addresses of a list: finished ones and those still being recorded.
std::vector<std::string> pieceUrls(const std::string& list) {
    std::vector<std::string> urls;
    std::istringstream in(list);
    std::string line;
    const std::string tag = "#EXT-X-TWITCH-PREFETCH:";
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind(tag, 0) == 0) urls.push_back(line.substr(tag.size()));
        else if (!line.empty() && line[0] != '#') urls.push_back(line);
    }
    return urls;
}

void watchList() {
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        dropOldWarm();
        std::string url;
        int gen;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!prefetch) continue;
            url = upstream;
            gen = generation;
        }
        if (url.empty() || nowMs() - lastAsked.load() > 5000) continue;  // paused or left
        http::Response r;
        const double listAsked = steadySeconds();
        try {
            r = http::get(url, {}, 3000);
        } catch (const std::exception&) {
            continue;
        }
        if (!r.ok()) continue;
        observeList(r.body, listAsked);
        std::vector<std::string> urls = pieceUrls(r.body);
        std::lock_guard<std::mutex> lock(aheadMutex);
        {
            // The player may have been left while the list was on its way: nothing would free
            // the pieces taken for it (after leave() has cleaned up).
            std::lock_guard<std::mutex> still(mutex);
            if (!prefetch) continue;
        }
        if (gen != aheadGeneration && url == aheadUpstream) {
            // Play after a pause on the same stream: the pieces already downloaded are
            // the very ones mpv asks for again. Cancelling them cut pieces mpv was being
            // given (0.10.8: corrupt packets, ~4 s skipped).
            aheadGeneration = gen;
        } else if (gen != aheadGeneration) {
            aheadUpstream = url;
            for (auto& p : pieces) {
                std::lock_guard<std::mutex> pl(p->m);
                p->cancelled = true;
            }
            pieces.clear();
            toLoad.clear();
            aheadGeneration = gen;
            // Only what is new from now on: mpv starts on the last pieces itself.
        }
        aheadList = r.body;
        aheadListAt = nowMs();
        // New pieces at the end of the list (the newest 3 at most; older ones mpv has).
        size_t from = urls.size() > 3 ? urls.size() - 3 : 0;
        for (size_t i = from; i < urls.size(); i++) {
            bool known = false;
            for (auto& p : pieces)
                if (p->url == urls[i]) known = true;
            if (known || findWarm(urls[i])) continue;
            auto p = std::make_shared<Piece>();
            p->url = urls[i];
            p->listedAt = nowMs();
            pieces.push_back(p);
            toLoad.push_back(p);
            aheadReady.notify_one();
        }
        while (pieces.size() > KEEP_PIECES) {
            {
                std::lock_guard<std::mutex> pl(pieces.front()->m);
                pieces.front()->cancelled = true;
            }
            pieces.pop_front();
        }
    }
}

// Hands mpv a piece that is (being) downloaded ahead: what is there at once, the rest
// as it arrives. False when that download failed before a byte (then fetch directly).
bool servePiece(Outlet& to, const std::shared_ptr<Piece>& piece) {
    const long long asked = nowMs();
    size_t sent = 0, readyAtAsk;
    {
        std::lock_guard<std::mutex> lock(piece->m);
        readyAtAsk = piece->data.size();
        if (piece->failed && readyAtAsk == 0) return false;
    }
    if (!to.send(CHUNKED_HEADER)) return true;
    constexpr size_t PART = 64 * 1024;
    std::string part;
    bool ok = false, clientGone = false;
    while (true) {
        {
            std::unique_lock<std::mutex> lock(piece->m);
            piece->cv.wait_for(lock, std::chrono::seconds(20),
                               [&] { return piece->data.size() > sent || piece->done || piece->cancelled; });
            if (piece->data.size() > sent) part.assign(piece->data, sent, PART);
            else {
                ok = piece->done && !piece->failed;
                break;
            }
        }
        if (!sendChunk(to, part.data(), part.size())) {
            clientGone = true;
            break;
        }
        sent += part.size();
    }
    // The download ahead stopped halfway (cancelled, failed, stuck): mpv must still get
    // a whole piece, so the rest comes straight from Twitch from the same byte on.
    bool resumed = false;
    if (!ok && !clientGone) {
        // The download ahead has already used up its time on broken connections.
        bool failedAhead;
        {
            std::lock_guard<std::mutex> lock(piece->m);
            failedAhead = piece->failed && !piece->cancelled;
        }
        PieceResult rest = downloadPiece(piece->url, [&](const char* data, size_t size) {
            if (!sendChunk(to, data, size)) return false;
            sent += size;
            return true;
        }, sent, [&] { return !to.abandoned(); }, failedAhead ? 0 : PIECE_KEEPS_TRYING_MS);
        ok = rest.complete;
        resumed = true;
    }
    if (ok) to.send("0\r\n\r\n");
    PieceResult r;
    {
        std::lock_guard<std::mutex> lock(piece->m);
        r = piece->result;
    }
    if (ok && !resumed && r.attempts <= 1 && r.firstByte <= 2000 && r.whole <= 5000) {
        countPiece(r.firstByte, r.whole, (long long)(sent / 1024), readyAtAsk == 0);
        // A piece the player had to wait for is an event of its own (the
        // download starts when the piece is listed).
        if (readyAtAsk == 0) {
            long long waited = std::max(0LL, (long long)(piece->listedAt + r.firstByte - asked));
            brls::Logger::info("live piece not ready when the player asked: waited ~{} ms for its first byte, whole {} ms, {} KB",
                               waited, r.whole, sent / 1024);
        }
        return true;
    }
    brls::Logger::info("live piece (ahead): listed {} ms before mpv asked, {} KB ready then; first byte {} ms, whole {} ms, {} KB{}{}",
                       asked - piece->listedAt, readyAtAsk / 1024, r.firstByte, r.whole, sent / 1024,
                       r.attempts > 1 ? fmt::format(", {} tries", r.attempts) : "",
                       ok ? (resumed ? ", rest fetched directly" : "") : clientGone ? ", player stopped reading" : ", cut");
    return true;
}

// The header of an fMP4 stream (#EXT-X-MAP). Without it mpv plays nothing, so it
// is tried a few times and kept: ffmpeg asks for it again at each reopening. A stream has
// one, another comes with an advert.
constexpr size_t KEEP_HEADERS = 4;
constexpr int HEADER_TRIES = 3, HEADER_RETRY_MS = 250;
std::mutex& headersMutex = *new std::mutex;
std::deque<std::pair<std::string, std::string>>& headers = *new std::deque<std::pair<std::string, std::string>>;  // address, bytes

std::string streamHeader(const std::string& url) {
    {
        std::lock_guard<std::mutex> lock(headersMutex);
        for (auto& [address, bytes] : headers)
            if (address == url) return bytes;
    }
    for (int attempt = 1; attempt <= HEADER_TRIES; attempt++) {
        if (attempt > 1) std::this_thread::sleep_for(std::chrono::milliseconds(HEADER_RETRY_MS));
        try {
            auto r = http::get(url, {}, 5000);
            if (r.ok() && !r.body.empty()) {
                brls::Logger::info("live: fMP4 header, {} bytes, try {}", r.body.size(), attempt);
                std::lock_guard<std::mutex> lock(headersMutex);
                headers.emplace_back(url, r.body);
                while (headers.size() > KEEP_HEADERS) headers.pop_front();
                return r.body;
            }
            brls::Logger::warning("live: fMP4 header HTTP {} ({} bytes), try {}", r.status, r.body.size(), attempt);
        } catch (const std::exception& e) {
            brls::Logger::warning("live: fMP4 header: {}, try {}", e.what(), attempt);
        }
    }
    return "";
}

void serve(Outlet& to) {
    // Only the request line matters ("GET /ll<generation>.m3u8 HTTP/1.1"). An encoded
    // Twitch address in it can be over 1 KB (ffmpeg's own limit is 4 KB).
    char buf[5120];
    ssize_t n = recv(to.socket(), buf, sizeof(buf) - 1, 0);
    std::string path, url;
    bool withPrefetch = false;
    int servedGeneration = -1;
    if (n > 0) {
        buf[n] = 0;
        std::string line(buf, strcspn(buf, "\r\n"));
        size_t a = line.find(' '), b = line.rfind(' ');
        if (a != std::string::npos && b > a) path = line.substr(a + 1, b - a - 1);
        std::lock_guard<std::mutex> lock(mutex);
        if (path == "/ll" + std::to_string(generation) + ".m3u8") url = upstream;
        withPrefetch = prefetch;
        servedGeneration = generation;
    }
    if (path.rfind("/live?u=", 0) == 0) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            pieceAsked = true;
        }
        lastAsked = nowMs();
        std::string piece = decode(path.substr(8));
        // A piece fetched for reopening (whole already) before one being downloaded ahead.
        auto ahead = findWarm(piece);
        if (!ahead) ahead = findPiece(piece);
        // A download ahead that failed has already used up its time on broken connections.
        if (!ahead) streamPiece(to, piece, PIECE_KEEPS_TRYING_MS);
        else if (!servePiece(to, ahead)) streamPiece(to, piece, 0);
        to.shut();
        return;
    }
    std::string out;
    if (path.rfind("/init?u=", 0) == 0) {
        std::string header = streamHeader(decode(path.substr(8)));
        out = header.empty() ? reply(404, "text/plain", "") : reply(200, "video/mp4", header);
    } else if (path.rfind("/seg?u=", 0) == 0) {
        // A whole piece of video, tried twice: a connection that broke halfway gave
        // ffmpeg a cut piece (green and blocky pictures, 0.9.3). A piece that still
        // fails is left out (ffmpeg skips it) instead of being shown broken.
        std::string segment = decode(path.substr(7));
        {
            std::lock_guard<std::mutex> lock(mutex);
            pieceAsked = true;
        }
        if (auto warmed = findWarm(segment); warmed && servePiece(to, warmed)) {
            to.shut();
            return;
        }
        http::Response r;
        for (int attempt = 0; attempt < 2; attempt++) {
            try {
                r = http::get(segment, {}, 8000);
                if (r.ok() && !r.body.empty()) break;
                brls::Logger::warning("live piece: HTTP {} ({} bytes), attempt {}", r.status, r.body.size(), attempt + 1);
            } catch (const std::exception& e) {
                r = {};
                brls::Logger::warning("live piece: {}, attempt {}", e.what(), attempt + 1);
            }
        }
        out = r.ok() && !r.body.empty() ? reply(200, "video/mp2t", r.body) : reply(404, "text/plain", "");
    } else if (url.empty()) {
        out = reply(404, "text/plain", "");
    } else {
        const long long asked = nowMs();
        http::Response r;
        bool fromAhead = false;
        if (withPrefetch) {
            lastAsked = asked;
            // The list the server got itself less than a second ago: no waiting.
            std::lock_guard<std::mutex> lock(aheadMutex);
            if (aheadGeneration == servedGeneration && asked - aheadListAt < 1000 && !aheadList.empty()) {
                r.status = 200;
                r.body = aheadList;
                fromAhead = true;
            }
        }
        if (!fromAhead) {
            const double listAsked = steadySeconds();
            r = http::get(url, {}, 8000);
            if (r.ok()) observeList(r.body, listAsked);
        }
        if (!r.ok()) out = reply(r.status > 0 ? (int)r.status : 502, "text/plain", "");
        else {
            std::string text = rewrite(r.body, withPrefetch);
            // When ffmpeg asks for the list of pieces and what Twitch had then:
            // a stall with pieces arriving in time means the list was asked for late.
            if (withPrefetch) {
                static std::atomic<long long> lastListAt{0};
                long long sequence = -1;
                int pieces = 0, ahead = 0;
                std::istringstream in(r.body);
                std::string line;
                while (std::getline(in, line)) {
                    if (line.rfind("#EXT-X-MEDIA-SEQUENCE:", 0) == 0) sequence = std::atoll(line.c_str() + 22);
                    else if (line.rfind("#EXT-X-TWITCH-PREFETCH:", 0) == 0) ahead++;
                    else if (!line.empty() && line[0] != '#') pieces++;
                }
                namedAhead = ahead > 0;
                long long gap = lastListAt.load() ? asked - lastListAt.load() : 0, answer = nowMs() - asked;
                if (gap > 3000 || answer > 500)
                    brls::Logger::info("live list{}: {} ms after the previous, answered in {} ms, newest piece {} (+{} being recorded)",
                                       fromAhead ? " (ahead)" : "", gap, answer, sequence >= 0 ? sequence + pieces - 1 : -1,
                                       ahead);
                else countList(gap, answer);
                lastListAt.store(asked);
            }
            // The playlist before the first piece fixes where playback starts. mpv
            // asks for it twice, and a new piece may come in between: then a whole piece off.
            std::lock_guard<std::mutex> lock(mutex);
            if (servedGeneration == generation && !(startKnown && pieceAsked)) startWall = startTimeOf(text, startFromEnd);
            if (servedGeneration == generation && !startKnown) {
                startKnown = true;
                kind = r.body.find("#EXT-X-MAP:") != std::string::npos ? "fMP4" : "ts";
                brls::Logger::info("live: pieces are {}", kind);
            }
            out = reply(200, "application/vnd.apple.mpegurl", text);
        }
    }
    to.send(out);
    to.shut();
}

// Requests are answered in parallel: ffmpeg asks for the next piece early and
// reads it only after the playlist was reloaded, so one-at-a-time serving made both
// wait on each other (0.9.4: "Failed to open segment" every 15 s). One thread
// accepts, a few workers answer. All are kept for the whole run and never joined
// (the app leaves with _Exit; detach is not available on the Switch).
// Six: in low latency a worker stays with a piece until it is recorded (~2 s), and
// ffmpeg may already wait on the next piece and the playlist.
constexpr int WORKERS = 6;
// Never destroyed: the threads that use them live until the app ends.
std::mutex& queueMutex = *new std::mutex;
std::condition_variable& queueReady = *new std::condition_variable;
std::deque<int>& waiting = *new std::deque<int>;

void work() {
    char* pages = static_cast<char*>(std::aligned_alloc(PAGE, SEND_BYTES));
    if (!pages) return brls::Logger::error("local playlist server: no memory for a worker");
    Outlet to(pages);  // both live as long as the app
    while (true) {
        int fd;
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            queueReady.wait(lock, [] { return !waiting.empty(); });
            fd = waiting.front();
            waiting.pop_front();
        }
        to.open(fd);
        try {
            serve(to);
        } catch (const std::exception& e) {
            brls::Logger::warning("local playlist server: {}", e.what());
            to.send(reply(502, "text/plain", ""));
            to.shut();
        }
    }
}

void loop() {
    while (true) {
        int fd = accept(listener.load(), nullptr, nullptr);
        if (fd < 0) {
            // The listening socket died (the console slept: 0.10.5 answered "Connection
            // refused" after waking); wrap() opens a new one. Never spin here.
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        timeval rt{5, 0}, st{READER_PATIENCE_S, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof(rt));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof(st));
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            waiting.push_back(fd);
        }
        queueReady.notify_one();
    }
}

// A loopback socket listening on a free port; -1 when it cannot be made.
int openListener(int& boundPort) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (sockaddr*)&addr, sizeof(addr)) < 0 || listen(fd, 16) < 0) {
        close(fd);
        return -1;
    }
    socklen_t len = sizeof(addr);
    getsockname(fd, (sockaddr*)&addr, &len);
    boundPort = ntohs(addr.sin_port);
    return fd;
}

bool startAcceptor() {
    try {
        new std::thread(loop);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// From the UI thread (wrap) and from a worker (warm), whichever comes first. What could not be
// made is tried again with the next stream; what works stays for the whole run on
// purpose. Without the acceptor or any worker, mpv plays Twitch directly.
bool start() {
    static std::mutex& one = *new std::mutex;
    static int workers = 0;
    static bool accepting = false;
    std::lock_guard<std::mutex> lock(one);
    if (accepting) return true;
    if (listener.load() < 0) {
        int p = 0;
        int fd = openListener(p);
        if (fd < 0) {
            brls::Logger::warning("local playlist server: no socket (errno {})", errno);
            return false;
        }
        port = p;
        listener = fd;
    }
    try {
        for (; workers < WORKERS; workers++) new std::thread(work);
    } catch (const std::exception& e) {
        brls::Logger::warning("local playlist server: only {} workers ({})", workers, e.what());
    }
    if (workers == 0 || !startAcceptor()) return false;
    accepting = true;
    // Downloading ahead; without these threads mpv's requests go to Twitch as before.
    try {
        for (int i = 0; i < PIECE_LOADERS; i++) new std::thread(loadPieces);
        loadersRunning = true;
        new std::thread(watchList);
    } catch (const std::exception& e) {
        brls::Logger::warning("local playlist server: no downloading ahead ({})", e.what());
    }
    brls::Logger::info("local playlist server on port {}", port.load());
    return true;
}

}  // namespace

bool selfTest();

namespace {

// After the console slept the listening socket is dead: open a new one (new port).
// If the acceptor still waits on the old socket, a second acceptor takes over.
bool reopen() {
    int p = 0;
    int fd = openListener(p);
    if (fd < 0) return false;
    int old = listener.exchange(fd);
    port = p;
    if (old >= 0) close(old);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (selfTest()) return true;
    startAcceptor();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return selfTest();
}

}  // namespace

std::string rewrite(const std::string& playlist, bool withPrefetch) {
    std::istringstream in(playlist);
    std::string line, out, duration = "2.000";
    const std::string tag = "#EXT-X-TWITCH-PREFETCH:";
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("#EXTINF:", 0) == 0) {
            size_t comma = line.find(',');
            duration = line.substr(8, comma == std::string::npos ? std::string::npos : comma - 8);
        }
        const std::string local = "http://127.0.0.1:" + std::to_string(port.load());
        if (line.rfind(tag, 0) == 0) {
            // Low latency: the pieces still being recorded, passed on as they arrive.
            // Both of them, also when they are 4 s long: one fewer starts a whole
            // piece further from live.
            if (withPrefetch)
                out += "#EXTINF:" + duration + ",live\n" + local + "/live?u=" + http::encode(line.substr(tag.size())) + "\n";
            continue;
        }
        // The fMP4 header comes through this server too. One given as a part of
        // a file (BYTERANGE, not seen on Twitch) stays as it is: ranges are not served here.
        static const std::string MAP = "#EXT-X-MAP:", URI = "URI=\"http";
        if (line.rfind(MAP, 0) == 0 && line.find("BYTERANGE=") == std::string::npos) {
            size_t from = line.find(URI);
            if (from != std::string::npos) {
                from += 5;  // after URI="
                size_t to = line.find('"', from);
                if (to != std::string::npos) line = line.substr(0, from) + local + "/init?u=" + http::encode(line.substr(from, to - from)) + line.substr(to);
            }
        }
        if (withPrefetch && !line.empty() && line[0] != '#' && line.rfind("http", 0) == 0) {
            out += local + "/live?u=" + http::encode(line) + "\n";
            continue;
        }
        // Normal delay: every piece comes through this server whole (see serve()).
        if (!withPrefetch && !line.empty() && line[0] != '#' && line.rfind("http", 0) == 0) {
            out += local + "/seg?u=" + http::encode(line) + "\n";
            continue;
        }
        out += line + "\n";
    }
    return out;
}

bool selfTest() {
    // The server must answer before playback goes through it; otherwise mpv plays
    // Twitch directly.
    opening_trace::StepTimes times;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    times.mark("socket");
    timeval tv{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port.load());
    bool ok = false;
    const bool connected = connect(fd, (sockaddr*)&addr, sizeof(addr)) == 0;
    times.mark("connect");
    if (connected) {
        const char* ask = "GET /ping HTTP/1.1\r\n\r\n";
        send(fd, ask, std::strlen(ask), 0);
        times.mark("send");
        char buf[64];
        ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
        times.mark("recv");
        ok = n > 9 && std::strncmp(buf, "HTTP/1.1 ", 9) == 0;
    }
    close(fd);
    times.mark("close");
    if (opening_trace::on()) brls::Logger::info("opening: the local server {}: {}", ok ? "answers" : "does not answer", times.text());
    return ok;
}

std::string wrap(const std::string& playlistUrl, const std::string& broadcast, bool withPrefetch, int liveStartFromEnd) {
    static bool answered = false;  // once in this run
    // A server that is there but silent costs seconds on the UI thread each time.
    constexpr int MOST_FAILURES = 3;
    static int failures = 0;
    forgetLateness();
    if (!answered && failures >= MOST_FAILURES) return "";
    if (!start()) return "";
    if (!selfTest()) {
        const bool ok = reopen();
        brls::Logger::warning("local playlist server {}: {}", answered ? "stopped answering (console slept?)" : "does not answer",
                              ok ? fmt::format("reopened on port {}", port.load()) : "playing directly this time");
        if (!ok) {
            failures++;
            return "";
        }
    }
    if (!answered) brls::Logger::info("local playlist server: ready");
    answered = true;
    std::lock_guard<std::mutex> lock(mutex);
    upstream = playlistUrl;
    prefetch = withPrefetch;
    startFromEnd = liveStartFromEnd;
    startKnown = pieceAsked = false;
    namedAhead = false;
    kind.clear();
    startWall = 0;
    if (playlistUrl != upstreamBefore || broadcast != broadcastBefore) {
        std::lock_guard<std::mutex> nl(nowMutex);
        broadcastClock.changeAddress(!broadcast.empty() && broadcast == broadcastBefore);
        broadcastBefore = broadcast;
    }
    upstreamBefore = playlistUrl;
    generation++;
    return "http://127.0.0.1:" + std::to_string(port.load()) + "/ll" + std::to_string(generation) + ".m3u8";
}

void warm(const std::string& playlistUrl, bool withPrefetch, int liveStartFromEnd, std::function<void()> done) {
    int left;
    {
        std::lock_guard<std::mutex> lock(warmMutex);
        left = warmLeft;
    }
    runAsync([playlistUrl, withPrefetch, liveStartFromEnd, done, left]() {
        long long began = nowMs();
        try {
            start();
            auto r = http::get(playlistUrl, {}, 5000);
            if (r.ok()) {
                // The pieces as mpv will see them (the rewritten list), and the one it
                // starts on: liveStartFromEnd from the end. Also the next one, in case
                // the list grows by a piece before mpv asks.
                std::vector<std::string> urls;
                std::istringstream in(rewrite(r.body, withPrefetch));
                std::string line;
                while (std::getline(in, line)) {
                    auto u = line.find("?u=");
                    if (line.rfind("http://127.0.0.1", 0) == 0 && u != std::string::npos) urls.push_back(decode(line.substr(u + 3)));
                }
                int first = std::max(0, (int)urls.size() - std::max(1, liveStartFromEnd));
                std::vector<std::shared_ptr<Piece>> fresh;
                for (int i = first; i < (int)urls.size() && i < first + 2; i++) {
                    auto p = std::make_shared<Piece>();
                    p->url = urls[i];
                    p->listedAt = nowMs();
                    fresh.push_back(p);
                }
                {
                    std::lock_guard<std::mutex> lock(warmMutex);
                    if (left != warmLeft) return;  // the player closed meanwhile
                    for (auto& old : warmPieces) {
                        std::lock_guard<std::mutex> pl(old->m);
                        old->cancelled = true;
                    }
                    warmPieces = fresh;
                }
                // Downloaded by the server's own loaders (not on the app's two workers,
                // which chat and pages need meanwhile); `done` once the first is in memory.
                if (!fresh.empty() && loadersRunning) {
                    Piece* lead = fresh[0].get();  // alive while its loader calls this (no cycle)
                    lead->onDone = [lead, began, done]() {
                        brls::Logger::info("live: first piece in memory after {} ms ({} KB{})", nowMs() - began,
                                           lead->data.size() / 1024, lead->failed ? ", not complete" : "");
                        if (done) done();
                    };
                    {
                        std::lock_guard<std::mutex> lock(aheadMutex);
                        for (auto& p : fresh) toLoad.push_front(p);  // before pieces of the old stream
                        std::reverse(toLoad.begin(), toLoad.begin() + fresh.size());
                    }
                    aheadReady.notify_all();
                    return;  // `done` comes from the loader
                }
            } else {
                brls::Logger::warning("live: ahead of the opening, list HTTP {}", r.status);
            }
        } catch (const std::exception& e) {
            brls::Logger::warning("live: ahead of the opening, list failed ({})", e.what());
        }
        if (done) done();
    });
}

void leave() {
    forgetLateness();
    {
        std::lock_guard<std::mutex> lock(mutex);
        prefetch = false;  // until the next stream asks for it
    }
    std::deque<std::shared_ptr<Piece>> gone;  // freed after the lock
    {
        std::lock_guard<std::mutex> lock(aheadMutex);
        for (auto& p : pieces) {
            std::lock_guard<std::mutex> pl(p->m);
            p->cancelled = true;
        }
        gone.swap(pieces);
        toLoad.clear();
        aheadGeneration = -1;
        aheadUpstream.clear();
        aheadList.clear();
    }
    gone.clear();
    std::vector<std::shared_ptr<Piece>> warm;
    {
        std::lock_guard<std::mutex> lock(warmMutex);
        warmLeft++;
        warm.swap(warmPieces);
    }
    for (auto& p : warm) {
        std::lock_guard<std::mutex> pl(p->m);
        p->cancelled = true;
    }
    warm.clear();
    std::lock_guard<std::mutex> lock(spareMutex);
    std::vector<std::string>().swap(spareBuffers);
}

long long silentMs() { return downloading > 0 ? nowMs() - lastBytesAt : 0; }

double twitchNow() {
    std::lock_guard<std::mutex> lock(nowMutex);
    return broadcastClock.now(steadySeconds());
}

double twitchLate() {
    std::lock_guard<std::mutex> lock(nowMutex);
    double late = broadcastClock.late();
    return late >= broadcastClock.lateFrom() ? late : 0;
}

std::string pieceKind() {
    std::lock_guard<std::mutex> lock(mutex);
    return kind;
}

bool twitchEnding() {
    std::lock_guard<std::mutex> lock(nowMutex);
    return broadcastClock.ending();
}

double newestEdge() {
    std::lock_guard<std::mutex> lock(nowMutex);
    return broadcastClock.newestEdge();
}

bool piecesAhead() { return namedAhead; }

double pieceSeconds() {
    std::lock_guard<std::mutex> lock(nowMutex);
    return broadcastClock.pieceSeconds();
}

double startTime() {
    std::lock_guard<std::mutex> lock(mutex);
    return startWall;
}

}  // namespace twns::low_latency
