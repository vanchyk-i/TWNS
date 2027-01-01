#pragma once

#include <borealis.hpp>

/// Small line icons drawn with nanovg, sharp at any size: (cx, cy) is the middle, `r`
/// half of the icon's width, `stroke` the line width.
namespace twns::icons {

void backspace(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Shift: an outline; filled while on; with a bar under it for Caps Lock.
void shift(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color, bool filled, bool bar);
void smile(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Paper plane: send.
void send(NVGcontext* vg, float cx, float cy, float r, NVGcolor color);
void search(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// The Enter arrow: add.
void enter(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Two sheets, one over the other.
void copy(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Clipboard: paste.
void paste(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
void cross(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
void plus(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Four arrows: drag this anywhere.
void move(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Two arrows: to the other side.
void moveAside(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// The player: its picture with «play» and the buttons under it; `off`: crossed out, the
/// gap along the line in the colour of what lies behind.
void player(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color, NVGcolor behind, bool off);
/// The arrow back to an answered message.
void reply(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Points down; right when `closed`.
void chevron(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color, bool closed);
/// A round mark of a chosen row: `plate` filled with a tick in it, or only its outline.
void tick(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor plate, NVGcolor color, bool on);
/// Five points, the outline or filled. `r`: from the middle to a point.
void star(NVGcontext* vg, float cx, float cy, float r, NVGcolor color, bool filled);
/// Points up.
void chevronUp(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// Corners pointing outwards: the whole screen.
void fullScreen(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color);
/// A circle with an arrowhead: load again.
void reload(NVGcontext* vg, float cx, float cy, float r, float stroke, NVGcolor color, bool mirrored = false);

}  // namespace twns::icons
