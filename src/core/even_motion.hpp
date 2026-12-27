#pragma once

#include <cstddef>
#include <vector>

namespace twns {

/// A Joy-Con sends three readings every 15 ms over the radio, a frame takes 16.7 ms: taken as
/// they come, every tenth frame moves the pointer twice as far. Here the way is laid
/// out by the readings' own time and shown evenly, a little behind them. A short silence of the
/// radio is bridged. No console calls: tests/even_motion_test.cpp.
class EvenMotion {
public:
    struct Way {
        float x = 0, y = 0;  // degrees
        float seconds = 0;
    };

    /// One reading: how far the hand turned and in how much time. `skipped`: s of readings that
    /// were made before it but never seen here.
    void add(float x, float y, float seconds, float skipped = 0);
    /// Once a frame, after its readings: the way to show since the last call. `now` in s.
    Way next(double now);
    void clear() { *this = {}; }

private:
    struct Place {
        double at = 0;  // s of the readings' clock
        double x = 0, y = 0;
    };
    Place placeAt(double at) const;
    void bridge(double silence);

    std::vector<Place> places;  // the last ones, oldest first
    size_t fresh = 0;           // how many of them came since the last next()
    double shift = 0;           // the frames' clock less the readings'
    bool shifted = false;
    double calledAt = 0;
    Place shown;                // by the readings' clock
    double restX = 0, restY = 0;  // what was guessed wrong; it fades away
    double speedX = 0, speedY = 0;  // °/s, of the newest readings
};

}  // namespace twns
