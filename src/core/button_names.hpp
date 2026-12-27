#pragma once

#include <string>

namespace twns {

/// The signs on the Joy-Con, as Nintendo draws them: triangles for the direction
/// buttons, a thick plus and minus. Names of signs for ui/button_sign.
namespace joycon {
inline constexpr const char* UP = "\uf8f0";
inline constexpr const char* RIGHT = "\uf8f1";
inline constexpr const char* DOWN = "\uf8f2";
inline constexpr const char* LEFT = "\uf8f3";
inline constexpr const char* PLUS = "\uf8f4";
inline constexpr const char* MINUS = "\uf8f5";
}  // namespace joycon

/// Pictures of buttons and sticks inside texts. A text names them in brackets and this
/// puts glyphs of our own font there (scripts/font/button_glyphs.py). All translations go
/// through it when they are loaded.
///
/// "[A]", "[B]", "[X]", "[Y]", "[+]", "[R]", "[ZR]", "[SL]", "[SR]", "[stick]", "[stick press]",
/// "[stick lr]", "[stick ud]": while the left Joy-Con points, they are drawn as its buttons.
/// With "=" before the name ("[=A]") always as written.
/// "[-]", "[L]", "[ZL]", "[up]", "[right]", "[down]", "[left]", "[left stick]", "[left stick ud]"…
/// are the left Joy-Con's own ones.
std::string withButtons(const std::string& text);

/// The same text with the buttons of one Joy-Con, whichever points now.
std::string buttonsOf(bool left, std::string text);

/// The name of one button in the strip of hints ("A", "+"), as it is on the left Joy-Con.
std::string onLeftJoyCon(const std::string& name);

}  // namespace twns
