#include "ui/grip_activity.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/navigation.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"
#include "ui/wrist_lesson_activity.hpp"

namespace twns {

using namespace brls;

namespace {
constexpr float PICTURE_W = 720, PICTURE_H = 453;  // joycon_grip.png is 1.5 times larger, for the dock
constexpr float MARGIN = 72, TEXT_W = 416;
}  // namespace

bool GripActivity::isDue() {
    auto& s = Settings::instance();
    return !s.get<bool>(key::GRIP_SHOWN, false) && s.get<bool>(key::MOTION_CURSOR, true);
}

View* GripActivity::createContentView() {
    auto* root = hbox();
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);
    root->setAlignItems(AlignItems::CENTER);
    root->setJustifyContent(JustifyContent::SPACE_BETWEEN);

    auto* words = vbox();
    words->setWidth(TEXT_W);
    words->setMarginLeft(MARGIN);
    words->setAlignItems(AlignItems::FLEX_START);
    auto* title = makeLabel(tr("grip/title"), 34, theme::text(), false);
    title->setMarginBottom(26);
    words->addView(title);
    for (const char* text : GRIP_WORDS) {
        auto* line = makeLabel(tr(text), 22, theme::text(), false);
        line->setLineHeight(1.35f);
        line->setMarginBottom(14);
        words->addView(line);
    }
    auto* buttons = hbox();
    buttons->setMarginTop(6);
    auto* teaching = new PillButton(plusLabel(tr("grip/teach")), true);
    teaching->onClick([this]() { teach(); });
    buttons->addView(teaching);
    auto* skip = new PillButton(backLabel(tr("grip/skip")));
    skip->setMarginLeft(14);
    skip->onClick([this]() { goOn(); });
    buttons->addView(skip);
    words->addView(buttons);
    auto* later = makeLabel(tr("grip/teach_text"), 18, theme::muted(), false);
    later->setLineHeight(1.35f);
    later->setMarginTop(20);
    words->addView(later);
    root->addView(words);

    // The forearm in the picture ends at its right side, so it touches the edge of the screen.
    auto* picture = new Image();
    picture->setImageFromRes("icons/joycon_grip.png");
    picture->setWidth(PICTURE_W);
    picture->setHeight(PICTURE_H);
    root->addView(picture);

    root->registerAction("", BUTTON_START, [this](View*) {
        teach();
        return true;
    }, true);
    root->registerAction("", BUTTON_B, [this](View*) {
        goOn();
        return true;
    }, true);
    return root;
}

void GripActivity::goOn() {
    if (leaving) return;  // a second press before the next screen
    leaving = true;
    Settings::instance().set<bool>(key::GRIP_SHOWN, true);
    nav::openFirst();
}

void GripActivity::teach() {
    if (leaving) return;
    leaving = true;
    Settings::instance().set<bool>(key::GRIP_SHOWN, true);
    Application::pushActivity(new WristLessonActivity([]() { nav::openFirst(); }));
}

}  // namespace twns
