#include "core/wrist_lesson.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace twns {

namespace {
using Vector = MotionPointer::Vector;
using Grip = MotionPointer::Grip;

constexpr float TURN = 360, DEGREES = 180 / 3.14159265f;

// The axis most hands start near and how much twisting finds it: six recordings of one person
// (reports of 24.12).
constexpr float USUAL_SIDE = 6.7f, USUAL_RAISE = 5;
constexpr float ENOUGH = 600;     // degrees in each step
constexpr float MOST = 20;        // degrees each way; an axis at the limit was not found
constexpr float PIECE_SECONDS = 0.1f, TWIST_SPEED = 20, ALONG = 0.85f;  // mostly round the Joy-Con
constexpr float WIDE = 60;        // degrees between both ends of the turns: smaller ones do not show the axis
constexpr float OTHER_WAY = 3;    // degrees of a piece across the Joy-Con: the nose went elsewhere
constexpr float HINT_AFTER = 1.2f;  // s
constexpr float SAMPLE_EVERY = 4;  // degrees
constexpr size_t LEAST_SAMPLES = 20;  // of a stretch that says something
constexpr float LEVEL_MOST = 30, RAISED_LEAST = 15, RAISED_MOST = 75;  // degrees of the nose

float dot(const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(const Vector& a) { return std::sqrt(dot(a, a)); }
Vector scaled(const Vector& a, float k) { return {a.x * k, a.y * k, a.z * k}; }
Vector sum(const Vector& a, const Vector& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vector cross(const Vector& a, const Vector& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

Vector direction(const Grip& axis) {
    const float side = axis.side / DEGREES, raise = axis.raise / DEGREES;
    return {std::sin(side), std::cos(side) * std::cos(raise), std::cos(side) * std::sin(raise)};
}
}  // namespace

Grip WristLesson::usual(bool left) { return left ? Grip{USUAL_SIDE, 0} : Grip{-USUAL_SIDE, -USUAL_RAISE}; }

bool WristLesson::likely(const Grip& axis) { return std::fabs(axis.side) < MOST && std::fabs(axis.raise) < MOST; }

Vector WristLesson::Pose::out(const Vector& v) const { return sum(sum(scaled(x, v.x), scaled(y, v.y)), scaled(z, v.z)); }

void WristLesson::begin() {
    if (done() || going) return;
    going = true;
    stretches.emplace_back();  // how the hand came here is no part of the twisting
    piece = {};
    samples = {};
    pieceTurned = pieceSeconds = sinceSample = otherwise = 0;
    roll = rollLow = rollHigh = 0;  // the hand turned unseen between the steps
    hintNow = Hint::None;
}

void WristLesson::turned(const Vector& turns, const Vector& up, float seconds) {
    if (!going || seconds <= 0) return;
    const Vector way = scaled(turns, TURN * seconds);
    const float angle = length(way) / DEGREES;
    if (angle > 0) {
        const Vector axis = scaled(way, 1 / (angle * DEGREES));
        const float c = std::cos(angle), s = std::sin(angle);
        const auto carried = [&](const Vector& v) { return sum(sum(scaled(v, c), scaled(cross(axis, v), s)), scaled(axis, dot(axis, v) * (1 - c))); };
        const Pose was = pose;
        pose = {was.out(carried({1, 0, 0})), was.out(carried({0, 1, 0})), was.out(carried({0, 0, 1}))};
    }
    piece = sum(piece, way);
    pieceTurned += length(way);
    pieceSeconds += seconds;
    sinceSample += std::fabs(way.y);
    if (sinceSample >= SAMPLE_EVERY) {
        sinceSample = 0;
        samples.push_back(pose);
    }
    if (pieceSeconds >= PIECE_SECONDS) closePiece(up);
}

void WristLesson::closePiece(const Vector& up) {
    const Vector way = piece;
    const Stretch seen = std::exchange(samples, {});
    const float speed = pieceTurned / pieceSeconds, lasted = pieceSeconds, size = length(way);
    piece = {};
    pieceTurned = pieceSeconds = 0;
    roll += way.y;
    rollLow = std::min(rollLow, roll);
    rollHigh = std::max(rollHigh, roll);
    widest = std::max(widest, rollHigh - rollLow);

    const float nose = std::asin(std::clamp(up.y, -1.0f, 1.0f)) * DEGREES;
    const Hint pose = stepNow == 0 ? (nose > LEVEL_MOST ? Hint::Lower : nose < -LEVEL_MOST ? Hint::Raise : Hint::None)
                                   : (nose > RAISED_MOST ? Hint::Lower : nose < RAISED_LEAST ? Hint::Raise : Hint::None);
    const bool twist = speed > TWIST_SPEED && std::fabs(way.y) > ALONG * size;
    if (!twist || pose != Hint::None) {
        otherwise += lasted;
        if (otherwise > HINT_AFTER) hintNow = pose != Hint::None ? pose : Hint::Twist;
        // The nose went somewhere else: what comes next is another cone.
        const float across = std::hypot(way.x, way.z);
        if ((across > OTHER_WAY && across > std::fabs(way.y)) || pose != Hint::None)
            if (!stretches.back().empty()) stretches.emplace_back();
        return;
    }
    otherwise = 0;
    hintNow = Hint::None;
    const float along = std::fabs(way.y);
    counted += along;
    inStep += along;
    stretches.back().insert(stretches.back().end(), seen.begin(), seen.end());
    if (inStep < ENOUGH) return;
    stepNow++;
    going = false;
    inStep = 0;
    stretches.emplace_back();
}

float WristLesson::part() const { return done() ? 1 : std::min(1.0f, inStep / ENOUGH); }

/// How far the axis strays from its own middle while the wrist twists: the squares of the angles.
float WristLesson::stray(const Stretch& stretch, const Grip& axis) {
    const Vector along = direction(axis);
    Vector middle;
    for (const auto& p : stretch) middle = sum(middle, p.out(along));
    middle = scaled(middle, 1 / std::max(1e-6f, length(middle)));
    float out = 0;
    for (const auto& p : stretch) {
        const float off = std::acos(std::clamp(dot(p.out(along), middle), -1.0f, 1.0f));
        out += off * off;
    }
    return out;
}

float WristLesson::stray(const Grip& axis) const {
    float out = 0;
    for (const auto& s : stretches)
        if (s.size() >= LEAST_SAMPLES) out += stray(s, axis);
    return out;
}

std::optional<Grip> WristLesson::axis() const {
    if (!done() || widest < WIDE) return std::nullopt;
    if (std::none_of(stretches.begin(), stretches.end(), [](const Stretch& s) { return s.size() >= LEAST_SAMPLES; })) return std::nullopt;
    Grip best;
    float least = stray(best);
    for (float by = 8; by > 0.2f;) {
        const Grip from = best;
        for (int i = -1; i <= 1; i++)
            for (int j = -1; j <= 1; j++) {
                const Grip there{std::clamp(from.side + i * by, -MOST, MOST), std::clamp(from.raise + j * by, -MOST, MOST)};
                if (const float v = stray(there); v < least - 1e-9f) least = v, best = there;
            }
        if (best.side == from.side && best.raise == from.raise) by /= 2;
    }
    return likely(best) ? std::optional(best) : std::nullopt;
}

}  // namespace twns
