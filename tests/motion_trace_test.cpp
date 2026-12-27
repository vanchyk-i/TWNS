// The short record of the pointer's movement in the log.
//   g++ -std=c++17 -O2 -Isrc tests/motion_trace_test.cpp -o /tmp/mt && /tmp/mt
#include "core/motion_trace.hpp"

#include <cstdio>
#include <string>
#include <vector>

using twns::MotionTrace;

namespace {

int failed = 0;

void check(bool good, const char* what) {
    std::printf("%s  %s\n", good ? "ok  " : "FAIL", what);
    failed += !good;
}

/// Frames of 1/60 s with three readings each; the hand turns 90 °/s round z, 1 g along z.
/// `speed`: of the pointer, px/s.
std::vector<std::string> play(MotionTrace& trace, double from, double seconds, bool used, float speed = 0) {
    std::vector<std::string> out;
    MotionTrace::Step step;
    for (int i = 0; i < seconds * 60; i++) {
        for (int k = 0; k < 3; k++) step.way.add({0, 0, 1}, {0, 0, 0.25f}, 1 / 180.0f);
        const double now = from + i / 60.0;
        step.x = 100 + speed * (float)(i / 60.0);
        if (!trace.due(now)) continue;
        if (const auto text = trace.add(step, used); !text.empty()) out.push_back(text);
        step.way = {};
    }
    return out;
}

int stepsIn(const std::vector<std::string>& lines) {
    int n = (int)lines.size();
    for (const auto& l : lines)
        for (char c : l) n += c == ';';
    return n;
}

}  // namespace

int main() {
    {
        MotionTrace trace;
        const auto lines = play(trace, 100, 10, true);
        size_t bytes = 0;
        for (const auto& l : lines) bytes += l.size();
        const int steps = stepsIn(lines);
        std::printf("      %zu lines, %d steps, %zu bytes; the first: %s\n", lines.size(), steps, bytes, lines.empty() ? "" : lines[0].c_str());
        check(steps >= 45 && steps <= 50 && lines.size() <= 10, "five steps a second, written once a second");
        check(bytes / (steps + 1) <= 60, "a step takes no more than 60 bytes");
        check(lines[0].find("18.00") != std::string::npos && lines[0].find("0,0,1000") != std::string::npos, "the turn of 0.2 s in degrees, the acceleration in mg");
    }
    {
        MotionTrace trace;
        play(trace, 100, 1, false);
        check(play(trace, 101, 5, false).empty(), "nothing while the pointer is not used");
        check(!play(trace, 106, 5, false, 20).empty(), "a pointer that creeps by itself is written");
    }
    {
        MotionTrace trace;
        play(trace, 100, 0.7, true);
        const auto rest = play(trace, 100.7, 0.5, false);
        check(rest.size() == 1, "what waits is written when the pointer stops");
    }
    {
        MotionTrace trace;
        trace.due(100);
        trace.add({}, true);
        check(trace.due(130) && trace.add({}, true).empty() && trace.due(130.25) && trace.add({}, true).empty(), "a long break is no step");
        trace.due(130.5);
        MotionTrace::Step marked;
        marked.centred = true;
        marked.poses = 1;
        marked.poseUp = {0, 0.5f, 0.866f};
        trace.add(marked, true);
        trace.due(130.75);
        marked.centred = false;
        marked.onTable = true;
        trace.add(marked, true);
        trace.due(131);
        marked.onTable = false;
        const auto text = trace.add(marked, false);
        check(text.find(" - CP30,0; ") != std::string::npos, "marks of the middle and of a new pose with its height");
        check(text.size() > 4 && text.substr(text.size() - 4) == " - T", "a mark of a Joy-Con that lies");
    }
    std::printf("%s\n", failed ? "FAILED" : "all good");
    return failed != 0;
}
