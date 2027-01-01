#include "ui/player_activity.hpp"

#include "core/app_place.hpp"
#include "core/dock.hpp"
#include "core/http.hpp"
#include "core/i18n.hpp"
#include "core/opening_trace.hpp"
#include "core/settings.hpp"
#include "core/sysstats.hpp"
#include "core/watch_stats.hpp"
#include "player/low_latency.hpp"
#include "player/mpv_player.hpp"
#include "player/video_blur.hpp"
#include "twitch/auth.hpp"
#include "twitch/demo.hpp"
#include "twitch/helix.hpp"
#include "twitch/points.hpp"
#include "twitch/social.hpp"
#include "ui/chat_view.hpp"
#include "ui/emotes.hpp"
#include "ui/fetch.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/main_activity.hpp"
#include "ui/motion_cursor.hpp"
#include "ui/navigation.hpp"
#include "ui/player_speed.hpp"
#include "ui/player_widgets.hpp"
#include "ui/rewards_view.hpp"
#include "ui/settings_items.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <yoga/Yoga.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <set>

namespace twns {

using namespace brls;
using namespace player_ui;
namespace si = settings_items;

namespace {
constexpr int OVERLAY_TIMEOUT_MS = 5000;
constexpr float POINTER_RESTS = OVERLAY_TIMEOUT_MS / 1000.0f;  // s
constexpr float TOP_BUTTONS_END = 90;  // the round buttons at the top reach this far down
constexpr float CHAT_BLUR_FULL = 14.4f;  // the blur under the chat at 100 %, its sigma in points
constexpr float SETTINGS_PANEL_W = 420;  // the settings and rewards panel on the right
// Beside the narrowest chat (20 %) the picture is 1024x576, which leaves this much
// for the panel under it.
constexpr float INFO_PANEL_H = 144;
constexpr float INFO_PANEL_TOP = 6, INFO_PANEL_BOTTOM = 14;  // the latter without the strip of hints
constexpr float AVATAR = 84, AVATAR_WITH_SEEK = 56;
constexpr float TITLE_GAP = 4;
constexpr int CONNECTION_TRIES = 20;  // s to wait for the network after a sleep
}  // namespace

PlayerActivity::PlayerActivity(PlayRequest r) : request(std::move(r)) {
    MpvPlayer::instance().setVolume(si::volumeDefault());  // each viewing starts at the default volume
    dockSub = dock::changed().subscribe([this]() { dockChanged(); });
    static int opened = 0;
    std::string step = "player opened (" + std::to_string(++opened) + ")";
    sysstats::logMemory(step);
    brls::Logger::info("{} by {}", step, Application::getLastPress());
}

PlayerActivity::~PlayerActivity() {
    // Leaving froze the picture for 0.4 to 0.75 s; the log tells which part it is.
    const Time from = getCPUTimeUsec();
    std::string parts;
    auto passed = [&parts, last = from](const char* part) mutable {
        const Time now = getCPUTimeUsec();
        parts += fmt::format("{}{} {:.0f}", parts.empty() ? "" : ", ", part, (now - last) / 1000.0);
        last = now;
    };
    *alive = false;
    dock::changed().unsubscribe(dockSub);
    watch_stats::add(request.live ? request.login : "", watchedSeconds);
    sysstats::setPanelShown(false);
    PlayCenter::fetching = false;
    PlayCenter::onToggle = nullptr;
    PlayCenter::onHiddenTap = nullptr;
    PlayCenter::onPointed = nullptr;
    timer.stop();
    backTimer.stop();
    if (messageMenu->getVisibility() == Visibility::VISIBLE) Application::firstForButtons = nullptr;
    Application::getGlobalFocusChangeEvent()->unsubscribe(focusSub);
    twitch::ChatClient::stopLater(chat);  // never blocks the screen
    passed("chat connection");
    MpvPlayer::instance().onStateChanged = nullptr;
    MpvPlayer::instance().onBackAfterLong = nullptr;
    MpvPlayer::instance().setTuning(false);  // the settings may still be open: no pink noise outside the player
    MpvPlayer::instance().stop();
    passed("video");
    Application::getPlatform()->disableScreenDimming(false, "Video playback", "TWNS");
    brls::rightStickNavigation = true;
    // The chat's pictures go with the player (nothing draws them now); mpv
    // lets go of the stream in its own thread, so memory is logged 3 s later.
    emotes::releaseTextures();
    ChatLine::held = nullptr;  // its line is freed later, with the chat
    passed("pictures");
    video_blur::release();
    low_latency::leave();
    passed("live pieces");
    // The views go after this, and then the screen under the player is drawn.
    brls::sync([parts, from, left = getCPUTimeUsec()]() {
        const Time now = getCPUTimeUsec();
        brls::Logger::info("player: closed in {:.0f} ms ({}, views {:.0f})", (now - from) / 1000.0, parts, (now - left) / 1000.0);
    });
    brls::delay(3000, []() { sysstats::logMemory("3 s after the player closed"); });
}

void PlayerActivity::updateStickMode() {
    root->setFocusByPlace(!keyboard);  // the keyboard moves the focus itself
    if (keyboard) {
        // The left stick moves between the keys. The right one scrolls the chat or the replies
        // beside them and, to the sides, moves the cursor in the text, whatever has the focus;
        // with the rewards open it is theirs.
        const bool beside = !settingsList;
        chatPanel->stickScrolling = beside;
        if (threadPanel) threadPanel->stickScrolling = beside;
        keyboard->stickMovesCursor = beside;
        brls::rightStickNavigation = false;
        return;
    }
    // With the chat on screen the right stick scrolls it; otherwise (and in the
    // settings panel) it moves the focus like the left stick.
    bool chatShown = chatPanel && chatPanel->getVisibility() == Visibility::VISIBLE;
    bool scrollChat = chatShown && !settingsList;
    if (chatPanel) chatPanel->stickScrolling = scrollChat;
    brls::rightStickNavigation = !scrollChat;
}

View* PlayerActivity::createContentView() {
    if (MpvPlayer::instance().muted()) MpvPlayer::instance().setMuted(false);  // muting was for the video before
    PlayCenter::reloadPhase = 0;  // a reload left unfinished in the previous player
    root = new Box(Axis::ROW);
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);

    video = new VideoView();
    video->setGrow(1);
    video->setAxis(Axis::COLUMN);
    video->setJustifyContent(JustifyContent::CENTER);
    video->setAlignItems(AlignItems::CENTER);
    root->addView(video);

    auto* catcher = new Catcher();
    catcher->setHideClickAnimation(true);
    catcher->setHideHighlight(true);
    video->addView(catcher);

    addPicture();
    addTopButtons();
    addInfoPanel();

    // The arrows go from button to button by their places on the screen (every
    // button of the top row in turn). The routes here only join the rows through play.
    root->setFocusByPlace(true);
    rewindButton->setFocusable(true);  // a route needs that; hidden again below
    for (View* top : {static_cast<View*>(backButton), static_cast<View*>(rewardsButton), static_cast<View*>(statsButton), static_cast<View*>(rewindButton), static_cast<View*>(speedButton),
                      static_cast<View*>(reloadButton), static_cast<View*>(muteButton), static_cast<View*>(chatButton),
                      static_cast<View*>(settingsButton)})
        top->setCustomNavigationRoute(FocusDirection::DOWN, playButton);
    rewindButton->setFocusable(false);
    showSpeedButton(isRecording());
    playButton->setCustomNavigationRoute(FocusDirection::UP, chatButton);
    playButton->setCustomNavigationRoute(FocusDirection::LEFT, leftOfPlay());
    playButton->setCustomNavigationRoute(FocusDirection::RIGHT, settingsButton);
    if (channelName->isFocusable()) {
        playButton->setCustomNavigationRoute(FocusDirection::DOWN, channelName);
        channelName->setCustomNavigationRoute(FocusDirection::UP, playButton);
    }

    showSkipButtons(false);

    // Held, it does what Y does; a recording's chat has nowhere to write.
    chatButton->onClickOrHold([this]() { chatAction(key::CHAT_PANEL_BUTTON); },
                              [this]() { request.live && !rewinding ? write({}) : chatAction(key::CHAT_PANEL_BUTTON); });
    settingsButton->onClick([this]() { openSettings(); });

    // With the settings open the controller goes only between the panel and Play:
    // left from the panel to Play, right from Play back to the panel.
    for (auto button : {BUTTON_NAV_UP, BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT}) {
        playButton->registerAction("", button, [this, button](View* v) {
            if (!settingsList) return false;
            View* to = button == BUTTON_NAV_RIGHT ? settingsList->getDefaultFocus() : nullptr;
            if (to) Application::giveFocus(to);
            else v->shakeHighlight(button == BUTTON_NAV_UP ? FocusDirection::UP : button == BUTTON_NAV_DOWN ? FocusDirection::DOWN : FocusDirection::LEFT);
            return true;
        }, true, true);
    }

    addChatViews();
    panelFade = new PanelFade();
    panelFade->setPositionType(PositionType::ABSOLUTE);
    panelFade->setHeight(PANEL_FADE);
    panelFade->setVisibility(Visibility::GONE);
    root->addView(panelFade);
    // The buttons lie above the chat (drawn and touched first): a chat placed in a
    // corner must not cover them. They follow the video's edges (see applyLayout).
    root->addView(backButton);
    root->addView(rewardsButton);
    root->addView(statsButton);
    root->addView(topRight);
    addPanels();
    registerButtons(catcher);

    focusSub = Application::getGlobalFocusChangeEvent()->subscribe([this](View*) {
        if (overlayVisible) bumpOverlayTimer();
        if (keyboard) updateStickMode();
    });

    timer.setCallback([this]() { tick(); });
    timer.start(500);
    return root;
}

// What lies over the picture: the area that takes the finger, the round button, captions.
void PlayerActivity::addPicture() {
    // Touching the picture pauses / resumes (buttons on top still get their own taps).
    auto* tapArea = new PictureArea();
    tapArea->setPositionType(PositionType::ABSOLUTE);
    tapArea->setPositionTop(0);
    tapArea->setPositionLeft(0);
    tapArea->setPositionRight(0);
    tapArea->setPositionBottom(0);
    tapArea->addGestureRecognizer(new TapGestureRecognizer(tapArea, [this]() {
        if (settingsList) return;
        // Touching the picture shows or hides the controls; the round button pauses.
        pointerSentAway = overlayVisible && brls::pointerLeads;
        if (overlayVisible) hideOverlay();
        else showOverlay(false);
    }));
    // A recording: a finger moved left / right over the picture seeks, slower than the
    // seek bar (the whole width ≈ 2.5 min); the place shows while moving, the video
    // jumps when the finger lets go.
    tapArea->addGestureRecognizer(new PanGestureRecognizer(
        [this](PanGestureStatus st, Sound*) {
            auto& p = MpvPlayer::instance();
            if (settingsList || (request.live && !rewinding) || p.duration() <= 0) return;
            if (st.state == GestureState::FAILED || st.state == GestureState::INTERRUPTED) {
                swipeHint->setVisibility(Visibility::GONE);
                return;
            }
            if (st.state == GestureState::START) swipeFrom = p.position();
            swipeTipUntil = 0;  // known now
            // Dead zone ±5 mm (~40 px): a small slip of the finger does not seek.
            const float DEAD = 40;
            float dx = st.position.x - st.startPosition.x;
            if (std::fabs(dx) < DEAD) {
                swipeHint->setVisibility(Visibility::GONE);
                return;
            }
            dx -= dx > 0 ? DEAD : -DEAD;
            float width = std::max(1.0f, video->getWidth());
            double to = std::clamp(swipeFrom + dx / width * 150.0, 0.0, std::max(0.0, p.duration() - 1));
            double by = to - swipeFrom;
            swipeLabel->setText(twitch::formatSeconds(to) + "   " + (by < 0 ? "−" : "+") + twitch::formatSeconds(std::fabs(by)));
            swipeHint->setVisibility(st.state == GestureState::END ? Visibility::GONE : Visibility::VISIBLE);
            if (st.state == GestureState::END) {
                p.seekTo(to);
                if (overlayVisible) bumpOverlayTimer();
            }
        },
        PanAxis::HORIZONTAL));
    tapArea->setHideClickAnimation(true);  // no white flash over the picture
    tapArea->setHideHighlight(true);
    video->addView(tapArea);
    swipeHint = new Box(Axis::ROW);
    swipeHint->setPositionType(PositionType::ABSOLUTE);
    swipeHint->setPositionTop(110);
    swipeHint->setPadding(10, 20, 10, 20);
    swipeHint->setCornerRadius(12);
    swipeHint->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    swipeLabel = makeLabel(" ", 26, theme::mediaText());
    swipeHint->addView(swipeLabel);
    swipeHint->setVisibility(Visibility::GONE);
    video->addView(swipeHint);

    // Play / pause in the middle; with a recording, «−20 s» and «+10 s» beside it.
    auto* centerRow = new PassThroughBox(Axis::ROW);
    centerRow->setAlignItems(AlignItems::CENTER);
    auto skip = [this](double by) {
        auto& p = MpvPlayer::instance();
        if (p.duration() > 0) p.seekTo(std::clamp(p.position() + by, 0.0, std::max(0.0, p.duration() - 1)));
        bumpOverlayTimer();
    };
    skipBack = new SkipButton(-10, [skip]() { skip(-10); });
    skipForward = new SkipButton(20, [skip]() { skip(20); });
    playButton = new PlayCenter();
    playButton->setMargins(0, 36, 0, 36);
    centerRow->addView(skipBack);
    centerRow->addView(playButton);
    centerRow->addView(skipForward);
    video->addView(centerRow);

    // Under the round button (its spinner): what is going on, errors.
    status = makeLabel(tr("player/loading"), 20, theme::mediaText(), false);
    status->setHorizontalAlign(HorizontalAlign::CENTER);
    status->setMarginTop(18);
    video->addView(status);

    statsPanel = new StatsPanel();
    statsPanel->setVisibility(Visibility::GONE);
    video->addView(statsPanel);
}

