#include "core/sysstats.hpp"

#include <borealis/core/gpu_timer.hpp>

#include "core/http.hpp"
#include "core/loop_watch.hpp"
#include "core/tasks.hpp"
#include "player/low_latency.hpp"
#include "player/mpv_player.hpp"
#include "ui/emotes.hpp"

#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <malloc.h>
#include <string>
#include <thread>
#include <utility>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::sysstats {

namespace {

constexpr int PERIOD_S = 5;
// Counting the heap keeps its lock, and the screen waits meanwhile.
constexpr int64_t MEMORY_PERIOD_US = 60 * 1000000LL;

// Frame times in microseconds since the last line (written by the drawing loop,
// taken by the stats thread).
std::atomic<uint32_t> frames{0};
std::atomic<uint64_t> frameSumUs{0};
std::atomic<uint32_t> frameMaxUs{0};
std::atomic<uint32_t> frames25{0}, frames40{0};  // frames longer than 25 / 40 ms
int64_t lastFrameUs = 0;
std::atomic<int64_t> lastLoopUs{0};  // any main loop iteration (watchdog)
std::atomic<bool> inFront{true};     // the app is on the screen, not the HOME menu
std::atomic<int64_t> backAtUs{0};    // since when
std::atomic<bool> started{false};
std::atomic<bool> stopping{false};
double catchupSeconds = 0;  // stream time played beyond real time since the last line (stats thread)
std::thread* worker = nullptr;
std::atomic<int> latencyTenths{-1};
std::atomic<bool> panelShown{false};

// The last measured memory, see memoryLately().
std::mutex lateMutex;
Memory late;
std::atomic<int64_t> lateAt{-MEMORY_PERIOD_US};  // not measured yet
std::atomic<bool> measuring{false};

// Parts that rarely change (clocks, memory, temperature, battery, emotes) are written
// only when they change, and all of them once a minute, so the log stays small.
int lineNo = 0;
constexpr int SLOTS = 8;
std::string sticky(int slot, const std::string& part) {
    static std::string last[SLOTS];
    if (lineNo % 12 == 0 || part != last[slot]) {
        last[slot] = part;
        return part;
    }
    return "";
}

int64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Not on the UI thread: see memoryLately().
Memory measureMemory() {
    const int64_t start = nowUs();
    Memory m = memory();
    m.tookMs = (nowUs() - start) / 1000.0;
    std::lock_guard<std::mutex> lock(lateMutex);
    late = m;
    lateAt = nowUs();
    return m;
}

bool memoryIsOld() { return nowUs() - lateAt >= MEMORY_PERIOD_US; }

std::string mb(uint64_t bytes) { return std::to_string((bytes + (1 << 19)) >> 20); }

#ifdef __SWITCH__
// The app may run on cores 0-2 (core 3 belongs to the system). The thread moves to
// each core in turn and reads that core's idle time.
constexpr int CORES = 3;
uint64_t lastIdle[CORES] = {};
uint64_t lastTick = 0;
bool clkOk = false, nvOk = false, tsOk = false, psmOk = false;
ClkrstSession cpuClk, gpuClk, memClk;
u32 gpuFd = 0;
TsSession tempSession;

void closeServices();

void openServices() {
    if (R_SUCCEEDED(clkrstInitialize())) {
        clkOk = R_SUCCEEDED(clkrstOpenSession(&cpuClk, PcvModuleId_CpuBus, 3)) &&
                R_SUCCEEDED(clkrstOpenSession(&gpuClk, PcvModuleId_GPU, 3)) &&
                R_SUCCEEDED(clkrstOpenSession(&memClk, PcvModuleId_EMC, 3));
    }
    if (R_SUCCEEDED(nvInitialize())) nvOk = R_SUCCEEDED(nvOpen(&gpuFd, "/dev/nvhost-ctrl-gpu"));
    if (R_SUCCEEDED(tsInitialize())) tsOk = R_SUCCEEDED(tsOpenSession(&tempSession, TsDeviceCode_LocationInternal));
    psmOk = R_SUCCEEDED(psmInitialize());
}

uint64_t idleOf(int core) {
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
    svcSleepThread(1000000);  // 1 ms: let the thread move there
    uint64_t idle = 0;
    svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, core);
    return idle;
}

