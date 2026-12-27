// The pointer's mathematics: made-up hands and recordings from a console.
//   g++ -std=c++17 -O2 -Isrc tests/motion_pointer_test.cpp src/core/motion_pointer.cpp src/core/wrist_lesson.cpp -o /tmp/mp && /tmp/mp
// Run it from the root of the repository: it reads tests/data/motion_poses.txt.
#include "core/motion_pointer.hpp"
#include "core/wrist_lesson.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using twns::MotionPointer;
using twns::WristLesson;
using Vector = MotionPointer::Vector;

namespace {

/// The acceleration as in a hand: it always trembles, by 4 mg. Without that the Joy-Con lies on
/// something.
Vector shaky(const Vector& v) {
    static std::mt19937 random(1);
    static std::normal_distribution<float> off(0, 0.004f);
    return {v.x + off(random), v.y + off(random), v.z + off(random)};
}

constexpr float DT = 0.005f, TWO_PI = 6.2831853f;
int failed = 0;

void check(bool good, const char* what) {
    std::printf("%s  %s\n", good ? "ok  " : "FAIL", what);
    failed += !good;
}

/// Everything is checked with both bases.
MotionPointer::Base base = MotionPointer::Base::Horizon;
struct Hand : MotionPointer::Hand {
    Hand() { tuning.base = base; }
};

struct Result {
    float x = 0, y = 0;      // where the pointer ended, px from the middle
};

/// `yaw` in °/s to the left at a time; the Joy-Con lies level, its sensor has its usual noise.
Result play(float seconds, float tremor, float error, const std::function<float(float)>& yaw, float steady = 2) {
    std::mt19937 dice(7);
    std::normal_distribution<float> noise;
    MotionPointer pointer(1e6f, 1e6f);
    Hand hand;
    MotionPointer::Settings settings;
    settings.speed = 32 * 40 / 1e6f;  // 32 px a degree, as on the 1280 px screen
    Result out;
    for (float t = 0; t < seconds; t += DT) {
        float shake = tremor * (std::sin(TWO_PI * 9.3f * t) + 0.6f * std::sin(TWO_PI * 0.7f * t));
        Vector turns{(shake + 0.07f * noise(dice)) / 360, 0.07f * noise(dice) / 360, (yaw(t) + shake + error + 0.07f * noise(dice)) / 360};
        Vector pull{0.002f * noise(dice), 0.002f * noise(dice), -1 + 0.002f * noise(dice)};
        const Vector way = MotionPointer::turn(hand, shaky(pull), turns, DT, steady);
        pointer.move(way, hand.speed, DT, settings);
    }
    out.x = pointer.x() - 5e5f;
    out.y = pointer.y() - 5e5f;
    return out;
}

/// How much of a turn of 30°/s round `axis` goes into left and right, with the nose `up` degrees up.
float sideways(float up, Vector axis) {
    const float r = up * TWO_PI / 360;
    Hand hand;
    float moved = 0;
    for (int i = 0; i < 20; i++) {
        const Vector turns{axis.x * 30 / 360, axis.y * 30 / 360, axis.z * 30 / 360};
        moved += MotionPointer::turn(hand, shaky({0, -std::sin(r), -std::cos(r)}), turns, DT, 0).x;
    }
    return std::fabs(moved) / (30 * 20 * DT);
}

/// The nose goes up past the vertical and on; then it is moved to the side.
float pastUpright(float end) {
    Hand hand;
    float angle = 0;
    for (; angle < end; angle += 60 * DT) {
        const float r = angle * TWO_PI / 360;
        MotionPointer::turn(hand, shaky({0, -std::sin(r), -std::cos(r)}), {60.0f / 360, 0, 0}, DT, 0);
    }
    const float r = angle * TWO_PI / 360;
    return MotionPointer::turn(hand, shaky({0, -std::sin(r), -std::cos(r)}), {0, 0, 30.0f / 360}, DT, 0).x;
}

/// Held for two minutes with the nose 50° up while the sensor thinks it turns 0.3°/s round the
/// Joy-Con's own length; then the nose goes to the side: the part of the way that stays level.
float afterLongError() {
    const float r = 50 * TWO_PI / 360;
    const Vector pull{0, -std::sin(r), -std::cos(r)};
    Hand hand;
    for (float t = 0; t < 120; t += DT) MotionPointer::turn(hand, shaky(pull), {0, 0.3f / 360, 0}, DT, 0);
    const Vector moved = MotionPointer::turn(hand, shaky(pull), {0, 0, 30.0f / 360}, DT, 0);
    return std::fabs(moved.x) / std::hypot(moved.x, moved.y);
}

/// First seen with the nose 50° up and rolled a quarter turn: a turn round the vertical one of
/// its cross axes goes sideways.
float firstSeenRolled() {
    const float r = 50 * TWO_PI / 360;
    Hand hand;
    const Vector moved = MotionPointer::turn(hand, shaky({-std::cos(r), -std::sin(r), 0}), {30.0f / 360, 0, 0}, DT, 0);
    const Vector next = MotionPointer::turn(hand, shaky({-std::cos(r), -std::sin(r), 0}), {30.0f / 360, 0, 0}, DT, 0);
    return std::fabs(moved.x + next.x) / (60 * DT);
}

struct Turned {
    Vector right, nose, face;  // the Joy-Con's axes in the room: x right, y ahead, z up
};

Turned pose(float yaw, float up, float roll) {
    const Vector nose{std::sin(yaw) * std::cos(up), std::cos(yaw) * std::cos(up), std::sin(up)}, r{std::cos(yaw), -std::sin(yaw), 0};
    const Vector u{r.y * nose.z - r.z * nose.y, r.z * nose.x - r.x * nose.z, r.x * nose.y - r.y * nose.x};
    const float c = std::cos(roll), s = std::sin(roll);
    return {{r.x * c - u.x * s, r.y * c - u.y * s, r.z * c - u.z * s}, nose, {u.x * c + r.x * s, u.y * c + r.y * s, u.z * c + r.z * s}};
}

/// Circles of the nose, 12° wide; returns how far each one takes the pointer, px.
/// `slow`: a part of each circle is drawn more slowly than the trembling limit.
float circleDrift(float up, float roll, int direction, bool slow) {
    constexpr float RAD = TWO_PI / 360, WIDE = 12 * RAD;
    constexpr int CIRCLES = 10;
    auto dot = [](Vector a, Vector b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto at = [&](float turn) {
        const float a = direction * TWO_PI * turn;
        return pose(WIDE * std::sin(a), up * RAD + WIDE * (std::cos(a) - 1), roll * RAD + 0.5f * WIDE * std::sin(a));
    };
    Hand hand;
    float turn = 0, x = 0, y = 0;
    Turned was = at(0);
    while (turn < CIRCLES) {
        const float place = turn - std::floor(turn);
        turn = std::min((float)CIRCLES, turn + (slow && place > 0.4f && place < 0.45f ? 0.02f : 1) * DT);
        const Turned is = at(turn);
        // The turn between the two poses, in the Joy-Con's axes, full turns per second.
        const float k = 0.5f / TWO_PI / DT;
        const Vector turns{(dot(is.nose, was.face) - dot(is.face, was.nose)) * k, (dot(is.face, was.right) - dot(is.right, was.face)) * k,
                           (dot(is.right, was.nose) - dot(is.nose, was.right)) * k};
        const Vector pull{-is.right.z, -is.nose.z, -is.face.z};
        const Vector d = MotionPointer::turn(hand, shaky(pull), turns, DT, 2);
        x += d.x;
        y += d.y;
        was = is;
    }
    return std::hypot(x, y) * 32 / CIRCLES;
}

/// The pointer after a movement given as poses over time, degrees.
Vector follow(float seconds, const std::function<Turned(float)>& at) {
    auto dot = [](Vector a, Vector b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    Hand hand;
    Vector out;
    Turned was = at(0);
    for (float t = DT; t < seconds; t += DT) {
        const Turned is = at(t);
        const float k = 0.5f / TWO_PI / DT;
        const Vector turns{(dot(is.nose, was.face) - dot(is.face, was.nose)) * k, (dot(is.face, was.right) - dot(is.right, was.face)) * k,
                           (dot(is.right, was.nose) - dot(is.nose, was.right)) * k};
        const Vector d = MotionPointer::turn(hand, shaky({-is.right.z, -is.nose.z, -is.face.z}), turns, DT, 0.5f);
        out.x += d.x;
        out.y += d.y;
        was = is;
    }
    return out;
}

void twists() {
    constexpr float RAD = TWO_PI / 360;
    // A twist by 90° in 0.5 s takes the nose 6° to the side.
    auto twist = [](float t) { return std::min(t, 0.5f) / 0.5f; };
    const Vector after = follow(0.6f, [&](float t) { return pose(6 * RAD * twist(t), 0, 90 * RAD * twist(t)); });
    // Then the hand points to and fro for 6 s and comes to 6° again.
    const Vector later = follow(7, [&](float t) { return pose((6 * twist(t) + (t > 1 ? 15 * std::sin(TWO_PI * 0.5f * (t - 1)) : 0)) * RAD, 0, 90 * RAD * twist(t)); });
    std::printf("      a twist whose nose goes 6 degrees moves the pointer %.1f, after pointing on %.1f\n", std::hypot(after.x, after.y), later.x);
    check(std::hypot(after.x, after.y) < 2, "a twist is held back");
    check(std::fabs(later.x - 6) < 0.7f, "what was held comes back while the hand points");
    // Slow twists too, 10 to 20 °/s.
    for (float speed : {10.0f, 15.0f, 20.0f}) {
        const float seconds = 60 / speed;
        const Vector slow = follow(seconds, [&](float t) { return pose(5 * RAD * t / seconds, 0, 60 * RAD * t / seconds); });
        std::printf("      a twist at %.0f degrees a second whose nose goes 5 degrees moves the pointer %.1f\n", speed, std::hypot(slow.x, slow.y));
        check(std::hypot(slow.x, slow.y) < 3.2f, "a slow twist is held back");
    }
    const Vector tilted = follow(0.5f, [&](float t) { return pose(40 * t * RAD, 0, 40 * t * RAD); });
    check(tilted.x > 0.93f * 40 * 0.5f, "pointing with a tilting wrist does not stick");
}

void circles() {
    float most = 0, mostSlow = 0;
    for (float up : {0.0f, 20.0f, 40.0f, 60.0f})
        for (float roll : {-25.0f, 0.0f, 25.0f})
            for (int direction : {1, -1}) {
                most = std::max(most, circleDrift(up, roll, direction, false));
                mostSlow = std::max(mostSlow, circleDrift(up, roll, direction, true));
            }
    std::printf("      a circle takes the pointer %.1f px away, one with a slow part %.1f px\n", most, mostSlow);
    check(most < 4, "circles come back to where they began");
    check(mostSlow < 6, "circles with a slow part too");
}

/// The real movements: the nose left and right must not go up and down, a twist must
/// not move much, whatever the pose.
void recordings() {
    std::ifstream file("tests/data/motion_poses.txt");
    check(file.good(), "the recordings are there");
    Hand hand;
    std::string line, part;
    char side = 'R';
    float across = 0, upright = 0, twisted = 0, noseWay = 0, arcs = 0;
    float x = 0, y = 0, left = 0, right = 0, top = 0, bottom = 0;  // the place and what it covers
    auto partOver = [&]() {
        if (part == "poses/twist") arcs += std::hypot(right - left, bottom - top);
        if (part == "poses/nose") noseWay += right - left;
        x = y = left = right = top = bottom = 0;
        if (part == "poses/nose") check(upright < 0.35f * across, "the nose left and right goes left and right");
        if (part == "poses/twist") twisted += across + upright;
        across = upright = 0;
    };
    auto recordingOver = [&]() {
        partOver();
        if (part.empty()) return;
        part.clear();
    };
    while (std::getline(file, line)) {
        std::istringstream in(line);
        if (line[0] == '#') continue;
        if (line[0] == 'H') {
            recordingOver();
            side = line[2];
            hand = {};
            hand.grip = WristLesson::usual(side == 'L');
            continue;
        }
        if (line[0] == 'S') {
            partOver();
            part = line.substr(2);
            hand.anchor();  // as the recorder does; the pauses between are not recorded
            continue;
        }
        Vector pull, turns;
        in >> pull.x >> pull.y >> pull.z >> turns.x >> turns.y >> turns.z;
        pull = {pull.x / 1000, pull.y / 1000, pull.z / 1000};
        turns = {turns.x / 3600, turns.y / 3600, turns.z / 3600};
        const Vector d = MotionPointer::turn(hand, shaky(pull), turns, 0.02f, 0.5f);
        x += d.x;
        y += d.y;
        left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
        across += std::fabs(d.x);
        upright += std::fabs(d.y);
    }
    recordingOver();
    std::printf("      twisting moved %.0f degrees in all\n", twisted);
    check(arcs < 50 && noseWay > 750, "twists draw no arc, the nose goes as far as before");  // 0.11.10: 199 and 771
    std::printf("      twists drew arcs of %.0f degrees in all, the nose went %.0f degrees\n", arcs, noseWay);
    check(twisted < 1750, "twisting hardly moves the pointer");  // 0.11.8: 2224
}

/// The nose goes up and down for 30 s while the gyroscope is wrong by 0.3 °/s
/// upwards; returns how far up or down the pointer ends, px.
float heightAfterError() {
    constexpr float RAD = TWO_PI / 360, WIDE = 12;
    Hand hand;
    float y = 0;
    for (float t = 0; t < 30; t += DT) {
        const float up = WIDE * std::sin(TWO_PI * 0.5f * t) * RAD;
        const float speed = WIDE * TWO_PI * 0.5f * std::cos(TWO_PI * 0.5f * t);
        y += MotionPointer::turn(hand, shaky({0, -std::sin(up), -std::cos(up)}), {(speed + 0.3f) / 360, 0, 0}, DT, 0.5f).y;
    }
    return std::fabs(y) * 32;
}

/// Laid down sharply, the nose falls by 50° in 1.2 s and the jolt goes into the
/// accelerometer; then it lies on the table, where the console gives exactly 0, but for the nudge
/// of SL. `centred`: SL 0.1 s after it lay still. Returns the way of the pointer from then on, px.
float afterLaidDown(bool centred, float jolt) {
    constexpr float RAD = TWO_PI / 360, FALL = 1.2f, LIES = 1, LOOK = LIES + FALL + 0.1f;
    Hand hand;
    float x = 0, y = 0;
    bool looking = false;
    for (float t = 0; t < 8; t += DT) {
        const float part = std::clamp((t - LIES) / FALL, 0.0f, 1.0f), up = 50 * RAD * (1 - part);
        const bool falls = part > 0 && part < 1;
        Vector turns{falls ? -50 / FALL / 360 : 0, 0, 0}, pull{0, -std::sin(up) + (falls ? jolt : 0), -std::cos(up)};
        if (!looking && t >= LOOK) {
            looking = true;
            if (centred) hand.anchor();
        }
        if (looking && t < LOOK + 0.15f) turns.x = 4 * std::sin((t - LOOK) / 0.15f * TWO_PI) / 360;
        const Vector d = MotionPointer::turn(hand, pull, turns, DT, 0.5f);
        if (looking) x += d.x, y += d.y;
    }
    return std::hypot(x, y) * 32;
}

/// Turned left and right on a table, then let go; for a second after that the console
/// tells of a tilt that is not there. Returns the way across the screen and the climb after it, px.
Vector onTable(float falseTilt) {
    std::mt19937 dice(3);
    std::normal_distribution<float> noise(0, 0.0007f);
    Hand hand;
    float across = 0, climb = 0;
    for (float t = 0; t < 5; t += DT) {
        const bool turned = t > 1 && t < 3, after = t >= 3 && t < 4;
        const Vector turns{after ? falseTilt / 360 : 0, 0, turned ? -20.0f / 360 : 0};
        const Vector d = MotionPointer::turn(hand, {noise(dice), noise(dice), -1 + noise(dice)}, turns, DT, 0.5f);
        across += d.x * 32;
        if (t >= 3) climb += std::fabs(d.y) * 32;
    }
    return {across, climb, 0};
}

/// The hand goes 100° to the right and 10° back; how far from the right edge it is then, px.
float backFromEdge(bool edges) {
    MotionPointer pointer(1280, 720);
    MotionPointer::Settings settings;
    settings.edges = edges;
    for (int i = 0; i < 100; i++) pointer.move({1, 0, 0}, 1 / DT, DT, settings);
    for (int i = 0; i < 10; i++) pointer.move({-1, 0, 0}, 1 / DT, DT, settings);
    return 1280 - pointer.x();
}

struct Reading {
    Vector pull, turns;
};

/// A step of a recording.
struct Part {
    bool twist;
    std::vector<Reading> readings;
};
struct Recording {
    bool left;
    std::vector<Part> parts;
};

std::vector<Recording> allRecordings() {
    std::ifstream file("tests/data/motion_poses.txt");
    std::vector<Recording> out;
    std::string line;
    while (std::getline(file, line)) {
        if (line[0] == '#') continue;
        if (line[0] == 'H') {
            out.push_back({line[2] == 'L', {}});
        } else if (line[0] == 'S') {
            out.back().parts.push_back({line.substr(2) == "poses/twist", {}});
        } else {
            std::istringstream in(line);
            Vector pull, turns;
            in >> pull.x >> pull.y >> pull.z >> turns.x >> turns.y >> turns.z;
            out.back().parts.back().readings.push_back({{pull.x / 1000, pull.y / 1000, pull.z / 1000}, {turns.x / 3600, turns.y / 3600, turns.z / 3600}});
        }
    }
    return out;
}

/// How far the pointer strays during each twisting (level, slanted, upright), px.
std::vector<float> strayed(const Recording& recording, const MotionPointer::Grip& grip) {
    Hand hand;
    hand.grip = grip;
    std::vector<float> out;
    for (const auto& part : recording.parts) {
        hand.anchor();
        float x = 0, y = 0, left = 0, right = 0, top = 0, bottom = 0;
        for (const auto& r : part.readings) {
            const Vector d = MotionPointer::turn(hand, shaky(r.pull), r.turns, 0.02f, 0.5f);
            x += d.x, y += d.y;
            left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
        }
        if (part.twist) out.push_back(std::hypot(right - left, bottom - top) * 32);
    }
    return out;
}

/// The axis comes from the level and the slanted twisting. The upright one, which the lesson
/// does not see, was compared on the full recordings: 50 readings a second are too few for it.
void lessons() {
    float usual = 0, taught = 0;
    for (const auto& recording : allRecordings()) {
        std::vector<const Part*> twists;
        for (const auto& part : recording.parts)
            if (part.twist) twists.push_back(&part);
        WristLesson lesson;
        Hand hand;
        for (int i = 0; i < 2; i++) {
            hand = {};
            lesson.begin();
            // The recordings are shorter than a lesson: each twisting is played again.
            for (int again = 0; again < 3 && lesson.step() == i; again++) {
                for (const auto& r : twists[i]->readings) {
                    MotionPointer::turn(hand, shaky(r.pull), r.turns, 0.02f, 0.5f);
                    if (lesson.step() == i) lesson.turned(r.turns, hand.up, 0.02f);
                }
                for (int k = 0; k < 10; k++) lesson.turned({0.3f, 0, 0}, hand.up, 0.02f);  // the next time is another cone
            }
        }
        check(lesson.done(), "the lesson ends");
        const auto axis = lesson.axis();
        check(axis.has_value(), "it finds an axis");
        if (!axis) continue;
        const bool left = recording.left;
        const auto moves = [&](const MotionPointer::Grip& grip) {
            const auto out = strayed(recording, grip);
            return out[0] + out[1];
        };
        const float before = moves(WristLesson::usual(left)), after = moves(*axis);
        std::printf("      %s: axis %.1f %.1f, the pointer strays %.0f px, before the lesson %.0f\n", left ? "left" : "right", axis->side, axis->raise, after, before);
        usual += before;
        taught += after;
    }
    check(taught < usual * 0.9f, "a lesson helps");
}

/// A hand whose axis is far from the usual one twists by `wide` degrees each way.
std::optional<MotionPointer::Grip> taughtBy(MotionPointer::Grip hand, float wide, float raised) {
    const float side = hand.side * TWO_PI / 360, raise = hand.raise * TWO_PI / 360;
    const Vector axis{std::sin(side), std::cos(side) * std::cos(raise), std::cos(side) * std::sin(raise)};
    WristLesson lesson;
    for (float t = 0; t < 60 && !lesson.done(); t += DT) {
        const float speed = wide * TWO_PI * 0.7f * std::cos(TWO_PI * 0.7f * t) / 360;
        const float nose = lesson.step() == 0 ? 0 : raised * TWO_PI / 360;
        lesson.begin();
        lesson.turned({axis.x * speed, axis.y * speed, axis.z * speed}, {0, std::sin(nose), std::cos(nose)}, DT);
    }
    return lesson.axis();
}

/// How far behind a hand that turns at `speed` °/s the pointer is, px.
float behind(MotionPointer::Settings::Smooth smooth, float speed) {
    MotionPointer pointer(1280, 720), hand(1280, 720);
    MotionPointer::Settings settings;
    settings.smooth = smooth;
    const Vector way{speed * DT, 0, 0};
    for (int i = 0; i < 100; i++) pointer.move(way, speed, DT, settings), hand.move(way, speed, DT, {});
    return hand.x() - pointer.x();
}

/// How wide a trembling of a third of a degree is on the screen, px.
float trembling(MotionPointer::Settings::Smooth smooth) {
    MotionPointer pointer(1280, 720);
    MotionPointer::Settings settings;
    settings.smooth = smooth;
    float low = 1e6f, high = 0, at = 0;
    for (float t = 0; t < 3; t += 1 / 60.0f) {
        const float next = 0.17f * std::sin(TWO_PI * 9.3f * t);
        pointer.move({next - at, 0, 0}, 1, 1 / 60.0f, settings);
        at = next;
        if (t < 1) continue;
        low = std::min(low, pointer.x()), high = std::max(high, pointer.x());
    }
    return high - low;
}

/// For how long a hand that trembles by `degrees` seems to stay in its place, s.
float staysFor(float degrees, float seconds) {
    MotionPointer pointer(1280, 720);
    MotionPointer::Place place;
    place.set(pointer.x(), pointer.y());
    float at = 0, stays = 0, longest = 0;
    for (float t = 0; t < seconds; t += DT) {
        const float next = degrees * (0.4f * std::sin(TWO_PI * 9.3f * t) + 0.6f * std::sin(TWO_PI * 0.7f * t));
        pointer.move({next - at, 0, 0}, std::fabs(next - at) / DT, DT, {});
        at = next;
        stays = place.left(pointer.x(), pointer.y()) ? 0 : stays + DT;
        longest = std::max(longest, stays);
    }
    return longest;
}

/// Twists of 40 degrees from end to end. `second`: 1 or -1, which way the second step begins:
/// one of them goes on where the first stopped.
std::optional<MotionPointer::Grip> taughtByNarrowTwists(float second) {
    WristLesson lesson;
    for (int step = 0; step < WristLesson::STEPS; step++) {
        const float nose = step == 0 ? 0 : 40 * TWO_PI / 360;
        lesson.begin();
        for (float t = 0; t < 60 && lesson.step() == step; t += DT) {
            const float speed = (step == 0 ? 1 : second) * 20 * TWO_PI * 0.7f * std::sin(TWO_PI * 0.7f * t) / 360;
            lesson.turned({0, speed, 0}, {0, std::sin(nose), std::cos(nose)}, DT);
        }
    }
    check(lesson.done(), "the narrow lesson ends");
    return lesson.axis();
}

void lessonRules() {
    const auto found = taughtBy({10, -8}, 60, 40);
    check(found && std::fabs(found->side - 10) < 1 && std::fabs(found->raise + 8) < 1, "an unusual axis is found");
    check(!taughtBy({10, -8}, 15, 40), "small turns teach nothing");
    check(!taughtByNarrowTwists(1) && !taughtByNarrowTwists(-1), "small turns do not add up over the steps");
    check(!taughtBy({10, -8}, 60, 0), "the second step waits for the raised nose");
    check(!taughtBy({28, 0}, 60, 40), "no axis no wrist has");
    WristLesson lesson;
    for (int i = 0; i < 4000; i++) lesson.turned({0, 0.3f * std::sin(i * 0.02f), 0}, {0, 0, 1}, DT);
    check(lesson.all() == 0, "nothing counts before the person starts");
    lesson.begin();
    for (int i = 0; i < 4000; i++) lesson.turned({0.3f * std::sin(i * 0.02f), 0, 0}, {0, 0, 1}, DT);
    check(lesson.part() == 0 && lesson.hint() == WristLesson::Hint::Twist, "swinging the nose does not count and is told");
    check(!WristLesson::likely({NAN, 0}) && !WristLesson::likely({0, 500}) && WristLesson::likely(WristLesson::usual(true)), "broken stored values are seen");
}

void everything() {
    recordings();
    circles();
    twists();
    const float height = heightAfterError();
    std::printf("      an error of the gyroscope moves the pointer %.0f px up or down in 30 s\n", height);
    check(height < 60, "gravity keeps the height while the hand moves");
    for (bool centred : {true, false})
        for (float jolt : {0.4f, -0.4f}) {
            const float way = afterLaidDown(centred, jolt);
            std::printf("      laid down sharply%s: the pointer goes %.0f px by itself\n", centred ? " and centred" : "", way);
            check(way < 7, "on the table it does not run away");
        }
    const Vector lying = onTable(1.5f);
    std::printf("      on a table: %.0f px across for a turn of 40 degrees, %.1f px up after it\n", lying.x, lying.y);
    check(std::fabs(std::fabs(lying.x) - 40 * 32) < 40, "on a table turning left and right moves the pointer as in a hand");
    check(lying.y < 10, "on a table a tilt that is not there does not move it");
    check(backFromEdge(false) == 0 && std::fabs(backFromEdge(true) - 320) < 1, "the hand turns back at the edge only when that is on");
    using Smooth = MotionPointer::Settings::Smooth;
    std::printf("      trembling on the screen: %.1f px, weak %.1f, usual %.1f\n", trembling(Smooth::Off), trembling(Smooth::Weak), trembling(Smooth::Usual));
    check(trembling(Smooth::Weak) < 0.7f * trembling(Smooth::Off) && trembling(Smooth::Usual) < 0.85f * trembling(Smooth::Weak), "smoothing calms a slow hand");
    check(behind(Smooth::Off, 2) == 0 && behind(Smooth::Weak, 2) < behind(Smooth::Usual, 2) && behind(Smooth::Usual, 2) < 4, "a slow pointer is hardly behind");
    check(behind(Smooth::Weak, 25) == 0 && behind(Smooth::Usual, 25) == 0, "a fast pointer is not behind at all");
    check(staysFor(0.6f, 10) > 9.9f, "a trembling hand stays in its place, so the pointer hides");
    check(staysFor(6, 10) < 1, "a hand that moves does not");
    lessons();
    lessonRules();
    for (float pose : {0.0f, 45.0f, 90.0f}) {
        check(sideways(pose, {0, 1, 0}) < 0.02f, "twisting round its own length moves nothing");
        check(std::fabs(sideways(pose, {0, 0, 1}) - 1) < 0.05f, "the nose left and right moves it fully");
    }
    check(pastUpright(60) < 0 && pastUpright(90) < 0 && pastUpright(110) < 0, "past upright left stays left");
    check(afterLongError() > 0.99f, "the sensor's error does not turn left and right away with the nose up");
    check(firstSeenRolled() > 0.95f, "a rolled Joy-Con first seen with the nose up knows its left and right");
    auto still = [](float) { return 0.0f; };
    auto slowStop = [](float t) { return t > 1 && t < 3 ? 3.0f : 0.0f; };
    Result stop = play(10, 0.3f, 0, slowStop);
    check(std::fabs(stop.x + 6 * 32) < 12, "after a slow movement the pointer stays where it came");
    // A sensor's error of 0.1 °/s in a hand that trembles; and a slow movement must not come back after the stop.
    const float crept = std::fabs(play(120, 0.35f, 0.1f, still, 0.5f).x);
    std::printf("      a held Joy-Con creeps %.0f px in 2 minutes\n", crept);
    check(crept < 40, "a hand held in one place does not creep");
    for (float speed : {0.8f, 1.2f, 1.8f}) {
        auto slow = [speed](float t) { return t > 8 && t < 13 ? speed : 0.0f; };
        const float back = play(33, 0.35f, 0, slow, 0.5f).x - play(13, 0.35f, 0, slow, 0.5f).x;
        std::printf("      after a movement of %.1f degrees a second the pointer goes %.0f px\n", speed, back);
        check(std::fabs(back) < 6, "after a slow movement the pointer does not go back");
    }
    Result table = play(10, 0, 0, still);
    check(std::hypot(table.x, table.y) < 1, "on a table the pointer does not move");
}

/// 40° up and back, twisted meanwhile. The way that is left for each strength.
float twisted(MotionPointer::Twist twist) {
    Hand hand;
    hand.tuning.twist = twist;
    float way = 0;
    // An axis 10° beside the Joy-Con's own length: the nose draws an arc.
    for (int i = 0; i < 400; i++) {
        const float speed = (i / 100) % 2 ? -90.0f : 90.0f;
        const Vector turns{speed * 0.17f / 360, speed * 0.98f / 360, 0};
        const Vector gone = MotionPointer::turn(hand, shaky({0, 0, -1}), turns, DT, 0);
        way += std::hypot(gone.x, gone.y);
    }
    return way;
}

/// The pose is taken during a push, as below, then the nose goes 20° up (or down, `way` -1): how far the pointer goes.
float raisedAfterPush(float way) {
    Hand hand;
    for (int i = 0; i < 10; i++) MotionPointer::turn(hand, {0, 0.25f, -0.97f}, {}, DT, 0);
    for (int i = 0; i < 300; i++) MotionPointer::turn(hand, shaky({0, 0, -1}), {}, DT, 0);
    float gone = 0;
    for (int i = 0; i < 200; i++) {
        const float r = way * 20 * (i + 1) / 200 * TWO_PI / 360;
        gone += MotionPointer::turn(hand, shaky({0, -std::sin(r), -std::cos(r)}), {way * 20.0f / 360, 0, 0}, DT, 0).y;
    }
    return std::fabs(gone);
}

/// The pose is taken with the hand `roll` degrees askew while gravity is not yet known to
/// the pointer (a push at that moment), then the hand goes 30° level to the side: how far up or down
/// the pointer goes, degrees. A tenth of the way is what paying back the correction takes.
float levelAfterPush(MotionPointer::Trust trust) {
    Hand hand;
    hand.tuning.gravity = trust;
    const Vector pushed{0, 0.25f, -0.97f};
    for (int i = 0; i < 10; i++) MotionPointer::turn(hand, pushed, {}, DT, 0);
    for (int i = 0; i < 200; i++) MotionPointer::turn(hand, shaky({0, 0, -1}), {}, DT, 0);
    float way = 0;
    for (int i = 0; i < 200; i++) way += MotionPointer::turn(hand, shaky({0, 0, -1}), {0, 0, -30.0f / 360}, DT, 0).y;
    return std::fabs(way);
}

void tunings() {
    using Twist = MotionPointer::Twist;
    using Trust = MotionPointer::Trust;
    const float off = twisted(Twist::Off), weak = twisted(Twist::Weak), usual = twisted(Twist::Usual);
    std::printf("      a twisted wrist moves the pointer %.1f degrees, weakly held %.1f, as usual %.1f\n", off, weak, usual);
    check(usual < 0.8f * weak && weak < 0.8f * off, "each strength of the twist protection holds more");
    if (base == MotionPointer::Base::Pose) std::printf("      a pose taken during a push: %.1f degrees up or down on 30 to the side\n", levelAfterPush(Trust::Usual));
    else for (Trust t : {Trust::Weak, Trust::Usual, Trust::Strong}) {
            const float way = levelAfterPush(t);
            std::printf("      a pose taken during a push: %.1f degrees up or down on 30 to the side\n", way);
            check(way < 3.3f, "a pose taken askew does not tilt the horizon");
        }
    const float up = raisedAfterPush(1), down = raisedAfterPush(-1);
    std::printf("      after a push 20 degrees up move the pointer %.1f, down %.1f\n", up, down);
    check(up > 16 && down > 16, "a pose taken askew does not hold the pointer back");
    Hand hand;
    hand.tuning.withoutCreep = false;
    float crept = 0;
    for (int i = 0; i < 6000; i++) crept += MotionPointer::turn(hand, shaky({0, 0, -1}), {0, 0, 0.1f / 360}, DT, 0).x;
    check(std::fabs(std::fabs(crept) - 3) < 0.1f, "with the creeping left in, the sensor's error is seen whole");
}

}  // namespace

int main() {
    for (auto b : {MotionPointer::Base::Horizon, MotionPointer::Base::Pose}) {
        base = b;
        std::printf("--- counted from the %s\n", b == MotionPointer::Base::Horizon ? "horizon" : "pose");
        everything();
        tunings();
    }
    return failed;
}
