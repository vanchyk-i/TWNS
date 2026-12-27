#include "core/opening_trace.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <borealis/core/logger.hpp>
#include <cerrno>
#include <exception>
#include <thread>

#include "core/http.hpp"
#include "core/log.hpp"

namespace twns::opening_trace {

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::chrono::seconds LASTS{30};
constexpr std::chrono::milliseconds LOOK_EVERY{100}, NAP{250};
constexpr long long SILENT_MS = 1000, OVERSLEPT_MS = 100;

std::atomic<bool> running{false};

long long msSince(Clock::time_point from) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count(); }

// How late a short sleep ends: when the whole program stood, this thread did too.
void nap(Clock::time_point began) {
    long long worst = 0;
    while (Clock::now() - began < LASTS) {
        const auto from = Clock::now();
        std::this_thread::sleep_for(NAP);
        const long long late = msSince(from) - NAP.count();
        worst = std::max(worst, late);
        if (late > OVERSLEPT_MS) brls::Logger::warning("opening: +{} ms: a sleep of {} ms ended {} ms late", msSince(began), NAP.count(), late);
    }
    brls::Logger::info("opening: a sleep of {} ms ended {} ms late at worst", NAP.count(), worst);
}

// A byte from this program to itself, with no TLS and none of the server's threads: does the
// console's network answer at all?
std::string askLoopback() {
    StepTimes times;
    const int listener = socket(AF_INET, SOCK_STREAM, 0), client = socket(AF_INET, SOCK_STREAM, 0);
    times.mark("sockets");
    int server = -1;
    const auto talk = [&]() -> const char* {  // where it failed
        if (listener < 0 || client < 0) return "sockets";
        timeval patience{2, 0};
        setsockopt(listener, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(address);
        if (bind(listener, (sockaddr*)&address, sizeof(address)) < 0 || listen(listener, 1) < 0 ||
            getsockname(listener, (sockaddr*)&address, &size) < 0)
            return "listen";
        times.mark("listen");
        if (connect(client, (sockaddr*)&address, sizeof(address)) < 0) return "connect";
        times.mark("connect");
        server = accept(listener, nullptr, nullptr);
        if (server < 0) return "accept";
        times.mark("accept");
        setsockopt(server, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
        char byte = 1;
        if (send(client, &byte, 1, 0) != 1) return "send";
        times.mark("send");
        if (recv(server, &byte, 1, 0) != 1) return "recv";
        times.mark("recv");
        return nullptr;
    };
    const char* failed = talk();
    const int reason = errno;
    if (failed) times.mark(failed);
    for (int fd : {server, client, listener})
        if (fd >= 0) close(fd);
    return times.text() + (failed ? ", failed (errno " + std::to_string(reason) + ")" : "");
}

void watch(Clock::time_point began) {
    std::thread sleeper;
    try {
        sleeper = std::thread(nap, began);
    } catch (const std::exception& e) {
        brls::Logger::warning("opening: no thread to time the sleeps ({})", e.what());
    }
    long long silent = 0;  // of the silence that lasts now
    while (Clock::now() - began < LASTS) {
        std::this_thread::sleep_for(LOOK_EVERY);
        const long long quiet = http::silentMs();
        if (quiet >= SILENT_MS && !silent) {
            brls::Logger::warning("opening: +{} ms: not a byte for {} ms, under way: {}", msSince(began), quiet, http::inFlight());
            const long long asked = msSince(began);
            const std::string answer = askLoopback();
            brls::Logger::warning("opening: +{} ms: 127.0.0.1 asked: {}", asked, answer);
        } else if (quiet < SILENT_MS && silent) {
            brls::Logger::warning("opening: +{} ms: the network goes on, it was silent for over {} ms", msSince(began), silent);
        }
        silent = quiet >= SILENT_MS ? quiet : 0;
    }
    running = false;
    http::logRequests(false);
    if (const std::string left = http::inFlight(); !left.empty()) brls::Logger::info("opening: still under way: {}", left);
    if (sleeper.joinable()) sleeper.join();
}

}  // namespace

bool begin() {
    static bool asked = false;
    if (asked) return false;
    asked = true;
    if (!log::writing()) return false;
    running = true;
    http::logRequests(true);
    try {
        new std::thread(watch, Clock::now());  // ends by itself; never joined, detach is banned
    } catch (const std::exception& e) {
        brls::Logger::warning("opening: no thread to watch it ({})", e.what());
        running = false;
        http::logRequests(false);
        return false;
    }
    return true;
}

bool on() { return running; }

}  // namespace twns::opening_trace
