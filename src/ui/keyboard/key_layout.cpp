#include "ui/keyboard/key_layout.hpp"

#include <algorithm>
#include <cstdint>

namespace twns::keys {

namespace {

// Each word is one key: the letter, then what holding it offers.
using Words = std::vector<std::vector<const char*>>;

const Words UKRAINIAN = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
    {"й+", "ц×", "у÷", "к=", "е/", "н_", "гґ", "ш<", "щ>", "з[", "х]"},
    {"ф!", "ії", "в#", "а$", "п%", "р^", "о&", "л*", "д(", "ж)", "є`"},
    {"я-", "ч'", "с\"", "м:", "и;", "т,", "ь?", "б|", "ю\\"},
};
const Words ENGLISH = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
    {"q+", "w×", "e÷èéêë", "r=", "t/", "y_ýÿ", "u<ùúûü", "i>ìíîï", "o[òóôöø", "p]"},
    {"a!àáâäå", "s@ß", "d#", "f$", "g%", "h&", "j*", "k(", "l)"},
    {"z-", "x'", "c\"ç", "v:", "b;", "n,ñ", "m?"},
};
const Words SYMBOLS = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
    {"!", "@", "#", "$", "%", "^", "&", "*", "(", ")"},
    {"-—–_", "_", "=", "+", "[", "]", "{", "}", "\\", "/"},
    {"\"", ":", ";", "'’«»\"", "<", ">", "?", "№"},
};
constexpr int LETTER_ROWS = 4;

Key textKey(const char* word) {
    Key key;
    auto all = letters(word);
    key.text = all.front();
    key.variants.assign(all.begin() + 1, all.end());
    return key;
}

Key special(Kind kind, float width) {
    Key key;
    key.kind = kind;
    key.w = width;
    return key;
}

// Every letter key of a page is as wide as in its longest row; the digits always fill the
// width.
float letterWidth(const Words& words) {
    size_t longest = std::max(words[1].size(), words[2].size());
    return (WIDTH - GAP * (longest - 1)) / longest;
}

// Places a row in the middle; keys without a width share what is left.
void place(std::vector<Key>& row, float y, float height = KEY_HEIGHT) {
    float total = GAP * (row.size() - 1);
    int shared = 0;
    for (auto& key : row) {
        total += key.w;
        if (key.w == 0) shared++;
    }
    float each = shared ? (WIDTH - total) / shared : 0;
    float x = shared ? 0 : (WIDTH - total) / 2;
    for (auto& key : row) {
        if (key.w == 0) key.w = each;
        key.x = x;
        key.y = y;
        key.h = height;
        x += key.w + GAP;
    }
}

uint32_t decode(const std::string& c) {
    unsigned char a = c[0];
    if (c.size() == 1) return a;
    unsigned char b = c[1];
    return c.size() == 2 ? (a & 0x1Fu) << 6 | (b & 0x3Fu) : 0;  // longer ones have no capitals here
}

std::string encode(uint32_t cp) {
    return {(char)(0xC0 | cp >> 6), (char)(0x80 | (cp & 0x3F))};
}

}  // namespace

std::vector<std::string> letters(const std::string& text) {
    std::vector<std::string> out;
    for (char c : text) {
        if (out.empty() || (c & 0xC0) != 0x80) out.emplace_back();
        out.back() += c;
    }
    return out;
}

std::string upper(const std::string& text) {
    std::string out;
    for (auto& c : letters(text)) {
        uint32_t cp = decode(c);
        if (c.size() == 1) out += cp >= 'a' && cp <= 'z' ? (char)(cp - 32) : c[0];
        else if ((cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) || (cp >= 0x430 && cp <= 0x44F)) out += encode(cp - 0x20);
        else if (cp >= 0x450 && cp <= 0x45F) out += encode(cp - 0x50);
        else if (cp == 0xFF) out += encode(0x178);
        else if (cp == 0x491) out += encode(0x490);
        else out += c;
    }
    return out;
}

std::vector<std::vector<Key>> rows(Page page, bool emotes) {
    std::vector<std::vector<Key>> out;
    if (page == Page::Emotes) {
        std::vector<Key> row = {special(Kind::Letters, EMOTE_KEY_W), special(Kind::Erase, EMOTE_KEY_W), special(Kind::Submit, EMOTE_KEY_W)};
        float x = EMOTE_KEYS_X;
        for (auto& key : row) {
            key.x = x;
            key.h = DIGIT_HEIGHT;
            x += EMOTE_KEY_W + GAP;
        }
        out.push_back(std::move(row));
        return out;
    }
    const Words& words = page == Page::English ? ENGLISH : page == Page::Symbols ? SYMBOLS : UKRAINIAN;
    float unit = letterWidth(words);
    for (int r = 0; r < LETTER_ROWS; r++) {
        std::vector<Key> row;
        bool digits = r == 0, last = r == LETTER_ROWS - 1;
        // Shift and Erase take what the letters leave.
        if (last && page != Page::Symbols) row.push_back(special(Kind::Shift, 0));
        for (const char* word : words[r]) {
            row.push_back(textKey(word));
            if (!digits) row.back().w = unit;
        }
        if (last) row.push_back(special(Kind::Erase, 0));
        if (digits) place(row, 0, DIGIT_HEIGHT);
        else place(row, DIGIT_HEIGHT + GAP + (r - 1) * STEP);
        out.push_back(std::move(row));
    }
    std::vector<Key> bottom;
    auto sign = [&](const char* word) {
        bottom.push_back(textKey(word));
        bottom.back().w = unit;
    };
    bottom.push_back(special(page == Page::Symbols ? Kind::Letters : Kind::Symbols, unit));
    bottom.push_back(special(Kind::Language, unit));
    if (emotes) bottom.push_back(special(Kind::Emotes, unit));
    sign(",'’-—");
    bottom.push_back(special(Kind::Space, 0));
    sign(".…·•");
    sign("?!¿‽‼");
    bottom.push_back(special(Kind::Submit, unit));
    place(bottom, DIGIT_HEIGHT + GAP + (LETTER_ROWS - 1) * STEP);
    out.push_back(std::move(bottom));
    return out;
}

}  // namespace twns::keys
