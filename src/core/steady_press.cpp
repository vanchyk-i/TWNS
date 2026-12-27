#include "core/steady_press.hpp"

#include <algorithm>
#include <cmath>

namespace twns {

namespace {
constexpr double KEPT_SECONDS = 0.25;
// From 253 presses on a console (report of 24.12): a still hand is shoved 3-4 px, 9 of 10 times
// less than 13 px; from 2 °/s on the way is the aiming itself.
constexpr double BEFORE_PRESS = 0.08;
constexpr float STANDS = 2;            // °/s
constexpr float LETS_GO = 14;          // px: the pointer goes with the hand again
constexpr float DRAG_FROM = 22;        // px: a press trembles, only more than this drags
constexpr double RETURNS = 0.1;        // s
constexpr double SHOVE_SECONDS = 0.1;

float apart(SteadyPress::Place a, SteadyPress::Place b) { return std::hypot(a.x - b.x, a.y - b.y); }
}  // namespace

const SteadyPress::Moment* SteadyPress::before(double seconds) const {
    const Moment* found = nullptr;
    for (const auto& m : moments) {
        if (found && m.at > now - seconds) break;
        found = &m;
    }
    return found;
}

void SteadyPress::returnToHand() {
    pointer = Pointer::Returns;
    since = now;
    off = {drawn.x - hand.x, drawn.y - hand.y};
}

void SteadyPress::place() {
    const float way = apart(hand, pressHand);
    if (finger == Finger::Down && way > DRAG_FROM) {
        finger = Finger::Drags;  // the page does not jump by the way so far
        dragOff = {touched.x - hand.x, touched.y - hand.y};
    }
    if (finger == Finger::Drags) touched = {hand.x + dragOff.x, hand.y + dragOff.y};
    if (finger == Finger::Free) touched = hand;

    if (pointer == Pointer::Stands && way > LETS_GO) returnToHand();
    if (pointer == Pointer::Returns && now - since >= RETURNS) pointer = Pointer::WithHand;
    if (pointer == Pointer::WithHand) drawn = hand;
    if (pointer == Pointer::Returns) {
        const float left = 1 - (float)((now - since) / RETURNS);
        drawn = {hand.x + off.x * left, hand.y + off.y * left};
    }
}

void SteadyPress::follow(double at, Place where, float turning) {
    now = at;
    hand = where;
    speed = turning;
    place();
    moments.push_back({now, hand, drawn, speed});
    while (now - moments.front().at > KEPT_SECONDS) moments.pop_front();
}

void SteadyPress::press(bool free) {
    pressHand = hand;
    finger = free ? Finger::Free : Finger::Down;
    if (const Moment* m = before(BEFORE_PRESS); on && !free && m && m->speed < STANDS) {
        pointer = Pointer::Stands;
        drawn = m->drawn;
    }
    touched = drawn;
    const Moment* m = before(SHOVE_SECONDS);
    told = {m ? apart(hand, m->hand) : 0, 0, m ? m->speed : speed};
    pressedAt = now;
}

void SteadyPress::release() {
    finger = Finger::Up;
    if (pointer == Pointer::Stands) returnToHand();
}

void SteadyPress::clear() {
    pointer = Pointer::WithHand;
    finger = Finger::Up;
    pressedAt = -1;
    moments.clear();
    drawn = hand;
}

void SteadyPress::moveTo(Place middle) {
    const Finger was = finger;
    pressHand = {pressHand.x + middle.x - hand.x, pressHand.y + middle.y - hand.y};
    dragOff = {dragOff.x + hand.x - middle.x, dragOff.y + hand.y - middle.y};
    hand = middle;
    clear();
    finger = was;
}

std::optional<SteadyPress::Shove> SteadyPress::shove() {
    if (pressedAt < 0 || now - pressedAt < SHOVE_SECONDS) return {};
    pressedAt = -1;
    told.after = apart(hand, pressHand);
    return told;
}

}  // namespace twns
