#pragma once

#include "core/motion_pointer.hpp"

#include <optional>
#include <vector>

namespace twns {

/// «Навчити під руку»: finds the axis one wrist twists round. The person turns the
/// wrist to and fro like a screwdriver, first with the Joy-Con level, then with its nose a
/// little up. What counts is how far it was turned, not for how long. No console calls here:
/// tests/motion_pointer_test.cpp.
class WristLesson {
public:
    using Vector = MotionPointer::Vector;
    using Grip = MotionPointer::Grip;

    static constexpr int STEPS = 2;

    /// The axis before any lesson.
    static Grip usual(bool left);
    /// False for values no wrist has, such as those of a broken file.
    static bool likely(const Grip& axis);

    enum class Hint { None, Twist, Lower, Raise };

    /// Each step waits for this: the person takes the pose first. Until then nothing counts.
    void begin();
    /// One reading; `up` is a hand's MotionPointer::Hand::up.
    void turned(const Vector& turns, const Vector& up, float seconds);

    int step() const { return stepNow; }  // STEPS: all done
    bool done() const { return stepNow == STEPS; }
    float part() const;                   // 0..1 of this step
    float all() const { return counted; }  // degrees of twisting so far
    Hint hint() const { return hintNow; }  // what the person does otherwise than asked
    /// The axis, once done; nothing when the movement was not one a wrist makes.
    std::optional<Grip> axis() const;

private:
    /// The Joy-Con's axes in the room.
    struct Pose {
        Vector x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
        Vector out(const Vector& v) const;
    };
    using Stretch = std::vector<Pose>;  // twisted without another movement in between

    static float stray(const Stretch& stretch, const Grip& axis);
    float stray(const Grip& axis) const;
    void closePiece(const Vector& up);

    Pose pose;
    std::vector<Stretch> stretches{1};
    Vector piece;                             // degrees
    Stretch samples;                          // of the piece
    float pieceTurned = 0, pieceSeconds = 0;
    float sinceSample = 0;                    // degrees of twisting
    float counted = 0, inStep = 0;            // the same
    float roll = 0, rollLow = 0, rollHigh = 0;  // degrees, signed: of this step
    float widest = 0;                         // degrees between both ends of the turns, in the wider step
    float otherwise = 0;                      // s of doing something else
    Hint hintNow = Hint::None;
    int stepNow = 0;
    bool going = false;
};

}  // namespace twns
