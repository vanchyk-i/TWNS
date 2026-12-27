#include "ui/pages.hpp"

#include "ui/hint_strip.hpp"
#include "ui/theme.hpp"

namespace twns {

using namespace brls;

Page::Page() : Box(Axis::COLUMN) {
    setGrow(1);
    scroll = new ScrollingFrame();
    scroll->setGrow(1);
    scroll->setScrollingIndicatorVisible(false);
    hint_strip::coversEndOf(scroll);
    content = new Box(Axis::COLUMN);
    content->setPadding(24, 0, 40, 32);
    scroll->setContentView(content);
    addView(scroll);
}

Page::~Page() { *alive = false; }

Label* Page::heading(const std::string& text) {
    auto* label = makeLabel(text, 30, theme::text());
    label->setMarginBottom(6);
    content->addView(label);
    return label;
}

}  // namespace twns
