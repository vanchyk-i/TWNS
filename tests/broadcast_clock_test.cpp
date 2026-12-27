// g++ -std=c++17 -Isrc tests/broadcast_clock_test.cpp -o /tmp/bc && /tmp/bc
#include "player/broadcast_clock.hpp"

#include <cmath>
#include <cstdio>
#include <functional>

using twns::BroadcastClock;

static int failures = 0;
static void check(bool ok, const char* what, double got) {
    std::printf("%s %s (%.2f)\n", ok ? "ok  " : "FAIL", what, got);
    if (!ok) failures++;
}

// Twitch's clock is 1000 s ahead of the steady one. Pieces of 2 s; each appears `delay(end)`
// after it was recorded. Lists come every `poll` seconds.
struct World {
    BroadcastClock clock;
    double steady = 0, poll = 0.5, answer = 0;  // seconds a list takes to come
    std::function<double(double)> delay = [](double) { return 0.0; };
    std::string address = "a";
    double maxLate = 0;
    int recording = 2;  // pieces the list names before they are finished

    double twitch() const { return steady + 1000; }
    void run(double seconds) {
        for (double until = steady + seconds; steady < until; steady += poll) {
            int last = (int)(twitch() / 2);
            while (last > 0 && last * 2 + delay(last * 2) > twitch()) last--;
            clock.observe(address + std::to_string(last), last * 2 - 2, 2, steady, steady + answer, recording, false);
            maxLate = std::max(maxLate, clock.late());
        }
    }
    double error() const { return clock.now(steady) - twitch(); }
};

int main() {
    for (double poll : {0.5, 1.9, 3.3}) {
        World w;
        w.poll = poll;
        w.run(120);
        check(w.maxLate < w.clock.lateFrom(), "an ordinary broadcast is never late", w.maxLate);
        check(std::fabs(w.error()) < 0.6 + (poll > 2 ? poll : 0), "now is known", w.error());
    }
    {
        World w;
        w.run(40);
        w.delay = [](double) { return 8.0; };
        w.run(60);
        check(std::fabs(w.clock.late() - 8) < 1, "8 s late is seen while it lasts", w.clock.late());
        check(std::fabs(w.error()) < 0.6, "being late does not move now", w.error());
        w.clock.changeAddress(true);
        check(w.clock.late() == 0, "at a new address nothing is late before its first list", w.clock.late());
        w.address = "b";
        w.run(10);
        check(std::fabs(w.error()) < 0.6, "a new address of the same broadcast keeps now", w.error());
        check(std::fabs(w.clock.late() - 8) < 1, "and still knows Twitch is late", w.clock.late());
        w.delay = [](double) { return 0.0; };
        w.run(6);
        check(w.clock.late() < 2, "Twitch has caught up", w.clock.late());
        w.steady += 300;  // a pause without lists
        check(w.clock.late() < 2, "a pause is not Twitch's fault", w.clock.late());
        w.run(1);
        check(w.clock.late() < w.clock.lateFrom(), "nor the first list after it", w.clock.late());
        w.clock.changeAddress(false);
        check(w.clock.now(w.steady) == 0, "another broadcast starts anew", w.clock.now(w.steady));
    }
    {
        World w;
        w.run(40);
        w.clock.observe("end", 1040, 2, w.steady + 100, w.steady + 100, 0, true);
        check(w.clock.late() == 0, "a finished broadcast is not late", w.clock.late());
    }
    {
        World w;
        w.run(40);
        w.delay = [](double) { return 100.0; };
        w.recording = 0;
        check(!w.clock.ending(), "an ordinary broadcast is not ending", 0);
        w.run(20);
        check(w.clock.ending(), "a broadcast that records nothing more is ending", 0);
        check(w.clock.late() > 8, "its lateness stays known, so nothing is opened again in vain", w.clock.late());
        World normal;
        normal.recording = 0;
        normal.run(40);
        normal.delay = [](double) { return 100.0; };
        normal.run(20);
        check(!normal.clock.ending(), "one that never names such pieces does not look ending", 0);
        check(normal.clock.late() > 8, "one that never names such pieces can be late", normal.clock.late());
    }
    {
        World w;
        w.run(40);
        w.answer = 6;
        w.maxLate = 0;
        w.run(20);
        check(w.maxLate < w.clock.lateFrom(), "a slow list is not Twitch's lateness", w.maxLate);
    }
    return failures ? 1 : 0;
}
