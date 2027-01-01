#pragma once

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace twns {

/// The text being typed: a row of cells with a cursor between them. A cell is one letter,
/// one emoji or one emote; the cursor steps over it and Backspace erases it as a whole.
class EditBuffer {
public:
    struct Cell {
        std::string text;     // what is sent
        std::string picture;  // an emoji's or emote's picture ("" = plain text)
        size_t length = 1;    // code points in `text`
        bool emote = false;
        bool space() const { return text == " "; }
    };
    struct Emote {
        std::string name, picture;  // both "" = none
    };
    /// The emote with this name; after a colon (`loosely`) capitals do not matter.
    using Lookup = std::function<Emote(const std::string& name, bool loosely)>;

    explicit EditBuffer(size_t maxLength) : maxLength(maxLength) {}

    const std::vector<Cell>& cells() const { return content; }
    size_t cursor() const { return at; }
    std::string text() const;
    size_t length() const { return used; }
    size_t limit() const { return maxLength; }
    /// For the text put in from now on.
    void setLimit(size_t length) { maxLength = length; }
    bool empty() const { return content.empty(); }
    /// What is selected, as everywhere: typing, pasting and erasing take it away first,
    /// moving the cursor only ends the selection.
    bool hasSelection() const { return selecting && mark != at; }
    size_t selectionFrom() const { return hasSelection() ? std::min(mark, at) : at; }
    size_t selectionTo() const { return hasSelection() ? std::max(mark, at) : at; }
    std::string selected() const;
    /// From one cell's left edge to another's, in any order; the cursor is at the second.
    void select(size_t from, size_t to);
    void selectAll() { select(0, content.size()); }
    /// The word with this cell, or beside it when that is a space; false if there is none.
    bool selectWord(size_t cell);
    /// Moves the selection's edge where the cursor is; at least one cell stays selected.
    void extendTo(size_t cell);
    /// Grows with every change of the text, the cursor or the selection.
    int version() const { return changes; }

    void clear();
    /// Puts text at the cursor as far as it fits. After a space or at `finish()` a word
    /// just typed that names an emote becomes the emote (`lookup`), also as «:name».
    void insert(const std::string& text, const Lookup& lookup = nullptr);
    /// An emote as a word of its own (spaces are added where needed).
    void insertEmote(const Emote& emote);
    /// Replaces the «:name» being typed.
    void completeColon(const Emote& emote);
    /// Before sending: a name at the end counts as finished.
    void finish(const Lookup& lookup);
    /// Erases the selection, or the cell before the cursor (with an emote the space after it too).
    void erase();
    void moveTo(size_t cell);
    void step(int cells);
    void end() { moveTo(content.size()); }
    /// The name being typed after a colon at the start of a word ("" if none).
    std::string colonName() const;

private:
    bool removeSelection();
    bool fitsInstead(size_t length) const;  // of the selection
    size_t wordStart(size_t from) const;
    bool put(Cell cell);
    void remove(size_t from, size_t to);
    void recognize(size_t from, size_t to, const Lookup& lookup);

    std::vector<Cell> content;
    size_t at = 0;
    size_t mark = 0;  // the selection's other edge
    bool selecting = false;
    size_t used = 0;
    size_t maxLength;
    int changes = 0;
};

}  // namespace twns