std::string systemPart() {
    std::string out;
    // CPU: busy share of each core since the last line.
    uint64_t idle[CORES];
    for (int c = 0; c < CORES; c++) idle[c] = idleOf(c);
    uint64_t tick = armGetSystemTick();
    if (lastTick) {
        out += "cpu";
        double span = (double)(tick - lastTick);
        for (int c = 0; c < CORES; c++) {
            double busy = 100.0 * (1.0 - (double)(idle[c] - lastIdle[c]) / span);
            if (busy < 0) busy = 0;
            out += (c ? "/" : " ") + std::to_string((int)(busy + 0.5));
        }
        out += "%";
    }
    for (int c = 0; c < CORES; c++) lastIdle[c] = idle[c];
    lastTick = tick;
    if (clkOk) {
        u32 cpu = 0, gpu = 0, mem = 0;
        clkrstGetClockRate(&cpuClk, &cpu);
        clkrstGetClockRate(&gpuClk, &gpu);
        clkrstGetClockRate(&memClk, &mem);
        out += sticky(0, " · clk cpu " + std::to_string(cpu / 1000000) + " gpu " + std::to_string(gpu / 1000000) +
                             " mem " + std::to_string(mem / 1000000) + " MHz");
    }
    if (nvOk) {
        u32 load = 0;  // tenths of a percent
        if (R_SUCCEEDED(nvIoctl(gpuFd, 0x80044715, &load))) out += " · gpu " + std::to_string(load / 10) + "%";
    }
    // Memory of this app (what the system gave it / what it uses).
    uint64_t total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    out += sticky(1, " · ram " + mb(used) + "/" + mb(total) + " MB");
    // Handheld or docked (a changed screen rate showed only as 50 fps).
    out += sticky(5, appletGetOperationMode() == AppletOperationMode_Console ? " · docked" : " · handheld");
    return out;
}

// The battery gauge (MAX17050 on i2c, read like the system's own tools do): average
// current and cell voltage. Opened on first use; also read from the drawing thread
// by the stats panel, so one lock.
std::mutex gaugeMutex;
int gaugeState = 0;  // 0 not tried, 1 open, -1 not available
I2cSession gauge;

bool gaugeRead(u8 reg, u16* value) {
    if (R_FAILED(i2csessionSendAuto(&gauge, &reg, 1, I2cTransactionOption_Start))) return false;
    return R_SUCCEEDED(i2csessionReceiveAuto(&gauge, value, 2, I2cTransactionOption_All));
}

double gaugeWatts() {
    std::lock_guard<std::mutex> lock(gaugeMutex);
    if (gaugeState == 0) {
        gaugeState = R_SUCCEEDED(i2cInitialize()) && R_SUCCEEDED(i2cOpenSession(&gauge, I2cDevice_Max17050)) ? 1 : -1;
        if (gaugeState < 0) brls::Logger::warning("stats: battery gauge not available");
    }
    if (gaugeState < 0) return NAN;
    u16 current = 0, voltage = 0;
    // 0x0B AvgCurrent: 156.25 uA a step (5 mOhm sense resistor, gain 2), + = charging;
    // 0x19 AvgVCELL: 78.125 uV a step.
    if (!gaugeRead(0x0B, &current) || !gaugeRead(0x19, &voltage)) return NAN;
    double amps = (int16_t)current * 156.25e-6;
    double volts = voltage * 78.125e-6;
    return -amps * volts;
}

void closeServices() {
    if (clkOk) {
        clkrstCloseSession(&cpuClk);
        clkrstCloseSession(&gpuClk);
        clkrstCloseSession(&memClk);
        clkrstExit();
    }
    if (nvOk) {
        nvClose(gpuFd);
        nvExit();
    }
    if (tsOk) {
        tsSessionClose(&tempSession);
        tsExit();
    }
    if (psmOk) psmExit();
    std::lock_guard<std::mutex> lock(gaugeMutex);
    if (gaugeState == 1) {
        i2csessionClose(&gauge);
        i2cExit();
    }
    gaugeState = -1;  // the stats panel must not open it again
    clkOk = nvOk = tsOk = psmOk = false;
}

