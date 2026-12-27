#include "core/log.hpp"

#include "core/app_place.hpp"

#include <borealis/core/logger.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <thread>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::log {

std::string folder() {
#ifdef __SWITCH__
    return place::programFolder();
#else
    return ".";
#endif
}

namespace {

std::FILE* file = nullptr;
std::time_t openedAt = 0;

void raw(const char* text) {
    if (!file) return;
    std::fputs(text, file);
    std::fflush(file);
}

std::thread::id mainThread;

// A line written from the drawing thread must not wait for the SD card.
// Lines go into `pending` (memory only); the writer thread puts them in the file and
// flushes it every few seconds, on stop(), before reading the log back and on a crash.
std::mutex queueMutex;   // guards pending, stopping
std::mutex writeMutex;   // one batch at a time into the file, in order
std::condition_variable queueWake;
std::string pending;
bool stopping = false;
std::thread* writer = nullptr;
constexpr auto FLUSH_EVERY = std::chrono::seconds(3);
constexpr size_t FLUSH_SIZE = 32 * 1024;  // or sooner, when this much is waiting

void drain() {
    std::lock_guard<std::mutex> w(writeMutex);
    std::string batch;
    {
        std::lock_guard<std::mutex> q(queueMutex);
        batch.swap(pending);
    }
    if (batch.empty() || !file) return;
    std::fwrite(batch.data(), 1, batch.size(), file);
    std::fflush(file);
}

void writerLoop() {
    std::unique_lock<std::mutex> lock(queueMutex);
    while (!stopping) {
        queueWake.wait_for(lock, FLUSH_EVERY, [] { return stopping || pending.size() >= FLUSH_SIZE; });
        lock.unlock();
        drain();
        lock.lock();
    }
}

// A crash: what is waiting goes to the file first, unless the crashed thread held
// the queue (then it is lost rather than the handler hanging).
void drainForCrash() {
    if (!queueMutex.try_lock()) return;
    if (file && !pending.empty()) std::fputs(pending.c_str(), file);
    pending.clear();
    queueMutex.unlock();
}

void onTerminate() {
    std::string what = "unknown";
    if (auto e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& ex) {
            what = ex.what();
        } catch (...) {
        }
    }
    char buf[512];
    std::snprintf(buf, sizeof(buf), "\n=== CRASH: uncaught error: %s (%s thread) ===\n", what.c_str(),
                  std::this_thread::get_id() == mainThread ? "main" : "other");
    drainForCrash();
    raw(buf);
#ifdef __SWITCH__
    // Where it came from: the frame-pointer chain (offsets inside TWNS, for addr2line).
    MemoryInfo info{};
    u32 page = 0;
    svcQueryMemory(&info, &page, (u64)&onTerminate);
    u64 base = info.addr;
    u64 fp = (u64)__builtin_frame_address(0);
    for (int i = 0; i < 24 && fp && (fp & 7) == 0; i++) {
        MemoryInfo m{};
        if (R_FAILED(svcQueryMemory(&m, &page, fp)) || !(m.perm & Perm_R)) break;
        u64* frame = (u64*)fp;
        std::snprintf(buf, sizeof(buf), "  #%d %#lx (+%#lx)\n", i, frame[1], frame[1] - base);
        raw(buf);
        if (frame[0] <= fp) break;
        fp = frame[0];
    }
    raw("=== end of crash report ===\n");
    // Leave through the normal exit (no abort: it hung, and a bare svcExitProcess
    // makes the system show an error).
    std::_Exit(EXIT_FAILURE);
#endif
    std::abort();
}

}  // namespace