// The round buttons above the picture (put on the screen later, over the chat).
void PlayerActivity::addTopButtons() {
    lateNotice = new LateNotice();  // with them: the shadow above the info panel would dim it
    root->addView(lateNotice);
    swipeTip = new SwipeTip();
    root->addView(swipeTip);
    auto* back = new BackButton();  // B leaves the player too; the arrows reach it as the others
    back->registerClickAction([this](View*) {
        exitPlayer();
        return true;
    });
    backButton = back;
    // The channel's rewards, also from the top row, right of the back arrow.
    rewardsButton = new RoundIconButton("rewards", 64, 41);  // fills 83 %: 34 px like the others
    rewardsButton->setPositionType(PositionType::ABSOLUTE);
    rewardsButton->setPositionTop(16);
    rewardsButton->setPositionLeft(20 + 64 + 12);
    rewardsButton->onClick([this]() { openRewards(); });

    // The statistics on the picture, on and off.
    statsButton = new StatsButton([this]() { return statsShown(); });
    statsButton->setPositionType(PositionType::ABSOLUTE);
    statsButton->setPositionTop(16);
    statsButton->registerClickAction([this](View*) {
        Settings::instance().set<bool>(key::PLAYBACK_STATS, !statsShown());
        updateStatsPanel();
        bumpOverlayTimer();
        return true;
    });

    // Top right: chat and settings (like the back arrow on the left).
    topRight = new PassThroughBox(Axis::ROW);  // round buttons: between them is the picture
    topRight->setPositionType(PositionType::ABSOLUTE);
    topRight->setPositionTop(16);  // same row as the 64 px back button
    topRight->setPositionRight(20);
    // Icons about 5 mm on a handheld screen (~40 px drawn): the gear fills 42/48 of
    // its picture, the chat bubble 36/48, so their sizes differ to look the same.
    // The icons fill their pictures differently, so each picture is sized for
    // the same visible size, 34 px (the gear: 37 px picture, it fills 92 %).
    chatButton = new RoundIconButton("chat", 64, 45);       // fills 75 %
    settingsButton = new RoundIconButton("settings", 64, 37);
    settingsButton->setMarginLeft(12);
    // Rewind (live only, when the streamer keeps recordings): left of the chat button.
    rewindButton = new RoundIconButton("rewind", 64, 42);  // fills 81 % of the width
    rewindButton->setMarginRight(12);
    rewindButton->setVisibility(Visibility::GONE);
    rewindButton->setFocusable(false);  // hidden views must not take the focus
    rewindButton->onClick([this]() { startRewind(); });
    // Open the stream again; TWNS's sound on / off (only that).
    auto* reload = new ReloadButton();
    reload->setMarginRight(12);
    reload->registerClickAction([this](View*) {
        reloadStream();
        bumpOverlayTimer();
        return true;
    });
    reloadButton = reload;
    muteButton = new RoundIconButton(MpvPlayer::instance().muted() ? "volume_off" : "volume_on", 64, 45);  // fills 75 %
    muteButton->nudgeIcon(3);  // the speaker sits 3/48 above its picture's middle
    muteButton->setMarginRight(12);
    muteButton->registerClickAction([this](View*) {
        auto& p = MpvPlayer::instance();
        p.setMuted(!p.muted());
        muteButton->setIcon(p.muted() ? "volume_off" : "volume_on");
        bumpOverlayTimer();
        return true;
    });
    speedButton = new SpeedButton([this]() { openSpeed(); });
    speedButton->setMarginRight(12);
    setRecordingSpeed(1);
    topRight->addView(rewindButton);
    topRight->addView(speedButton);
    topRight->addView(reload);
    topRight->addView(muteButton);
    topRight->addView(chatButton);
    topRight->addView(settingsButton);
}

void PlayerActivity::addInfoPanel() {
    // Bottom panel: avatar, channel line, title, and the seek bar of a recording. One height
    // everywhere (INFO_PANEL_H); only much bigger text makes it taller.
    auto* panel = new InfoPanel();
    std::weak_ptr<bool> weakPanel = alive;
    // Called in the middle of the layout pass: the changes wait for its end.
    panel->onLaidOut = [this, weakPanel]() {
        brls::sync([this, weakPanel]() {
            if (auto a = weakPanel.lock(); a && *a) updateChatBottom();
        });
    };
    overlay = panel;
    overlay->setPositionType(PositionType::ABSOLUTE);
    overlay->setPositionLeft(0);
    overlay->setPositionRight(0);
    overlay->setPositionBottom(0);
    overlay->setPadding(INFO_PANEL_TOP, 28, INFO_PANEL_BOTTOM, 28);
    overlay->setMinHeight(INFO_PANEL_H);
    overlay->setJustifyContent(JustifyContent::CENTER);

    auto* top = hbox();
    top->setAlignItems(AlignItems::CENTER);
    avatar = new RemoteImage(AVATAR, AVATAR, AVATAR / 2);
    avatar->setPlaceholder(request.userName);
    avatar->load(request.profileImageUrl);
    avatar->setMarginRight(20);
    avatar->setShrink(0);
    top->addView(avatar);
    auto* names = vbox();
    names->setShrink(1);
    names->setGrow(1);
    metaRow = hbox();
    metaRow->setAlignItems(AlignItems::CENTER);
    // The channel name opens the channel (touch or A).
    channelName = new Box(Axis::ROW);
    channelName->setFocusable(!request.login.empty());
    channelName->setHideHighlightBackground(true);
    channelName->setCornerRadius(6);
    channelName->setHighlightCornerRadius(8);
    channelName->setPadding(4, 6, 4, 6);
    channelName->setMargins(-4, 0, -4, -6);
    channelName->setShrink(0);
    channelName->addView(makeLabel(request.userName, 22, nvgRGB(200, 178, 255)));
    channelName->addGestureRecognizer(new TapGestureRecognizer(channelName));
    channelName->registerClickAction([this](View*) {
        openChannelPage();
        return true;
    });
    metaRow->addView(channelName);
    bool showViewers = request.live && request.viewers > 0;
    std::string meta;
    if (!request.gameName.empty()) meta += "· " + request.gameName;
    if (showViewers) meta += meta.empty() ? "·" : " ·";
    if (!meta.empty()) {
        auto* metaLabel = makeLabel(meta, 22, theme::mediaMuted());
        metaLabel->setShrink(1);
        metaLabel->setMarginLeft(4);
        metaRow->addView(metaLabel);
    }
    if (showViewers) {
        auto* viewers = new Box(Axis::ROW);
        viewers->setAlignItems(AlignItems::CENTER);
        auto* vIcon = new Image();
        vIcon->setImageFromRes("icons/viewers_red.png");
        float vs = scaledFont(22) * 1.05f;
        vIcon->setWidth(vs);
        vIcon->setHeight(vs);
        vIcon->setMarginRight(6);
        viewers->addView(vIcon);
        viewers->addView(makeLabel(fullNumber(request.viewers), 22, nvgRGB(235, 4, 0)));
        viewers->setShrink(0);
        // Trailing spaces are not measured, so the gap after "·" is a margin.
        viewers->setMarginLeft(8);
        metaRow->addView(viewers);
    }
    if (request.live) {
        // A little darker than the red viewer count, so it does not catch the eye.
        liveBadge = makeBadge(tr("common/live"), nvgRGB(178, 16, 12), 16);
        liveBadge->setMarginLeft(12);
        liveBadge->setShrink(0);
        metaRow->addView(liveBadge);
        // Watching the stream's recording (rewound): a grey "ЗАПИС" instead.
        recordBadge = makeBadge(tr("player/recording"), nvgRGB(70, 70, 80), 16);
        recordBadge->setMarginLeft(12);
        recordBadge->setShrink(0);
        recordBadge->setVisibility(Visibility::GONE);
        metaRow->addView(recordBadge);
        // At the right end: how long the stream is on, then the delay behind the broadcast.
        auto* spacer = new Box();
        spacer->setGrow(1);
        metaRow->addView(spacer);
        liveStats = new Box(Axis::ROW);
        liveStats->setAlignItems(AlignItems::CENTER);
        liveStats->setShrink(0);
        liveStats->setMarginLeft(16);
        uptimeLabel = makeLabel(" ", 22, theme::mediaText());
        liveStats->addView(uptimeLabel);
        auto* gauge = new GaugeIcon(scaledFont(22) * 1.05f);
        gauge->setMarginLeft(20);
        gauge->setMarginRight(6);
        liveStats->addView(gauge);
        latencyLabel = makeLabel("–", 22, theme::mediaText());
        liveStats->addView(latencyLabel);
        metaRow->addView(liveStats);
    }
    names->addView(metaRow);
    if (!request.title.empty()) {
        // A long title wraps to a second line and the panel grows with it.
        titleLabel = makeLabel(request.title, 22, theme::mediaText(), false);
        auto* title = titleLabel;
        title->setLineHeight(1.25f);  // two lines fit
        title->setMarginTop(TITLE_GAP);
        names->addView(title);
    }
    top->addView(names);
    overlay->addView(top);

    // Recordings (and a rewound stream): seek bar; while rewound, a "Наживо" button.
    seekRow = hbox();
    seekRow->setAlignItems(AlignItems::CENTER);
    seekBar = new SeekBar();
    static_cast<SeekBar*>(seekBar)->onSeek = [this](double t) {
        MpvPlayer::instance().seekTo(t);
        bumpOverlayTimer();
    };
    seekRow->addView(seekBar);
    liveButton = new PillButton("● " + tr("player/to_live"));
    liveButton->setMarginLeft(16);
    liveButton->setPadding(0, 16, 0, 16);  // no higher than the seek bar
    liveButton->setHeight(40);
    liveButton->setShrink(0);
    liveButton->onClick([this]() { goLive(); });
    liveButton->setVisibility(Visibility::GONE);
    seekRow->addView(liveButton);
    overlay->addView(seekRow);
    if (request.live) {
        // Hidden views can still take the focus in borealis: the bar must not, or
        // left / right would seek a live stream.
        seekBar->setFocusable(false);
        liveButton->setFocusable(false);
    }
    showSeekRow(!request.live);
    video->addView(overlay);
    miniProgress = new MiniProgress();
    miniProgress->setVisibility(Visibility::GONE);
    video->addView(miniProgress);
}

// The settings (and rewards) panel on the right and the message menu.
void PlayerActivity::addPanels() {
    // The held message's menu over everything; a tap outside closes it.
    messageMenu = new Box(Axis::ROW);
    messageMenu->setPositionType(PositionType::ABSOLUTE);
    messageMenu->setPositionTop(0);
    messageMenu->setPositionLeft(0);
    messageMenu->setWidth(1280);
    messageMenu->setHeight(720);
    messageMenu->setVisibility(Visibility::GONE);
    messageMenu->setHideClickAnimation(true);  // a tap must not light up the whole screen
    messageMenu->setPointing(View::Pointing::NOT_POINTED);
    messageMenu->addGestureRecognizer(new TapGestureRecognizer(messageMenu, [this]() { closeMessageMenu(); }));

    settingsHolder = new FocusTrap();
    settingsHolder->setPositionType(PositionType::ABSOLUTE);
    placeSettings();
    settingsHolder->setWidth(SETTINGS_PANEL_W);
    settingsHolder->setLineColor(theme::line(nvgRGB(47, 47, 53)));
    settingsHolder->setLineLeft(1);
    settingsHolder->setVisibility(Visibility::GONE);
    root->addView(settingsHolder);
    addGainLayer();
    root->addView(messageMenu);  // last: above the settings and the chat
}