std::string tailPart() {
    std::string out;
    double watts = gaugeWatts();
    if (!std::isnan(watts)) {
        char buf[32];
        std::snprintf(buf, sizeof buf, " · power %.2f W", watts);
        out += buf;
    }
    if (tsOk) {
        float t = 0;
        if (R_SUCCEEDED(tsSessionGetTemperature(&tempSession, &t)))
            out += sticky(2, " · soc " + std::to_string((int)t) + "°C");
    }
    if (psmOk) {
        u32 pct = 0;
        PsmChargerType charger = PsmChargerType_Unconnected;
        psmGetBatteryChargePercentage(&pct);
        psmGetChargerType(&charger);
        out += sticky(3, " · battery " + std::to_string(pct) + "%" + (charger != PsmChargerType_Unconnected ? " charging" : ""));
    }
    return out;
}
#else
// Desktop: process CPU time and resident memory only.
std::clock_t lastClock = 0;
int64_t lastWall = 0;

void openServices() {}
void closeServices() {}

std::string systemPart() {
    std::string out;
    std::clock_t c = std::clock();
    int64_t wall = nowUs();
    if (lastWall) {
        double busy = 100.0 * (double)(c - lastClock) / CLOCKS_PER_SEC * 1e6 / (double)(wall - lastWall);
        out += "cpu " + std::to_string((int)(busy + 0.5)) + "% (process)";
    }
    lastClock = c;
    lastWall = wall;
    long pages = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
        std::fclose(f);
    }
    out += " · ram " + mb((uint64_t)resident * 4096) + " MB";
    return out;
}

std::string tailPart() { return ""; }
double gaugeWatts() { return NAN; }
#endif

// Frames the player loses are an event: one line at once (at most each
// second), besides the total in the 5 s line. Not counted while another screen
// covers the player and for one piece after it, nor what catching up
// skips on purpose.
struct Period {
    bool playing = false, covered = false;
    long long lost = 0, decoder = 0, skipped = 0;
};
Period period;
// Frames lost in this video, without those while covered and the catch-up's own: what the on-screen
// stats panel shows.
std::atomic<long long> realDropped{0};

void checkDrops() {
    auto& p = MpvPlayer::instance();
    static int64_t lastVo = 0, lastDec = 0;
    int64_t vo = p.droppedFrames(), dec = p.decoderDroppedFrames();
    if (vo < lastVo || dec < lastDec) {  // a new video: counting from 0
        lastVo = lastDec = 0;
        realDropped = 0;
    }
    uint32_t drawn = p.takeDrawnFrames();
    if (p.state() != MpvPlayer::State::Idle) {
        period.playing = true;
        double piece = low_latency::pieceSeconds();
        double grace = piece > 0 ? std::clamp(piece, 2.0, 4.0) : 2.0;
        // Another screen over the player (it is not drawn at all), and just after it.
        int64_t uncovered = p.uncoveredAt();
        // Paused video is not drawn either: that is not "covered".
        bool hidden = p.state() == MpvPlayer::State::Playing && p.videoFps() > 0 && drawn * 2 < p.shownFps() * std::min(1.0, p.speed());
        bool justShown = uncovered && brls::getCPUTimeUsec() - uncovered < (int64_t)((1 + grace) * 1e6);
        // Changing the speed of a recording throws out what was on its way, on purpose.
        constexpr int64_t SPEED_SETTLES = 2000000;
        const int64_t changed = p.speedChangedAt();
        const bool newSpeed = changed && brls::getCPUTimeUsec() - changed < SPEED_SETTLES;
        if (newSpeed) {
            // not counted
        } else if (hidden || justShown) {
            period.covered = true;
        } else {
            long long lost = vo - lastVo, decLost = dec - lastDec;
            long long skipped = std::min(lost, (long long)std::lround(catchupSeconds * p.shownFps()));
            lost -= skipped;
            period.lost += lost;
            period.decoder += decLost;
            period.skipped += skipped;
            realDropped += lost + decLost;
            if ((lost > 0 || decLost > 0) && !p.spedUp())  // sped up: a line of its own every 5 s
                brls::Logger::info("player: dropped {} frames (+{} by the decoder)", lost, decLost);
        }
    }
    lastVo = vo;
    lastDec = dec;
    catchupSeconds = 0;
}

