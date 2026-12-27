// The list of changes out of a release's text (core/release_notes).
// g++ -std=c++17 -I src tests/release_notes_test.cpp -o notes && ./notes
#include "core/release_notes.hpp"

#include <cstdio>

static int failed = 0;
static void check(const std::string& got, const std::string& wanted, const char* what) {
    std::printf("%s  %s\n", got == wanted ? "ok  " : "FAIL", what);
    if (got != wanted) std::printf("got:\n%s\n", got.c_str()), failed++;
}

int main() {
    using twns::changesFromRelease;
    const std::string text =
        "Перший реліз.\r\n\r\n## Українська\r\n\r\n### Нові функції\r\n\r\n- Мова **стрімів** у [Опціях](https://a.b/c)\r\n- Друга\r\n\r\n"
        "### Виправлення:\r\n* `Третя`\r\n\r\n## Встановлення\r\n- Розпакуйте архів\r\n\r\n## English\r\n\r\n### New\r\n- One [2] a\r\n";
    check(changesFromRelease(text, false), "Нові функції:\nМова стрімів у Опціях\nДруга\nВиправлення:\nТретя\n", "Ukrainian");
    check(changesFromRelease(text, true), "New:\nOne [2] a\n", "English");
    check(changesFromRelease("- a\n- b", true), "a\nb\n", "a text without parts");
    check(changesFromRelease("", false), "", "no text");
    return failed != 0;
}
