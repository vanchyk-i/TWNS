#pragma once

#include "ui/widgets.hpp"

#include <borealis.hpp>

#include <functional>
#include <string>

namespace twns {

/// The panel beside the keyboard: a heading over a scrolled list (search results, emotes
/// for a name being typed, a message with its replies).
class SideList : public brls::Box {
public:
    static constexpr float HEADER_H = 52;

    explicit SideList(const std::string& title);
    void setTitle(const std::string& title);
    /// Not while hasFocus(): the focused row would go away.
    void clear();
    bool hasFocus() const;
    /// A line of grey text: a section's name or why the list is empty.
    void addNote(const std::string& text);
    struct Item {
        std::string name, detail;
        std::string imageUrl;
        float imageWidth = 48, imageHeight = 48, imageRadius = 24;
        brls::View* picture = nullptr;  // instead of imageUrl
    };
    void addItem(const Item& item, std::function<void()> onPick);
    void add(brls::View* view);
    brls::Box* list() const { return content; }
    void scrollToEnd();

private:
    brls::Label* heading;
    brls::ScrollingFrame* scroller;
    brls::Box* content;
};

}  // namespace twns