void loop() {
    openServices();
    while (true) {
        // Watchdog: every 0.25 s, is the main loop still turning? (It turns at
        // least every 0.5 s.) A stall says in which part it stopped, and when it ends.
        for (int step = 0; step < PERIOD_S * 4; step++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (stopping) return;
            // Catching up plays faster, so mpv skips frames on purpose.
            {
                auto& p = MpvPlayer::instance();
                if (p.catchingUp() && p.state() == MpvPlayer::State::Playing) catchupSeconds += (p.speed() - 1.0) * 0.25;
            }
            if (step % 4 == 3) checkDrops();
            // What else was asked for while the live pieces stood.
            {
                constexpr long long SILENT_MS = 1500;
                static bool told = false;
                const long long silent = low_latency::silentMs();
                if (silent > SILENT_MS && !told) {
                    const std::string asked = http::inFlight();
                    brls::Logger::warning("live: no piece got a byte for {} ms, requests under way: {}", silent, asked);
                }
                told = silent > SILENT_MS;
            }
            static LoopWatch watch;
            static const char* stuckIn = "";
            switch (watch.ask(nowUs(), lastLoopUs, inFront, backAtUs)) {
                case LoopWatch::Sign::Stuck:
                    stuckIn = brls::Application::loopPhase.load();
                    brls::Logger::warning("ui: main loop stuck for {} ms in «{}»", watch.standsFor() / 1000, stuckIn);
                    if (const std::string asked = http::inFlight(); !asked.empty())
                        brls::Logger::warning("ui: requests under way: {}", asked);
                    break;
                case LoopWatch::Sign::GoingAgain:
                    brls::Logger::warning("ui: main loop going again (was stuck in «{}»)", stuckIn);
                    break;
                default:
                    break;
            }
        }
        std::string line = systemPart();
        if (memoryIsOld()) {
            const Memory heap = measureMemory();
            line += fmt::format(" · heap {} of {} MB (counted in {:.1f} ms)", mb(heap.heapUsed), mb(heap.heapTotal), heap.tookMs);
        }
        uint32_t n = frames.exchange(0);
        uint64_t sum = frameSumUs.exchange(0);
        uint32_t worst = frameMaxUs.exchange(0);
        uint32_t long25 = frames25.exchange(0), long40 = frames40.exchange(0);
        char buf[96];
        std::snprintf(buf, sizeof(buf), " · fps %.1f, avg %.1f ms, max %.1f ms", n / (double)PERIOD_S,
                      n ? sum / 1000.0 / n : 0.0, worst / 1000.0);
        line += buf;
        if (long25) {
            std::snprintf(buf, sizeof(buf), ", long >25 ms %u, >40 ms %u", long25, long40);
            line += buf;
        }
        // The graphics chip's time per frame, for the video and for the interface.
        {
            auto g = brls::GpuTimer::take();
            if (g.allFrames) {
                double ui = g.us[brls::GpuTimer::UI] / 1000.0 / g.allFrames;
                uint32_t vf = g.frames[brls::GpuTimer::VIDEO];
                if (vf)
                    std::snprintf(buf, sizeof(buf), " · gpu time video %.1f ms, ui %.1f ms",
                                  g.us[brls::GpuTimer::VIDEO] / 1000.0 / vf, ui);
                else
                    std::snprintf(buf, sizeof(buf), " · gpu time ui %.1f ms", ui);
                line += buf;
                // Frames taken from the kept picture of the interface.
                uint32_t kept = g.kinds[1] + g.kinds[2];
                if (kept) {
                    std::snprintf(buf, sizeof(buf), " (picture %u%%, drawn %u)", kept * 100 / g.allFrames, g.kinds[1]);
                    line += buf;
                }
            }
        }
        line += sticky(4, " · emotes " + std::to_string(emotes::textureCount()) + " (" + mb(emotes::textureBytes()) + " MB)");
        line += sticky(6, panelShown ? " · panel on" : " · panel off");
        // Video frames the player skipped in these 5 s, from checkDrops().
        if (period.playing) {
            if (period.covered) line += " · covered";
            else {
                std::snprintf(buf, sizeof(buf), " · dropped %lld+%lld", period.lost, period.decoder);
                line += buf;
            }
            if (period.skipped > 0) line += " · catch-up " + std::to_string(period.skipped);
        }
        period = Period{};
        int lat = latencyTenths.exchange(-1);
        if (lat >= 0) line += " · live delay " + std::to_string(lat / 10) + "." + std::to_string(lat % 10) + " s";
        line += tailPart();
        const std::string sep = " · ";
        if (line.compare(0, sep.size(), sep) == 0) line.erase(0, sep.size());  // first line: no CPU figure yet
        brls::Logger::info("stats: {}", line);
        lineNo++;
    }
}

}  // namespace

bool running() { return started.load(); }

void stop() {
    if (!worker) return;
    stopping = true;
    worker->join();  // it wakes every 0.25 s
    delete worker;
    worker = nullptr;
    closeServices();
}

double batteryWatts() { return gaugeWatts(); }

