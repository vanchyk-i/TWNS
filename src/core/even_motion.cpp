#include "core/even_motion.hpp"

#include <algorithm>
#include <cmath>

namespace twns {

namespace {
constexpr double BEHIND = 0.016;       // s: a batch of readings is always there by then
constexpr double LATE = 0.028;         // a newest reading this old means that some were lost
constexpr double USUAL_LATE = 0.008;
constexpr double MOST_BRIDGED = 0.05;  // a longer silence is not guessed
constexpr double GUESS_FADES = 0.025, REST_FADES = 0.03;
constexpr double CLOCKS_PART = 0.001;  // s a second: the two clocks do not run quite the same
constexpr size_t SPEED_OVER = 4, KEEP = 8;  // readings
}  // namespace

void EvenMotion::add(float x, float y, float seconds, float skipped) {
    if (places.empty()) places.push_back({});
    Place next = places.back();
    next.at += seconds + skipped;
    if (skipped <= MOST_BRIDGED) {
        next.x += speedX * skipped;
        next.y += speedY * skipped;
    }
    next.x += x;
    next.y += y;
    places.push_back(next);
    fresh++;
}

EvenMotion::Place EvenMotion::placeAt(double at) const {
    const Place& newest = places.back();
    if (at >= newest.at) {
        // Not there yet: on with the last speed, which fades.
        const double way = GUESS_FADES * (1 - std::exp(-std::min(at - newest.at, MOST_BRIDGED) / GUESS_FADES));
        return {at, newest.x + speedX * way, newest.y + speedY * way};
    }
    const auto after = std::upper_bound(places.begin(), places.end(), at, [](double t, const Place& p) { return t < p.at; });
    if (after == places.begin()) return {at, after->x, after->y};
    const auto before = after - 1;
    const double part = (at - before->at) / (after->at - before->at);
    return {at, before->x + (after->x - before->x) * part, before->y + (after->y - before->y) * part};
}

/// The numbers of the readings do not show a silence of the radio, only their lateness does.
/// The fresh places move on in time, and by the way the hand went meanwhile if that is known.
void EvenMotion::bridge(double silence) {
    const size_t from = places.size() - fresh;
    const Place& last = places[from - 1];
    const double took = places.back().at - last.at;
    double wayX, wayY;
    if (silence <= MOST_BRIDGED) {
        wayX = (speedX + (places.back().x - last.x) / took) / 2 * silence;
        wayY = (speedY + (places.back().y - last.y) / took) / 2 * silence;
    } else {  // what was guessed stays, no more
        const double way = GUESS_FADES * (1 - std::exp(-MOST_BRIDGED / GUESS_FADES));
        wayX = speedX * way;
        wayY = speedY * way;
    }
    for (size_t i = from; i < places.size(); i++) places[i] = {places[i].at + silence, places[i].x + wayX, places[i].y + wayY};
}

EvenMotion::Way EvenMotion::next(double now) {
    if (places.empty()) return {};
    const double passed = calledAt > 0 ? std::max(0.0, now - calledAt) : 0;
    calledAt = now;
    if (fresh > 0) {
        const double late = now - shift - places.back().at;
        if (!shifted) {
            shift = now - places.back().at;
            shown = places.front();
            shown.at = places.back().at - BEHIND;
            shifted = true;
        } else if (late > LATE) {
            bridge(late - USUAL_LATE);
            const Place meant = placeAt(shown.at);
            restX = shown.x - meant.x;
            restY = shown.y - meant.y;
        }
        shift = std::min(shift + CLOCKS_PART * passed, now - places.back().at);
        const size_t over = std::min(SPEED_OVER, places.size() - 1);
        const Place &to = places.back(), &from = places[places.size() - 1 - over];
        speedX = (to.x - from.x) / (to.at - from.at);
        speedY = (to.y - from.y) / (to.at - from.at);
        fresh = 0;
    }
    const double kept = std::exp(-passed / REST_FADES);
    restX *= kept;
    restY *= kept;
    Place to = placeAt(std::max(shown.at, now - shift - BEHIND));
    to.x += restX;
    to.y += restY;
    const Way way{(float)(to.x - shown.x), (float)(to.y - shown.y), (float)(to.at - shown.at)};
    shown = to;
    while (places.size() > KEEP && places[1].at < shown.at) places.erase(places.begin());
    return way;
}

}  // namespace twns