void PlayerActivity::registerButtons(View* catcher) {
    // Controller shortcuts (they work whether the controls are shown or not).
    root->registerAction(tr("common/back"), BUTTON_B, [this](View*) {
        if (settingsList) {
            closeSettings();
            return true;
        }
        const bool holds = Settings::instance().get<bool>(key::HOLD_TO_LEAVE, true);
        const bool hid = overlayVisible;
        if (overlayVisible) {
            pointerSentAway = brls::pointerLeads;  // or the pointer would bring them back at once
            hideOverlay();
        } else if (!holds) exitPlayer();
        if (holds) leaveWhenHeld(!hid);
        return true;
    });
    root->registerAction(tr("player/settings_short"), BUTTON_START, [this](View*) {
        if (settingsList) closeSettings();
        else if (keyboard) keyboard->submitBy(BUTTON_START);  // «+» sends from the chat beside it too
        else openSettings();
        return true;
    });
    root->registerAction(tr("player/chat_mode_switch"), BUTTON_X, [this](View*) {
        // The rewards over the keyboard: back to the keys, as its hint says.
        if (keyboard && settingsList && !brls::pointerLeads) {
            closeSettings();
            return true;
        }
        if (keyboard) keyboard->pressedBeside(BUTTON_X);
        else chatAction(key::CHAT_BUTTON);
        return true;
    });
    root->registerAction(tr("player/write"), BUTTON_Y, [this](View*) {
        if (keyboard && settingsList && !brls::pointerLeads) return true;
        if (keyboard) keyboard->pressedBeside(BUTTON_Y);  // what is being written stays
        else write({});
        return true;
    });
    offerWriting();
    catcher->registerAction("", BUTTON_A, [this](View*) {
        showOverlay(true);
        return true;
    }, true);
    for (auto button : {BUTTON_UP, BUTTON_DOWN, BUTTON_NAV_UP, BUTTON_NAV_DOWN}) {
        catcher->registerAction("", button, [this](View*) {
            showOverlay(true);
            return true;
        }, true);
    }
    for (auto button : {BUTTON_LEFT, BUTTON_NAV_LEFT, BUTTON_RIGHT, BUTTON_NAV_RIGHT}) {
        bool forward = button == BUTTON_RIGHT || button == BUTTON_NAV_RIGHT;
        catcher->registerAction("", button, [this, forward](View*) {
            if (request.live && !rewinding) {
                showOverlay(true);
            } else {
                MpvPlayer::instance().seekRelative(forward ? 10 : -10);
                showOverlay(false);
            }
            return true;
        }, true, true);
    }
}

// B leaves only after it was held. `tells`: a short press did nothing else.
void PlayerActivity::leaveWhenHeld(bool tells) {
    constexpr Time HELD = 500000;
    backPressedAt = getCPUTimeUsec();
    backTimer.setCallback([this, tells]() {
        if (!Application::getControllerState().buttons[BUTTON_B]) {
            backTimer.stop();
            if (tells) toast(tr("player/hold_to_leave"));
        } else if (getCPUTimeUsec() - backPressedAt >= HELD) {
            backTimer.stop();
            exitPlayer();
        }
    });
    backTimer.start(30);
}

void PlayerActivity::onContentAvailable() {
    applyLayout();
    showOverlay(true);

    std::weak_ptr<bool> weak = alive;
    MpvPlayer::instance().onStateChanged = [this, weak](MpvPlayer::State state) {
        if (!weak.lock()) return;
        // While a video plays the console must not dim or turn off the screen; paused,
        // ended or outside the player the system's own setting applies again.
        bool watching = state == MpvPlayer::State::Playing || state == MpvPlayer::State::Loading;
        Application::getPlatform()->disableScreenDimming(watching, "Video playback", "TWNS");
        switch (state) {
            case MpvPlayer::State::Loading:
                // The round button shows a spinner instead of a "loading" caption.
                status->setVisibility(Visibility::GONE);
                updateOverlayExtras();
                break;
            case MpvPlayer::State::Playing:
                retries = 0;
                if (rewinding) vodReady = true;
                status->setVisibility(Visibility::GONE);
                updateOverlayExtras();
                break;
            case MpvPlayer::State::Paused:
                status->setVisibility(Visibility::GONE);
                showOverlay(false);
                break;
            case MpvPlayer::State::Ended:
                if (rewinding) break;  // the recording is loaded again (see tick)
                if (request.live && retryPlayback()) break;  // a live stream "ends" when its pieces fail
                status->setText(request.live ? tr("player/stream_ended") : tr("player/video_ended"));
                status->setVisibility(Visibility::VISIBLE);
                showOverlay(true);
                break;
            case MpvPlayer::State::Error:
                if (retryPlayback()) break;
                status->setText(tr("player/error"));  // the reason is in the log
                status->setVisibility(twitch::demo::mockBackground() ? Visibility::GONE : Visibility::VISIBLE);
                showOverlay(true);
                break;
            default:
                break;
        }
    };

    if (request.live && !request.recordingId.empty()) {
        vodId = request.recordingId;
        streamStart = twitch::parseIsoTime(request.startedAt);
        playRecording(0);
    } else {
        loadPlaylist();
    }
    // Live: play after a pause continues from "now", not from the paused moment. The
    // addresses of the qualities stay valid for a while: within 5 minutes the same one
    // is opened again at once (if it fails, the retry asks Twitch for new ones).
    MpvPlayer::instance().onBackAfterLong = [this, weak]() {
        if (!weak.lock() || (request.live && !rewinding)) return;
        const auto state = MpvPlayer::instance().state();
        if (state == MpvPlayer::State::Paused) reopenOnPlay = true;
        else if (state == MpvPlayer::State::Playing || state == MpvPlayer::State::Loading) reopenWhenConnected(CONNECTION_TRIES);
    };
    PlayCenter::onToggle = [this, weak]() {
        if (!weak.lock()) return false;
        if (openLiveOnPlay) {
            openLiveOnPlay = false;
            reconnectLive();
            return true;
        }
        if (MpvPlayer::instance().state() != MpvPlayer::State::Paused) return false;
        if (playWanted) return true;  // already on its way
        if (reopenOnPlay) {
            reopenOnPlay = false;
            playWanted = true;
            PlayCenter::fetching = true;  // the spinner, meanwhile
            updateOverlayExtras();
            reopenWhenConnected(CONNECTION_TRIES);
            return true;
        }
        if (!request.live || rewinding) return false;
        if (PlayCenter::fetching) return !openingOverPicture;  // being opened already, or the old picture goes on till then
        reconnectLive();
        return true;
    };
    // The hidden play / skip buttons still sit under the finger: a tap there shows the controls.
    PlayCenter::onHiddenTap = [this, weak]() {
        if (!weak.lock() || overlayVisible || settingsList) return false;
        showOverlay(false);
        return true;
    };
    PlayCenter::onPointed = [this, weak]() {
        if (!weak.lock() || overlayVisible) return false;
        if (!settingsList && !keyboard && !pointerSentAway && motion_cursor::present(POINTER_RESTS)) showOverlay(false);
        return true;
    };
    if (request.live && vodId.empty() && !request.login.empty()) findStreamRecording();

    if (request.live && !request.login.empty() && !twitch::demo::enabled())
        fetch<double>(alive, [login = request.login]() { return twitch::social::streamFps(login); },
                      [this](const double& fps, const std::string&) { sourceFps = fps; });

    if (!request.login.empty()) startChat();
}

void PlayerActivity::loadPlaylist(bool reload) {
    retryWaiting = 0;
    ++liveOpening;  // one that waits for its piece gives way to this
    openingOverPicture = false;
    if (!reload) {
        status->setVisibility(Visibility::GONE);
        PlayCenter::fetching = true;
        updateOverlayExtras();
    }
    PlayRequest r = request;
    const Time asked = getCPUTimeUsec();
    if (request.live && !reload && opening_trace::begin()) firstOpening.asked = asked;
    fetch<twitch::playback::Playlist>(
        alive,
        [r]() {
            if (!r.clipSlug.empty()) return twitch::playback::clip(r.clipSlug);
            if (!r.live) return twitch::playback::vod(r.videoId);
            return twitch::playback::live(r.login);
        },
        [this, reload, asked](const twitch::playback::Playlist& p, const std::string& error) {
            brls::Logger::info("playback: list of qualities after {} ms", (getCPUTimeUsec() - asked) / 1000);
            PlayCenter::fetching = false;
            if (!error.empty()) {
                PlayCenter::reloadPhase = 0;
                if (error == "offline" && raidExpected()) {  // over before Twitch told to go
                    raidStarted = streamOver = true;
                    return updateRaid();
                }
                if (error != "offline" && retryPlayback()) return;
                playWanted = reopening = false;
                brls::Logger::error("playback: not opened ({})", error);
                status->setText(error == "offline" ? tr("player/offline") : tr("player/error"));
                status->setVisibility(twitch::demo::mockBackground() ? Visibility::GONE : Visibility::VISIBLE);
                return;
            }
            if (pausedMeanwhile()) return;
            if (request.live && rewinding && !reload) return;  // the recording was opened meanwhile
            playlist = p;
            playlistAtUs = getCPUTimeUsec();
            if (firstOpening.asked && !firstOpening.listed) firstOpening.listed = playlistAtUs;
            const int index = wantedVariant();
            if (!reload) {
                if (request.live) openLive(index);
                else playVariant(index, loadCount > 0);  // a recording goes on from its place
                return;
            }
            // The piece playback starts on goes into memory first, then one
            // switch (no black pause while it downloads).
            auto& st = Settings::instance();
            bool lowLatency = st.get<bool>(key::LOW_LATENCY, true);
            int fromEnd = lowLatency ? 2 : std::clamp(st.get<int>(key::LIVE_DELAY, 2), 1, 5);
            std::weak_ptr<bool> weak = alive;
            const int loads = loadCount, opening = ++liveOpening;
            low_latency::warm(playlist.variants[index].url, lowLatency, fromEnd, [this, weak, index, loads, opening]() {
                brls::sync([this, weak, index, loads, opening]() {
                    if (!weak.lock()) return;
                    // Meanwhile something else opened a video (rewind, quality, a retry):
                    // that one stays.
                    if (loads != loadCount || opening != liveOpening || rewinding || PlayCenter::reloadPhase != 1) {
                        brls::Logger::info("live: reopening dropped (another video opened meanwhile)");
                        if (PlayCenter::reloadPhase == 1) PlayCenter::reloadPhase = 0;
                        return;
                    }
                    PlayCenter::reloadPhase = 2;
                    brls::Logger::info("live: reopening now ({} ms after the tap)",
                                       (getCPUTimeUsec() - PlayCenter::reloadAt) / 1000);
                    playVariant(index, false);
                });
            });
        });
}

// With low latency every opening waits for a new piece to begin, as the reload button does. Opened
// at once it starts where the piece being recorded began, up to 2 s ago, and stays that far behind.
// What was on the screen plays on meanwhile.
void PlayerActivity::openLive(int index) {
    constexpr long WAIT_MS = 2500;  // then it opens as it is: an answer may never come, a piece may last 4 s
    if (index < 0 || index >= (int)playlist.variants.size()) return;
    if (!Settings::instance().get<bool>(key::LOW_LATENCY, true)) return playVariant(index, false);
    retryWaiting = 0;
    variant = index;
    PlayCenter::fetching = true;  // the spinner, until playVariant()
    const auto before = MpvPlayer::instance().state();  // Loading: the picture stopped for more of the stream
    openingOverPicture = !MpvPlayer::instance().paused() && (before == MpvPlayer::State::Playing || before == MpvPlayer::State::Loading);
    updateOverlayExtras();
    const Time began = getCPUTimeUsec();
    auto open = [this, weak = std::weak_ptr<bool>(alive), opening = ++liveOpening, loads = loadCount, began]() {
        if (!weak.lock() || opening != liveOpening) return;  // opened already, or something newer is being opened
        ++liveOpening;
        if (loads != loadCount || rewinding || leaving) return;
        const auto now = MpvPlayer::instance().state();
        const bool over = now == MpvPlayer::State::Ended || now == MpvPlayer::State::Error;  // mpv pauses at the end by itself
        if (openingOverPicture && !over && MpvPlayer::instance().paused()) {  // paused meanwhile: it stays so until play
            PlayCenter::fetching = false;
            openLiveOnPlay = true;
            return updateOverlayExtras();
        }
        brls::Logger::info("live: waited {} ms for the next piece", (getCPUTimeUsec() - began) / 1000);
        playVariant(wantedVariant(), false);  // asked again: the console may have been docked meanwhile
    };
    low_latency::warm(playlist.variants[index].url, true, 2, [open]() { brls::sync(open); });
    brls::delay(WAIT_MS, open);
}

std::string PlayerActivity::wantedQuality() const {
    return chosenQuality.empty() ? Settings::instance().get<std::string>(key::QUALITY, "720") : chosenQuality;
}

// The quality chosen in this player (kept after a failure, rewind or going live), else the
// default from the settings.
int PlayerActivity::wantedVariant() const {
    const auto* chosen = twitch::playback::pick(playlist, wantedQuality());
    for (size_t i = 0; i < playlist.variants.size(); i++)
        if (&playlist.variants[i] == chosen) return (int)i;
    return 0;
}

void PlayerActivity::playVariant(int index, bool keepPosition) {
    if (index < 0 || index >= (int)playlist.variants.size()) return;
    loadCount++;
    retryWaiting = 0;
    PlayCenter::fetching = false;
    reopenOnPlay = playWanted = reopening = openLiveOnPlay = false;
    variant = index;
    const auto& v = playlist.variants[index];
    brls::Logger::info("play {} {} quality {} ({} options), {}, {}", request.live ? "live" : (request.clipSlug.empty() ? "vod" : "clip"),
                       request.live ? request.login : (request.clipSlug.empty() ? request.videoId : request.clipSlug),
                       v.name, playlist.variants.size(), v.format, playlist.transcode);
    double position = keepPosition && !request.live ? MpvPlayer::instance().resumePosition() : 0;
    MpvPlayer::instance().load(v.url, request.live, position, request.login);
    keepRecordingSpeed();
    marginB = -1;  // a vertical picture has margins of its own
    updateChatBottom();
}