namespace {

const size_t KEEP = 5;  // finished logs kept besides the current one

// When the run of a log started: from its first line ("... started 2026-12-12 14:05:33").
std::time_t startedAt(const std::string& p) {
    std::FILE* f = std::fopen(p.c_str(), "r");
    if (!f) return 0;
    char line[256] = {};
    std::fgets(line, sizeof(line), f);
    std::fclose(f);
    std::tm tm{};
    const char* at = std::strstr(line, "started ");
    if (!at || std::sscanf(at + 8, "%d-%d-%d %d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour,
                           &tm.tm_min, &tm.tm_sec) != 6)
        return 0;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

// A finished log gets the time its run started in the name: twns-1212-1405.log.
void archive(const std::string& p) {
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) return;
    std::time_t t = startedAt(p);
    if (!t) t = std::time(nullptr);
    char stem[32];
    std::strftime(stem, sizeof(stem), "twns-%d%m-%H%M", std::localtime(&t));
    std::string target = folder() + "/" + stem + ".log";
    for (int n = 2; std::filesystem::exists(target, ec); n++)
        target = folder() + "/" + stem + "-" + std::to_string(n) + ".log";
    std::filesystem::rename(p, target, ec);
}

}  // namespace

std::string path() { return folder() + "/twns-now.log"; }

bool writing() { return file != nullptr; }

std::string existence() {
    std::error_code ec;
    if (std::filesystem::exists(path(), ec)) return "yes";
    return "no (" + std::to_string(ec.value()) + " " + ec.message() + ")";
}

// This run's log is read through the app's own open file: read from the card while
// it is open for writing it came out empty (0 bytes, 0.10.14 and 0.10.15).
static long long currentText(std::string* out) {
    if (!file) return -1;
    drain();
    flockfile(file);
    std::fflush(file);
    long end = std::ftell(file);
    if (out && end > 0 && std::fseek(file, 0, SEEK_SET) == 0) {
        out->resize(end);
        out->resize(std::fread(&(*out)[0], 1, end, file));
    }
    std::fseek(file, 0, SEEK_END);
    funlockfile(file);
    return end;
}

std::string read(const std::string& p) {
    std::string text;
    if (p == path() && currentText(&text) >= 0) return text;
    if (std::FILE* f = std::fopen(p.c_str(), "rb")) {
        char buf[16384];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
        std::fclose(f);
    }
    return text;
}

std::vector<File> files() {
    std::vector<File> out;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(folder(), ec)) {
        std::string name = e.path().filename().string();
        if (name.rfind("twns-", 0) != 0 || e.path().extension() != ".log") continue;
        File f{e.path().string(), startedAt(e.path().string()), (long long)e.file_size(ec), name == "twns-now.log"};
        if (f.current && file) f.size = currentText(nullptr);
        out.push_back(f);
    }
    // The console sometimes does not list the file that is being written.
    bool listed = std::any_of(out.begin(), out.end(), [](const File& f) { return f.current; });
    if (file && !listed) out.push_back({path(), openedAt, currentText(nullptr), true});
    // The current run first, then the newest.
    std::sort(out.begin(), out.end(), [](const File& a, const File& b) {
        return a.current != b.current ? a.current : a.started > b.started;
    });
    return out;
}

