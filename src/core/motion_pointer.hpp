#pragma once

namespace twns {

/// Turns the readings of a Joy-Con's motion sensor into a point on the screen, like a
/// pointing remote: the point follows the Joy-Con's nose left and right, up and down,
/// however the Joy-Con is held; twisting it round its own length moves nothing. No console calls here, so it can be tested
/// on a computer (tests/motion_pointer_test.cpp).
class MotionPointer {
public:
    /// Where the point was when it last really went somewhere. A trembling hand leaves
    /// it by a few pixels all the time, by more than AWAY only when it moves.
    class Place {
    public:
        static constexpr float AWAY = 32;  // px
        void set(float x, float y) { atX = x, atY = y; }
        /// True when the point has left it; the new place is remembered then.
        bool left(float x, float y);

    private:
        float atX = 0, atY = 0;
    };
    struct Settings {
        float speed = 1;      // 1: 40° of the hand cross the screen's width
        float vertical = 1;   // up and down against left and right
        /// The slower the hand, the calmer the point; a fast one it follows at once.
        enum class Smooth { Off, Weak, Usual } smooth = Smooth::Off;
        bool edges = false;   // the hand's way beyond the screen's edge is forgotten
    };
    /// x to the right, y to the Joy-Con's top end, z out of the buttons' side.
    struct Vector {
        float x = 0, y = 0, z = 0;
    };

    /// How the axis a wrist twists round lies in the Joy-Con, degrees: `side` to its right side,
    /// `raise` out of the buttons. Both are 0 for the Joy-Con's own length.
    struct Grip {
        float side = 0, raise = 0;
    };

    /// What the angles are counted from. Horizon: from the real one, by gravity.
    /// Pose: from the pose of the anchoring, as up to 0.11.22.
    enum class Base { Horizon, Pose };
    enum class Trust { Weak, Usual, Strong };
    enum class Twist { Off, Weak, Usual };
    /// For trying on a console which one is best; the best stay, the rest go.
    struct Tuning {
        Base base = Base::Horizon;
        Trust gravity = Trust::Usual;  // only for Base::Horizon
        Twist twist = Twist::Usual;    // how much a twist of the wrist is held back
        bool withoutCreep = true;
    };

    /// A Joy-Con's own state: which way is up for it and how fast it turns.
    struct Hand {
        Grip grip;  // set by the owner; the rest of the state counts from this axis, not from the Joy-Con's
        Tuning tuning;  // set by the owner; after another base call anchor()
        Vector up;
        /// The axis of left and right: across the Joy-Con, as near to «up» as it can be.
        Vector side{0, 0, 1};
        bool known = false;
        bool sideKnown = false;  // seen at least once, not only the usual one
        float speed = 0;  // °/s, smoothed
        int poses = 0;    // how many times the pose below was taken
        Vector poseUp;    // «up» of that moment, for the log
        bool onTable() const { return rest.lies; }
        /// Left and right, up and down count from the pose of this moment on (SL, or the
        /// pointer comes back).
        void anchor() { frame = {}; debt = {}; }

    private:
        friend class MotionPointer;
        /// Whether the Joy-Con lies on something. A hand always shakes it more; in one
        /// this comes true for moments at most. The gyroscope there still tells of a tilt for up to
        /// a second after a movement.
        struct Rest {
            bool lies = false;
            Vector from, sum;     // the first acceleration of this stretch; the others, counted from it, g
            float squares = 0, seconds = 0;
            int count = 0;
            Vector mean;          // of the stretch before
            void add(const Vector& acceleration, float seconds);
        } rest;
        Vector calmPull;  // the acceleration, smoothed
        Vector debt;  // degrees gravity knows of and the pointer does not yet
        float shaking = 0;  // g: how far it leaves that
        /// The pose the pointing counts from, carried along in the Joy-Con's own axes.
        /// Steps added up do not come back to where a circle began; the nose's angles from one
        /// pose do.
        struct Frame {
            bool set = false;
            Vector nose, right, screenUp;  // where they were
            Vector gravity;                // «up» of that moment
            float x = 0, y = 0;            // degrees of the nose from there
            float calm = 0;                // s without a movement
            Vector owed;                   // degrees that weakening took off and has not given back
            Vector held;                   // the same for a twist
            bool even = false;             // taken from the horizon
        } frame;
        // °/s, smoothed: how fast the wrist twists and how fast the nose goes meanwhile.
        float twisting = 0, aiming = 0;
        // Held in one place: how far the hand is from its own average, degrees, and how fast it creeps, °/s.
        Vector offPlace, creep;
        Vector going;       // °/s over GOING_SECONDS: a slow movement is not creeping
        bool goes = false;
        Vector withoutCreep(const Vector& way, float seconds);
        Vector weakened(const Vector& way, float seconds, float steady);
        Vector withoutTwist(const Vector& way, const Vector& turns, float seconds);
        Vector aimFromHorizon(const Vector& turns, float seconds, float steady);
        Vector aimFromPose(const Vector& turns, float seconds, float steady);
        void takeLevelPose(float level);
        void carryPose(const Vector& angle);
        void settlePose(float level, float seconds);
        bool poseIsOld() const;
        void chooseSide(const Vector& turns, float seconds);
        void followGravity(const Vector& acceleration, const Vector& turns, float seconds);
    };

    MotionPointer(float width, float height) : width(width), height(height) { recentre(); }
    /// One reading: acceleration in g, turning in full turns per second. Returns how far
    /// the hand turned, in degrees (x to the right, y down). Slower than `steady` °/s the
    /// movement counts the less the slower it is: a trembling hand.
    static Vector turn(Hand& hand, const Vector& acceleration, const Vector& turns, float seconds, float steady);
    /// Moves the point by a hand's turn; `speed`: the hand's own, °/s (Hand::speed).
    void move(const Vector& degrees, float speed, float seconds, const Settings& s);
    /// The point goes to the middle, where the hand is now (SL).
    void recentre();
    /// Another hand takes over: from the point's own place.
    void takeOver();
    float x() const;
    float y() const;

private:
    void startFrom(float x, float y);

    float width, height;
    // Where the hand points, also far beyond the edges (unless Settings::edges): the point waits
    // at the edge until the hand is back there.
    float handX = 0, handY = 0;
    float shownX = 0, shownY = 0;  // the same, smoothed
};

}  // namespace twns
