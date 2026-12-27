// A press of ZR or A must not take the pointer off what it stood on, nor stop a hand on the move.
//   g++ -std=c++17 -O2 -Isrc tests/steady_press_test.cpp src/core/steady_press.cpp -o /tmp/sp && /tmp/sp
#include "core/steady_press.hpp"

#include <cmath>
#include <cstdio>

using twns::SteadyPress;

namespace {

constexpr double FRAME = 1 / 60.0;
int failed = 0;

void check(bool good, const char* what) {
    std::printf("%s  %s\n", good ? "ok  " : "FAIL", what);
    failed += !good;
}

struct Play {
    SteadyPress press;
    double now = 10;
    float x = 600;
    void frames(int n, float step, float speed) {
        for (int i = 0; i < n; i++) {
            now += FRAME;
            x += step;
            press.follow(now, {x, 300}, speed);
        }
    }
};

}  // namespace

int main() {
    Play a;
    a.frames(20, 0, 1);
    a.frames(3, 5, 9);  // the wrist begins to turn before the button gives way
    a.press.press();
    check(std::fabs(a.press.shown().x - 600) < 0.01f, "a press lands where the pointer stood before the shove");
    a.frames(6, 1, 9);
    check(a.press.shown().x == a.press.touch().x && std::fabs(a.press.shown().x - 600) < 0.01f, "while pressed the pointer stands");
    const auto shove = a.press.shove();
    check(shove && std::fabs(shove->before - 15) < 0.01f && std::fabs(shove->after - 6) < 0.01f && !a.press.shove(), "the shove is told once");
    a.press.release();
    a.frames(3, 0, 1);
    check(a.press.shown().x > 605 && a.press.shown().x < 620, "after the release it goes to the hand at once, smoothly");
    a.frames(5, 0, 1);
    check(std::fabs(a.press.shown().x - a.x) < 0.01f, "then it is with the hand again");

    Play h;
    h.frames(20, 0, 1);
    h.press.press();
    h.frames(1, 16, 60);
    h.frames(8, 0, 1);
    check(!h.press.drags() && std::fabs(h.press.shown().x - h.x) < 0.01f && std::fabs(h.press.touch().x - 600) < 0.01f, "the pointer goes with a hand 16 px away, the finger stays");

    Play b;
    b.frames(20, 0, 1);
    b.press.press();
    b.frames(1, 30, 60);
    check(b.press.drags() && std::fabs(b.press.touch().x - 600) < 0.01f, "a drag begins where the finger was");
    b.frames(5, 10, 60);
    check(std::fabs(b.press.touch().x - 650) < 0.01f, "a drag goes with the hand");
    b.frames(3, 0, 1);
    const float end = b.press.shown().x;
    b.press.release();
    b.frames(1, 0, 1);
    check(std::fabs(b.press.shown().x - end) < 0.01f && std::fabs(end - b.x) < 0.01f, "the pointer does not jump at the end of a drag");

    Play c;
    c.frames(20, 10, 40);
    c.press.press();
    check(std::fabs(c.press.shown().x - c.x) < 0.01f, "a hand on the move presses where it is now");
    const float pressed = c.x;
    bool stood = false;
    for (int i = 0; i < 12; i++) {
        if (i == 6) c.press.release();
        c.frames(1, 2, 5);
        stood |= std::fabs(c.press.shown().x - c.x) > 0.01f;
    }
    check(!stood, "and is not stopped by the press or the release");
    c.press.press();
    c.frames(1, 8, 5);
    c.frames(1, 8, 5);
    check(std::fabs(c.press.touch().x - (pressed + 24)) < 0.01f, "the finger stays where it was pressed");

    Play k;
    k.frames(20, 0, 1);
    k.press.press(true);
    k.frames(3, 5, 9);
    check(std::fabs(k.press.shown().x - k.x) < 0.01f && std::fabs(k.press.touch().x - k.x) < 0.01f, "over the keys pointer and finger go with the hand");

    Play d;
    d.press.on = false;
    d.frames(20, 0, 1);
    d.frames(3, 5, 9);
    d.press.press();
    d.frames(2, 3, 9);
    check(std::fabs(d.press.touch().x - 615) < 0.01f && std::fabs(d.press.shown().x - 621) < 0.01f, "off: the press lands at once, the pointer goes with the hand");
    d.press.release();
    d.frames(1, 0, 1);
    check(std::fabs(d.press.shown().x - d.x) < 0.01f, "off: no waiting after the release");

    Play f;
    f.frames(20, 0, 1);
    f.press.press();
    f.frames(2, 1, 9);
    f.x = 100;  // SL while the button is down
    f.press.moveTo({f.x, 300});
    check(std::fabs(f.press.shown().x - 100) < 0.01f, "centring takes the pointer to the middle at once");
    f.frames(3, 0, 1);
    check(!f.press.drags() && std::fabs(f.press.touch().x - 600) < 0.01f, "centring does not move a finger that is down");
    f.frames(5, 10, 60);
    check(f.press.drags() && std::fabs(f.press.touch().x - 600) < 30.01f, "and a drag goes on from there");

    Play e;
    e.press.press();
    check(e.press.drags() == false, "a press before any movement is harmless");
    return failed;
}
