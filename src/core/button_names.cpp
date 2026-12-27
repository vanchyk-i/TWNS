#include "core/button_names.hpp"

#include <algorithm>
#include <iterator>

namespace twns {

namespace {

// In the order of the font's codes: RIGHT_HAND and OTHERS in scripts/font/button_glyphs.py.
constexpr const char* BUTTONS[] = {
    "A",  "B",  "X",     "Y",    "+",    "R",          "ZR",               "SL",           "SR",          "stick", "stick press", "stick lr", "stick ud", "-", "L",
    "ZL", "up", "right", "down", "left", "left stick", "left stick press", "left stick lr", "left stick ud"};
static_assert(std::size(BUTTONS) == 24);

// U+F880 + i is always drawn as written, U+F8A0 + i as the button of the Joy-Con that points,
// U+F8C0 + i as that of the left one.
std::string code(size_t i, bool fixed) { return {'\xef', '\xa2', (char)((fixed ? 0x80 : 0xa0) + i)}; }

}  // namespace

std::string withButtons(const std::string& text) {
    std::string out;
    size_t from = 0;
    for (size_t open; (open = text.find('[', from)) != std::string::npos;) {
        const size_t close = text.find(']', open);
        if (close == std::string::npos) break;
        const bool fixed = text[open + 1] == '=';
        const std::string name = text.substr(open + 1 + fixed, close - open - 1 - fixed);
        const auto* found = std::find(std::begin(BUTTONS), std::end(BUTTONS), name);
        const bool known = found != std::end(BUTTONS);
        out += text.substr(from, open - from) + (known ? code(found - BUTTONS, fixed) : "[");
        from = known ? close + 1 : open + 1;
    }
    return out + text.substr(from);
}

std::string buttonsOf(bool left, std::string text) {
    for (size_t at = 0; (at = text.find("\xef\xa2", at)) != std::string::npos; at += 3) {
        if (at + 2 >= text.size() || (unsigned char)text[at + 2] < 0xa0) continue;
        if (left) text[at + 1] = '\xa3';
        text[at + 2] = (char)((unsigned char)text[at + 2] - 0x20);
    }
    return text;
}

std::string onLeftJoyCon(const std::string& name) {
    if (name == "A") return joycon::RIGHT;
    if (name == "B") return joycon::DOWN;
    if (name == "X") return joycon::UP;
    if (name == "Y") return joycon::LEFT;
    if (name == "+") return joycon::MINUS;
    return name;
}

}  // namespace twns
