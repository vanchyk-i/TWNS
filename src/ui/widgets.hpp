#pragma once

#include "twitch/types.hpp"
#include "ui/image_loader.hpp"
#include "ui/theme.hpp"

#include <borealis.hpp>

#include <functional>
#include <list>
#include <string>
#include <vector>

namespace twns {

/// Font size after the "interface font size" settings: sizes of 18 and up are
/// main text, smaller ones are captions and descriptions.
float scaledFont(float size);
brls::Label* makeLabel(const std::string& text, float size, NVGcolor color, bool singleLine = true);
/// Small label on a coloured plate; icon (resources/icons/<icon>.png) goes before the text.
brls::Box* makeBadge(const std::string& text, NVGcolor background, float size = 12, const std::string& icon = "");
brls::Box* hbox();
brls::Box* vbox();

/// Rounded, focusable button with a label (and optional icon).
// Card widths: three cards across a page next to the side menu, four across a
// full-width screen (channel, category).
constexpr float PAGE_CARD = 306;
constexpr float WIDE_CARD = 288;

class PillButton : public brls::Box {
public:
    PillButton(const std::string& text, bool primary = false, const std::string& icon = "");
    void setText(const std::string& text);
    void setPrimary(bool primary);
    void setTextColor(NVGcolor color) { label->setTextColor(color); }
    void onClick(std::function<void()> cb);
    /// Bigger padding, text and icon (player controls).
    /// Changes the icon (resources/icons/<name>.png) if the button has one.
    void setIcon(const std::string& icon);

private:
    brls::Label* label;
    brls::Image* iconView = nullptr;
    bool primary = false;
};

/// The label of a button that «+» presses too, and of one that B does.
std::string plusLabel(const std::string& label);
std::string backLabel(const std::string& label);

/// Confirmation alert (Apple-style): a dimmed screen with a centred card holding a
/// title, an optional short message and the buttons «Скасувати» / the action side by
/// side. The focus starts on the action; «+» does the action too, B or
/// «Скасувати» closes it, and both buttons show that. A destructive action is red.
class Alert : public brls::Box {
public:
    Alert(const std::string& title, const std::string& message = "", float width = 520);
    /// The action button (closes the alert, then runs `cb`).
    void addAction(const std::string& label, std::function<void()> cb, bool destructive = false);
    /// A ready-made action view (e.g. a hold-to-confirm button) next to «Скасувати»; it looks
    /// after «+» itself.
    void addActionView(brls::View* view);
    /// A view between the message and the buttons.
    void addContent(brls::View* view);
    void setCancelText(const std::string& text);
    /// The focus starts on «Скасувати»: for what cannot be brought back.
    void focusCancel() { focus = nullptr; }
    /// A finished wait: the content between the title and the buttons gives way to a message.
    void showResult(const std::string& title, const std::string& message);
    void open();
    void close();
    /// Runs when «Скасувати» or B closed it.
    std::function<void()> onCancel;
    bool isTranslucent() override { return true; }

private:
    void dismiss();
    bool closed = false;  // two buttons at once close it once
    float buttonWidth;
    brls::Label* head;
    brls::Box* card;
    brls::Box* buttons;
    brls::View* focus = nullptr;
    PillButton* cancel;
};

/// Square/round picture that downloads itself, once it is on the screen or near it.
class RemoteImage : public brls::Image {
public:
    RemoteImage(float width, float height, float radius);
    ~RemoteImage() override;
    void load(const std::string& url);
    void setPlaceholder(const std::string& name);  // initials on a colour
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

private:
    AliveToken alive = makeAlive();
    std::string wanted;  // not asked for yet
    std::string shown;   // asked for; downloaded again after letGo()
    float shownWidth;
    /// Those with a picture asked for, the longest unseen first.
    static std::list<RemoteImage*>& held();
    std::list<RemoteImage*>::iterator place;
    bool isHeld = false;
    brls::Time lastNear = 0;
    void seenNow();
    void letGo();
    static void letGoOfUnseen();
    std::string initials;
    NVGcolor placeholderColor;
};

/// A box with one action for a tap (a finger, or A let go soon) and another for holding.
class HoldableBox : public brls::Box {
public:
    explicit HoldableBox(brls::Axis axis) : Box(axis) {}
    void onTapOrHold(std::function<void()> tap, std::function<void()> hold);
    void frame(brls::FrameContext* ctx) override;

private:
    void later(const std::function<void()>& what);

