#pragma once

#include <algorithm>
#include <cstdint>

namespace twns {

/// Is the main loop still turning? Asked every quarter of a second from another
/// thread. The time the console slept, or another program was in front, is not the loop's:
/// it counts as standing still only from the moment the app was back.
/// All times in microseconds.
class LoopWatch {
public:
    enum class Sign { None, Stuck, GoingAgain };

    static constexpr int64_t STUCK_AFTER = 1500000;

    /// `lastTurn`: when the loop turned last, 0 before its first turn. `inFront`: the app is
    /// on the screen, since `backAt`.
    Sign ask(int64_t now, int64_t lastTurn, bool inFront, int64_t backAt) {
        // Asked this late, the whole program stood still, not the loop alone.
        const bool slept = askedAt && now - askedAt >= STUCK_AFTER;
        askedAt = now;
        if (slept || !inFront) countsFrom = now;
        gap = lastTurn ? now - std::max({lastTurn, countsFrom, backAt}) : 0;
        if (!stuck && gap >= STUCK_AFTER) {
            stuck = true;
            return Sign::Stuck;
        }
        if (stuck && gap < STUCK_AFTER) {
            stuck = false;
            return Sign::GoingAgain;
        }
        return Sign::None;
    }

    int64_t standsFor() const { return gap; }

private:
    int64_t askedAt = 0, countsFrom = 0, gap = 0;
    bool stuck = false;
};

}  // namespace twns
