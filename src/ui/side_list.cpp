#include "ui/side_list.hpp"

#include "ui/theme.hpp"

namespace twns {

using namespace brls;

namespace {
constexpr float PADDING = 14, ROW_GAP = 2;
}

SideList::SideList(const std::string& title) : Box(Axis::COLUMN) {
    setBackgroundColor(theme::panel());
    heading = makeLabel(title, 20, theme::text());
    heading->setHeight(HEADER_H);
    heading->setMargins(0, PADDING, 0, PADDING);
    addView(heading);
    scroller = new ScrollingFrame();
    scroller->setGrow(1);
    scroller->setScrollingIndicatorVisible(false);
    scroller->setScrollingBehavior(ScrollingBehavior::CENTERED);
    content = new Box(Axis::COLUMN);
    content->setPadding(4, 8, 12, 8);
    scroller->setContentView(content);
    addView(scroller);
}

void SideList::setTitle(const std::string& title) { heading->setText(title); }

bool SideList::hasFocus() const {
    for (View* v = Application::getCurrentFocus(); v; v = v->getParent())
        if (v == content) return true;
    return false;
}

void SideList::clear() {
    content->clearViews();
    scroller->setContentOffsetY(0, false);
}

void SideList::addNote(const std::string& text) {
    auto* note = makeLabel(text, 17, theme::muted(), false);
    note->setMargins(10, 8, 6, 8);
    content->addView(note);
}

void SideList::add(View* view) { content->addView(view); }

void SideList::scrollToEnd() { scroller->setContentOffsetY(std::max(0.0f, content->getHeight() - scroller->getHeight()), false); }

void SideList::addItem(const Item& item, std::function<void()> onPick) {
    auto* row = new Box(Axis::ROW);
    row->setFocusable(true);
    row->setAlignItems(AlignItems::CENTER);
    row->setPadding(8, 8, 8, 8);
    row->setMarginBottom(ROW_GAP);
    row->setCornerRadius(8);
    row->setHighlightCornerRadius(10);
    row->setHideHighlightBackground(true);
    View* picture = item.picture;
    if (!picture && !item.imageUrl.empty()) {
        auto* image = new RemoteImage(item.imageWidth, item.imageHeight, item.imageRadius);
        image->setPlaceholder(item.name);
        image->load(item.imageUrl);
        picture = image;
    }
    if (picture) {
        picture->setMarginRight(12);
        row->addView(picture);
    }
    auto* texts = vbox();
    texts->setGrow(1);
    texts->setShrink(1);
    texts->addView(makeLabel(item.name, 19, theme::text()));
    if (!item.detail.empty()) texts->addView(makeLabel(item.detail, 16, theme::muted()));
    row->addView(texts);
    row->registerClickAction([onPick](View*) {
        onPick();
        return true;
    });
    row->addGestureRecognizer(new TapGestureRecognizer(row));
    content->addView(row);
}

}  // namespace twns
