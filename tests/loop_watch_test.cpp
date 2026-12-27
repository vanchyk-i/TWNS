// The watch over the main loop (core/loop_watch.hpp).
// g++ -std=c++17 -I src tests/loop_watch_test.cpp -o watch && ./watch
#include "core/loop_watch.hpp"

#include <cstdio>

using twns::LoopWatch;
using Sign = twns::LoopWatch::Sign;

static int failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

constexpr int64_t STEP = 250000, SECOND = 1000000;

// Asks every 0.25 s from `from` to `to`; the loop turned last at `turn`, or turns on (-1).
static int warnings(LoopWatch& w, int64_t from, int64_t to, int64_t turn, bool inFront = true, int64_t backAt = 0) {
    int n = 0;
    for (int64_t t = from; t <= to; t += STEP) n += w.ask(t, turn < 0 ? t : turn, inFront, backAt) == Sign::Stuck;
    return n;
}

int main() {
    {
        LoopWatch w;
        check(warnings(w, SECOND, 10 * SECOND, -1) == 0, "a loop that turns");
        check(warnings(w, 10 * SECOND, 15 * SECOND, 10 * SECOND) == 1, "a loop that stands is told once");
        check(w.standsFor() == 5 * SECOND, "for how long");
        check(w.ask(15 * SECOND + STEP, 15 * SECOND + STEP, true, 0) == Sign::GoingAgain, "and that it goes again");
    }
    {
        LoopWatch w;
        warnings(w, SECOND, 10 * SECOND, -1);
        const int64_t woke = 36000 * SECOND;
        check(w.ask(woke, 10 * SECOND, true, 0) == Sign::None, "ten hours of sleep");
        check(w.ask(woke + STEP, woke, true, 0) == Sign::None, "and the first turn after it");
        check(warnings(w, woke + 2 * STEP, woke + 10 * SECOND, woke) == 1, "standing after the sleep is told");
    }
    {
        LoopWatch w;
        warnings(w, SECOND, 10 * SECOND, -1);
        check(warnings(w, 10 * SECOND, 60 * SECOND, 10 * SECOND, false) == 0, "another program in front");
        check(warnings(w, 60 * SECOND + STEP, 61 * SECOND, 10 * SECOND, true, 60 * SECOND) == 0, "just back");
        check(warnings(w, 61 * SECOND, 70 * SECOND, 10 * SECOND, true, 60 * SECOND) == 1, "back, and it stands");
    }
    return failed;
}
