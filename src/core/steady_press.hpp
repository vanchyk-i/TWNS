#pragma once

#include <deque>
#include <optional>

namespace twns {

/// A press of ZR or A turns the wrist, and the pointer jerks off what it stood on.
/// The finger touches where the pointer was at the press and stays there until the hand
/// clearly drags. The pointer itself stands too, but only for a hand that was still: one on
/// the move is not stopped. Where the hand points is never changed, so the pose
/// of SL stays in the middle.
/// No console calls: tests/steady_press_test.cpp.
class SteadyPress {
public:
    struct Place {
        float x = 0, y = 0;
    };
    /// How far the hand went in the 0.1 s before a press and in the 0.1 s after it, for the log.
    struct Shove {
        float before = 0, after = 0;  // px
        float speed = 0;              // °/s of the hand a moment before the press
    };

    /// Off: the pointer always stands where the hand points; a press still does not drag at once.
    bool on = true;

    /// Every frame: where the hand points and how fast it turns, °/s. `now` in s.
    void follow(double now, Place hand, float speed);
    /// The button went down. `free`: over the keys the finger goes with the hand.
    void press(bool free = false);
    void release();
    /// The pointer is with the hand again, at once.
    void clear();
    /// The pointer went to the middle by a button, not by the hand: the pointer goes there
    /// too, but a finger that is down stays where it is.
    void moveTo(Place middle);

    /// Where the pointer is drawn.
    Place shown() const { return drawn; }
    /// Where the finger touches while the button is down.
    Place touch() const { return touched; }
    bool drags() const { return finger == Finger::Drags; }
    /// Once for each press, 0.1 s after it.
    std::optional<Shove> shove();

private:
    struct Moment {
        double at;
        Place hand, drawn;
        float speed;
    };
    enum class Pointer { WithHand, Stands, Returns };
    enum class Finger { Up, Down, Drags, Free };
    const Moment* before(double seconds) const;
    void place();
    void returnToHand();

    Pointer pointer = Pointer::WithHand;
    Finger finger = Finger::Up;
    double now = 0, since = 0;   // s; when the pointer began to return
    double pressedAt = -1;       // for shove()
    Place hand, drawn, touched;
    float speed = 0;
    Place pressHand;             // where the hand was when the button went down
    Place off;                   // from the hand to the returning pointer
    Place dragOff;               // from the hand to the finger that drags
    Shove told;
    std::deque<Moment> moments;  // the last ones, oldest first
};

}  // namespace twns
