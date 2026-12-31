#include "ui/keyboard/keyboard_pane.hpp"

#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "ui/haptics.hpp"
#include "ui/icons.hpp"
#include "ui/keyboard/emote_picker.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/keyboard/text_field.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;

/// A round touch button in the header (each has a controller button: B, «−»).
class HeaderButton : public Box {
public:
    static constexpr float SIZE = 52;
    using Icon = std::function<void(NVGcontext*, float cx, float cy, NVGcolor)>;
    HeaderButton(Icon icon, std::function<void()> tap) : icon(std::move(icon)) {
        setPositionType(PositionType::ABSOLUTE);
        setPositionTop(10);
        setWidth(SIZE);
        setHeight(SIZE);
        setHighlightCornerRadius(SIZE / 2 + 4);
        addGestureRecognizer(new TapGestureRecognizer(this, std::move(tap)));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(plate));
        nvgFill(vg);
        icon(vg, x + w / 2, y + h / 2, a(theme::text()));
    }

protected:
    NVGcolor plate = theme::pill();

private:
    Icon icon;
};

/// The channel's rewards, as the button beside the chat's field. No button of the
/// controller is left for it, so the arrows reach it.
class RewardsButton : public HeaderButton {
public:
    explicit RewardsButton(std::function<void()> open)
        : HeaderButton([](NVGcontext*, float, float, NVGcolor) {}, open) {
        constexpr float PICTURE = 34;
        setJustifyContent(JustifyContent::CENTER);
        setAlignItems(AlignItems::CENTER);
        setFocusable(true);
        setHideHighlightBackground(true);
        auto* picture = new Image();
        picture->setImageFromRes("icons/rewards.png");
        picture->setWidth(PICTURE);
        picture->setHeight(PICTURE);
        addView(picture);
        registerClickAction([open](View*) {
            open();
            return true;
        });
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        HeaderButton::draw(vg, x, y, w, h, style, ctx);
        Box::draw(vg, x, y, w, h, style, ctx);
    }
    void setLit(bool lit) {
        plate = lit ? theme::ready() : theme::pill();
        Application::requestFrame();
    }
};

