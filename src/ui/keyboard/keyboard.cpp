#include "ui/keyboard/keyboard.hpp"

#include "core/settings.hpp"
#include "ui/theme.hpp"

namespace twns {

using namespace brls;

namespace {
std::string clipboard;
}

bool useSystemKeyboard() { return Settings::instance().get<std::string>(key::KEYBOARD, "twns") == "system"; }

void openSystemKeyboard(const std::string& title, const std::string& text, size_t maxLength,
                        std::function<void(const std::string&)> onSubmit) {
    Application::getImeManager()->openForText(std::move(onSubmit), title, "", (int)maxLength, text);
}

void setClipboardText(const std::string& text) { clipboard = text; }
const std::string& clipboardText() { return clipboard; }

bool keyboardOnLeft() { return Settings::instance().get<std::string>(key::KEYBOARD_SIDE, "right") == "left"; }
void setKeyboardOnLeft(bool left) { Settings::instance().set<std::string>(key::KEYBOARD_SIDE, left ? "left" : "right"); }

bool keyboardHidesVideo() { return Settings::instance().get<bool>(key::KEYBOARD_HIDES_VIDEO, false); }
float keyboardPictureHeight() { return keyboardHidesVideo() ? 0 : KeyboardPane::SIDE_WIDTH * 9 / 16; }

KeyboardActivity::KeyboardActivity(KeyboardPane::Options options, View* sidePanel) : side(sidePanel) {
    options.onClose = [this]() { close(); };
    options.onMove = [this]() {
        setKeyboardOnLeft(!keyboardOnLeft());
        placeParts();
    };
    options.onSide = [this]() {
        if (View* to = side->getDefaultFocus()) Application::giveFocus(to);
    };
    pane = new KeyboardPane(std::move(options));
}

View* KeyboardActivity::createContentView() {
    auto* root = new Box(Axis::ROW);
    root->setWidth(1280);
    root->setHeight(720);
    root->setBackgroundColor(theme::background());
    for (View* part : {static_cast<View*>(pane), side}) {
        part->setPositionType(PositionType::ABSOLUTE);
        part->setPositionTop(0);
        part->setHeight(720);
        root->addView(part);
    }
    side->setWidth(KeyboardPane::SIDE_WIDTH);
    placeParts();
    // From the side panel X and B lead back to the keys (what they do under a pointer, see there).
    for (auto button : {BUTTON_X, BUTTON_B})
        side->registerAction("", button, [this, button = button](View*) {
            pane->pressedBeside(button);
            return true;
        }, true);
    for (auto button : {BUTTON_Y, BUTTON_START})
        side->registerAction("", button, [this, button = button](View*) {
            if (brls::pointerLeads) pane->pressedBeside(button);
            return brls::pointerLeads;
        }, true);
    return root;
}

void KeyboardActivity::onContentAvailable() { pane->focusKeys(); }

void KeyboardActivity::placeParts() {
    bool left = keyboardOnLeft();
    pane->setPositionLeft(left ? 0 : KeyboardPane::SIDE_WIDTH);
    pane->setMirrored(left);
    side->setPositionLeft(left ? KeyboardPane::WIDTH : 0);
}

void KeyboardActivity::close(std::function<void()> after) {
    Application::popActivity(TransitionAnimation::FADE, after ? after : []() {});
}

}  // namespace twns