namespace {
std::deque<std::pair<brls::Time, size_t>>& uploads = *new std::deque<std::pair<brls::Time, size_t>>;  // UI thread only
void forgetOldUploads() {
    constexpr brls::Time LATELY_US = 1000000;
    while (!uploads.empty() && brls::getCPUTimeUsec() - uploads.front().first > LATELY_US) uploads.pop_front();
}
}  // namespace

void pictureUploaded(size_t bytes) {
    forgetOldUploads();
    uploads.emplace_back(brls::getCPUTimeUsec(), bytes);
}

std::string picturesLately() {
    forgetOldUploads();
    size_t sum = 0, largest = 0;
    for (auto& [at, bytes] : uploads) sum += bytes, largest = std::max(largest, bytes);
    return fmt::format("{} pictures in the last second, {} KB, largest {} KB", uploads.size(), sum >> 10, largest >> 10);
}

Memory memory() {
    Memory m;
#ifdef __SWITCH__
    struct mallinfo heap = mallinfo();
    u64 used = 0, total = 0;
    if (R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0))) m.processUsed = used;
    if (R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0))) m.processTotal = total;
    // Mpv's audio thread may fail to start when threads run out.
    static const Handle limit = [] {
        u64 h = 0;
        return R_SUCCEEDED(svcGetInfo(&h, InfoType_ResourceLimit, INVALID_HANDLE, 0)) ? (Handle)h : INVALID_HANDLE;
    }();
    if (limit != INVALID_HANDLE) {
        s64 cur = 0, max = 0;
        if (R_SUCCEEDED(svcGetResourceLimitCurrentValue(&cur, limit, LimitableResource_Threads)) &&
            R_SUCCEEDED(svcGetResourceLimitLimitValue(&max, limit, LimitableResource_Threads))) {
            m.threads = cur;
            m.threadLimit = max;
        }
    }
#else
    struct mallinfo2 heap = mallinfo2();
#endif
    m.heapUsed = (uint64_t)heap.uordblks;
    m.heapTotal = (uint64_t)heap.arena;
    m.holes = (uint64_t)heap.ordblks;
    m.topFree = (uint64_t)heap.keepcost;
    return m;
}

Memory memoryLately() {
    if (memoryIsOld() && !measuring.exchange(true))
        runAsync([]() {
            measureMemory();
            measuring = false;
        });
    std::lock_guard<std::mutex> lock(lateMutex);
    return late;
}

void setPanelShown(bool shown) { panelShown = shown; }

void logMemory(const std::string& step) {
    if (!started) return;
    runAsync([step]() {
        const Memory m = measureMemory();
        brls::Logger::info("memory: {}: heap {} of {} MB ({} free blocks, {} MB free at the end), process {} of {} MB, threads {} of {}, pictures {} ({} MB), counted in {:.1f} ms", step,
                           mb(m.heapUsed), mb(m.heapTotal), m.holes, mb(m.topFree), mb(m.processUsed), mb(m.processTotal), m.threads,
                           m.threadLimit, emotes::textureCount(), mb(emotes::textureBytes()), m.tookMs);
    });
}

void setLatency(double seconds) { latencyTenths = seconds < 0 ? -1 : (int)(seconds * 10 + 0.5); }

void start() {
    if (started) return;
    started = true;
    static const auto watching = brls::Application::getWindowFocusChangedEvent()->subscribe([](bool focused) {
        if (focused) backAtUs = nowUs();
        inFront = focused;
    });
    (void)watching;
    try {
        worker = new std::thread(loop);  // until stop() (no detach on the Switch)
    } catch (const std::exception& e) {
        brls::Logger::warning("stats: not started ({})", e.what());
    }
}

long long droppedFrames() { return realDropped; }

void frame() {
    // One main loop iteration; only those that drew a frame count (a still screen
    // is not redrawn, see Application::requestFrame()).
    int64_t now = nowUs();
    lastLoopUs = now;
    uint32_t us = lastFrameUs ? (uint32_t)(now - lastFrameUs) : 0;
    lastFrameUs = now;
    if (!us || !brls::Application::lastLoopDrew()) return;
    frames++;
    frameSumUs += us;
    if (us > 25000) frames25++;
    if (us > 40000) frames40++;
    uint32_t prev = frameMaxUs.load();
    while (us > prev && !frameMaxUs.compare_exchange_weak(prev, us)) {
    }
}

}  // namespace twns::sysstats
