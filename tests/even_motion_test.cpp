// The pointer goes evenly although the Joy-Con's readings do not come evenly.
//   g++ -std=c++17 -O2 -Isrc tests/even_motion_test.cpp src/core/even_motion.cpp -o /tmp/em && /tmp/em
#include "core/even_motion.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using twns::EvenMotion;

namespace {

constexpr double READING = 0.005, BATCH = 0.015, FRAME = 1 / 60.0;
int failed = 0;

void check(bool good, const char* what) {
    std::printf("%s  %s\n", good ? "ok  " : "FAIL", what);
    failed += !good;
}

struct Shown {
    float shortest = 1e9f, longest = 0;  // a frame's step, degrees, after the first half second
    float farthest = 0;                  // from where the hand was 16 ms before
    double end = 0;
};

/// A hand that turns 40°/s for `seconds`, then stands. Nothing comes, and is lost, in the silence.
Shown play(double seconds, double silentFrom = 0, double silentFor = 0, double clocks = 1, double total = 4) {
    EvenMotion motion;
    Shown out;
    double read = 0;  // s of the hand already handed over
    auto hand = [&](double t) { return 40 * std::min(t, seconds); };
    for (int frame = 1; frame * FRAME < total; frame++) {
        const double now = frame * FRAME, sent = std::floor(now / BATCH) * BATCH;
        for (; read + READING <= sent + 1e-9; read += READING) {
            if (read >= silentFrom - 1e-9 && read < silentFrom + silentFor - 1e-9) continue;
            motion.add((float)(hand(read + READING) - hand(read)), 0, (float)READING);
        }
        const auto way = motion.next(100 + now * clocks);
        out.end += way.x;
        if (now < 0.5 || now > seconds) continue;
        out.shortest = std::min(out.shortest, way.x);
        out.longest = std::max(out.longest, way.x);
        out.farthest = std::max(out.farthest, (float)std::fabs(out.end - hand(now - 0.016)));
    }
    return out;
}

}  // namespace

int main() {
    const float step = (float)(40 * FRAME);
    const Shown even = play(3);
    std::printf("      a frame's step %.2f to %.2f, meant %.2f\n", even.shortest, even.longest, step);
    check(even.shortest > 0.97f * step && even.longest < 1.03f * step, "every frame shows the same step");
    check(even.farthest < 0.7f && std::fabs(even.end - 120) < 0.3f, "it stays close behind the hand and stops with it");
    const Shown slowClock = play(60, 0, 0, 1.0002, 61), fastClock = play(60, 0, 0, 0.9998, 61);
    check(slowClock.longest < 1.1f * step && fastClock.longest < 1.1f * step && slowClock.shortest > 0.9f * step && fastClock.shortest > 0.9f * step,
          "clocks that do not agree do not break it");
    const Shown gap = play(3, 1.5, 0.045);
    std::printf("      with 45 ms lost: steps %.2f to %.2f, ends %.2f degrees from the hand\n", gap.shortest, gap.longest, std::fabs(gap.end - 120));
    check(std::fabs(gap.end - 120) < 0.7f, "a short silence loses hardly any of the way");
    check(gap.shortest > 0.2f * step && gap.longest < 2.2f * step, "and the pointer neither stands nor jumps");
    const Shown silence = play(3, 1.5, 0.6);
    std::printf("      with 600 ms lost: longest step %.2f, ends %.2f degrees before the hand\n", silence.longest, 120 - silence.end);
    check(silence.shortest > -0.01f && silence.longest < 1.5f * step, "a long silence is waited out, without a jump or a step back");
    check(120 - silence.end > 20 && 120 - silence.end < 24.5f, "and not guessed");
    EvenMotion stalled;
    double shown = 0;
    for (int frame = 1; frame < 60; frame++) {  // the app itself stood for 300 ms: 16 readings are left
        const bool late = frame == 30;
        if (frame > 30 || frame < 30)
            for (int i = 0; i < 3; i++) stalled.add(0.2f, 0, 0.005f);
        if (late)
            for (int i = 0; i < 16; i++) stalled.add(0.2f, 0, 0.005f, i == 0 ? 0.22f : 0);
        shown += stalled.next(100 + frame * 0.015 + (frame >= 30 ? 0.285 : 0)).x;
    }
    check(std::fabs(shown - (58 * 3 + 16) * 0.2) < 1, "after a long frame the readings that are left are shown once");
    return failed;
}
