#pragma once

#include <string>
#include <vector>

/// What the keys of the on-screen keyboard are and where they lie; drawing and input are
/// in key_grid.hpp.
namespace twns::keys {

enum class Kind { Text, Shift, Erase, Space, Symbols, Letters, Language, Emotes, Submit };

struct Key {
    Kind kind = Kind::Text;
    std::string text;                   // Kind::Text: what it types
    std::vector<std::string> variants;  // typed by holding the key; the first is in its corner
    float x = 0, y = 0, w = 0, h = 0;   // within the grid
};

enum class Page { Ukrainian, English, Symbols, Emotes };

constexpr float WIDTH = 864;
constexpr float KEY_HEIGHT = 72;
constexpr float DIGIT_HEIGHT = 62;  // the top row
constexpr float GAP = 8;
constexpr float STEP = KEY_HEIGHT + GAP;
constexpr float HEIGHT = DIGIT_HEIGHT + 4 * STEP;
/// The emotes page: four tabs in the top row, then three keys after a divider. The tabs are a
/// quarter narrower than beside square keys, the keys take what that leaves.
constexpr float EMOTE_DIVIDER = 17;  // room for the divider with its margins
constexpr float EMOTE_TAB_W = (WIDTH - 3 * DIGIT_HEIGHT - 5 * GAP - EMOTE_DIVIDER) / 4 * 0.75f;
constexpr float EMOTE_KEYS_X = 4 * EMOTE_TAB_W + 3 * GAP + EMOTE_DIVIDER;
constexpr float EMOTE_KEY_W = (WIDTH - EMOTE_KEYS_X - 2 * GAP) / 3;

/// The page's keys by rows, laid out on WIDTH x HEIGHT. `emotes`: with the key that
/// opens them. The emotes page has only its three keys: the emotes lie beside and under.
std::vector<std::vector<Key>> rows(Page page, bool emotes);
/// Capital letters for Ukrainian and Latin text (also with accents).
std::string upper(const std::string& text);
/// Splits text into code points.
std::vector<std::string> letters(const std::string& text);

}  // namespace twns::keys
