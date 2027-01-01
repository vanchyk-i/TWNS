// The text of the on-screen keyboard (ui/keyboard/edit_buffer.hpp): selecting and what replaces it.
// g++ -std=c++17 -I src -I library/borealis/library/include/borealis/extern/nanovg tests/edit_buffer_test.cpp src/ui/keyboard/edit_buffer.cpp src/ui/keyboard/key_layout.cpp -o edit && ./edit
#include "ui/keyboard/edit_buffer.hpp"

#include <cstdio>

namespace twns::emotes {
// Here the only emoji are 🙂 and the two code points of 🇺🇦.
size_t emojiAt(const std::string& text, size_t pos, std::string& picture) {
    const size_t flag = sizeof("🇺🇦") - 1;
    if (text.compare(pos, flag, "🇺🇦") == 0) return picture = "flag", flag;
    if (text.compare(pos, 4, "🙂") != 0) return 0;
    picture = "smile";
    return 4;
}
}  // namespace twns::emotes

using twns::EditBuffer;

static int failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

static EditBuffer with(const std::string& text, size_t limit = 100) {
    EditBuffer b(limit);
    b.insert(text);
    return b;
}

static std::string word(const std::string& text, size_t cell) {
    auto b = with(text);
    return b.selectWord(cell) ? b.selected() : "-";
}

int main() {
    check(word("привіт, світе", 2) == "привіт", "a word without its comma");
    check(word("привіт, світе", 12) == "світе", "the last word");
    check(word("п'ять пʼять п’ять", 1) == "п'ять" && word("п'ять пʼять п’ять", 8) == "пʼять" && word("п'ять пʼять п’ять", 14) == "п’ять",
          "an apostrophe is part of the word");
    check(word("«так»", 2) == "так", "a word without its quotes");
    check(word("що ...", 4) == "...", "signs in a row");
    check(word("два слова", 3) == "два", "the space after a word: that word");
    check(word(" слово", 0) == "слово", "a space with no word before it: the next one");
    check(word("  ", 1) == "-" && word("", 0) == "-", "nothing to select");
    check(word("ні🙂так", 2) == "🙂" && word("ні🙂так", 1) == "ні", "an emoji by itself");

    auto b = with("один два три");
    b.selectWord(6);
    b.insert("2");
    check(b.text() == "один 2 три" && b.cursor() == 6 && !b.hasSelection(), "typing replaces the selection");
    b.selectAll();
    check(b.selected() == "один 2 три", "all of the text");
    b.erase();
    check(b.empty() && b.length() == 0, "erasing takes the selection away");

    b = with("один два три");
    b.selectWord(6);
    b.erase();
    check(b.text() == "один  три" && b.cursor() == 5, "only the selection");
    b.erase();
    check(b.text() == "один три", "then letter by letter");

    b = with("один два");
    b.select(8, 5);  // by its left edge
    check(b.selected() == "два" && b.cursor() == 5, "selected backwards");
    b.extendTo(8);
    check(b.selected() == "два", "never shrinks to nothing");
    b.extendTo(2);
    check(b.selected() == "ин два", "an edge dragged");
    b.step(-1);
    check(b.cursor() == 2 && !b.hasSelection(), "a step left: to the left edge");
    b.select(5, 8);
    b.step(1);
    check(b.cursor() == 8 && !b.hasSelection(), "a step right: to the right edge");
    b.select(0, 4);
    b.moveTo(6);
    check(!b.hasSelection() && b.text() == "один два", "the cursor moved: nothing selected");

    b = with("12345", 5);
    b.select(1, 3);
    b.insert("abcd");
    check(b.text() == "1ab45", "a full text has the selection's room");
    b.selectAll();
    b.insertEmote({"Kappa", "url"});
    check(b.text() == "Kappa", "an emote in place of the whole text");
    b.selectAll();
    b.insertEmote({"TooLong", "url"});
    check(b.text() == "Kappa", "an emote with no room leaves the text");

    b = with("12345", 5);
    b.select(1, 2);
    b.insert("🇺🇦!");
    check(b.text() == "12345" && b.selected() == "2", "a sign with no room leaves the text");

    b = with("а :ka");
    b.select(0, 5);
    check(b.colonName().empty(), "no emote name is being typed while text is selected");
    return failed ? 1 : 0;
}