    AliveToken alive = makeAlive();
    std::function<void()> tapped, held;
    brls::Time pressedAt = 0;  // A went down
};

/// What a held stream offers: its channel (not where a button for it stands beside), its tags and
/// its category to hide.
void openStreamMenu(const twitch::Stream& stream, bool withChannel = true);

class StreamCard : public HoldableBox {
public:
    explicit StreamCard(const twitch::Stream& stream, float width = PAGE_CARD);
    std::function<void(const twitch::Stream&)> onOpen;
    std::function<void(const twitch::Stream&)> onFocused;
    void onFocusGained() override;

private:
    twitch::Stream stream;
};

class CategoryCard : public brls::Box {
public:
    explicit CategoryCard(const twitch::Game& game, float width = 126);
    std::function<void(const twitch::Game&)> onOpen;

private:
    twitch::Game game;
};

/// Channel avatars in a grid: 5 across, this far apart.
constexpr float CHANNEL_GAP = 16;
float channelCardWidth();

class ChannelCard : public brls::Box {
public:
    explicit ChannelCard(const twitch::Channel& channel, float width = 150);
    const std::string& channelId() const { return channel.id; }
    std::function<void(const twitch::Channel&)> onOpen;

private:
    twitch::Channel channel;
};

class VideoCard : public brls::Box {
public:
    explicit VideoCard(const twitch::Video& video, float width = WIDE_CARD);
    std::function<void(const twitch::Video&)> onOpen;

private:
    twitch::Video video;
};

/// Title + horizontally scrolling row of cards.
class CardRow : public brls::Box {
public:
    explicit CardRow(const std::string& title);
    void add(brls::View* card);
    /// Several cards, laid out once.
    void add(const std::vector<brls::View*>& cards);
    void clear();
    void setMessage(const std::string& text);  // "Завантаження…", "Нічого немає"
    /// Called while the last card is in sight or close to it: time for the next portion.
    std::function<void()> onNearEnd;
    void frame(brls::FrameContext* ctx) override;
    /// A view on the right of the title (e.g. a sort button).
    void setAccessory(brls::View* view);
    brls::View* firstCard() const;
    brls::View* card(size_t index) const;
    size_t count() const;
    /// Coming into the row lands on its cards, not on the accessory next to the title.
    brls::View* getDefaultFocus() override;

private:
    brls::Label* title;
    brls::Label* message;
    brls::HScrollingFrame* scroller;
    brls::Box* items;
    float rowHeight = 0;
};

/// Wrapping grid built from rows (keeps controller navigation predictable).
class CardGrid : public brls::Box {
public:
    explicit CardGrid(int columns, float gap = 16);
    void add(brls::View* card);
    /// Several cards, laid out once.
    void add(const std::vector<brls::View*>& cards);
    void clear();
    /// Called while the last row is in sight or close to it: time for the next portion.
    std::function<void()> onNearEnd;
    void frame(brls::FrameContext* ctx) override;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override;
    void setMessage(const std::string& text);
    brls::View* getDefaultFocus() override;

private:
    int columns;
    float gap;
    brls::Box* currentRow = nullptr;
    int inRow = 0;
    brls::Label* message = nullptr;
};

/// Shows the borealis notification toast.
void toast(const std::string& text);

/// Round "back" button for the top-left corner of the player.
class BackButton : public brls::Box {
public:
    /// focusable=false: touch only (B already goes back on pages).
    explicit BackButton(bool focusable = true) {
        setFocusable(focusable);
        setWidth(64);
        setHeight(64);
        setHighlightCornerRadius(36);
        setHideHighlightBackground(true);
        setPositionType(brls::PositionType::ABSOLUTE);
        setPositionTop(16);
        setPositionLeft(20);
        if (focusable) addGestureRecognizer(new brls::TapGestureRecognizer(this));
    }
    /// Touch-only variant: what a tap does.
    void onTap(std::function<void()> fn) {
        addGestureRecognizer(new brls::TapGestureRecognizer(this, [fn]() { fn(); }));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style, brls::FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        float cx = x + w / 2 - 2, cy = y + h / 2, s = w * 0.18f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx + s * 0.6f, cy - s);
        nvgLineTo(vg, cx - s * 0.6f, cy);
        nvgLineTo(vg, cx + s * 0.6f, cy + s);
        nvgStrokeColor(vg, a(nvgRGB(255, 255, 255)));
        nvgStrokeWidth(vg, 4);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStroke(vg);
    }
};