void PlayerActivity::switchVariant(int index) {
    if (rewinding) {
        variant = index;
        loadVod(MpvPlayer::instance().resumePosition());  // the recording plays from a rewritten list
    } else if (request.live) {
        openLive(index);
    } else {
        playVariant(index, true);
    }
}

void PlayerActivity::dockChanged() {
    applyLayout();
    if (reloadingVod) return;  // loadVod() looks at the quality again when its answer comes
    // A quality chosen by hand in this player stays. Paused, a live stream takes the new one
    // when it goes on (it is opened again then).
    auto state = MpvPlayer::instance().state();
    bool runs = state == MpvPlayer::State::Playing || state == MpvPlayer::State::Loading;
    if (!chosenQuality.empty() || playlist.variants.empty() || !runs) return;
    const auto* wanted = twitch::playback::pick(playlist, wantedQuality());
    if (!wanted) return;
    int index = (int)(wanted - playlist.variants.data());
    if (index != variant) switchVariant(index);
}

void PlayerActivity::applyLayout() {
    auto& s = Settings::instance();
    // Beside the open keyboard the chat is there whatever its settings say.
    bool show = keyboard || (s.get<bool>(key::CHAT_SHOW, true) && !request.login.empty());
    bool overlayMode = !keyboard && s.get<std::string>(key::CHAT_MODE, "overlay") == "overlay";
    int opacity = s.get<int>(key::CHAT_OPACITY, 40);
    ChatLine::showEmotes = true;  // emotes are always pictures
    ChatLine::animateEmotes = s.get<bool>(key::CHAT_ANIMATED, true);
    ChatLine::use7tv = s.get<bool>(key::CHAT_7TV, true);
    ChatLine::showTime = s.get<bool>(key::CHAT_TIME, false);
    ChatLine::showBadges = s.get<bool>(key::CHAT_BADGES, true);
    ChatLine::showRewards = s.get<bool>(key::CHAT_REWARDS, true);
    ChatLine::highlightForMe = s.get<bool>(key::CHAT_FOR_ME, true);
    ChatLine::main = overlayMode ? si::chatTone(false) : ChatLine::Tone{theme::text()};
    ChatLine::grey = overlayMode ? si::chatTone(true) : ChatLine::Tone{theme::faint()};
    chatPanel->historyLines = (size_t)std::clamp(s.get<int>(key::CHAT_HISTORY, 200), 0, 200);
    chatPanel->deferHidden = s.get<bool>(key::CHAT_DEFER_HIDDEN, true);
    if (!keyboard && (chatPanel->getVisibility() == Visibility::VISIBLE) != show)
        brls::Logger::info("chat: {}", show ? "shown" : "hidden");
    chatPanel->setVisibility(show ? Visibility::VISIBLE : Visibility::GONE);
    chatPanel->setOverlay(overlayMode, opacity);
    // The video under the chat over it is blurred.
    bool blurred = overlayMode && show && s.get<bool>(key::CHAT_BLUR, true);
    chatPanel->blurSigma = blurred ? CHAT_BLUR_FULL * std::clamp(s.get<int>(key::CHAT_BLUR_LEVEL, 20), 5, 100) / 100 : 0;
    if (!blurred) video_blur::release();

    // The panel is always placed on top of the root; next to the video the video
    // box (and the picture) leave room for it on its side.
    const float screenH = 720;
    chatPanel->setPositionType(PositionType::ABSOLUTE);
    chatPanel->setPositionTop(View::AUTO);
    chatPanel->setPositionBottom(View::AUTO);
    chatPanel->setPositionLeft(View::AUTO);
    chatPanel->setPositionRight(View::AUTO);
    chatPanel->setHeight(View::AUTO);
    bool left = false;
    float width;
    bool compact = false;
    std::string zone = "lb";
    if (!overlayMode) {
        width = std::clamp(s.get<int>(key::CHAT_WIDTH_PCT, 30), 20, 50) * 1280 / 100.0f;
        std::string sideZone = s.get<std::string>(key::CHAT_SIDE_ZONE, "lb");
        left = !sideZone.empty() && sideZone[0] == 'l';
    } else {
        // Sizes in % of the screen; below full height the panel sits in a row (top,
        // middle, bottom) and has no heading.
        width = std::clamp(s.get<int>(key::CHAT_OVERLAY_WIDTH_PCT, 30), 20, 50) * 1280 / 100.0f;
        int heightPct = std::clamp(s.get<int>(key::CHAT_OVERLAY_HEIGHT, 50), 20, 100);
        zone = s.get<std::string>(key::CHAT_OVERLAY_ZONE, "lc");
        if (zone.size() != 2) zone = "lb";
        left = zone[0] == 'l';
        compact = heightPct < 100;
        if (compact) {
            float h = screenH * heightPct / 100;
            chatPanel->setHeight(h);
            if (zone[1] == 't') chatPanel->setPositionTop(0);
            else if (zone[1] == 'b') chatPanel->setPositionBottom(0);
            else chatPanel->setPositionTop((screenH - h) / 2);
        }
    }
    if (!compact) {
        chatPanel->setPositionTop(0);
        chatPanel->setPositionBottom(0);
    }
    // The settings panel opens on the right: a chat there moves to the left meanwhile,
    // so its changes stay visible (the same height and row).
    if (settingsList) left = true;
    if (left) chatPanel->setPositionLeft(0);
    else chatPanel->setPositionRight(0);
    // Each chat mode has its own text size.
    const float font = std::clamp(s.get<int>(keyboard ? key::CHAT_FONT_KEYBOARD : overlayMode ? key::CHAT_FONT_FULL : key::CHAT_FONT_BESIDE, 24), 10, 40);
    chatPanel->setTextRoom(font, keyboard ? KeyboardPane::SIDE_WIDTH : width);
    if (threadPanel) threadPanel->setTextRoom(font, KeyboardPane::SIDE_WIDTH);
    chatPanel->setSide(left);
    {
        if (!compact) zone.clear();
        chatCompactTop = compact && zone.size() == 2 && zone[1] == 't';
        chatCompactBottom = compact && zone.size() == 2 && zone[1] == 'b';
        chatCompact = compact;
        chatAtBottom = show && overlayMode && (!compact || (zone.size() == 2 && zone[1] == 'b'));
        chatLeft = left;
        chatLift = -1;  // corners and lift are applied in updateChatBottom()
    }

    bool beside = show && !overlayMode && !keyboard;
    MpvPlayer::instance().setHidden(keyboard && keyboardHidesVideo());
    if (keyboard) {
        layoutKeyboard();
        left = keyboardOnLeft();
    }
    // The settings and rewards panel takes its own room on the right and the
    // picture shrinks into the rest, as beside the chat.
    float panelW = settingsList && !keyboard ? SETTINGS_PANEL_W : 0;
    settingsHolder->setPaddingBottom(hint_strip::on() ? 0 : 20);  // its rows run on under the strip
    // The picture leaves room for the chat beside it, or shrinks to its place by the keyboard.
    float taken = keyboard ? KeyboardPane::WIDTH : beside ? width : 0;
    video->setMarginLeft(left ? taken : 0);
    video->setMarginRight((left ? 0 : taken) + panelW);
    backButton->setPositionLeft(video->getMarginLeft() + 20);
    rewardsButton->setPositionLeft(video->getMarginLeft() + 20 + 64 + 12);
    placeStatsButton();
    topRight->setPositionRight(video->getMarginRight() + 20);
    placeSpeed();
    marginL = video->getMarginLeft() / 1280.0f;
    marginR = video->getMarginRight() / 1280.0f;
    marginB = -1;  // applied (with the panel's height) in updateChatBottom()
    besideMode = beside;
    updateStatsPanel();
    updateMiniProgress();  // beside the chat the line goes at once
    // With the settings open only the beside layout keeps the info panel.
    bool panel = !keyboard && (settingsList ? besideMode : overlayVisible || besideMode);
    overlay->setVisibility(panel ? Visibility::VISIBLE : Visibility::GONE);
    // The panel width changed: measure the title again so it wraps (not "…").
    if (titleLabel) {
        YGNodeMarkDirty(titleLabel->getYGNode());
        titleLabel->invalidate();
    }
    updateOverlayExtras();
    applyControlsAnim();  // the panel shows at once when the chat moves beside the video
    updateRaid();
    updateStickMode();
}

void PlayerActivity::showSeekRow(bool on) {
    seekRow->setVisibility(on ? Visibility::VISIBLE : Visibility::GONE);
    const float size = on ? AVATAR_WITH_SEEK : AVATAR;
    avatar->setWidth(size);
    avatar->setHeight(size);
    avatar->setCornerRadius(size / 2);
}

// The title takes the lines the panel has room for; a longer one is cut after the
// last of them and ends with "…" (the end of a title is mostly tags and hearts anyway).
void PlayerActivity::fitTitle() {
    if (!titleLabel || request.title.empty()) return;
    float w = titleLabel->getWidth();
    if (w <= 0) return;
    float lineH = titleLabel->getFontSize() * titleLabel->getLineHeight();
    float room = INFO_PANEL_H - overlay->getPaddingTop() - overlay->getPaddingBottom() - metaRow->getHeight() - TITLE_GAP;
    if (seekRow->getVisibility() == Visibility::VISIBLE) room -= std::max(seekBar->getHeight(), seekRow->getHeight());
    int maxLines = std::max(1, (int)std::floor(room / lineH));
    if (w == titleWidth && maxLines == titleLines) return;
    titleWidth = w;
    titleLines = maxLines;

    NVGcontext* vg = Application::getNVGContext();
    nvgSave(vg);
    nvgFontFaceId(vg, titleLabel->getFont());
    nvgFontSize(vg, titleLabel->getFontSize());
    nvgTextLineHeight(vg, titleLabel->getLineHeight());
    const std::string& full = request.title;
    const char* start = full.c_str();
    const char* end = start + full.size();
    NVGtextRow rows[8];
    int lines = 0;
    const char* cut = end;
    const char* p = start;
    while (p < end) {
        int n = nvgTextBreakLines(vg, p, end, w, rows, 8);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            lines++;
            if (lines == maxLines && rows[i].next < end) cut = rows[i].end;
        }
        p = rows[n - 1].next;
        if (lines >= maxLines) break;
    }
    std::string text = full;
    if (cut < end) {
        std::string head(start, cut);
        text = head;
        while (!text.empty() && (text.back() == ' ' || text.back() == ',' || text.back() == '|')) text.pop_back();
        // Drop the last word if it is needed to make room for "…" on that line.
        size_t sp = text.find_last_of(' ');
        if (sp != std::string::npos && sp > 0) {
            float b[4];
            const char* lastLine = text.c_str();
            for (const char* q = text.c_str(); q < text.c_str() + text.size();) {
                int n = nvgTextBreakLines(vg, q, text.c_str() + text.size(), w, rows, 8);
                if (n <= 0) break;
                lastLine = rows[n - 1].start;
                q = rows[n - 1].next;
                if (q >= text.c_str() + text.size()) break;
            }
            nvgTextBounds(vg, 0, 0, (std::string(lastLine) + "…").c_str(), nullptr, b);
            if (b[2] - b[0] > w) text = text.substr(0, sp);
        }
        text += "…";
    }
    nvgRestore(vg);
    if (text != titleShown) {
        titleShown = text;
        titleLabel->setText(text);
    }
}

