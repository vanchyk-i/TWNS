#include "core/tag_filter.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <set>

namespace twns::tag_filter {

namespace {

const char* STUBBORN = "русский";
const char* GLORY = "Слава Україні!!";
const char* CHAT_GLORY = "Слава Україні!!!";

// Latin and Cyrillic letters (UTF-8) in lower case.
std::string lower(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = s[i], next = i + 1 < s.size() ? s[i + 1] : 0;
        if (c >= 'A' && c <= 'Z') {
            out += (char)(c + 32);
        } else if (c == 0xD0 && next >= 0x80 && next <= 0xAF) {
            // Ѐ..Џ go 80 further, А..Я 32: to 0xD0B0..BF and 0xD180..8F
            if (next < 0x90) out += {(char)0xD1, (char)(next + 0x10)};
            else if (next < 0xA0) out += {(char)0xD0, (char)(next + 0x20)};
            else out += {(char)0xD1, (char)(next - 0x20)};
            i++;
        } else if (c == 0xD2 && next == 0x90) {  // Ґ
            out += "\xD2\x91";
            i++;
        } else {
            out += (char)c;
        }
    }
    return out;
}

// What stays readable: the way to the list and everything in it.
std::set<std::string> kept;

const char* instead(const std::string& text) {
    static const std::string BACK = "‹ ";
    bool back = text.compare(0, BACK.size(), BACK) == 0;
    return kept.count(back ? text.substr(BACK.size()) : text) ? nullptr : GLORY;
}

void save(const std::vector<std::string>& list) {
    Settings::instance().set(key::TAG_FILTER, list);
    applyLabels();
}

}  // namespace

std::vector<std::string> tags() { return Settings::instance().get<std::vector<std::string>>(key::TAG_FILTER, {STUBBORN}); }

std::string clean(const std::string& typed) {
    std::string out;
    for (char c : typed)
        if (c != '#' && c != ' ' && c != '\n') out += c;
    return out;
}

bool add(const std::string& tag) {
    auto list = tags();
    if (tag.empty() || hides({tag})) return false;
    // The stubborn one takes its first place again.
    list.insert(isStubborn(tag) ? list.begin() : list.end(), tag);
    save(list);
    return true;
}

void remove(const std::string& tag) {
    auto list = tags();
    std::string gone = lower(tag);
    list.erase(std::remove_if(list.begin(), list.end(), [&](const std::string& t) { return lower(t) == gone; }), list.end());
    save(list);
}

bool hides(const std::vector<std::string>& streamTags) {
    if (streamTags.empty()) return false;
    std::set<std::string> hidden;
    for (auto& t : tags()) hidden.insert(lower(t));
    return std::any_of(streamTags.begin(), streamTags.end(), [&](const std::string& t) { return hidden.count(lower(t)) > 0; });
}

// Kept as pairs [id, name]: the name is for the list in the options.
std::vector<Category> categories() {
    std::vector<Category> out;
    for (auto& pair : Settings::instance().get<std::vector<std::vector<std::string>>>(key::CATEGORY_FILTER, {}))
        if (pair.size() == 2) out.push_back({pair[0], pair[1]});
    return out;
}

static void saveCategories(const std::vector<Category>& list) {
    std::vector<std::vector<std::string>> pairs;
    for (auto& c : list) pairs.push_back({c.id, c.name});
    Settings::instance().set(key::CATEGORY_FILTER, pairs);
}

void addCategory(const Category& category) {
    if (category.id.empty() || hidesCategory(category.id)) return;
    auto list = categories();
    list.push_back(category);
    saveCategories(list);
}

void removeCategory(const std::string& id) {
    auto list = categories();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Category& c) { return c.id == id; }), list.end());
    saveCategories(list);
}

bool hidesCategory(const std::string& id) {
    if (id.empty()) return false;
    const auto list = categories();
    return std::any_of(list.begin(), list.end(), [&](const Category& c) { return c.id == id; });
}

bool isStubborn(const std::string& tag) { return lower(tag) == STUBBORN; }

const char* chatText() { return brls::Label::substitute ? CHAT_GLORY : nullptr; }

void applyLabels() {
    bool gone = !hides({STUBBORN});
    if (gone) {
        kept.clear();
        for (const char* k : {"nav/settings", "filter/title", "tags/title", "tags/about", "tags/panel", "tags/keyboard_title", "tags/hold_hint", "tags/exists"})
            kept.insert(tr(k));
        for (auto& t : tags()) kept.insert(t);
    }
    brls::Label::substitute = gone ? instead : nullptr;
    brls::Application::requestFrame();
}

}  // namespace twns::tag_filter