void init() {
    std::error_code ec;
    std::filesystem::create_directories(folder(), ec);
    // The last run's log (and the names before 0.10.14) become finished logs;
    // only the newest KEEP of those stay.
    for (const char* old : {"twns-previous.log", "twns.log", "twns-now.log"}) archive(folder() + "/" + old);
    auto old = files();
    for (size_t i = KEEP; i < old.size(); i++) std::filesystem::remove(old[i].path, ec);
    std::string current = path();
    file = std::fopen(current.c_str(), "w+");  // + : read back for sending
    if (!file) return;
    openedAt = std::time(nullptr);
    std::setvbuf(file, nullptr, _IOFBF, 16384);
    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);
    brls::Logger::setThreadSafeLogging(true);
    // Plain lines (no terminal colours) in the file.
    brls::Logger::getLogEvent()->subscribe([](brls::Logger::TimePoint now, brls::LogLevel level, std::string text) {
        static const char* names[] = {"ERROR", "WARN", "INFO", "DEBUG", "VERBOSE"};
        std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm tm = *std::localtime(&tt);
        char stamp[16];
        std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);
        int idx = (int)level;
        std::string line = std::string(stamp) + " " + ((idx >= 0 && idx < 5) ? names[idx] : "?") + " " + text + "\n";
        bool queued = false;
        {
            std::lock_guard<std::mutex> q(queueMutex);
            if (writer && !stopping) {
                pending += line;
                queued = true;
                if (pending.size() >= FLUSH_SIZE) queueWake.notify_one();
            }
        }
        if (!queued) {  // before the writer started or after stop(): straight to the file
            std::lock_guard<std::mutex> w(writeMutex);
            std::fputs(line.c_str(), file);
            std::fflush(file);
        }
    });

    std::time_t t = std::time(nullptr);
    char date[64];
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    char head[256];
#ifdef __SWITCH__
    u32 hos = hosversionGet();
    std::snprintf(head, sizeof(head), "%s %s log, started %s, system %u.%u.%u%s\n", place::FOLDER, TWNS_VERSION, date,
                  HOSVER_MAJOR(hos), HOSVER_MINOR(hos), HOSVER_MICRO(hos),
                  appletGetAppletType() == AppletType_Application ? "" : " (applet mode: little memory!)");
#else
    std::snprintf(head, sizeof(head), "%s %s log, started %s\n", place::FOLDER, TWNS_VERSION, date);
#endif
    raw(head);
    mainThread = std::this_thread::get_id();
    std::set_terminate(onTerminate);
    try {
        std::lock_guard<std::mutex> q(queueMutex);
        writer = new std::thread(writerLoop);  // until stop() (no detach on the Switch)
    } catch (const std::exception&) {
        writer = nullptr;  // lines then go straight to the file, as before
    }
}

void stop() {
    {
        std::lock_guard<std::mutex> q(queueMutex);
        if (!writer || stopping) return;
        stopping = true;
    }
    queueWake.notify_one();
    writer->join();
    delete writer;
    drain();
}

}  // namespace twns::log

#ifdef __SWITCH__
// libnx calls this when the app crashes (bad memory access, abort...). We write the
// details to twns.log; the system then shows its usual error screen.
extern "C" {
alignas(16) u8 __nx_exception_stack[0x2000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    using twns::log::file;
    // Only the first crash is written: a crash inside this report (or another
    // thread crashing next) must not loop and fill the log (the console froze).
    static volatile bool reported = false;
    if (!reported && file) {
        reported = true;
        twns::log::drainForCrash();
        MemoryInfo info{};
        u32 page = 0;
        svcQueryMemory(&info, &page, (u64)&__libnx_exception_handler);
        u64 base = info.addr;
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "\n=== CRASH (error %u) ===\npc=%#lx (+%#lx) lr=%#lx (+%#lx)\nsp=%#lx far=%#lx base=%#lx\n",
                      ctx->error_desc, ctx->pc.x, ctx->pc.x - base, ctx->lr.x, ctx->lr.x - base, ctx->sp.x,
                      ctx->far.x, base);
        std::fputs(buf, file);
        // Walk the frame-pointer chain for a short backtrace (offsets inside TWNS).
        u64 fp = ctx->fp.x;
        for (int i = 0; i < 24 && fp && (fp & 7) == 0; i++) {
            MemoryInfo m{};
            if (R_FAILED(svcQueryMemory(&m, &page, fp)) || !(m.perm & Perm_R)) break;
            u64* frame = (u64*)fp;
            u64 ret = frame[1];
            std::snprintf(buf, sizeof(buf), "  #%d %#lx (+%#lx)\n", i, ret, ret - base);
            std::fputs(buf, file);
            if (frame[0] <= fp) break;
            fp = frame[0];
        }
        std::fputs("=== end of crash report ===\n", file);
        std::fflush(file);
    }
    // Returning to the system left TWNS spinning on one core with the screen
    // frozen (Atmosphère homebrew). std::_Exit from here gave a red fatal screen
    // (2349-0004): abort the usual way, the system closes the app with its
    // error message.
    diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen));
}
}
#endif