namespace {

constexpr float MARGIN = 16;
constexpr float KEYS_Y = 720 - MARGIN - keys::HEIGHT;
constexpr float FIELD_Y = 74, FIELD_H = KEYS_Y - 10 - FIELD_Y;
constexpr float PICKER_H = 720 - KEYS_Y;  // its rows run on to the screen's edge
constexpr float HEADER_GAP = 12;          // between the header's buttons and from the edge
constexpr float TITLE_W = 600;
constexpr float CANCEL = 44;
constexpr float PASTE_W = 60, PASTE_H = 48;
constexpr Time LEAVE_AGAIN = 2500000;  // the second press of «back» counts this long

void place(View* view, float x, float y) {
    view->setPositionType(PositionType::ABSOLUTE);
    view->setPositionLeft(x);
    view->setPositionTop(y);
}

class PasteButton : public Box {
public:
    explicit PasteButton(std::function<void()> paste) {
        setWidth(PASTE_W);
        setHeight(PASTE_H);
        setCornerRadius(8);
        setHighlightCornerRadius(10);
        setBackgroundColor(theme::pill());
        registerClickAction([paste](View*) {
            paste();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        icons::paste(vg, x + w / 2, y + h / 2, 13, 2.2f, a(theme::text()));
        Box::draw(vg, x, y, w, h, style, ctx);
    }
};

/// The cross after the title: no plate, as high as the line of text.
class CancelCross : public Box {
public:
    explicit CancelCross(std::function<void()> cancel) {
        setWidth(CANCEL);
        setHeight(CANCEL);
        setMarginLeft(8);
        setShrink(0);
        setFocusable(true);
        setHideHighlightBackground(true);
        setHighlightCornerRadius(8);
        registerClickAction([cancel](View*) {
            cancel();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        icons::cross(vg, x + w / 2, y + h / 2, 7, 2.6f, a(theme::text()));
    }
};

}  // namespace

KeyboardPane::KeyboardPane(Options o) : options(std::move(o)), buffer(options.maxLength) {
    brls::Logger::info("keyboard: opened («{}»)", options.title);
    setWidth(WIDTH);
    setHeight(720);
    setBackgroundColor(theme::background());

    auto cross = [](NVGcontext* vg, float cx, float cy, NVGcolor color) { icons::cross(vg, cx, cy, 8, 3, color); };
    closeButton = new HeaderButton(cross, [this]() { leave(true); });
    addView(closeButton);
    moveButton = new HeaderButton([](NVGcontext* vg, float cx, float cy, NVGcolor color) { icons::moveAside(vg, cx, cy, 14, 2.4f, color); },
                                  [this]() {
                                      if (options.onMove) options.onMove();
                                  });
    addView(moveButton);
    if (options.onRewards) {
        rewardsButton = new RewardsButton([this]() { options.onRewards(); });
        addView(rewardsButton);
        for (auto button : {BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT, BUTTON_NAV_UP})
            rewardsButton->registerAction("", button, [this, button](View* v) {
                const float middle = v->getX() + HeaderButton::SIZE / 2;
                const bool toTitle = button == (mirrored ? BUTTON_NAV_RIGHT : BUTTON_NAV_LEFT);
                if (button == BUTTON_NAV_UP) {
                    if (keys->emotesShown()) picker->enter(false, middle);
                    else keys->enter(false, middle);
                } else if (toTitle && cancel->getVisibility() == Visibility::VISIBLE) {
                    Application::giveFocus(cancel);
                } else {
                    focusBelow(middle);
                }
                return true;
            }, true, false, SOUND_FOCUS_CHANGE);
    }
    titleRow = new Box(Axis::ROW);
    titleRow->setAlignItems(AlignItems::CENTER);
    titleRow->setWidth(TITLE_W);
    titleRow->setHeight(HeaderButton::SIZE);
    place(titleRow, MARGIN, 10);
    title = makeLabel(options.title, 22, theme::text());
    title->setShrink(1);
    titleRow->addView(title);
    cancel = new CancelCross([this]() {
        std::weak_ptr<bool> weak = alive;
        brls::sync([this, weak]() {
            if (weak.lock() && onCancel) onCancel();
        });
    });
    cancel->setVisibility(Visibility::GONE);
    for (auto button : {BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT})
        cancel->registerAction("", button, [this, button](View* v) {
            if (rewardsButton && button == (mirrored ? BUTTON_NAV_LEFT : BUTTON_NAV_RIGHT)) Application::giveFocus(rewardsButton);
            else focusBelow(v->getX() + CANCEL / 2);
            return true;
        }, true, false, SOUND_FOCUS_CHANGE);
    titleRow->addView(cancel);
    addView(titleRow);
    counter = makeLabel(" ", 16, theme::faint());
    counter->setPositionType(PositionType::ABSOLUTE);
    counter->setPositionTop(10);
    counter->setHeight(HeaderButton::SIZE);
    addView(counter);
    setMirrored(false);

    field = new TextField(&buffer);
    field->setHint(options.hint);
    field->setWidth(keys::WIDTH);
    field->setHeight(FIELD_H);
    place(field, MARGIN, FIELD_Y);
    addView(field);
    field->setButtonHints([this]() { return buttonHints(); }, options.emotes ? PASTE_W + 24 : 18);
    if (options.emotes) {
        pasteButton = new PasteButton([this]() { paste(); });
        place(pasteButton, WIDTH - MARGIN - PASTE_W - 12, FIELD_Y + FIELD_H - PASTE_H - 12);
        addView(pasteButton);
        for (auto button : {BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT, BUTTON_NAV_UP})
            pasteButton->registerAction("", button, [this, button](View* v) {
                float middle = v->getX() + PASTE_W / 2;
                if (button == BUTTON_NAV_UP) {
                    if (focusTop(middle)) return true;
                    if (keys->emotesShown()) picker->enter(false, middle);
                    else keys->enter(false, middle);
                } else {
                    focusBelow(button == BUTTON_NAV_LEFT ? middle - PASTE_W * 1.5f : middle);
                }
                return true;
            }, true, false, SOUND_FOCUS_CHANGE);
    }

    keys = new KeyGrid(
        {
            [this](const std::string& s) {
                buffer.insert(s, lookup());
                changed();
            },
            [this]() {
                buffer.erase();
                changed();
            },
            [this]() { submit(); },
            options.onSubmitHeld ? std::function<void()>([this]() { submit(true); }) : nullptr,
            [this](bool open) { showEmotes(open); },
            [this](bool down, float x) {
                if (down && keys->emotesShown()) return picker->enter(true, x), true;
                return !down && focusAbove(x);
            },
            [this](int way) {
                picker->enterTab(way < 0);
                return true;
            },
        },
        options.submitIcon, options.emotes != nullptr);
    place(keys, MARGIN, KEYS_Y);
    if (options.emotes) {
        picker = new EmotePicker(options.emotes, [this](const EmoteCatalog::Emote& e) {
            // An emoji is a character like any other; an emote is a word.
            if (e.id.empty() && (unsigned char)e.name[0] >= 0xE0) buffer.insert(e.name);
            else buffer.insertEmote({e.name, e.url});
            changed();
        });
        picker->setWidth(keys::WIDTH);
        picker->setHeight(PICKER_H);
        picker->onLeave = [this](float x) { return focusAbove(x); };
        picker->onBeside = [this](bool toRight) { keys->enterBeside(toRight); };
        place(picker, MARGIN, KEYS_Y);
        picker->setVisibility(Visibility::GONE);
        addView(picker);
        options.emotes->load();  // for «:name» too
    }
    addView(keys);  // last: its row of extra symbols lies over everything

    // With a pointing Joy-Con L and R do nothing here.
    auto unlessPointing = [](std::function<void()> run) {
        return [run = std::move(run)]() {
            if (!brls::pointerLeads) run();
        };
    };
    auto action = [this](ControllerButton button, std::function<void()> run, bool repeat = false) {
        registerAction("", button, [run](View*) {
            run();
            return true;
        }, true, repeat);
    };
    action(BUTTON_B, [this]() {
        if (!uncovered()) goBack();
    });
    action(BUTTON_START, [this]() {
        if (!uncovered()) keys->holdSubmit(BUTTON_START);
    });
    action(BUTTON_Y, [this]() { keys->holdErase(BUTTON_Y); });
    action(BUTTON_LB, unlessPointing([this]() { buffer.step(-1), changed(); }), true);
    action(BUTTON_RB, unlessPointing([this]() { buffer.step(1), changed(); }), true);
    action(BUTTON_LT, [this]() { buffer.home(), changed(); });
    action(BUTTON_RT, [this]() { buffer.end(), changed(); });
    action(BUTTON_BACK, [this]() {
        if (options.onMove) options.onMove();
    });
    action(BUTTON_X, [this]() {
        if (brls::pointerLeads) space();
        else if (options.onSide) options.onSide();
    });

    buffer.insert(options.text, lookup());
    showEmotes(options.openEmotes);
    changed();
}

KeyboardPane::~KeyboardPane() {
    *alive = false;
    brls::Logger::info("keyboard: closed");
}

// The right stick scrolls the chat beside the keys; there is room only for a short label.
static std::vector<hint_strip::Hint> withStick(std::vector<hint_strip::Hint> hints) {
    for (auto& h : hint_strip::stickHints()) hints.push_back({h.letter, h.letter == "stick ud" ? tr("hints/scroll") : h.label});
    return hints;
}

// What the buttons do now, most needed first.
std::vector<hint_strip::Hint> KeyboardPane::buttonHints() const {
    std::string submit = tr(options.submitIcon == KeyGrid::SubmitIcon::Send     ? "keyboard/send"
                            : options.submitIcon == KeyGrid::SubmitIcon::Search ? "keyboard/search"
                                                                                : "keyboard/add");
    std::string back = tr(keys->emotesShown() ? "keyboard/to_letters" : "keyboard/close");
    // With a pointing Joy-Con the others do nothing here.
    if (brls::pointerLeads) return withStick({{"+", submit}, {"X", tr("keyboard/space")}, {"Y", tr("keyboard/backspace")}, {"B", back}});
    bool here = false;
    for (View* v = Application::getCurrentFocus(); v && !here; v = v->getParent()) here = v == this;
    if (!here) {
        std::vector<hint_strip::Hint> hints = {{"X", tr("keyboard/to_keys")}};
        if (View* focus = Application::getCurrentFocus())
            for (const auto& action : focus->getActions())  // the chat's text size
                if (action->getButton() == BUTTON_A && !action->getHintText().empty()) hints.push_back({"A", action->getHintText()});
        return withStick(hints);
    }
    return withStick({{"+", submit}, {"Y", tr("keyboard/backspace")}, {"B", back}, {"L", tr("keyboard/cursor"), "R"},
            {"X", options.sideName.empty() ? tr("keyboard/to_list") : options.sideName}, {joycon::MINUS, tr("keyboard/other_side")}});
}

EditBuffer::Lookup KeyboardPane::lookup() const {
    if (!options.emotes) return nullptr;
    return [catalog = options.emotes](const std::string& name, bool loosely) -> EditBuffer::Emote {
        const auto* emote = catalog->find(name, loosely);
        if (!emote) return {};
        return {emote->name, emote->url};
    };
}

// X of a pointing Joy-Con, whose way to the panel beside is the pointer itself.
void KeyboardPane::space() {
    haptics::pulse();  // as the key itself
    buffer.insert(" ", lookup());
    changed();
}

void KeyboardPane::changed() {
    leaveAsked = 0;
    if (shownVersion == buffer.version()) return;
    shownVersion = buffer.version();
    counter->setText(std::to_string(buffer.length()) + " / " + std::to_string(buffer.limit()));
    updatePaste();
    Application::requestFrame();
    if (options.onChange) options.onChange(buffer.text());
}

void KeyboardPane::updatePaste() {
    if (!pasteButton) return;
    pasteButton->setAlpha(canPaste() ? 1.0f : 0.4f);
    pasteButton->setFocusable(canPaste());
}

void KeyboardPane::clipboardChanged() {
    updatePaste();
    Application::requestFrame();
}

void KeyboardPane::setRewardsLit(bool lit) {
    if (rewardsButton) rewardsButton->setLit(lit);
}

bool KeyboardPane::uncovered() { return options.uncover && options.uncover(); }

void KeyboardPane::goBack() {
    if (keys->closeSymbolRow()) return;
    if (keys->emotesShown()) showEmotes(false);
    else leave(false);
}

void KeyboardPane::pressedBeside(ControllerButton button) {
    if (!brls::pointerLeads) return focusKeys();
    if ((button == BUTTON_B || button == BUTTON_START) && uncovered()) return;
    if (button == BUTTON_B) goBack();
    else if (button == BUTTON_Y) keys->holdErase(BUTTON_Y);
    else if (button == BUTTON_X) space();
    else if (button == BUTTON_START) keys->holdSubmit(BUTTON_START);
    else focusKeys();
}

void KeyboardPane::submitBy(ControllerButton button) { keys->holdSubmit(button); }

void KeyboardPane::submit(bool held) {
    buffer.finish(lookup());
    // The handler may close the keyboard, whose key is still being pressed.
    std::weak_ptr<bool> weak = alive;
    brls::sync([this, weak, held, value = buffer.text()]() {
        if (!weak.lock()) return;
        const auto& send = held ? options.onSubmitHeld : options.onSubmit;
        if (send) send(value);
    });
}

// With something typed the first press only asks for another one.
void KeyboardPane::leave(bool byTouch) {
    Time now = getCPUTimeUsec();
    if (!buffer.empty() && (!leaveAsked || now - leaveAsked > LEAVE_AGAIN)) {
        leaveAsked = now;
        // A pointing Joy-Con presses the cross with ZR or A, not with a finger.
        toast(byTouch ? tr(brls::pointerLeads ? "keyboard/leave_click_again" : "keyboard/leave_tap_again") : tr("keyboard/leave_press_again"));
        return;
    }
    std::weak_ptr<bool> weak = alive;
    brls::sync([this, weak]() {
        if (weak.lock() && options.onClose) options.onClose();
    });
}

void KeyboardPane::paste() {
    if (clipboardText().empty()) return;
    buffer.insert(clipboardText(), lookup());
    changed();
}

void KeyboardPane::completeColon(const EmoteCatalog::Emote& emote) {
    if (buffer.colonName().empty()) return;
    buffer.completeColon({emote.name, emote.url});
    changed();
}

bool KeyboardPane::canPaste() const { return pasteButton && !clipboardText().empty(); }

bool KeyboardPane::focusAbove(float x) {
    if (canPaste() && x >= pasteButton->getX() - PASTE_W) {
        Application::giveFocus(pasteButton);
        return true;
    }
    return focusTop(x);
}

// In the header: the cross after the title or the rewards, the nearer one.
bool KeyboardPane::focusTop(float x) {
    View* to = cancel->getVisibility() == Visibility::VISIBLE ? cancel : nullptr;
    auto away = [x](View* v) { return std::fabs(v->getX() + v->getWidth() / 2 - x); };
    if (rewardsButton && (!to || away(rewardsButton) < away(to))) to = rewardsButton;
    if (to) Application::giveFocus(to);
    return to != nullptr;
}

void KeyboardPane::focusBelow(float x) {
    if (keys->emotesShown() && x < keys->getX() + keys::EMOTE_KEYS_X) picker->enter(true, x);
    else keys->enter(true, x);
}

void KeyboardPane::setMirrored(bool on) {
    mirrored = on;
    constexpr float STEP = HeaderButton::SIZE + HEADER_GAP;
    const float closeAt = HEADER_GAP, moveAt = closeAt + STEP, rewardsAt = moveAt + STEP;
    const float counterAt = (rewardsButton ? rewardsAt : moveAt) + HeaderButton::SIZE + 20;
    auto put = [on](View* view, float fromEdge) {
        view->setPositionLeft(on ? fromEdge : View::AUTO);
        view->setPositionRight(on ? View::AUTO : fromEdge);
    };
    put(closeButton, closeAt);
    put(moveButton, moveAt);
    if (rewardsButton) put(rewardsButton, rewardsAt);
    put(counter, counterAt);
    titleRow->setPositionLeft(on ? View::AUTO : MARGIN);
    titleRow->setPositionRight(on ? MARGIN : View::AUTO);
    titleRow->setJustifyContent(on ? JustifyContent::FLEX_END : JustifyContent::FLEX_START);
}

void KeyboardPane::setTitle(const std::string& text, const std::string& hint, std::function<void()> giveUp) {
    title->setText(text);
    onCancel = std::move(giveUp);
    if (!onCancel && Application::getCurrentFocus() == cancel) focusKeys();
    cancel->setVisibility(onCancel ? Visibility::VISIBLE : Visibility::GONE);
    field->setHint(hint);
    Application::requestFrame();
}

void KeyboardPane::setMaxLength(size_t length) {
    if (length == buffer.limit()) return;
    buffer.setLimit(length);
    setText(text());  // what is over the new limit goes
}

void KeyboardPane::setText(const std::string& text) {
    buffer.clear();
    buffer.insert(text, lookup());
    changed();
}

void KeyboardPane::showEmotes(bool on) {
    on = on && picker;
    if (picker) picker->setVisibility(on ? Visibility::VISIBLE : Visibility::GONE);
    if (on) picker->open();
    else if (picker) picker->close();
    keys->showEmotes(on);
    // Not while it is being built: the owner gives the focus then.
    if (getParent()) Application::giveFocus(getDefaultFocus());
}

void KeyboardPane::focusKeys() { Application::giveFocus(getDefaultFocus()); }

View* KeyboardPane::getDefaultFocus() { return keys->emotesShown() ? static_cast<View*>(picker) : keys; }

}  // namespace twns
