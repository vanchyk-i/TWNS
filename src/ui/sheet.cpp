#include "ui/sheet.hpp"

#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;

Sheet::Sheet(float width, float height) : Box(Axis::COLUMN) {
    setWidthPercentage(100);
    setHeightPercentage(100);
    setJustifyContent(JustifyContent::CENTER);
    setAlignItems(AlignItems::CENTER);
    setBackgroundColor(theme::dim());
    addGestureRecognizer(new TapGestureRecognizer(this, [this]() { close(); }));
    setPointing(Pointing::NOT_POINTED);
    setHideClickAnimation(true);  // a tap must not light up the whole screen
    auto* plate = new Box(Axis::COLUMN);
    plate->setWidth(width);
    plate->setHeight(height);
    plate->setBackgroundColor(theme::surface());
    plate->setCornerRadius(20);
    // A tap on the card itself does not close it.
    plate->setPointing(Pointing::NOT_POINTED);
    plate->setHideClickAnimation(true);
    plate->addGestureRecognizer(new TapGestureRecognizer(plate, []() {}));
    addView(plate);
    content = new Box(Axis::COLUMN);
    content->setGrow(1);
    content->setShrink(1);
    plate->addView(content);
    // After the content, so it lies over it and takes the finger first.
    auto* cross = new CloseCross([this]() { close(); });
    cross->setPositionType(PositionType::ABSOLUTE);
    cross->setPositionTop(4);
    cross->setPositionRight(4);
    plate->addView(cross);
    registerAction("", BUTTON_B, [this](View*) {
        close();
        return true;
    });
}

void Sheet::open(View* focus) {
    Application::pushActivity(new Activity(this));
    if (focus) Application::giveFocus(focus);
}

void Sheet::close(std::function<void()> after) {
    if (closed) return;
    closed = true;
    // Not inside the tap being handled: the view goes away with the activity.
    brls::sync([after]() { Application::popActivity(TransitionAnimation::FADE, after ? after : []() {}); });
}

}  // namespace twns