void PlayerActivity::updateChatBottom() {
    bool panelShown = overlay->getVisibility() == Visibility::VISIBLE;
    if (panelShown) fitTitle();
    // Beside the chat the picture keeps clear of the info panel.
    float bottom = keyboard ? 1 - KeyboardPane::SIDE_WIDTH * 9 / 16 / 720 : besideMode && panelShown ? overlay->getHeight() / 720.0f : 0;
    if (bottom != marginB) {
        marginB = bottom;
        // The picture stays in the middle of the screen and rises only when the panel
        // under it would cover it.
        const float free = 720 * (1 - bottom), picture = std::min(free, 1280 * (1 - marginL - marginR) * 9 / 16);
        const float centre = std::min(360.0f, free - picture / 2);
        const bool raised = centre < 360;
        float top = raised ? 0 : 720 * bottom, under = 720 * bottom;
        // A vertical picture keeps to the place of an ordinary 16:9 one.
        if (variant >= 0 && variant < (int)playlist.variants.size() && playlist.variants[variant].vertical) {
            top = centre - picture / 2;
            under = 720 - centre - picture / 2;
        }
        MpvPlayer::instance().setSideMargins(marginL, marginR, under / 720, top / 720);
        MpvPlayer::instance().setAlignBottom(raised);
        // Play / pause and the skip buttons stay in the middle of the picture.
        video->setPaddingTop(std::max(0.0f, 2 * centre - 720));
        video->setPaddingBottom(std::max(0.0f, 720 - 2 * centre));
    }
    // The panel's soft top edge follows the panel (over the video's width only);
    // beside the chat the panel has a straight edge under the picture.
    Visibility fv = panelShown && !besideMode ? Visibility::VISIBLE : Visibility::GONE;
    if (panelFade->getVisibility() != fv) panelFade->setVisibility(fv);
    if (panelShown) {
        float h = overlay->getHeight(), l = video->getMarginLeft(), r = video->getMarginRight();
        if (fadeBottom != h || fadeLeft != l || fadeRight != r) {
            fadeBottom = h;
            fadeLeft = l;
            fadeRight = r;
            panelFade->setPositionBottom(h);
            panelFade->setPositionLeft(l);
            panelFade->setPositionRight(r);
        }
    }
    // A chat being moved keeps its height until it leaves its place, then
    // goes over the whole screen, as if the panel were not there.
    float lift = !chatAtBottom ? 0 : dragLift >= 0 ? dragLift : panelShown ? std::round(overlay->getHeight() * controlsShown) : 0;
    // A recording: with the panel away the chat stands right on the thin progress line
    // (MiniProgress; its time moves aside), and rises from there with the panel.
    bool recording = !request.live || rewinding;
    if (chatAtBottom && recording) lift = std::max(lift, MINI_LINE_H);
    static_cast<MiniProgress*>(miniProgress)->bottomChat = chatAtBottom ? chatPanel : nullptr;
    if (lift == chatLift) return;
    chatLift = lift;
    if (chatAtBottom) chatPanel->setPositionBottom(lift);
    // Over the video the chat has a sharp edge; corners round where nothing touches.
    bool touchesBottom = chatAtBottom || chatCompactBottom;
    bool touchesTop = chatCompactTop || !chatCompact;
    chatPanel->setEdges(touchesTop, !chatLeft, touchesBottom, chatLeft);
    // The panel's soft top edge is drawn only where the chat does not stand on it.
    auto* fade = static_cast<PanelFade*>(panelFade);
    if (chatAtBottom && lift > 0) {
        float w = chatPanel->getWidth();
        fade->chatFrom = chatLeft ? 0 : 1280 - w;
        fade->chatTo = chatLeft ? w : 1280;
    } else {
        fade->chatFrom = fade->chatTo = 0;
    }
}

// Right of the rewards; in their place where there are none (recordings).
void PlayerActivity::placeStatsButton() {
    int before = request.live && !request.login.empty() ? 2 : 1;
    statsButton->setPositionLeft(video->getMarginLeft() + 20 + before * (64 + 12));
}

void PlayerActivity::updateOverlayExtras() {
    if (!overlayVisible || settingsList || keyboard) closeSpeed();
    updateChatBottom();
    // The top buttons and the round play button appear together with the panel.
    bool shown = overlayVisible && !settingsList && !keyboard;
    topRight->setVisibility(shown ? Visibility::VISIBLE : Visibility::GONE);
    backButton->setVisibility(shown ? Visibility::VISIBLE : Visibility::GONE);
    backButton->setFocusable(shown);
    ChatLine::stillAbove = shown && !besideMode ? TOP_BUTTONS_END : 0;  // they lie over the chat
    bool rewardsShown = shown && request.live && !request.login.empty();
    rewardsButton->setVisibility(rewardsShown ? Visibility::VISIBLE : Visibility::GONE);
    rewardsButton->setFocusable(rewardsShown);  // hidden views must not take the focus
    statsButton->setVisibility(shown ? Visibility::VISIBLE : Visibility::GONE);
    statsButton->setFocusable(shown);
    placeStatsButton();
    // While the settings are open the round button stays, so the video can still be paused.
    bool loading = PlayCenter::fetching || MpvPlayer::instance().state() == MpvPlayer::State::Loading;
    // The window of the speed lies over them, and it is see-through.
    const bool covered = speedWindow != nullptr;
    playButton->setVisibility((shown && !covered) || (settingsList && !keyboard) || loading ? Visibility::VISIBLE : Visibility::INVISIBLE);
    // Settings opened with the controls hidden: the button is not faded in by the controls
    // animation, so make it fully visible here.
    if (settingsList || loading) playButton->setAlpha(1.0f);
    showSkipButtons(shown && !covered && isRecording());
    showSpeedButton(isRecording());
}

// Left from play: the rewards, or «back» where there are none (recordings).
View* PlayerActivity::leftOfPlay() const {
    return request.live && !request.login.empty() ? static_cast<View*>(rewardsButton) : backButton;
}

// The skip buttons beside play / pause, and the controller routes through them.
void PlayerActivity::showSkipButtons(bool show) {
    if (skipBack->getVisibility() == (show ? Visibility::VISIBLE : Visibility::INVISIBLE) && skipBack->isFocusable() == show) return;
    bool hadFocus = Application::getCurrentFocus() == skipBack || Application::getCurrentFocus() == skipForward;
    // Routes go on while the buttons can take the focus: borealis stops the app with a
    // fatal error when a route is set on a view that can't (0.7.10-0.7.12).
    for (View* b : {static_cast<View*>(skipBack), static_cast<View*>(skipForward)}) {
        b->setFocusable(true);
        b->setCustomNavigationRoute(FocusDirection::UP, chatButton);
        if (channelName->isFocusable()) b->setCustomNavigationRoute(FocusDirection::DOWN, channelName);
    }
    skipBack->setCustomNavigationRoute(FocusDirection::LEFT, leftOfPlay());
    skipBack->setCustomNavigationRoute(FocusDirection::RIGHT, playButton);
    skipForward->setCustomNavigationRoute(FocusDirection::LEFT, playButton);
    skipForward->setCustomNavigationRoute(FocusDirection::RIGHT, settingsButton);
    for (View* b : {static_cast<View*>(skipBack), static_cast<View*>(skipForward)}) {
        b->setVisibility(show ? Visibility::VISIBLE : Visibility::INVISIBLE);  // keeps play in the middle
        b->setFocusable(show);
    }
    playButton->setCustomNavigationRoute(FocusDirection::LEFT, show ? static_cast<View*>(skipBack) : leftOfPlay());
    playButton->setCustomNavigationRoute(FocusDirection::RIGHT, show ? static_cast<View*>(skipForward) : settingsButton);
    if (hadFocus && !show) Application::giveFocus(playButton);
}

void PlayerActivity::showOverlay(bool focusControls) {
    if (keyboard) return;
    overlayVisible = true;
    updateMiniProgress();
    overlay->setPaddingBottom(hint_strip::on() ? hint_strip::HEIGHT + 2 : INFO_PANEL_BOTTOM);  // the times of the seek bar stay above the strip
    overlay->setVisibility(Visibility::VISIBLE);
    updateOverlayExtras();
    animateControls(true);
    if (focusControls && !settingsList && !speedWindow) Application::giveFocus(playButton);
    bumpOverlayTimer();
}

void PlayerActivity::reloadStream() {
    if (PlayCenter::reloadPhase) return;  // already opening again
    brls::Logger::info("player: reload button");
    PlayCenter::reloadAt = getCPUTimeUsec();
    Application::requestFrame();
    if (request.live && !rewinding) {
        PlayCenter::reloadPhase = 1;
        loadPlaylist(true);  // a fresh address from Twitch, the old picture plays on
    } else if (rewinding) {
        // The recording of the running stream goes on from where it is.
        if (reloadingVod) return;  // already opening
        double at = MpvPlayer::instance().resumePosition();
        PlayCenter::reloadPhase = 2;
        loadVod(at > 0 ? at : vodFrom);
    } else {
        PlayCenter::reloadPhase = 2;
        playVariant(variant, true);
    }
}

// The connections of a recording do not live through a long sleep, and the first
// piece read from a broken one came damaged. It is opened again where it stood, as the sound is.
void PlayerActivity::reopenRecording() {
    if (reloadingVod || retryWaiting || (!rewinding && loadCount == 0)) return;  // already opening
    const double at = MpvPlayer::instance().resumePosition();
    brls::Logger::info("player: a recording after a long sleep, opened again at {:.0f} s", at);
    reopening = true;
    if (rewinding) loadVod(at);
    else loadPlaylist();
}

// Just after a sleep the console has no network yet; what is loaded plays meanwhile.
void PlayerActivity::reopenWhenConnected(int triesLeft) {
    const int loads = loadCount;
    fetch<bool>(alive, []() { return http::connected(); }, [this, triesLeft, loads](const bool& connected, const std::string&) {
        if (loads != loadCount || (request.live && !rewinding)) return;  // something else was opened
        if (!connected && triesLeft > 0) {
            std::weak_ptr<bool> weak = alive;
            brls::delay(1000, [this, weak, triesLeft, loads]() {
                if (weak.lock() && loads == loadCount) reopenWhenConnected(triesLeft - 1);
            });
            return;
        }
        if (!playWanted && MpvPlayer::instance().paused()) reopenOnPlay = true;
        else reopenRecording();
    });
}

// The answer for a recording that is opened again came: true when the viewer has paused it
// since. Opening would play it, so that waits for play.
bool PlayerActivity::pausedMeanwhile() {
    const bool wait = reopening && !playWanted && MpvPlayer::instance().paused();
    reopening = playWanted = false;
    if (wait) reopenOnPlay = true;
    return wait;
}

void PlayerActivity::hideOverlay() {
    closeSpeed();
    overlayVisible = false;
    animateControls(false);  // the views are hidden when the animation ends
    if (!settingsList) Application::giveFocus(video->getChildren()[0]);
}

// A chat in a lower corner over the video keeps its place: the strip takes the
// wider side beside it. Under the settings or rewards panel it goes to the edge.
HintZone PlayerActivity::hintZone() {
    if (keyboard || !video) return {0, 0, 0};
    const float right = settingsList ? 1280 : video->getX() + video->getWidth();
    HintZone zone{video->getX(), right, settingsList ? 1.0f : (float)controlsAnim.getValue()};
    if (chatPanel && chatPanel->getVisibility() == Visibility::VISIBLE && chatPanel->getY() + chatPanel->getHeight() > 720 - hint_strip::HEIGHT) {
        float from = chatPanel->getX(), to = from + chatPanel->getWidth();
        if (from < zone.right && to > zone.left) {
            if (from - zone.left > zone.right - to) zone.right = from;
            else zone.left = to;
        }
    }
    return zone;
}

std::vector<hint_strip::Hint> PlayerActivity::stickHints() {
    ChatPanel* panel = threadPanel ? threadPanel : chatPanel;
    if (!panel || panel->getVisibility() != Visibility::VISIBLE) return {};
    return panel->stickHints();
}

void PlayerActivity::animateControls(bool show) {
    // The round button fades, the top buttons slide down from the top edge and the
    // info panel slides up from the bottom (and back).
    float from = controlsAnim.getValue();
    controlsAnim.stop();
    controlsAnim.reset(from);
    controlsAnim.addStep(show ? 1.0f : 0.0f, 200, EasingFunction::quadraticOut);
    std::weak_ptr<bool> weak = alive;
    controlsAnim.setTickCallback([this, weak]() {
        if (weak.lock()) applyControlsAnim();
    });
    controlsAnim.setEndCallback([this, weak](bool) {
        if (!weak.lock()) return;
        applyControlsAnim();
        if (!overlayVisible) {
            if (!besideMode) overlay->setVisibility(Visibility::GONE);
            updateOverlayExtras();
            updateMiniProgress();  // the line comes back once the panel is gone
        }
    });
    controlsAnim.start();
}

void PlayerActivity::applyControlsAnim() {
    float p = controlsAnim.getValue();
    bool loading = PlayCenter::fetching || MpvPlayer::instance().state() == MpvPlayer::State::Loading;
    playButton->setAlpha(settingsList || loading ? 1.0f : p);
    skipBack->setAlpha(p);
    skipForward->setAlpha(p);
    backButton->setTranslationY(-(1 - p) * 100);
    rewardsButton->setTranslationY(-(1 - p) * 100);
    statsButton->setTranslationY(-(1 - p) * 100);
    topRight->setTranslationY(-(1 - p) * 100);
    float panel = besideMode ? 1.0f : p;
    float h = overlay->getHeight();
    overlay->setTranslationY((1 - panel) * h);
    panelFade->setTranslationY((1 - panel) * h);
    controlsShown = panel;
    updateChatBottom();
}

void PlayerActivity::bumpOverlayTimer() {
    int token = ++overlayToken;
    std::weak_ptr<bool> weak = alive;
    brls::delay(OVERLAY_TIMEOUT_MS, [this, weak, token]() {
        if (!weak.lock() || token != overlayToken) return;
        auto state = MpvPlayer::instance().state();
        if (settingsList || speedWindow || keyboard || state != MpvPlayer::State::Playing) return;
        if (motion_cursor::present(POINTER_RESTS) || static_cast<SeekBar*>(seekBar)->held()) return bumpOverlayTimer();
        hideOverlay();
    });
}

void PlayerActivity::chatAction(const char* settingKey) {
    auto& s = Settings::instance();
    bool show = s.get<bool>(key::CHAT_SHOW, true);
    std::string mode = s.get<std::string>(key::CHAT_MODE, "overlay");
    std::string action = s.get<std::string>(settingKey, "cycle");
    if (action == "overlay" || action == "side") {
        // Toggle this one layout on and off.
        if (show && mode == action) {
            show = false;
        } else {
            show = true;
            mode = action;
        }
    } else {
        // No chat -> chat beside the video -> chat over the video -> no chat.
        if (!show) {
            show = true;
            mode = "side";
        } else if (mode == "side") {
            mode = "overlay";
        } else {
            show = false;
        }
    }
    s.set<bool>(key::CHAT_SHOW, show);
    s.set<std::string>(key::CHAT_MODE, mode);
    applyLayout();
}

