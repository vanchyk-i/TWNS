#include "ui/keyboard/edit_buffer.hpp"

#include "ui/emotes.hpp"
#include "ui/keyboard/key_layout.hpp"

#include <algorithm>
#include <cctype>

namespace twns {

namespace {

enum class Sort { Space, Word, Sign, Picture };

Sort sortOf(const EditBuffer::Cell& cell) {
    const std::string& t = cell.text;
    if (cell.emote || !cell.picture.empty()) return Sort::Picture;
    if (cell.space()) return Sort::Space;
    if (t.size() == 1) return std::isalnum((unsigned char)t[0]) || t[0] == '_' || t[0] == '\'' ? Sort::Word : Sort::Sign;
    // « » and their neighbours, then dashes, quotes, dots, but not the apostrophe ’.
    const bool sign = t[0] == '\xC2' || (t[0] == '\xE2' && (t[1] == '\x80' || t[1] == '\x81') && t != "’");
    return sign ? Sort::Sign : Sort::Word;
}

}  // namespace

std::string EditBuffer::text() const {
    std::string out;
    for (auto& cell : content) out += cell.text;
    return out;
}

void EditBuffer::clear() {
    content.clear();
    at = used = 0;
    selecting = false;
    changes++;
}

bool EditBuffer::put(Cell cell) {
    if (used + cell.length > maxLength) return false;
    used += cell.length;
    content.insert(content.begin() + at++, std::move(cell));
    changes++;
    return true;
}

void EditBuffer::remove(size_t from, size_t to) {
    for (size_t i = from; i < to; i++) used -= content[i].length;
    content.erase(content.begin() + from, content.begin() + to);
    if (at >= to) at -= to - from;
    else at = std::min(at, from);
    changes++;
}

std::string EditBuffer::selected() const {
    std::string out;
    for (size_t i = selectionFrom(); i < selectionTo(); i++) out += content[i].text;
    return out;
}

void EditBuffer::select(size_t from, size_t to) {
    mark = std::min(from, content.size());
    at = std::min(to, content.size());
    selecting = true;
    changes++;
}

bool EditBuffer::selectWord(size_t cell) {
    if (cell >= content.size()) return false;
    if (content[cell].space()) {
        if (cell > 0 && !content[cell - 1].space()) cell--;
        else if (cell + 1 < content.size() && !content[cell + 1].space()) cell++;
        else return false;
    }
    const Sort sort = sortOf(content[cell]);
    size_t from = cell, to = cell + 1;
    if (sort != Sort::Picture) {
        while (from > 0 && sortOf(content[from - 1]) == sort) from--;
        while (to < content.size() && sortOf(content[to]) == sort) to++;
    }
    select(from, to);
    return true;
}

void EditBuffer::extendTo(size_t cell) {
    cell = std::min(cell, content.size());
    if (!selecting || cell == mark || cell == at) return;
    at = cell;
    changes++;
}

bool EditBuffer::removeSelection() {
    const bool had = hasSelection();
    if (had) remove(selectionFrom(), selectionTo());
    selecting = false;
    return had;
}

bool EditBuffer::fitsInstead(size_t length) const {
    size_t left = used;
    for (size_t i = selectionFrom(); i < selectionTo(); i++) left -= content[i].length;
    return left + length <= maxLength;
}

size_t EditBuffer::wordStart(size_t from) const {
    while (from > 0 && !content[from - 1].space() && !content[from - 1].emote) from--;
    return from;
}

// The word in cells [from, to): an emote's name, or «:name».
void EditBuffer::recognize(size_t from, size_t to, const Lookup& lookup) {
    if (from >= to || !lookup) return;
    std::string word;
    for (size_t i = from; i < to; i++) word += content[i].text;
    Emote emote = lookup(word, false);
    if (emote.name.empty() && word.size() > 1 && word[0] == ':') {
        word.erase(0, 1);
        if (word.back() == ':') word.pop_back();  // «:name:» as in other chats
        if (!word.empty()) emote = lookup(word, true);
    }
    if (emote.name.empty()) return;
    size_t cursorAfter = at - to;  // the cursor stands at or behind the word
    remove(from, to);
    at = from;
    put({emote.name, emote.picture, keys::letters(emote.name).size(), true});
    at += cursorAfter;
}

void EditBuffer::insert(const std::string& text, const Lookup& lookup) {
    size_t pos = 0;
    while (pos < text.size()) {
        Cell cell;
        size_t bytes = emotes::emojiAt(text, pos, cell.picture);
        if (bytes == 0) {
            bytes = 1;
            while (pos + bytes < text.size() && (text[pos + bytes] & 0xC0) == 0x80) bytes++;
        }
        cell.text = text.substr(pos, bytes);
        pos += bytes;
        if (cell.text == "\n" || cell.text == "\r" || cell.text == "\t") cell.text = " ";
        cell.length = keys::letters(cell.text).size();
        if (!fitsInstead(cell.length)) return;  // the selection stays too
        removeSelection();
        if (cell.space()) recognize(wordStart(at), at, lookup);
        if (!put(std::move(cell))) return;
    }
}

void EditBuffer::insertEmote(const Emote& emote) {
    Cell cell{emote.name, emote.picture, keys::letters(emote.name).size(), true};
    const size_t place = selectionFrom();
    bool before = place > 0 && !content[place - 1].space();
    if (!fitsInstead(cell.length + before)) return;
    removeSelection();
    if (before) put({" ", "", 1, false});
    put(std::move(cell));
    if (at < content.size() && content[at].space()) at++;
    else put({" ", "", 1, false});
}

std::string EditBuffer::colonName() const {
    if (hasSelection()) return "";
    size_t from = wordStart(at);
    if (from >= at || content[from].text != ":") return "";
    std::string name;
    for (size_t i = from + 1; i < at; i++) name += content[i].text;
    return name;
}

void EditBuffer::completeColon(const Emote& emote) {
    remove(wordStart(at), at);
    insertEmote(emote);
}

void EditBuffer::finish(const Lookup& lookup) {
    end();
    recognize(wordStart(at), at, lookup);
}

void EditBuffer::erase() {
    if (removeSelection() || at == 0) return;
    size_t from = at - 1, to = at;
    // The space that came with an emote goes with it.
    if (content[from].space() && from > 0 && content[from - 1].emote) from--;
    remove(from, to);
}

void EditBuffer::moveTo(size_t cell) {
    at = std::min(cell, content.size());
    selecting = false;
    changes++;
}

// From a selection the first step only goes to its edge on that side.
void EditBuffer::step(int cells) {
    if (hasSelection()) return moveTo(cells < 0 ? selectionFrom() : selectionTo());
    if (cells < 0) moveTo(at - std::min(at, (size_t)-cells));
    else moveTo(at + cells);
}

}  // namespace twns
