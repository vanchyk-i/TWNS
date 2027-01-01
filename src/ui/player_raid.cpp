// The streamer raids another channel. As on Twitch's site the player goes there by
// itself, and «Лишитися» declines it. The rest of the player is in player_activity.cpp.
#include "core/i18n.hpp"
#include "player/mpv_player.hpp"
#include "ui/chat_view.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/navigation.hpp"
#include "ui/player_activity.hpp"
#include "ui/player_widgets.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>

namespace twns {

using namespace brls;

namespace {
// Twitch repeats a raid's state about every second, and the longest raid gathers for 90 s.
constexpr Time RAID_SILENT = 100000000;
constexpr float BANNER_EDGE = 14;     // to the panel under it and to the picture's sides
constexpr float BANNER_WIDE = 560;
constexpr float BANNER_NARROW = 440;  // with less room the button goes under the text
}  // namespace

/// «Рейд на канал X», what will happen, and the button to stay.
class RaidBanner : public Box {
public:
    /// `beside`: X and B go to the open keyboard; false when there is none.
    RaidBanner(const twitch::Raid& raid, std::function<void()> stay, std::function<bool(ControllerButton)> beside) : Box(Axis::ROW) {
        setPositionType(PositionType::ABSOLUTE);
        setAlignItems(AlignItems::CENTER);
        setBackgroundColor(theme::sheet());
        setCornerRadius(12);
        setPadding(12, 16, 12, 16);
        picture = new RemoteImage(52, 52, 26);
        picture->setPlaceholder(raid.name);
        picture->load(raid.image);
        picture->setShrink(0);
        picture->setMarginRight(14);
        addView(picture);
        texts = vbox();
        texts->setShrink(1);
        texts->addView(makeLabel(tr("player/raid_to", raid.name), 20, theme::text()));
        auto* what = makeLabel(tr("player/raid_auto"), 17, theme::muted());
        what->setMarginTop(4);
        texts->addView(what);
        addView(texts);
        button = new PillButton(tr("player/raid_stay"));
        button->setShrink(0);
        button->onClick(std::move(stay));
        addView(button);
        for (auto key : {BUTTON_X, BUTTON_B})
            button->registerAction("", key, [beside, key](View*) { return beside(key); }, true);
    }
    View* stayButton() const { return button; }

