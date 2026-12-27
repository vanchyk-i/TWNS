#include "core/motion_pointer.hpp"

#include <algorithm>
#include <cmath>

namespace twns {

namespace {
using Vector = MotionPointer::Vector;

constexpr float DEGREES_ACROSS = 40;  // of the hand for the screen's width at speed 1
constexpr float TURN = 360, TO_RADIANS = 2 * 3.14159265f;
constexpr float SPEED_SECONDS = 0.05f;

// «Up» (gyrowiki, «Finding gravity»): the accelerometer corrects it fast in calm and slowly
// while the hand shakes.
constexpr float SHAKE_SECONDS = 0.25f, SHAKING_TRUST = 0.1f;  // s; per second
/// From how much shaking (g) it is trusted less, from how much hardly; and how fast in calm, per second.
struct GravityTrust {
    float shakesFrom, shakesFully, calm;
};
constexpr GravityTrust POSE_TRUST{0.01f, 0.4f, 1};
// Base::Horizon believes it only in calm, but then at once: pushes on a table must not tilt the horizon.
constexpr float HORIZON_FROM = 0.005f, HORIZON_FULLY = 0.05f;
constexpr float HORIZON_CALM[] = {3, 6, 10};  // Trust::Weak, Usual, Strong

// Base::Horizon: what gravity corrects reaches the pointer only with the hand's own movement, as
// this part of it, and so much of the rest per second at most.
constexpr float PART = 0.1f, PAY = 6;
constexpr float CANCEL = 0.85f;       // of a movement gravity does not see
// °: what gravity corrects beyond this moves the middle instead. Else a pose taken during a push
// would hold the pointer back for half a turn of the hand.
constexpr float MOST_DEBT = 3;
constexpr float LOW = 15, HIGH = 40;  // degrees: up to the first the angles count from the horizon, from the second on from the nose

constexpr float NEARLY_UPRIGHT = 0.7f, CLEARLY_LEVEL = 0.85f;  // sine of the way from the vertical: 44°, 58°; from a recording
constexpr float UPRIGHT = 0.2f;    // 12°: here «up» says nothing about left and right
constexpr float OPPOSITE = -0.7f;   // cosine
constexpr float LEVEL_PULL = 1;    // per second: «up» corrects the axis the gyroscope carries
constexpr float FACE_PULL = 2;     // per second, nose up: the axis goes to the buttons' own one
constexpr float TWISTING = 60;     // °/s: at this speed the face is on its way and pulls nothing

constexpr float NEW_POSE_FROM = 60;  // degrees: near 90° the angles from a pose are no use
// A hand that holds the Joy-Con another way now stops in between: the pose is taken anew there.
constexpr float OTHER_POSE_FROM = 35, OTHER_ROLL_FROM = 30, CALM_SECONDS = 0.3f, CALM_SPEED = 2;
constexpr float SURE_FROM = 0.7f, SURE_FULLY = 0.95f;  // sine of the way from the vertical
constexpr float ROLL_TRUST = 1;     // per second: gravity corrects the pose round the nose
// Base::Pose, per second: and how high the nose is.
constexpr float HEIGHT_TRUST = 0.5f, HEIGHT_PART = 0.1f;
constexpr float MOVES_FROM = 0.5f;    // °/s: not while the hand is still, or the pointer would creep

// What «steady» takes off is given back while the hand moves faster: this part of the way,
// fully from this many times «steady».
constexpr float PAYS_BACK = 0.25f, PAYS_FULLY = 3, MOST_OWED = 3;  // °

// The nose never lies quite on the axis the wrist twists round, so a twist draws an arc.
// A twist is a fast turn round that axis while the nose hardly moves; the numbers come from four
// recordings (reports of 24.12).
constexpr float TWIST_SECONDS = 0.06f;
constexpr float TWISTS_FROM = 6, TWISTS_FULLY = 15;    // °/s
constexpr float NOSE_LEAST = 0.21f, NOSE_MOST = 0.42f;  // the nose's part of it: a twist only, no twist
constexpr float TWIST_HELD[] = {0, 0.5f, 1};  // Twist::Off, Weak, Usual: the part of it that is held
// What was held is given back while the hand clearly points: this part of the way.
constexpr float HELD_BACK = 0.25f, POINTS_FROM = 5, POINTS_FULLY = 20;  // °/s

// A Joy-Con held in one place still creeps: the sensor's error in a hand is up to about 0.1 °/s, too
// slow to tell from one reading and hidden under the trembling. Only the average over seconds shows it.
constexpr float PLACE_SECONDS = 0.5f, PLACE_WIDE = 1;  // °: farther from its average the hand moves
constexpr float CREEP_SECONDS = 5;
constexpr float CREEPS_FULLY = 0.15f, CREEPS_MOST = 0.3f;  // °/s: faster is the person's own slow movement
// Without this the average keeps a slow movement and takes the pointer back after the stop.
constexpr float GOING_SECONDS = 2, GOES_FROM = 0.4f, GOES_UNTIL = 0.24f;  // °/s

// How far the shown point is behind a hand at rest, and the hand's speed from which it is
// not behind at all; from recordings of 0.11.8 and 0.11.12.
constexpr float WEAK_LAG = 0.03f, WEAK_UNTIL = 20;    // s, °/s
constexpr float USUAL_LAG = 0.05f, USUAL_UNTIL = 15;

// Whether a Joy-Con lies on something: how far its acceleration strays in a stretch of
// time. Recordings: 0.8 to 1.7 mg on a table, 3.5 and more in a hand held as still as can be.
constexpr float REST_STRETCH = 0.1f;  // s
// g: on average, one reading, from stretch to stretch
constexpr float REST_STRAYS = 0.0025f, REST_LEAVES = 0.012f, REST_TILTS = 0.003f;

float dot(const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector cross(const Vector& a, const Vector& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(const Vector& a) { return std::sqrt(dot(a, a)); }
Vector scaled(const Vector& a, float k) { return {a.x * k, a.y * k, a.z * k}; }
Vector sum(const Vector& a, const Vector& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vector plus(const Vector& a, const Vector& b) { return sum(a, b); }  // where a member hides that name
Vector towards(const Vector& a, const Vector& b, float part) { return sum(scaled(a, 1 - part), scaled(b, part)); }
/// A direction fixed in the room, in the Joy-Con's axes after it has turned by `angle` (radians).
Vector carriedBy(const Vector& v, const Vector& angle) {
    const float a = length(angle);
    if (a < 1e-9f) return v;
    const Vector axis = scaled(angle, -1 / a);
    return sum(sum(scaled(v, std::cos(a)), scaled(cross(axis, v), std::sin(a))), scaled(axis, dot(axis, v) * (1 - std::cos(a))));
}

/// Round the Joy-Con's own length.
Vector rolled(const Vector& v, float angle) { return carriedBy(v, {0, -angle, 0}); }
}  // namespace

void MotionPointer::Hand::Rest::add(const Vector& acceleration, float dt) {
    if (!count) from = acceleration;
    const Vector off = plus(acceleration, scaled(from, -1));
    if (length(off) > REST_LEAVES) {
        *this = {};
        return;
    }
    sum = plus(sum, off);
    squares += dot(off, off);
    count++;
    seconds += dt;
    if (seconds < REST_STRETCH) return;
    const Vector middle = scaled(sum, 1.0f / count), now = plus(from, middle);
    const float strays = std::sqrt(std::max(0.0f, squares / count - dot(middle, middle)));
    lies = strays < REST_STRAYS && length(plus(now, scaled(mean, -1))) < REST_TILTS;
    *this = {lies, {}, {}, 0, 0, 0, now};
}

void MotionPointer::Hand::followGravity(const Vector& acceleration, const Vector& turns, float seconds) {
    const float g = length(acceleration);
    // At rest the sensor reads gravity itself, which points down.
    const Vector measured = g > 0 ? scaled(acceleration, -1 / g) : Vector{0, 0, 1};
    if (!known) {
        up = measured;
        calmPull = acceleration;
        known = true;
        return;
    }
    // The gyroscope carries both along with the Joy-Con.
    const Vector w = scaled(turns, TO_RADIANS * seconds);
    up = sum(up, scaled(cross(w, up), -1));
    calmPull = sum(calmPull, scaled(cross(w, calmPull), -1));
    const float kept = std::exp2(-seconds / SHAKE_SECONDS);
    shaking = std::max(shaking * kept, length(sum(acceleration, scaled(calmPull, -1))));
    calmPull = towards(acceleration, calmPull, kept);
    const GravityTrust in = tuning.base == Base::Pose ? POSE_TRUST : GravityTrust{HORIZON_FROM, HORIZON_FULLY, HORIZON_CALM[(int)tuning.gravity]};
    const float shakes = std::clamp((shaking - in.shakesFrom) / (in.shakesFully - in.shakesFrom), 0.0f, 1.0f);
    const float trust = in.calm + (SHAKING_TRUST - in.calm) * shakes;
    up = towards(up, measured, std::min(1.0f, trust * seconds));
    const float n = length(up);
    up = n > 0.01f ? scaled(up, 1 / n) : measured;
}

void MotionPointer::Hand::chooseSide(const Vector& turns, float seconds) {
    // Carried on by the gyroscope, always across the Joy-Con.
    Vector carried = sum(side, scaled(cross(scaled(turns, TO_RADIANS * seconds), side), -1));
    carried.y = 0;
    const float left = length(carried);
    if (left > 0.01f) side = scaled(carried, 1 / left);
    // «Up» without its part along the Joy-Con. Tipped over backwards it turns round, but the
    // person's left and right do not: the direction it came with stays, until the Joy-Con lies
    // clearly the other way. A nose swung far to the side is across, not the other way.
    const Vector level{up.x, 0, up.z};
    const float n = length(level), along = dot(level, side);
    const bool lies = n >= CLEARLY_LEVEL;
    if ((!sideKnown && n >= UPRIGHT) || (lies && along < OPPOSITE * n)) {
        side = scaled(level, 1 / n);
        sideKnown = true;
        anchor();
        return;
    }
    Vector wanted;
    float pull;
    if (n >= NEARLY_UPRIGHT) {
        // Only corrected: a nose that swings to the side must not turn the axis with it.
        wanted = scaled(level, (along < 0 && !lies ? -1 : 1) / n);
        pull = LEVEL_PULL;
    } else {
        // Nose up the buttons look at the person, and left and right go round the axis out of them.
        wanted = {0, 0, side.z < 0 ? -1.0f : 1.0f};
        pull = FACE_PULL * (1 - std::min(1.0f, std::fabs(turns.y) * TURN / TWISTING));
    }
    const Vector pulled = towards(side, wanted, std::min(1.0f, pull * seconds));
    const float size = length(pulled);
    if (size > 0.01f) side = scaled(pulled, 1 / size);
}

constexpr float DEGREES = TURN / TO_RADIANS;

bool MotionPointer::Hand::poseIsOld() const {
    const float away = frame.nose.y;  // cosine: the nose is y
    if (away < std::cos(NEW_POSE_FROM / DEGREES)) return true;
    if (frame.calm < CALM_SECONDS) return false;
    if (away < std::cos(OTHER_POSE_FROM / DEGREES)) return true;
    const Vector across{frame.screenUp.x, 0, frame.screenUp.z};
    return dot(across, side) < std::cos(OTHER_ROLL_FROM / DEGREES) * length(across);
}

/// Base::Horizon: how far the nose went, in degrees. How high it is always comes from
/// gravity, not from a pose taken at some moment, so a pose taken askew tilts nothing. What gravity
/// corrects is a debt: a pointer at rest never moves by it, the hand's own movement carries it.
Vector MotionPointer::Hand::aimFromHorizon(const Vector& turns, float seconds, float steady) {
    frame.calm = speed < std::max(steady, CALM_SPEED) ? frame.calm + seconds : 0;
    const float level = std::hypot(up.x, up.z);
    auto place = [&] {
        return Vector{std::atan2(frame.right.y, frame.nose.y) * DEGREES,
                      -std::atan2(frame.screenUp.y, std::hypot(frame.right.y, frame.nose.y)) * DEGREES, 0};
    };
    if (!frame.set || poseIsOld() || (!frame.even && level >= CLEARLY_LEVEL && frame.calm >= CALM_SECONDS)) {
        takeLevelPose(level);
        const Vector now = place();
        frame.x = now.x;
        frame.y = now.y;
    }
    carryPose(scaled(turns, TO_RADIANS * seconds));
    const Vector gone = place();
    settlePose(level, seconds);
    const Vector now = place();
    Vector out{gone.x - frame.x, gone.y - frame.y, 0};
    debt = sum(debt, Vector{now.x - gone.x, now.y - gone.y, 0});
    if (const float n = length(debt); n > MOST_DEBT) debt = scaled(debt, MOST_DEBT / n);
    frame.x = now.x;
    frame.y = now.y;
    // It may always hold back a way that gravity does not see.
    if (debt.y * out.y < 0) {
        const float back = std::copysign(std::min(std::fabs(debt.y), CANCEL * std::fabs(out.y)), debt.y);
        out.y += back;
        debt.y -= back;
    }
    const float n = length(debt);
    if (n > 1e-6f && length(offPlace) > PLACE_WIDE && speed >= MOVES_FROM) {
        const Vector back = scaled(debt, std::min({1.0f, PAY * seconds, PART * length(out) / n}));
        out = sum(out, back);
        debt = sum(debt, scaled(back, -1));
    }
    return out;
}

/// The pose of now, straightened by the horizon where gravity tells it.
void MotionPointer::Hand::takeLevelPose(float level) {
    const Vector ahead{0, 1, 0};
    // Moving, the person's own left and right stay; at rest the horizon tells them.
    const Vector flat{up.x, 0, up.z};
    const float same = level > 0.01f ? dot(flat, side) / level : 0;
    const bool calm = frame.calm >= CALM_SECONDS && level >= CLEARLY_LEVEL;
    const bool even = level >= NEARLY_UPRIGHT && (same > std::cos(OTHER_ROLL_FROM / DEGREES) || calm);
    const Vector over = even ? scaled(flat, 1 / level) : side;
    frame = {true, ahead, cross(ahead, over), over, up, 0, 0, 0, frame.owed, frame.held, even};
    if (even) {
        const float high = std::asin(std::clamp(up.y, -1.0f, 1.0f)) * DEGREES;
        const float part = std::clamp((std::fabs(high) - LOW) / (HIGH - LOW), 0.0f, 1.0f);
        const float down = high * (1 - part * part * (3 - 2 * part)) / DEGREES;  // towards the horizon
        frame.nose = sum(scaled(ahead, std::cos(down)), scaled(over, -std::sin(down)));
        frame.screenUp = sum(scaled(over, std::cos(down)), scaled(ahead, std::sin(down)));
    }
    poses++;
    poseUp = up;
}

/// The Joy-Con turned by `angle` (radians); the room stays.
void MotionPointer::Hand::carryPose(const Vector& angle) {
    for (Vector* v : {&frame.nose, &frame.right, &frame.screenUp, &frame.gravity}) *v = carriedBy(*v, angle);
}

/// Brings the pose's «up» to the real one.
void MotionPointer::Hand::settlePose(float level, float seconds) {
    // First round the nose, which leaves the pointer where it is. The nearer the nose is to the
    // vertical, the less gravity knows about the way round it.
    const float sure = std::max(std::min(1.0f, ROLL_TRUST * seconds), std::clamp((level - SURE_FROM) / (SURE_FULLY - SURE_FROM), 0.0f, 1.0f));
    const Vector was{frame.gravity.x, 0, frame.gravity.z}, is{up.x, 0, up.z};
    if (length(was) > UPRIGHT && length(is) > UPRIGHT) {
        const float off = std::atan2(was.z * is.x - was.x * is.z, dot(was, is));
        for (Vector* v : {&frame.nose, &frame.right, &frame.screenUp, &frame.gravity}) *v = rolled(*v, off * sure);
    }
    // What is left is how high the nose is.
    const Vector flat{frame.gravity.x, 0, frame.gravity.z};
    const float wide = length(flat), off = std::atan2(up.y, level) - std::atan2(frame.gravity.y, wide);
    carryPose(scaled(wide > 0.01f ? scaled(cross(Vector{0, 1, 0}, flat), 1 / wide) : Vector{1, 0, 0}, off));
}

/// Base::Pose: how far the nose went, in degrees, as angles from the pose of the anchoring.
Vector MotionPointer::Hand::aimFromPose(const Vector& turns, float seconds, float steady) {
    frame.calm = speed < std::max(steady, CALM_SPEED) ? frame.calm + seconds : 0;
    if (!frame.set || poseIsOld()) {
        const Vector ahead{0, 1, 0}, owed = frame.owed, held = frame.held;
        frame = {true, ahead, cross(ahead, side), side, up, 0, 0, 0, owed, held};
        poses++;
        poseUp = up;
    }
    const Vector angle = scaled(turns, TO_RADIANS * seconds);
    for (Vector* v : {&frame.nose, &frame.right, &frame.screenUp, &frame.gravity}) *v = carriedBy(*v, angle);
    // Only round the nose: this leaves the angles below as they are, so the pointer stays.
    const Vector was{frame.gravity.x, 0, frame.gravity.z}, is{up.x, 0, up.z};
    if (length(was) > UPRIGHT && length(is) > UPRIGHT) {
        const float off = std::atan2(was.z * is.x - was.x * is.z, dot(was, is));
        for (Vector* v : {&frame.nose, &frame.right, &frame.screenUp, &frame.gravity}) *v = rolled(*v, off * std::min(1.0f, ROLL_TRUST * seconds));
    }
    // Gravity always knows how high the nose is, so an error of the gyroscope cannot take the
    // pointer up or down for long. It is only a part of the hand's own way: what gravity still
    // finds out about a pose that has just been taken must not move a pointer at rest.
    const Vector off = cross(frame.gravity, up);
    const float turned = length(angle), wrong = length(off);
    if (speed < MOVES_FROM) {
        // Only its height: taken over with it, a slow error round the nose would never be seen above.
        const float level = length(was), k = level > UPRIGHT ? length(is) / level : 0;
        const Vector seen = k > 0 ? Vector{frame.gravity.x * k, up.y, frame.gravity.z * k} : up;
        frame.gravity = towards(frame.gravity, seen, std::min(1.0f, 4 * seconds));
    }
    else if (length(offPlace) > PLACE_WIDE && turned > MOVES_FROM / DEGREES * seconds && wrong > 1e-6f) {
        const Vector part = scaled(off, -std::min({1.0f, HEIGHT_TRUST * seconds, HEIGHT_PART * turned / wrong}));
        for (Vector* v : {&frame.nose, &frame.right, &frame.screenUp, &frame.gravity}) *v = carriedBy(*v, part);
    }
    const float x = std::atan2(frame.right.y, frame.nose.y) * DEGREES, y = -std::atan2(frame.screenUp.y, std::hypot(frame.right.y, frame.nose.y)) * DEGREES;
    const Vector out{x - frame.x, y - frame.y, 0};
    frame.x = x;
    frame.y = y;
    return out;
}

// A reading as if the Joy-Con lay in the hand along the axis the wrist twists round.
static Vector straightened(const Vector& v, const MotionPointer::Grip& grip) {
    const float a = grip.raise * TO_RADIANS / TURN, b = grip.side * TO_RADIANS / TURN;
    const float y = v.y * std::cos(a) + v.z * std::sin(a), z = v.z * std::cos(a) - v.y * std::sin(a);
    return {v.x * std::cos(b) - y * std::sin(b), v.x * std::sin(b) + y * std::cos(b), z};
}

Vector MotionPointer::turn(Hand& hand, const Vector& acceleration, const Vector& measuredTurns, float seconds, float steady) {
    hand.rest.add(acceleration, seconds);
    Vector turns = straightened(measuredTurns, hand.grip);
    const Vector pull = straightened(acceleration, hand.grip);
    // Base::Pose: what lies on a table can only be turned round the vertical.
    if (const float g = dot(pull, pull); hand.tuning.base == Base::Pose && hand.rest.lies && g > 0) turns = scaled(pull, dot(turns, pull) / g);
    hand.followGravity(pull, turns, seconds);
    hand.chooseSide(turns, seconds);
    // Also at steady 0: the trembling stays as it is, only the creeping goes.
    const Vector way = hand.tuning.base == Base::Pose ? hand.aimFromPose(turns, seconds, steady) : hand.aimFromHorizon(turns, seconds, steady);
    return hand.withoutCreep(hand.withoutTwist(hand.weakened(way, seconds, steady), turns, seconds), seconds);
}

/// The trembling of a hand counts the less the slower it is.
Vector MotionPointer::Hand::weakened(const Vector& out, float seconds, float steady) {
    const float way = length(out), now = seconds > 0 ? way / seconds : 0;
    speed += (now - speed) * std::min(1.0f, seconds / SPEED_SECONDS);
    // The slow part of a circle must not be lost for good, or it does not close.
    Vector& owed = frame.owed;
    if (speed < steady) {
        const Vector shown = scaled(out, speed / steady);
        owed = sum(owed, sum(out, scaled(shown, -1)));
        if (const float n = length(owed); n > MOST_OWED) owed = scaled(owed, MOST_OWED / n);
        return shown;
    }
    const float n = length(owed);
    if (n < 1e-6f || steady <= 0) return out;
    const float part = std::min(1.0f, (speed / steady - 1) / (PAYS_FULLY - 1));
    const Vector back = scaled(owed, std::min(1.0f, PAYS_BACK * part * way / n));
    owed = sum(owed, scaled(back, -1));
    return sum(out, back);
}

Vector MotionPointer::Hand::withoutTwist(const Vector& way, const Vector& turns, float seconds) {
    if (seconds <= 0) return way;
    const float size = length(way), part = std::min(1.0f, seconds / TWIST_SECONDS);
    twisting += (std::fabs(turns.y) * TURN - twisting) * part;
    aiming += (size / seconds - aiming) * part;
    const float fast = std::clamp((twisting - TWISTS_FROM) / (TWISTS_FULLY - TWISTS_FROM), 0.0f, 1.0f);
    const float only = std::clamp((NOSE_MOST - aiming / std::max(1.0f, twisting)) / (NOSE_MOST - NOSE_LEAST), 0.0f, 1.0f);
    const float keep = 1 - fast * only * TWIST_HELD[(int)tuning.twist];
    // Remembered, not lost: else the pose of SL would not point at the middle any more.
    Vector& held = frame.held;
    held = sum(held, scaled(way, 1 - keep));
    const Vector out = scaled(way, keep);
    const float n = length(held);
    if (n < 1e-6f) return out;
    const float points = std::clamp((aiming - POINTS_FROM) / (POINTS_FULLY - POINTS_FROM), 0.0f, 1.0f);
    const Vector back = scaled(held, std::min(1.0f, HELD_BACK * points * keep * size / n));
    held = sum(held, scaled(back, -1));
    return sum(out, back);
}

/// What a hand held in one place creeps by is the sensor's error, not a movement.
Vector MotionPointer::Hand::withoutCreep(const Vector& way, float seconds) {
    if (seconds <= 0 || length(way) < 1e-6f) return way;
    offPlace = scaled(sum(offPlace, way), std::exp(-seconds / PLACE_SECONDS));
    if (length(offPlace) > PLACE_WIDE) {
        creep = {};
        going = scaled(offPlace, 1 / PLACE_SECONDS);
        goes = true;
        return way;
    }
    going = towards(going, scaled(way, 1 / seconds), std::min(1.0f, seconds / GOING_SECONDS));
    if (length(going) > GOES_FROM) {
        goes = true;
        creep = {};
    } else if (length(going) < GOES_UNTIL) {
        goes = false;
    }
    if (goes) return way;
    if (!tuning.withoutCreep) return way;
    creep = towards(creep, scaled(way, 1 / seconds), std::min(1.0f, seconds / CREEP_SECONDS));
    const float part = std::clamp((CREEPS_MOST - length(creep)) / (CREEPS_MOST - CREEPS_FULLY), 0.0f, 1.0f);
    return sum(way, scaled(creep, -part * seconds));
}

void MotionPointer::move(const Vector& degrees, float speed, float seconds, const Settings& s) {
    const float k = width / DEGREES_ACROSS * s.speed;
    const float x = degrees.x * k, y = degrees.y * k * s.vertical;
    handX += x;
    handY += y;
    if (s.edges) {
        handX = std::clamp(handX, 0.0f, width);
        handY = std::clamp(handY, 0.0f, height);
    }
    const bool weak = s.smooth == Settings::Smooth::Weak;
    const float most = s.smooth == Settings::Smooth::Off ? 0 : weak ? WEAK_LAG : USUAL_LAG;
    const float lag = most * std::max(0.0f, 1 - speed / (weak ? WEAK_UNTIL : USUAL_UNTIL));
    const float part = lag > 0 ? 1 - std::exp(-seconds / lag) : 1;
    shownX += (handX - shownX) * part;
    shownY += (handY - shownY) * part;
}

bool MotionPointer::Place::left(float x, float y) {
    if (std::hypot(x - atX, y - atY) <= AWAY) return false;
    set(x, y);
    return true;
}

void MotionPointer::startFrom(float x, float y) {
    handX = shownX = x;
    handY = shownY = y;
}

void MotionPointer::recentre() { startFrom(width / 2, height / 2); }
void MotionPointer::takeOver() { startFrom(x(), y()); }

float MotionPointer::x() const { return std::clamp(shownX, 0.0f, width); }
float MotionPointer::y() const { return std::clamp(shownY, 0.0f, height); }

}  // namespace twns
