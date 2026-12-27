#pragma once

#include <borealis.hpp>

#include <string>
#include <vector>

/// The signs in the pictures of buttons: letters, plus, minus and the triangles of the
/// left Joy-Con. They are shapes, not text, because a font has thin letters, puts them on whole
/// pixels and stands lower or higher depending on which font has the sign. Proportions are
/// those of the console's own button pictures, a little bolder.
namespace twns::button_sign {

/// Height of a letter for a round button of the radius `r`.
constexpr float heightIn(float r) { return r * 1.1f; }

struct Sign {
    std::string name;  // "A", "ZR", "SL", "+" or one of joycon::
    float x, y;        // the middle
    float height;
};
/// All of them in one drawing.
void draw(NVGcontext* vg, const std::vector<Sign>& signs, NVGcolor color);

}  // namespace twns::button_sign