void PlayerActivity::updateMiniProgress() {
    // Beside the chat the info panel (with its seek bar) is always there: no second line.
    // Called from tick() and at once when the controls or the chat mode change, so the
    // line goes together with the panel coming, not up to half a second later.
    if (!miniProgress) return;
    bool recording = !request.live || rewinding;
    Visibility mini = recording && !overlayVisible && !besideMode && !keyboard ? Visibility::VISIBLE : Visibility::GONE;
    if (miniProgress->getVisibility() != mini) miniProgress->setVisibility(mini);
}

// The controls go together with the pointer that brought or kept them.
void PlayerActivity::followPointer() {
    bool here = motion_cursor::present(POINTER_RESTS);
    bool gone = pointerHere && !here;
    pointerHere = here;
    if (!gone) return;
    pointerSentAway = false;
    bool playing = MpvPlayer::instance().state() == MpvPlayer::State::Playing;
    if (brls::pointerLeads && overlayVisible && playing && onTop() && !settingsList && !speedWindow && !keyboard) hideOverlay();
}

void PlayerActivity::tick() {
    // The reload's turning arrow ends here too (the button is not drawn while
    // the panel is hidden, and the round button's ring waits for it).
    if (int& phase = PlayCenter::reloadPhase) {
        auto st = MpvPlayer::instance().state();
        bool overdue = getCPUTimeUsec() - PlayCenter::reloadAt > 20000000;
        if ((phase == 2 && !reloadingVod && st != MpvPlayer::State::Loading) || overdue) phase = 0;
    }
    // Viewing time for the «Рекомендовано» order (core/watch_stats).
    Time now = getCPUTimeUsec();
    // The channel's points and the bonus chest, once a minute (first after 5 s).
    if (request.live && !request.login.empty() && twitch::Auth::twitchApp().loggedIn()) {
        if (nextPointsPoll == 0) nextPointsPoll = now + 5000000;
        else if (now >= nextPointsPoll) {
            if (!shareOffered && !keyboard && !rewinding) {
                shareOffered = true;
                offerShare();
            }
            nextPointsPoll = now + 60000000;
            pollPoints();
        }
    }
    if (lastTickUs && MpvPlayer::instance().state() == MpvPlayer::State::Playing)
        watchedSeconds += std::min(1.0, (now - lastTickUs) / 1e6);
    lastTickUs = now;
    followPointer();
    updateMiniProgress();
    updateRaid();
    updateLateNotice();
    updateSwipeTip();
    catchUp();
    updateLiveStats();
    updateStatsPanel();
    updateReplay();
    // Figures on screen (delay, statistics) every 0.1 s while shown, else twice a second.
    bool figures = statsShown() || (controlsShown > 0 && request.live && !rewinding) || (overlayVisible && brls::pointerLeads);
    brls::Time period = figures ? 100 : 500;
    if (period != tickPeriod) {
        tickPeriod = period;
        timer.setPeriod(period);
    }
    if (!rewinding || reloadingVod || !vodReady) return;
    askVodLength();
    // At the end of what is recorded load it again and go on from the same place (loadVod goes
    // live once caught up). A list that grows is read again by the player itself, well
    // before the end: only when the picture has stood there for a while was it no help.
    auto& p = MpvPlayer::instance();
    double pos = p.position(), dur = p.duration();
    if (pos != vodPos || p.state() == MpvPlayer::State::Paused) {
        vodPos = pos;
        vodPosAt = now;
    }
    const bool atEnd = dur > 0 && pos > dur - 2 && (!vodGrows || now - vodPosAt > VOD_PATIENCE);
    if (p.state() == MpvPlayer::State::Ended || atEnd) loadVod(dur > 0 ? std::min(pos, dur) : pos);
}

// The video failed to open or broke off (e.g. the console ran short of network
// memory; the failed player holds no connections): wait and try again. At most 3
// times (after 2, 4 and 8 s), so a broken stream does not keep the console busy. A
// recording has nothing to wait for on Twitch's side: 4 times, after 0.5, 1, 2 and 4 s.
bool PlayerActivity::retryPlayback() {
    if (retryWaiting) return true;  // the same failure may be told more than once
    const bool recording = isRecording();
    if (retries >= (recording ? 4 : 3)) return false;
    int wait = (recording ? 500 : 2000) << retries;
    retries++;
    brls::Logger::warning("playback: retry {} in {} ms", retries, wait);
    PlayCenter::fetching = true;  // the round button shows the spinner meanwhile
    status->setVisibility(Visibility::GONE);
    std::weak_ptr<bool> weak = alive;
    static int lastRetry = 0;
    int mine = retryWaiting = ++lastRetry;
    brls::delay(wait, [this, weak, mine]() {
        // Something else has been opened meanwhile (it set retryWaiting to 0).
        if (!weak.lock() || !*alive || retryWaiting != mine) return;
        // Until the recording has opened, mpv still tells the place in the broadcast.
        const double at = vodReady ? MpvPlayer::instance().position() : 0;
        if (rewinding) loadVod(at > 0 ? at : vodFrom);
        else loadPlaylist();
    });
    return true;
}

namespace {
// How old the newest piece of the live playlist is: now minus the end of its last
// piece (Twitch marks each piece with the time it was filmed). -1 if not known.
double liveEdgeAge(const std::string& url) {
    auto r = twns::http::get(url, {}, 5000);
    if (!r.ok()) return -1;
    double pieceStart = 0, pieceLength = 0, edge = 0;
    size_t pos = 0;
    while (pos < r.body.size()) {
        size_t end = r.body.find('\n', pos);
        if (end == std::string::npos) end = r.body.size();
        std::string line = r.body.substr(pos, end - pos);
        pos = end + 1;
        if (line.rfind("#EXT-X-PROGRAM-DATE-TIME:", 0) == 0) pieceStart = twitch::parseIsoTime(line.substr(25));
        else if (line.rfind("#EXTINF:", 0) == 0) pieceLength = std::atof(line.c_str() + 8);
        else if (!line.empty() && line[0] != '#' && pieceStart > 0) edge = pieceStart + pieceLength;
    }
    if (edge <= 0) return -1;
    // Twitch's clock, not the console's: that one can be half a minute off.
    double now = low_latency::twitchNow();
    return now > 0 ? std::max(0.0, now - edge) : -1;
}
}  // namespace


bool PlayerActivity::statsShown() const {
    return Settings::instance().get<bool>(key::PLAYBACK_STATS, false);
}

// «Статистика відтворення» (player settings › Розширене): where a stall comes from —
// the internet (speed under what the quality needs), the buffer running dry, the console
// (dropped frames) or Twitch (its newest piece is old). Updated every 0.1 s, see tick().
void PlayerActivity::updateStatsPanel() {
    if (!statsPanel) return;
    bool on = statsShown() && !keyboard;  // the small video has no room for it
    Visibility want = on ? Visibility::VISIBLE : Visibility::GONE;
    if (statsPanel->getVisibility() != want) statsPanel->setVisibility(want);
    sysstats::setPanelShown(on);
    if (!on) return;
    auto& p = MpvPlayer::instance();
    std::vector<std::string> lines;
    // Megabytes per second (clearer than megabits); bandwidth is in bits.
    double speed = p.downloadBytesPerSecond() / 1e6;
    double need = variant >= 0 && variant < (int)playlist.variants.size() ? playlist.variants[variant].bandwidth / 8e6 : 0;
    if (isRecording()) need *= recordingSpeed;  // twice as fast needs twice as much
    lines.push_back(need > 0 ? tr("player/stats_speed_need", decimal(speed, 2), decimal(need, 2))
                             : tr("player/stats_speed", decimal(speed, 2)));
    // Twitch's newest piece second, before the buffer.
    if (request.live && !rewinding)
        lines.push_back(edgeAge >= 0 ? tr("player/stats_twitch", decimal(edgeAge)) : tr("player/stats_twitch", "–"));
    // Without the frames lost under another screen; with the log off the stats
    // thread that sorts them out does not run, so then all of them.
    long long dropped = sysstats::running() ? sysstats::droppedFrames() : p.droppedFrames() + p.decoderDroppedFrames();
    lines.push_back(tr("player/stats_buffer", decimal(p.bufferedAhead()), std::to_string(dropped)));
    if (request.live && !rewinding) {
        double d = currentDelay();
        lines.push_back(tr("player/stats_delay", d >= 0 ? decimal(d) : "–", delayFloor >= 0 ? decimal(delayFloor) : "–"));
        double rate = p.speed();
        // Frames skipped per second while catching up: "−2", or "0".
        int skipped = (int)std::lround((rate - 1.0) * streamFps());
        std::string rateLine = tr("player/stats_rate", skipped > 0 ? "\u2212" + std::to_string(skipped) : std::string("0"));
        // What the pieces are made of.
        std::string pieces = low_latency::pieceKind();
        if (!pieces.empty()) rateLine += " · " + tr("player/stats_kind", pieces);
        lines.push_back(rateLine);
    }
    // How often the Joy-Con the pointer follows is heard, 60 a second when all is well.
    if (int updates = motion_cursor::updatesPerSecond(); updates >= 0)
        lines.push_back(tr("player/stats_joycon", std::to_string(updates)));
    // What the console draws from the battery; not on the desktop.
    double watts = sysstats::batteryWatts();
    if (!std::isnan(watts))
        lines.push_back(watts >= 0 ? tr("player/stats_power", decimal(watts, 2)) : tr("player/stats_charging", decimal(-watts, 2)));
    // Memory in use of what TWNS may have (the process counts its whole heap
    // as used from the start, so the heap's figure shows what really changes).
    sysstats::Memory mem = sysstats::memoryLately();
    uint64_t used = mem.heapUsed;
    uint64_t total = mem.processTotal ? mem.processTotal : mem.heapTotal;
    lines.push_back(total ? tr("player/stats_memory", std::to_string(used >> 20), std::to_string(total >> 20))
                          : tr("player/stats_memory", "–", "–"));  // not measured yet
    static_cast<StatsPanel*>(statsPanel)->setLines(lines);
    // Top centre of the picture, between the back arrow and the top right buttons; lower
    // down when the picture is too narrow for that.
    // Beside the chat with the settings open the free part ends left of the panel, like
    // play / pause.
    float w = 1280 - video->getMarginLeft() - video->getMarginRight();  // before the layout catches up
    statsPanel->setPositionLeft(std::max(0.0f, (w - StatsPanel::WIDTH) / 2));
    // With the settings open the top buttons are hidden, so it stays up there.
    constexpr float TOP_BUTTONS = 400;  // five of them on the right
    statsPanel->setPositionTop(settingsList || w - StatsPanel::WIDTH >= 2 * TOP_BUTTONS ? 24 : 100);
    if (speedWindow) statsPanel->setPositionTop(speedWindow->bottom() + 8);  // what each speed costs stays in sight
}

// Live only, and only while the info panel is on screen (nothing runs when it is hidden):
// the time since the stream began, every second, and the delay behind the broadcast,
// asked again every 4 s (one small playlist request).
double PlayerActivity::currentDelay() {
    if (!request.live || rewinding) return -1;
    auto& p = MpvPlayer::instance();
    if (!p.playsLive()) return -1;  // the recording still plays while the live stream is being opened
    double start = low_latency::startTime();
    if (start <= 0 || p.state() != MpvPlayer::State::Playing) return -1;
    // By Twitch's clock only: the console clock is ~1 s off, and a
    // delay measured by it in the first seconds became a "smallest" that could never be
    // reached again, so the speed-up kept chasing it. Unknown until then.
    double now = low_latency::twitchNow();
    if (now <= 0) return -1;
    double delay = now - (start + p.position());
    return delay > -5 && delay < 600 ? std::max(0.0, delay) : -1;
}

// Frames per second of the quality playing, from its name ("720p60" = 60, "480p" = 30).
double PlayerActivity::streamFps() const {
    if (variant < 0 || variant >= (int)playlist.variants.size()) return 30;
    const auto& name = playlist.variants[variant].name;
    size_t p = name.find('p');
    int fps = p == std::string::npos ? 0 : std::atoi(name.c_str() + p + 1);
    return fps >= 20 && fps <= 120 ? fps : 30;
}

