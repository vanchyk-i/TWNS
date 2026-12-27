#pragma once

#include <chrono>
#include <string>

namespace twns::opening_trace {

/// The first live stream of a run sometimes stands still for seconds. With the log on,
/// the first 30 s after it is asked for are written down closely: every request (http.cpp), a
/// silence of the network, and whether the whole program stood. It changes nothing in how a
/// stream opens. From the UI thread; true when this is that first stream and the log is on.
bool begin();
/// Those 30 s are running. From any thread.
bool on();

/// How long the parts of one job took, for a line of the log.
class StepTimes {
public:
    void mark(const char* step) {
        const auto now = Clock::now();
        parts += (parts.empty() ? "" : ", ") + std::string(step) + " " + ms(now - last);
        last = now;
    }
    /// "socket 0, connect 1, send 0 ms"
    std::string text() const { return parts + " ms"; }

private:
    using Clock = std::chrono::steady_clock;
    static std::string ms(Clock::duration d) { return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(d).count()); }
    Clock::time_point last = Clock::now();
    std::string parts;
};

}  // namespace twns::opening_trace
