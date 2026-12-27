#pragma once

#include "core/motion_pointer.hpp"

#include <string>

struct NVGcontext;

namespace twns {
class MotionRecord;
class WristLesson;
}

/// The pointer of a detached Joy-Con: a circle over every screen that
/// leads the focus. ZR or A is a finger under it, the stick scrolls, the other buttons do what
/// they do on a controller. Joy-Cons on the console and other controllers stay as they are.
namespace brls {
class View;
}

namespace twns::motion_cursor {

/// Reads the settings again and starts or stops the sensors.
void applySettings();
/// While lessons are given, each Joy-Con's readings go into the one of its hand; the
/// pointer is away, and only B and A (also ZR) work, as on a controller. nullptr for both ends
/// it. They must live until then.
void teach(WristLesson* right, WristLesson* left);
/// The axis of a wrist found by a lesson: used from now on and kept; or forgotten.
void setWrist(bool left, const MotionPointer::Grip& axis);
void forgetWrist(bool left);
bool taught(bool left);
/// The pointer is on the screen. One that never hides (a setting) counts for as long as it
/// has not rested for `seconds`.
bool present(float seconds);
/// The hand moved it, or its stick scrolled, just now.
bool moving();
/// Every main loop iteration: follows the Joy-Con.
void update();
/// The circle, over everything else on the screen.
void draw(NVGcontext* vg);

/// What the Joy-Con that points does now, named after the right one's buttons.
struct Hand {
    bool there = false, left = false;
    bool a = false, b = false, x = false, y = false, plus = false, shoulder = false, trigger = false, stickPress = false;
    float stickX = 0, stickY = 0;  // right and down are positive
};

/// While a record is given, everything the sensors say goes into it. The pointer
/// starts from the middle and moves, but presses, scrolls and outlines nothing; only B and A (also ZR) work, as on a controller.
/// nullptr ends it. The record must live until then.
void record(MotionRecord* record);
/// The pointer is over this view, whatever it may press now.
bool over(brls::View* view);
/// The pointer goes to the middle, where the hand is now: before each recorded movement.
void recentre();
/// Seconds of the clock the record uses.
float recordSeconds();
/// In how many frames of the last second the Joy-Con that points sent something; -1: none points.
int updatesPerSecond();
/// This Joy-Con is off the console and its sensor can be read.
bool sees(bool left);
/// For the head of a record: the settings and what the console says about the sensors.
std::string describe();

#ifndef __SWITCH__
/// On a computer, to try it without a console: this hand points at (x, y).
void pretend(const Hand& hand, float x, float y);
#endif

}  // namespace twns::motion_cursor