/// Round 64 px button with an icon, in the style of BackButton (player top bar).
class RoundIconButton : public brls::Box {
public:
    explicit RoundIconButton(const std::string& icon, float size = 64, float iconSize = 28) {
        setFocusable(true);
        setWidth(size);
        setHeight(size);
        setHighlightCornerRadius(size / 2 + 4);
        setHideHighlightBackground(true);
        setJustifyContent(brls::JustifyContent::CENTER);
        setAlignItems(brls::AlignItems::CENTER);
        img = new brls::Image();
        img->setImageFromRes("icons/" + icon + ".png");
        img->setWidth(iconSize);
        img->setHeight(iconSize);
        addView(img);
        addGestureRecognizer(new brls::TapGestureRecognizer(this));
    }
    void setIcon(const std::string& icon) { img->setImageFromRes("icons/" + icon + ".png"); }
    /// Moves the picture down (px) when its icon is not centred in its own image.
    void nudgeIcon(float dy) { img->setTranslationY(dy); }
    void onClick(std::function<void()> cb) {
        registerClickAction([cb](brls::View*) {
            cb();
            return true;
        });
    }
    /// Two actions: `tap`, and `held` when a finger, ZR or A rests on it for half a second. A then
    /// acts when it is let go.
    void onClickOrHold(std::function<void()> tap, std::function<void()> held);
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style style, brls::FrameContext* ctx) override {
        if (pressedAt) waitForHold();
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(lit ? theme::ready() : nvgRGBA(0, 0, 0, 140)));
        nvgFill(vg);
        brls::Box::draw(vg, x, y, w, h, style, ctx);
    }
    /// Green: something to take (the bonus chest).
    void setLit(bool on) {
        if (lit == on) return;
        lit = on;
        brls::Application::requestFrame();
    }

protected:
    brls::Image* img;
    bool lit = false;

private:
    void waitForHold();
    std::function<void()> tapped, held;
    brls::Time pressedAt = 0;  // A is down on a button with two actions
};

/// Touch-only «back» of a header, beside a CloseCross: the right half of the same cross.
class BackArrow : public brls::Box {
public:
    explicit BackArrow(std::function<void()> fn) {
        setWidth(64);
        setHeight(64);
        setHighlightCornerRadius(10);
        addGestureRecognizer(new brls::TapGestureRecognizer(this, [fn]() { fn(); }));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style, brls::FrameContext*) override {
        constexpr float S = 10;
        float cx = x + w / 2, cy = y + h / 2;
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx + S / 2, cy - S);
        nvgLineTo(vg, cx - S / 2, cy);
        nvgLineTo(vg, cx + S / 2, cy + S);
        nvgStrokeWidth(vg, 3);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStrokeColor(vg, a(theme::text()));
        nvgStroke(vg);
    }
};

/// Touch-only cross (64 px zone): the player's settings close with it, the main
/// screen quits with it (B already does both with buttons).
class CloseCross : public brls::Box {
public:
    /// round: a dark disc behind the cross, like the player's round touch buttons.
    explicit CloseCross(std::function<void()> fn, bool round = false) : round(round) {
        setWidth(64);
        setHeight(64);
        setHighlightCornerRadius(round ? 36 : 10);
        addGestureRecognizer(new brls::TapGestureRecognizer(this, [fn]() { fn(); }));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style, brls::FrameContext*) override {
        float cx = x + w / 2, cy = y + h / 2, s = 10;
        if (round) {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, w / 2);
            nvgFillColor(vg, a(theme::disc()));
            nvgFill(vg);
        }
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx - s, cy - s);
        nvgLineTo(vg, cx + s, cy + s);
        nvgMoveTo(vg, cx + s, cy - s);
        nvgLineTo(vg, cx - s, cy + s);
        nvgStrokeWidth(vg, 3);
        nvgLineCap(vg, NVG_ROUND);
        nvgStrokeColor(vg, a(round ? theme::focus() : theme::text()));
        nvgStroke(vg);
    }

    void setRound(bool on) { round = on; }

private:
    bool round;
};

}  // namespace twns
