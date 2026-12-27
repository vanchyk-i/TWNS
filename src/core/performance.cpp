#include "core/performance.hpp"

#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace twns::perf {

namespace {

// The boost stays on this long after the last heavy work, so that one job right after
// another does not switch the clock off and on.
constexpr int64_t BOOST_GRACE_US = 300000;
// Moving about the screen holds the page boost off this much longer.
constexpr int64_t MOVING_US = 1000000;
// Without a boost the thread only waits for news.
constexpr int64_t IDLE_WAIT_US = 2000000;

// Shared with the clock thread. Never freed (no destructors at exit).
std::mutex& mutex() {
    static auto* m = new std::mutex();
    return *m;
}
std::condition_variable& wake() {
    static auto* cv = new std::condition_variable();
    return *cv;
}
// Clock calls go one at a time (clock thread, UI thread on leaving the front).
std::mutex& clockMutex() {
    static auto* m = new std::mutex();
    return *m;
}
// Under mutex():
std::vector<const char*> holders;  // reasons of the living Boost objects
int64_t pageUntil = 0, movedAt = -MOVING_US, lastWanted = 0;
const char* pageReason = "";
bool enabled = true, focused = true, quitting = false, changed = false, videoPlaying = false;
std::thread* worker = nullptr;

int64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Clock state, under clockMutex().
bool cpuBoosted = false;

// The system boost mode (apm): the only clock change the system offers an application.
// The app does not set clock rates itself (0.10.0 did through clkrst and the console
// stopped with a system error at start).
void setCpu(bool boost, const char* reason) {
    if (boost == cpuBoosted) return;
#ifdef __SWITCH__
    if (R_FAILED(appletSetCpuBoostMode(boost ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal))) return;
#endif
    if (boost) brls::Logger::info("perf: CPU boost on ({})", reason);
    else brls::Logger::info("perf: CPU boost off");
    cpuBoosted = boost;
}

// What the clocks should be, set. Runs on the clock thread, and right away on the UI
// thread when the app leaves the front or quits (it may be suspended next).
// Returns whether the processor is sped up.
bool update() {
    std::lock_guard<std::mutex> clocks(clockMutex());
    bool boost;
    const char* reason = "";
    {
        std::lock_guard<std::mutex> lock(mutex());
        int64_t now = nowUs();
        // Never while a video plays: the boost mode lowers the graphics clock to its
        // minimum, and video then skips frames.
        bool allowed = focused && enabled && !quitting && !videoPlaying;
        bool still = now - movedAt >= MOVING_US;
        bool page = still && now < pageUntil;
        bool want = allowed && (!holders.empty() || page);
        if (want) {
            lastWanted = now;
            reason = holders.empty() ? pageReason : holders.back();
        }
        boost = want || (cpuBoosted && allowed && still && now - lastWanted < BOOST_GRACE_US);
    }
    setCpu(boost, reason);
    return cpuBoosted;
}

void loop() {
    while (true) {
        bool boosted = update();
        std::unique_lock<std::mutex> lock(mutex());
        // While sped up, look again often: the boost ends 0.3 s after the work. Also while
        // work waits for the end of a movement: a page boost lasts less than the long wait.
        bool waiting = !holders.empty() || nowUs() < pageUntil;
        wake().wait_for(lock, std::chrono::microseconds(boosted || (waiting && focused && enabled && !videoPlaying) ? 100000 : IDLE_WAIT_US),
                        []() { return changed || quitting; });
        changed = false;
        if (quitting) return;
    }
}

// Under mutex().
void notify() {
    changed = true;
    wake().notify_all();
}

}  // namespace

void start() {
    if (worker) return;
    brls::Application::getWindowFocusChangedEvent()->subscribe([](bool inFocus) {
        {
            std::lock_guard<std::mutex> lock(mutex());
            focused = inFocus;
            notify();
        }
        if (!inFocus) update();
    });
    worker = new std::thread(loop);
}

void stop() {
    if (!worker) return;
    {
        std::lock_guard<std::mutex> lock(mutex());
        quitting = true;
        notify();
    }
    update();  // boost off
    worker->join();
    delete worker;
    worker = nullptr;
}

void setBoostEnabled(bool on) {
    std::lock_guard<std::mutex> lock(mutex());
    enabled = on;
    notify();
}

Boost::Boost(const char* reason) : reason(reason) {
    std::lock_guard<std::mutex> lock(mutex());
    holders.push_back(reason);
    notify();
}

Boost::~Boost() {
    std::lock_guard<std::mutex> lock(mutex());
    auto it = std::find(holders.begin(), holders.end(), reason);
    if (it != holders.end()) holders.erase(it);
}

void setVideoPlaying(bool playing) {
    std::lock_guard<std::mutex> lock(mutex());
    if (playing == videoPlaying) return;
    videoPlaying = playing;
    notify();
}

void boostForPage(int ms, const char* reason) {
    std::lock_guard<std::mutex> lock(mutex());
    pageUntil = nowUs() + ms * 1000LL;
    pageReason = reason;
    notify();
}

void pageReady() {
    std::lock_guard<std::mutex> lock(mutex());
    pageUntil = 0;
}

void moving() {
    std::lock_guard<std::mutex> lock(mutex());
    int64_t now = nowUs();
    bool first = now - movedAt >= MOVING_US;
    movedAt = now;
    if (first && now < pageUntil) notify();
}

}  // namespace twns::perf