// Shown while Twitch is late, and for a moment after: the figure comes and goes
// with each piece. With the controls hidden it stands in the corner of the picture.
void PlayerActivity::updateLateNotice() {
    constexpr Time LINGER = 2000000;
    const Time now = getCPUTimeUsec();
    // Waiting for data counts as well: that is what Twitch's lateness leads to.
    const auto state = MpvPlayer::instance().state();
    const bool playing = request.live && !rewinding && (state == MpvPlayer::State::Playing || state == MpvPlayer::State::Loading);
    twitchLate = playing ? low_latency::twitchLate() : 0;
    if (twitchLate > 0) {
        if (!lateSince) {
            lateSince = now;
            latestTwitch = 0;
            brls::Logger::info("live: Twitch is {:.1f} s late with new pieces", twitchLate);
        }
        lateSeenAt = now;
        latestTwitch = std::max(latestTwitch, twitchLate);
    } else if (lateSince && (now - lateSeenAt > LINGER || !playing)) {
        brls::Logger::info("live: Twitch is on time again, was late for {} s, at most {:.1f} s", (lateSeenAt - lateSince) / 1000000, latestTwitch);
        lateSince = 0;
    }
    // An ending broadcast is not late: nothing more comes.
    const Visibility want = lateSince && !keyboard && !raidBanner && !low_latency::twitchEnding() ? Visibility::VISIBLE : Visibility::GONE;
    if (lateNotice->getVisibility() != want) lateNotice->setVisibility(want);
    if (want == Visibility::GONE) return;
    auto* notice = static_cast<LateNotice*>(lateNotice);
    if (twitchLate > 0) notice->setSeconds((int)std::lround(twitchLate));
    const bool panelShown = overlay->getVisibility() == Visibility::VISIBLE;
    const float bottom = (panelShown ? std::round(overlay->getHeight() * controlsShown) : 0) + LateNotice::EDGE;
    // A chat over the video in this corner: beside it.
    float place = video->getX() + video->getWidth() - LateNotice::EDGE;
    if (!besideMode && chatPanel->getVisibility() == Visibility::VISIBLE && chatPanel->getX() < place &&
        chatPanel->getX() + chatPanel->getWidth() >= place && chatPanel->getY() + chatPanel->getHeight() > 720 - bottom - LateNotice::HEIGHT &&
        chatPanel->getY() < 720 - bottom)
        place = chatPanel->getX() - LateNotice::EDGE;
    const float right = 1280 - place;
    if (bottom != lateBottom) lateNotice->setPositionBottom(lateBottom = bottom);
    if (right != lateRight) lateNotice->setPositionRight(lateRight = right);
}

// In the middle of the picture, right above the info panel.
void PlayerActivity::updateSwipeTip() {
    constexpr Time SHOWN = 6000000;
    constexpr float ABOVE = LateNotice::EDGE;
    const Time now = getCPUTimeUsec();
    if (!isRecording()) {
        swipeTipTold = false;
        swipeTipUntil = 0;
    } else if (!swipeTipTold && !MpvPlayer::instance().playsLive() && MpvPlayer::instance().state() == MpvPlayer::State::Playing && !MpvPlayer::instance().opening()) {
        swipeTipTold = true;
        swipeTipUntil = now + SHOWN;
    }
    const bool shown = now < swipeTipUntil && !settingsList && !speedWindow && !keyboard && !raidBanner && !shareBanner;
    const Visibility want = shown ? Visibility::VISIBLE : Visibility::GONE;
    if (swipeTip->getVisibility() != want) swipeTip->setVisibility(want);
    if (!shown) return;
    const bool panelShown = overlay->getVisibility() == Visibility::VISIBLE;
    const float bottom = (panelShown ? std::round(overlay->getHeight() * controlsShown) : MINI_LINE_H) + ABOVE;
    float left = video->getX(), right = left + video->getWidth();
    // A chat over the video at this height: beside it.
    if (!besideMode && chatPanel->getVisibility() == Visibility::VISIBLE && chatPanel->getY() < 720 - bottom &&
        chatPanel->getY() + chatPanel->getHeight() > 720 - bottom - LateNotice::HEIGHT)
        (chatLeft ? left : right) = chatLeft ? chatPanel->getX() + chatPanel->getWidth() : chatPanel->getX();
    swipeTip->setPositionBottom(bottom);
    swipeTip->setPositionLeft(std::round((left + right - swipeTip->getWidth()) / 2));
}

// The smallest delay came out under 1 s though the picture never was that close.
// Right after a start Twitch's "now" is still estimated too early and grows with the next
// pieces, and mpv says it plays before the picture moves: both make the first delays too
// small. So it is measured on a moving picture only, and follows the estimate.
void PlayerActivity::measureFloor(double delay) {
    constexpr Time SETTLE = 2000000;
    constexpr double LEAST = 1.2;  // low latency never starts nearer
    // The first stream after the app starts opened at 4.3 to 4.8 s and stayed there,
    // its own smallest delay. Low latency gets nearer than this, with longer pieces less so.
    constexpr double USUAL = 2.5, USUAL_PIECE = 2, FOR_LONGER = 1.4;
    const Time now = getCPUTimeUsec();
    const double clock = low_latency::twitchNow() - now / 1e6;
    if (delayFloor >= 0) delayFloor += clock - delayClock;
    delayClock = clock;
    if (!movingSince || now - movingSince < SETTLE) return;
    if (delayFloor < 0 || delay < delayFloor) delayFloor = delay;
    delayFloor = std::max(delayFloor, LEAST);
    if (Settings::instance().get<bool>(key::LOW_LATENCY, true) && low_latency::piecesAhead()) {
        const double most = USUAL + std::max(0.0, low_latency::pieceSeconds() - USUAL_PIECE) * FOR_LONGER;
        delayFloor = std::min(delayFloor, most);
    }
}

// What the delay after the first opening is made of, once the picture has moved long
// enough for Twitch's "now" to settle.
void PlayerActivity::tellFirstOpening(double delay) {
    constexpr Time SETTLE = 2000000;
    const Time now = getCPUTimeUsec();
    if (!firstOpening.asked || delay < 0 || !movingSince || now - movingSince < SETTLE) return;
    const FirstOpening f = std::exchange(firstOpening, {});
    const auto& p = MpvPlayer::instance();
    const auto& s = p.openingSteps();
    if (loadCount != 1) return brls::Logger::info("opening: opened {} times, not told in parts", loadCount);
    const auto ms = [](Time from, Time to) { return from && to ? std::to_string((to - from) / 1000) : std::string("?"); };
    brls::Logger::info("opening: from the tap, ms: list of qualities {}, asked to open {}, file open {}, first picture decoded {}, ready {}, moves {}",
                       ms(f.asked, f.listed), ms(f.asked, s.asked), ms(f.asked, s.loaded), ms(f.asked, s.decoded), ms(f.asked, s.ready), ms(f.asked, s.moved));
    const double pieceAge = low_latency::twitchNow() - (now - s.asked) / 1e6 - low_latency::startTime();
    brls::Logger::info("opening: delay {:.1f} s = the piece it starts on began {:.1f} s before mpv was asked + {:.1f} s until the picture moved + "
                       "{:.1f} s lost since; buffer {:.1f} s when it moved, {:.1f} s now, Twitch late by {:.1f} s",
                       delay, pieceAge, (s.moved - s.asked) / 1e6, delay - pieceAge - (s.moved - s.asked) / 1e6, s.buffer, p.bufferedAhead(), low_latency::twitchLate());
}

void PlayerActivity::catchUp() {
    // After the player stopped to load more, live playback stays that much further
    // behind. Play a little faster (sound keeps its pitch) until back near the smallest
    // delay seen since playback (re)started, but only while there is buffer to spare.
    // Far behind, reconnect to the live edge instead. All limits are settings
    // (player › Розширене). Not after a long pause: that was the viewer's choice.
    if (isRecording()) {
        movingSince = 0;
        return keepRecordingSpeed();
    }
    auto& p = MpvPlayer::instance();
    double start = low_latency::startTime();
    if (p.opening() || p.state() != MpvPlayer::State::Playing || start != delayStart) movingSince = 0;
    else if (!movingSince) movingSince = getCPUTimeUsec();
    if (start != delayStart) {
        delayStart = start;
        if (start > 0) {  // 0 until the first piece is asked for
            if (!keepFloor) delayFloor = -1;
            keepFloor = false;
        }
    }
    double d = currentDelay();
    tellFirstOpening(d);
    auto& st = Settings::instance();
    if (d < 0 || !st.get<bool>(key::CATCHUP, true)) {
        if (p.speed() != 1.0 && p.state() == MpvPlayer::State::Playing) p.setSpeed(1.0);
        return;
    }
    measureFloor(d);
    if (delayFloor < 0) return;
    double buffer = p.bufferedAhead();
    double behind = d - delayFloor;
    double from = st.get<int>(key::CATCHUP_FROM, 10) / 10.0, to = st.get<int>(key::CATCHUP_TO, 4) / 10.0;
    double bufferOn = st.get<int>(key::CATCHUP_BUFFER_ON, 14) / 10.0, bufferOff = st.get<int>(key::CATCHUP_BUFFER_OFF, 8) / 10.0;
    int jump = st.get<int>(key::LIVE_JUMP, 8);  // under 4: off
    // With nothing newer to show, opening the stream again only stops the picture.
    const bool far = jump >= 4 && behind >= jump, jumpHelps = far && behind - twitchLate >= jump;
    if (far && !jumpHelps && !waitingForTwitch)
        brls::Logger::info("live: {:.1f} s behind, {:.1f} s of them Twitch's own, not reconnecting", d, twitchLate);
    waitingForTwitch = far && !jumpHelps;
    if (jumpHelps) {
        Time now = getCPUTimeUsec();
        if (now - lastLiveJumpUs < 20000000LL) return;
        lastLiveJumpUs = now;
        brls::Logger::info("live: {:.1f} s behind (smallest {:.1f} s), reconnecting to the live edge", d, delayFloor);
        reconnectLive();
        // Opened again while Twitch is late, the delay counts its lateness too; the
        // smallest one from before is still what to come back to.
        keepFloor = twitchLate > 0;
    } else if (p.speed() == 1.0 && behind > from && buffer >= bufferOn) {
        // N frames of the stream skipped per second: 1 + N / frame rate.
        int frames = std::clamp(st.get<int>(key::CATCHUP_FRAMES, CATCHUP_FRAMES_DEFAULT), 1, 5);
        double speed = 1.0 + frames / streamFps();
        brls::Logger::info("live: catching up, skipping {} frames/s (delay {:.1f} s, smallest {:.1f} s, buffer {:.1f} s)",
                           frames, d, delayFloor, buffer);
        p.setSpeed(speed, true);
    } else if (p.speed() != 1.0 && (behind <= to || buffer < bufferOff)) {
        brls::Logger::info("live: normal speed (delay {:.1f} s, buffer {:.1f} s)", d, buffer);
        p.setSpeed(1.0);
    }
}

// Opens the live stream again from its edge: the same quality address while it is
// under 5 minutes old, else a fresh one from Twitch.
void PlayerActivity::reconnectLive() {
    keepFloor = false;
    if (variant >= 0 && variant < (int)playlist.variants.size() && getCPUTimeUsec() - playlistAtUs < 300000000LL) {
        brls::Logger::info("live: reconnect to the same quality address");
        openLive(variant);
    } else {
        loadPlaylist();
    }
}

void PlayerActivity::updateLiveStats() {
    if (!liveStats) return;
    bool show = !rewinding && streamStart > 0;
    Visibility want = show ? Visibility::VISIBLE : Visibility::GONE;
    if (liveStats->getVisibility() != want) liveStats->setVisibility(want);
    bool panelShown = controlsShown > 0 && overlay && overlay->getVisibility() == Visibility::VISIBLE;
    // With the log on the delay is also measured while the panel is hidden (one small
    // playlist request every 4 s), for the "stats:" line.
    if (!show || (!panelShown && !statsShown() && !sysstats::running())) return;
    if (panelShown) {
        long up = std::max(0L, (long)std::time(nullptr) - (long)streamStart);
        char text[32];
        std::snprintf(text, sizeof text, "%ld:%02ld:%02ld", up / 3600, up / 60 % 60, up % 60);
        if (uptimeLabel->getFullText() != text) uptimeLabel->setText(text);
    }
    double now = (double)brls::getCPUTimeUsec() / 1e6;
    // The delay of the picture on screen, from the broadcast time of the piece playback
    // started on; once a second, no request.
    double exact = currentDelay();
    if (exact >= 0 && now - latencyShownAt >= 0.1) {
        latencyShownAt = now;
        latencyLabel->setText(tr("player/latency", decimal(exact)));
        sysstats::setLatency(exact);
    }
    // The age of Twitch's newest piece (statistics panel; also the delay when the
    // exact one is not known): from the list the local server keeps fetching anyway,
    // otherwise one small playlist request every 4 s.
    if (exact >= 0 && !statsShown()) return;
    double edge = low_latency::newestEdge(), twitch = low_latency::twitchNow();
    if (edge > 0 && twitch > 0) {
        edgeAge = std::max(0.0, twitch - edge);
        return;
    }
    if (latencyBusy || now - latencyAskedAt < 4) return;
    if (variant < 0 || variant >= (int)playlist.variants.size()) return;
    if (MpvPlayer::instance().state() != MpvPlayer::State::Playing) return;
    latencyBusy = true;
    latencyAskedAt = now;
    std::string url = playlist.variants[variant].url;
    fetch<double>(
        alive, [url]() { return liveEdgeAge(url); },
        [this](const double& age, const std::string&) {
            latencyBusy = false;
            if (age < 0 || age > 600) return;
            edgeAge = age;
            if (currentDelay() >= 0) return;
            // The picture is behind the newest piece by what is downloaded but not shown yet.
            double delay = age + MpvPlayer::instance().bufferedAhead();
            latencyLabel->setText(tr("player/latency", decimal(delay)));
            sysstats::setLatency(delay);
        });
}