    /// In the picture's part from `left` to `right`, `bottom` above the screen's lower edge.
    void place(float left, float right, float bottom) {
        const float room = std::max(0.0f, right - left - 2 * BANNER_EDGE), width = std::min(BANNER_WIDE, room);
        if (const bool narrow = room < BANNER_NARROW; narrow != column || !placed) {
            column = narrow;
            setAxis(narrow ? Axis::COLUMN : Axis::ROW);
            setAlignItems(narrow ? AlignItems::STRETCH : AlignItems::CENTER);
            setPadding(12, narrow ? 10 : 16, 12, narrow ? 10 : 16);
            picture->setVisibility(narrow ? Visibility::GONE : Visibility::VISIBLE);
            texts->setGrow(narrow ? 0 : 1);
            button->setJustifyContent(JustifyContent::CENTER);
            button->setMargins(narrow ? 10 : 0, 0, 0, narrow ? 0 : 14);
        }
        const Rect wanted(std::round((left + right - width) / 2), bottom, width, 0);
        if (placed && wanted.origin.x == at.origin.x && wanted.origin.y == at.origin.y && wanted.size.width == at.size.width) return;
        placed = true;
        at = wanted;
        setWidth(width);
        setPositionLeft(at.origin.x);
        setPositionBottom(bottom);
    }

private:
    RemoteImage* picture;
    Box* texts;
    PillButton* button;
    Rect at;
    bool column = false, placed = false;
};

/// Twitch told about the raid (many times for one raid).
void PlayerActivity::raidTold(const twitch::Raid& told) {
    if (leaving || told.id == raidDeclined) return;
    if (told.step == twitch::Raid::Step::Cancelled) {
        if (raid && raid->id == told.id) {
            brls::Logger::info("raid: cancelled by the streamer");
            raid.reset();
            raidStarted = streamOver = false;
        }
        return updateRaid();
    }
    if (!raid || raid->id != told.id) {
        brls::Logger::info("raid: to {}", told.login);
        raidStarted = streamOver = false;
    }
    raid = told;
    raidSeenAt = getCPUTimeUsec();
    raidStarted |= told.step == twitch::Raid::Step::Start;
    updateRaid();
}

/// There is a raid to follow when the stream ends.
bool PlayerActivity::raidExpected() const {
    return raid && !leaving && (raidStarted || getCPUTimeUsec() - raidSeenAt < RAID_SILENT);
}

// Down from play. Beside the keyboard the banner is for a finger and the pointer.
void PlayerActivity::routeRaidBanner(bool shown) {
    View* button = shown ? raidBanner->stayButton() : nullptr;
    const bool channel = channelName->isFocusable();
    playButton->setCustomNavigationRoute(FocusDirection::DOWN, button ? button : channel ? channelName : nullptr);
    if (channel) channelName->setCustomNavigationRoute(FocusDirection::UP, button ? button : playButton);
    if (!button) return;
    // Without the keyboard X and B are the player's own, and the strip of hints tells them.
    for (auto key : {BUTTON_X, BUTTON_B}) button->setActionAvailable(key, keyboard != nullptr);
    button->setCustomNavigationRoute(FocusDirection::UP, keyboard ? nullptr : playButton);
    button->setCustomNavigationRoute(FocusDirection::DOWN, keyboard || !channel ? nullptr : channelName);
}

/// Shows or hides the banner, and goes to the other channel once the raid has started. A
/// viewer of the rewound stream, or with a window over the player, is left alone meanwhile.
void PlayerActivity::updateRaid() {
    if (leaving) return;
    const Time now = getCPUTimeUsec();
    if (raid && !raidExpected()) {
        brls::Logger::info("raid: nothing heard of it any more");
        raid.reset();
        raidStarted = streamOver = false;
    }
    // Started long ago (the viewer was rewound, or a window lay over the player): only the end
    // of this stream still leads there.
    const bool wanted = raid && !rewinding && (streamOver || now - raidSeenAt < RAID_SILENT);
    if (raidBanner && (!wanted || raidShown != raid->id)) {
        if (View* focus = Application::getCurrentFocus(); focus && focus->getParent() == raidBanner) {
            if (keyboard) keyboard->focusKeys();
            else Application::giveFocus(video->getChildren()[0]);
        }
        routeRaidBanner(false);
        root->removeView(raidBanner);
        raidBanner = nullptr;
        if (keyboard) layoutKeyboard();
    }
    if (!wanted) return;
    if (raidStarted && Application::getActivitiesStack().back() == this) return followRaid();
    if (!raidBanner) {
        hideShare();
        raidShown = raid->id;
        raidBanner = new RaidBanner(*raid, [this, weak = std::weak_ptr<bool>(alive)]() {
            brls::sync([this, weak]() {
                if (weak.lock()) declineRaid();
            });
        }, [this](ControllerButton key) {
            if (keyboard) keyboard->pressedBeside(key);
            return keyboard != nullptr;
        });
        root->addView(raidBanner, root->getChildren().size() - 2);  // under the gains and the menu
        if (keyboard) layoutKeyboard();
    }
    placeRaidBanner();
    routeRaidBanner(true);
}

void PlayerActivity::placeRaidBanner() {
    if (!raidBanner) return;
    float left = video->getMarginLeft(), right = 1280 - video->getMarginRight(), bottom = BANNER_EDGE;
    if (keyboard) {  // over the small picture beside the keys, or in its own place without it
        left = keyboardOnLeft() ? KeyboardPane::WIDTH : 0;
        right = left + KeyboardPane::SIDE_WIDTH;
        bottom += 720 - sideTop();
    } else {
        if (overlay->getVisibility() == Visibility::VISIBLE) bottom += std::round(overlay->getHeight() * controlsShown);
        // Beside a chat over the video, whatever its height.
        if (!besideMode && chatPanel->getVisibility() == Visibility::VISIBLE) {
            if (chatLeft) left = std::max(left, chatPanel->getWidth());
            else right = std::min(right, 1280 - chatPanel->getWidth());
        }
    }
    raidBanner->place(left, right, bottom);
}

void PlayerActivity::declineRaid() {
    if (!raid) return;
    brls::Logger::info("raid: declined");
    raidDeclined = raid->id;
    raid.reset();
    raidStarted = streamOver = false;
    updateRaid();
}

void PlayerActivity::followRaid() {
    brls::Logger::info("raid: going to {}", raid->login);
    leaving = true;
    twitch::Stream stream;
    stream.userLogin = raid->login;
    stream.userName = raid->name;
    stream.profileImageUrl = raid->image;
    stream.title = raid->title;
    stream.gameName = raid->category;
    stream.viewers = raid->viewers;
    // Later, for this may run in the player's own timer; and the new player opens once this one
    // is gone, for both use the same mpv.
    brls::sync([this, weak = std::weak_ptr<bool>(alive), stream]() {
        if (!weak.lock()) return;
        if (Application::getActivitiesStack().back() != this) {  // a window has opened: after it
            leaving = false;
            return;
        }
        Application::popActivity(TransitionAnimation::NONE, [stream]() { brls::sync([stream]() { nav::playLive(stream); }); });
    });
}

}  // namespace twns