void PlayerActivity::findStreamRecording() {
    // The newest archive of the channel that records the current broadcast.
    std::string login = request.login;
    using Found = std::pair<twitch::Video, std::string>;  // the recording, the stream's start time
    fetch<Found>(
        alive,
        [login]() {
            auto users = twitch::helix::users({}, {login});
            if (users.empty()) return Found{};
            auto streams = twitch::helix::streamsByUser({users[0].id});
            if (streams.empty()) return Found{};
            for (auto& v : twitch::helix::videos(users[0].id, 3).list)
                if (v.streamId == streams[0].id) return Found{v, streams[0].startedAt};
            return Found{twitch::Video{}, streams[0].startedAt};  // no recording: still the start time
        },
        [this](const Found& f, const std::string&) {
            if (!f.second.empty()) streamStart = twitch::parseIsoTime(f.second);
            if (f.first.id.empty()) return;
            vodId = f.first.id;
            if (streamStart <= 0) streamStart = twitch::parseIsoTime(f.first.createdAt);
            showRewindButton(true);
        });
}

// Shows or hides the rewind button; hidden it can't take the focus either.
void PlayerActivity::showRewindButton(bool show) {
    bool hadFocus = Application::getCurrentFocus() == rewindButton;
    rewindButton->setVisibility(show ? Visibility::VISIBLE : Visibility::GONE);
    rewindButton->setFocusable(show);
    if (hadFocus && !show) Application::giveFocus(playButton);
}

void PlayerActivity::startRewind() {
    if (vodId.empty()) return;
    playRecording(-1);  // starts two minutes before the end of what is recorded
}

void PlayerActivity::playRecording(double at) {
    rewinding = true;
    vodLength = 0;
    // A recording is watched without offers; this one comes back with the broadcast.
    postponeShare();
    showRewindButton(false);
    liveBadge->setVisibility(Visibility::GONE);
    recordBadge->setVisibility(Visibility::VISIBLE);
    showSeekRow(true);
    liveButton->setVisibility(Visibility::VISIBLE);
    seekBar->setFocusable(true);
    liveButton->setFocusable(true);
    // Left / right on the bar seek, so the button beside it is one step down.
    seekBar->setCustomNavigationRoute(FocusDirection::DOWN, liveButton);
    liveButton->setCustomNavigationRoute(FocusDirection::UP, seekBar);
    static_cast<SeekBar*>(seekBar)->remainingOnRight = true;
    loadVod(at);
    showOverlay(false);
    Application::giveFocus(seekBar);
}

namespace {
// The recording of a running broadcast, ready for mpv. Twitch marks its growing playlist as one
// that only grows (EVENT), and ffmpeg reads it again by itself. Without the mark it would be
// treated like a live stream (no seeking, starts at the end), so then it is given absolute piece addresses and an end mark, and
// saved as a local .m3u8 file (ffmpeg won't take a playlist from memory); its length
// is the sum of the pieces.
struct VodLoad {
    twitch::playback::Playlist playlist;
    std::string source;
    double length = 0;
    int variant = 0;  // index of the quality used
    bool ended = false;  // the broadcast is over: nothing will be added
    bool grows = false;  // `source` is Twitch's own list, which the player reads again
};

/// The seconds in a list of pieces.
double recordedLength(const std::string& list) {
    const std::string mark = "#EXTINF:";
    double sum = 0;
    for (size_t at = list.find(mark); at != std::string::npos; at = list.find(mark, at)) sum += std::atof(list.c_str() + (at += mark.size()));
    return sum;
}

VodLoad prepareVod(const std::string& id, const std::string& quality) {
    VodLoad out;
    out.playlist = twitch::playback::vod(id);
    const auto* v = twitch::playback::pick(out.playlist, quality);
    if (!v && !out.playlist.variants.empty()) v = &out.playlist.variants[0];
    if (!v) throw std::runtime_error("no variants");
    out.variant = (int)(v - out.playlist.variants.data());
    auto r = http::get(v->url);
    if (!r.ok()) throw std::runtime_error("vod playlist HTTP " + std::to_string(r.status));
    std::string base = v->url.substr(0, v->url.find('?'));
    base = base.substr(0, base.rfind('/') + 1);
    out.length = recordedLength(r.body);
    std::string text;
    text.reserve(r.body.size() + r.body.size() / 2);
    size_t pos = 0;
    while (pos < r.body.size()) {
        size_t end = r.body.find('\n', pos);
        if (end == std::string::npos) end = r.body.size();
        std::string line = r.body.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("#EXT-X-PLAYLIST-TYPE", 0) == 0) line = "#EXT-X-PLAYLIST-TYPE:VOD";
        if (line.rfind("#EXT-X-ENDLIST", 0) == 0) out.ended = true;
        // Relative addresses made whole: the pieces and the fMP4 header.
        if (line.rfind("#EXT-X-MAP:", 0) == 0) {
            size_t uri = line.find("URI=\"");
            if (uri != std::string::npos && line.find("://", uri) == std::string::npos) line.insert(uri + 5, base);
        }
        if (!line.empty() && line[0] != '#' && line.find("://") == std::string::npos) line = base + line;
        text += line;
        text += '\n';
    }
    // A list that says it only grows can be played and searched while it does.
    if (!out.ended && r.body.find("#EXT-X-PLAYLIST-TYPE:EVENT") != std::string::npos) {
        out.source = v->url;
        out.grows = true;
        return out;
    }
    if (!out.ended) text += "#EXT-X-ENDLIST\n";
    // Two files in turn: the player may still hold the one it is playing, and the Switch
    // will not let another handle rewrite an open file ("can't write" → went live).
    static std::atomic<int> turn{0};
    std::string path;
    bool written = false;
    for (int attempt = 0; attempt < 2 && !written; attempt++) {
        std::string name = (turn++ % 2) ? "rewind-b.m3u8" : "rewind-a.m3u8";
#ifdef __SWITCH__
        path = place::configFolder("") + "/" + name;  // no "sdmc:" (ffmpeg would read it as a protocol)
#else
        path = configDir() + "/" + name;
#endif
        std::ofstream file(path, std::ios::trunc | std::ios::binary);
        file << text;
        file.flush();
        written = file.good();
    }
    if (!written) throw std::runtime_error("can't write " + path);
    out.source = path;
    return out;
}
}  // namespace

// Mpv learns the length of a growing recording only as it reads the new pieces. The
// seek bar and the seeking need all that is recorded, as after an hour of watching there may be
// an hour more.
void PlayerActivity::askVodLength() {
    constexpr Time EVERY = 30000000;
    const Time now = getCPUTimeUsec();
    if (!vodGrows || askingVodLength || now - vodLengthAt < EVERY) return;
    vodLengthAt = now;
    askingVodLength = true;
    fetch<double>(
        alive, [url = vodUrl]() { auto r = http::get(url); return r.ok() ? recordedLength(r.body) : 0.0; },
        [this, url = vodUrl](const double& length, const std::string&) {
            askingVodLength = false;
            if (rewinding && !reloadingVod && vodGrows && url == vodUrl) MpvPlayer::instance().setRecorded(length);
        });
}

void PlayerActivity::loadVod(double at) {
    retryWaiting = 0;
    reopenOnPlay = openLiveOnPlay = false;
    reloadingVod = true;
    vodReady = false;
    vodFrom = at;
    PlayCenter::fetching = true;
    ++vodWaitToken;
    if (at >= 0) {
        status->setText(tr("player/vod_asking"));
        status->setVisibility(Visibility::VISIBLE);
    }
    std::string id = vodId;
    double before = vodLength;
    std::string quality = wantedQuality();
    fetch<VodLoad>(
        alive, [id, quality]() { return prepareVod(id, quality); },
        [this, at, before, quality](const VodLoad& v, const std::string& error) {
            PlayCenter::fetching = false;
            reloadingVod = false;
            if (!rewinding) return;
            if (!error.empty() || v.source.empty()) {
                // One refused connection is no reason to leave the recording: the place is kept
                // and tried again.
                if (retryPlayback()) return;
                retries = 0;  // the broadcast starts with tries of its own
                return goLive();
            }
            if (quality != wantedQuality()) return loadVod(at);  // docked or undocked meanwhile
            if (pausedMeanwhile()) {
                status->setVisibility(Visibility::GONE);
                return;
            }
            // How far behind the broadcast this place is (Twitch writes the recording
            // a couple of minutes late, so its end is not the live edge).
            double lag = streamStart > 0 && at >= 0 ? (double)std::time(nullptr) - streamStart - at : -1;
            brls::Logger::info("rewind: recording {:.0f} s (was {:.0f} s), from {:.0f} s, {:.0f} s behind live", v.length, before, at, lag);
            vodLength = v.length;
            if (at >= 0) {
                // Live only when the recording is less than 30 s behind the broadcast
                // (without the start time: less than 30 s left in the fresh recording).
                if (lag >= 0 ? lag < 30 : v.length - at < 30) return goLive();
                // The recording has not grown yet: wait and ask Twitch again.
                // After the end of the broadcast it never will: «Наживо» says it is over.
                if (v.length - at < 10) return v.ended ? goLive() : waitForRecording(at, 10);
            }
            status->setVisibility(Visibility::GONE);
            playlist = v.playlist;
            variant = v.variant;
            marginB = -1;  // a vertical picture has margins of its own
            updateChatBottom();
            double start = at >= 0 ? at : std::max(0.0, v.length - 120);
            vodGrows = v.grows;
            vodUrl = v.source;
            vodPosAt = vodLengthAt = getCPUTimeUsec();
            MpvPlayer::instance().load(v.source, false, start, "", v.grows);
            // Mpv tells the length of a growing list only as far as it has loaded.
            if (v.grows) MpvPlayer::instance().setRecorded(v.length);
            keepRecordingSpeed();
        });
}

// The recording ends where Twitch has written it so far: the spinner stays, with what
// is going on and a countdown to the next request under it.
void PlayerActivity::waitForRecording(double at, int seconds) {
    reloadingVod = true;
    PlayCenter::fetching = true;
    status->setText(tr("player/vod_waiting") + "\n" + tr("player/vod_next_try", std::to_string(seconds)));
    status->setVisibility(Visibility::VISIBLE);
    int token = ++vodWaitToken;
    std::weak_ptr<bool> weak = alive;
    brls::delay(1000, [this, weak, token, at, seconds]() {
        if (!weak.lock() || token != vodWaitToken || !rewinding) return;
        if (seconds > 1) waitForRecording(at, seconds - 1);
        else loadVod(at);
    });
}

void PlayerActivity::goLive() {
    rewinding = false;
    reopenOnPlay = playWanted = reopening = false;
    setRecordingSpeed(1);
    reloadingVod = false;
    ++vodWaitToken;
    status->setVisibility(Visibility::GONE);
    recordBadge->setVisibility(Visibility::GONE);
    liveBadge->setVisibility(Visibility::VISIBLE);
    showSeekRow(false);
    liveButton->setVisibility(Visibility::GONE);
    seekBar->setFocusable(false);
    liveButton->setFocusable(false);
    showRewindButton(!vodId.empty());
    if (Application::getCurrentFocus() == seekBar || Application::getCurrentFocus() == liveButton)
        Application::giveFocus(playButton);
    loadPlaylist();
}

bool PlayerActivity::onTop() { return Application::getActivitiesStack().back() == this; }

void PlayerActivity::exitPlayer() {
    if (leaving) return;  // already on the way: the raid's move, or B twice
    if (!onTop()) {  // popActivity() would take away what lies over it, and this one could not be left again
        brls::Logger::warning("player: not leaving, another screen lies over it ({})", Application::getLastPress());
        return;
    }
    // Leaving still stops the screen for 0.3 to 0.7 s; the log tells the steps.
    const Time pressed = getCPUTimeUsec();
    leaving = true;
    Application::popActivity(TransitionAnimation::FADE, [pressed]() {
        const Time faded = getCPUTimeUsec();
        auto stack = Application::getActivitiesStack();
        if (!stack.empty())
            if (auto* main = dynamic_cast<MainActivity*>(stack.back())) main->refreshAfterPlayer();
        const Time refreshed = getCPUTimeUsec();
        // Twice: the task of the next turn of the main loop, after the page was drawn once.
        brls::sync([=]() {
            brls::sync([=]() {
                brls::Logger::info("player: left: fading {} ms, the page under it made again {} ms, player closed and page drawn {} ms",
                                   (faded - pressed) / 1000, (refreshed - faded) / 1000, (getCPUTimeUsec() - refreshed) / 1000);
            });
        });
    });
    brls::Logger::info("player: leaving ({}), the first step took {} ms", Application::getLastPress(), (getCPUTimeUsec() - pressed) / 1000);
}

void PlayerActivity::openChannelPage() {
    std::string login = request.login;
    if (login.empty() || leaving || !onTop()) return;
    leaving = true;
    Application::popActivity(TransitionAnimation::NONE, [login]() { nav::openChannel(login); });
}

}  // namespace twns
