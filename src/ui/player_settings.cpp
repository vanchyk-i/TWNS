#include "ui/player_activity.hpp"

#include "core/http.hpp"
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "core/sysstats.hpp"
#include "core/watch_stats.hpp"
#include "player/low_latency.hpp"
#include "player/mpv_player.hpp"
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
#include "ui/navigation.hpp"
#include "ui/player_widgets.hpp"
#include "ui/rewards_view.hpp"
#include "ui/settings_items.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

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

// The stream's own quality sends more pictures than the Switch shows.
bool PlayerActivity::tooFast(const twitch::playback::Variant& v) const {
    constexpr double SURELY = 5;  // Twitch's number is an average
    return v.source && !v.audioOnly && sourceFps > MpvPlayer::SCREEN_FPS + SURELY;
}

// «1080p60*» in place of «1080p60 (source)»: only here, the frame rate is read from the name.
std::string PlayerActivity::qualityLabel(const twitch::playback::Variant& v) const {
    if (v.audioOnly) return tr("quality/audio");
    return tooFast(v) ? v.name.substr(0, v.name.find(' ')) + "*" : v.name;
}

std::vector<SettingItem> PlayerActivity::settingsRoot() {
    auto changed = [this]() { applyLayout(); };
    std::vector<SettingItem> items;

    SettingItem quality = si::group(tr("settings/quality"), "play", nullptr, [this]() {
        if (variant < 0 || variant >= (int)playlist.variants.size()) return std::string();
        auto& v = playlist.variants[variant];
        return qualityLabel(v);
    });
    quality.kind = SettingItem::Kind::Choice;
    quality.children = nullptr;
    // A list from the best down, as the stream gives it.
    for (size_t k = 0; k < playlist.variants.size(); k++) {
        auto& v = playlist.variants[k];
        quality.options.push_back({std::to_string(k), qualityLabel(v)});
        if (tooFast(v)) quality.optionsNote = tr("quality/note_fps", std::lround(sourceFps));
    }
    quality.getValue = [this]() { return std::to_string(variant); };
    quality.setValue = [this](const std::string& value) {
        int index = std::atoi(value.c_str());
        if (index == variant || index < 0 || index >= (int)playlist.variants.size()) return;
        auto& v = playlist.variants[index];
        chosenQuality = v.audioOnly ? "audio" : v.name;
        switchVariant(index);
    };
    quality.detail = nullptr;
    quality.description = tr("settings_desc/player_quality");
    items.push_back(quality);

    // Volume of this viewing; every video starts with the default from the settings.
    SettingItem volume;
    volume.kind = SettingItem::Kind::Choice;
    volume.slider = true;
    volume.title = tr("settings/volume");
    volume.options = si::volumeSteps();
    volume.getValue = []() { return std::to_string(MpvPlayer::instance().volume() / 10 * 10); };
    volume.setValue = [](const std::string& v) { MpvPlayer::instance().setVolume(std::atoi(v.c_str())); };
    volume.description = tr("settings_desc/player_volume");
    volume.resetTo = []() { return std::to_string(si::volumeDefault()); };  // back to the volume from «Опції»
    items.push_back(volume);

    items.push_back(si::audioProcessing(volume));

    auto chatGroup = si::group(tr("settings/chat"), "chat", [changed]() { return si::chat(changed); });
    chatGroup.description = tr("settings_desc/player_chat");
    items.push_back(chatGroup);

    // «Розширене»: live delay.
    auto advanced = si::group(tr("settings/advanced"), "settings", [this]() {
        SettingItem delay;
        delay.kind = SettingItem::Kind::Choice;
        delay.slider = true;
        delay.title = tr("settings/live_delay");
        for (int n = 1; n <= 5; n++) delay.options.push_back({std::to_string(n), "~" + tr("common/seconds", n * 2)});
        delay.intValue = true;
        delay.intDefault = 2;
        delay.visible = []() { return !Settings::instance().get<bool>(key::LOW_LATENCY, true); };
        SettingItem lowLatency;
        lowLatency.kind = SettingItem::Kind::Toggle;
        lowLatency.title = tr("settings/low_latency");
        lowLatency.key = key::LOW_LATENCY;
        lowLatency.boolDefault = true;
        lowLatency.description = tr("settings_desc/low_latency");
        lowLatency.relayout = true;
        delay.key = key::LIVE_DELAY;
        delay.description = tr("settings_desc/live_delay");
        // Fine-tuning of live playback, for finding values on a console.
        auto catchOn = []() { return Settings::instance().get<bool>(key::CATCHUP, true); };
        auto seconds = [](int tenths) { return tr("common/seconds", decimal(tenths / 10.0)); };
        // These are read when a stream opens: a change reopens it.
        auto restart = [this]() { restartLater(); };
        for (auto* item : {&lowLatency, &delay}) item->onChanged = restart;
        SettingItem restartMode;
        restartMode.kind = SettingItem::Kind::Choice;
        restartMode.title = tr("settings/restart_on_change");
        restartMode.description = tr("settings_desc/restart_on_change");
        restartMode.key = key::RESTART_ON_CHANGE;
        restartMode.stringDefault = "now";
        restartMode.options = {{"now", tr("settings/restart_now")},
                               {"close", tr("settings/restart_close")},
                               {"off", tr("settings/off")}};
        SettingItem catchUpItem;
        catchUpItem.kind = SettingItem::Kind::Toggle;
        catchUpItem.title = tr("settings/catchup");
        catchUpItem.key = key::CATCHUP;
        catchUpItem.boolDefault = true;
        catchUpItem.description = tr("settings_desc/catchup");
        catchUpItem.relayout = true;
        auto speed = si::tenthsSlider("catchup_speed", key::CATCHUP_FRAMES, 1, 5, 1, CATCHUP_FRAMES_DEFAULT,
                                  [](int n) { return tr(n == 1 ? "settings/frames_1" : n < 5 ? "settings/frames_2" : "settings/frames_5", n); },
                                  catchOn);
        // While catching up, a new count applies at once.
        speed.onChanged = [this]() {
            auto& p = MpvPlayer::instance();
            if (isRecording() || p.speed() == 1.0) return;
            int frames = std::clamp(Settings::instance().get<int>(key::CATCHUP_FRAMES, CATCHUP_FRAMES_DEFAULT), 1, 5);
            brls::Logger::info("live: catching up, now skipping {} frames/s", frames);
            p.setSpeed(1.0 + frames / streamFps(), true);
        };
        auto from = si::tenthsSlider("catchup_from", key::CATCHUP_FROM, 0, 30, 2, 10, seconds, catchOn);
        auto to = si::tenthsSlider("catchup_to", key::CATCHUP_TO, 0, 20, 2, 4, seconds, catchOn);
        auto bufOn = si::tenthsSlider("catchup_buffer_on", key::CATCHUP_BUFFER_ON, 10, 30, 2, 14, seconds, catchOn);
        auto bufOff = si::tenthsSlider("catchup_buffer_off", key::CATCHUP_BUFFER_OFF, 0, 20, 2, 8, seconds, catchOn);
        auto jump = si::tenthsSlider("live_jump", key::LIVE_JUMP, 3, 20, 1, 8,
                                 [](int s) { return s < 4 ? tr("settings/off") : tr("common/seconds", s); }, catchOn);
        SettingItem stats;
        stats.kind = SettingItem::Kind::Toggle;
        stats.title = tr("settings/playback_stats");
        stats.key = key::PLAYBACK_STATS;
        stats.boolDefault = false;
        stats.description = tr("settings_desc/playback_stats");
        std::weak_ptr<bool> weak = alive;
        stats.onChanged = [this, weak]() {
            if (weak.lock()) updateStatsPanel();
        };
        return std::vector<SettingItem>{lowLatency, delay, restartMode,
                                        catchUpItem, speed, from, to, bufOn, bufOff, jump, stats};
    });
    advanced.description = tr("settings_desc/player_advanced");
    items.push_back(advanced);
    return items;
}

void PlayerActivity::openSettings() {
    if (settingsList) return;
    auto* list = new SettingsList(tr("player/settings"), settingsRoot(), true);
    list->setRebuild([this]() { return settingsRoot(); });
    showSettingsList(list);
}

void PlayerActivity::openChatSettings() {
    if (settingsList) return;
    auto items = settingsRoot();
    size_t chatIndex = 0;
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].title == tr("settings/chat")) chatIndex = i;
    auto* list = new SettingsList(tr("player/settings"), std::move(items), true);
    list->setRebuild([this]() { return settingsRoot(); });
    list->openGroup(chatIndex);
    bool overlayMode = Settings::instance().get<std::string>(key::CHAT_MODE, "overlay") == "overlay";
    list->openGroup(overlayMode ? 1 : 0);  // «Чат біля відео», «Чат поверх відео»
    showSettingsList(list);
}

// The channel's rewards in the same side panel as the chat settings.
void PlayerActivity::openRewards() {
    if (settingsList || request.login.empty()) return;
    SettingItem view;
    view.kind = SettingItem::Kind::Custom;
    std::string login = request.login;
    // The panel's arrow and B go back inside the view first (a reward's own screen).
    auto made = std::make_shared<RewardsView*>(nullptr);
    view.makeView = [login, made]() { return *made = new RewardsView(login); };
    auto* list = new SettingsList(tr("rewards/title"), {view}, true);
    if (RewardsView* rv = *made) {
        rv->onWrite = [this, weak = std::weak_ptr<bool>(alive)](const twitch::points::Reward& r) {
            brls::sync([this, weak, r]() {
                if (!weak.lock()) return;
                closeSettings();  // the panel the button is in
                Writing text;
                text.reward = r;
                write(std::move(text));
            });
        };
        rv->onTitle = [list](const std::string& title) { list->setHeader(title); };
        list->onBack = [rv]() { return rv->back(); };
    }
    showSettingsList(list, "rewards panel opened");
}

// The size of the chat's text beside the keyboard, in a small window next to the chat.
void PlayerActivity::openChatFont() {
    if (settingsList || !keyboard) return;
    fontMenu = true;
    auto size = si::chatFont(key::CHAT_FONT_KEYBOARD, [this]() {
        applyLayout();
        showSideNote();
    });
    showSettingsList(new SettingsList(tr("settings/chat"), {size}, true), "chat text size opened");
}

// The whole height at the right edge; only the text size stands beside the chat's button.
void PlayerActivity::placeSettings() {
    constexpr float FONT_MENU_H = 216, CHAT_TOP = KeyboardPane::SIDE_WIDTH * 9 / 16;  // under the picture
    settingsHolder->setPositionTop(fontMenu ? CHAT_TOP : 0);
    settingsHolder->setPositionBottom(fontMenu ? View::AUTO : 0);
    settingsHolder->setHeight(fontMenu ? FONT_MENU_H : View::AUTO);
    const bool toRight = !fontMenu || keyboardOnLeft();
    settingsHolder->setPositionRight(!toRight ? View::AUTO : fontMenu ? KeyboardPane::SIDE_WIDTH : 0);
    settingsHolder->setPositionLeft(toRight ? View::AUTO : KeyboardPane::SIDE_WIDTH);
    settingsHolder->setCornerRadius(fontMenu ? 12 : 0);
    settingsHolder->setBackgroundColor(fontMenu ? theme::sheet() : theme::panel());
}

void PlayerActivity::showSettingsList(SettingsList* list, const char* step) {
    sysstats::logMemory(step);
    settingsList = list;
    MpvPlayer::instance().setTuning(true);
    settingsList->onCloseRequested = [this]() { closeSettings(); };
    settingsHolder->addView(settingsList);
    placeSettings();
    if (keyboard) raiseSettings();
    static_cast<player_ui::FocusTrap*>(settingsHolder)->left = keyboard ? nullptr : playButton;  // which leads back to the panel (see createContentView)
    settingsHolder->setVisibility(Visibility::VISIBLE);
    applyLayout();  // a chat on the right moves left of the panel
    // Beside the chat the panel with the stream's name stays.
    if (!besideMode) overlay->setVisibility(Visibility::GONE);
    updateOverlayExtras();
    updateStickMode();
    // A tap on the settings button focuses that button after this handler; move
    // the focus into the list on the next frame so the D-pad and stick work.
    std::weak_ptr<bool> weak = alive;
    brls::sync([this, weak]() {
        if (!weak.lock() || !settingsList) return;
        if (auto* f = settingsList->getDefaultFocus()) Application::giveFocus(f);
    });
}

// A setting read when a stream opens changed: open the live stream again,
// by «Перезапуск стріму після зміни» — at once (1 s after the last change, so a slider
// does not restart on every step), when the settings close, or never.
void PlayerActivity::restartLater() {
    std::string mode = Settings::instance().get<std::string>(key::RESTART_ON_CHANGE, "now");
    if (mode == "off" || !request.live || rewinding) return;
    restartPending = true;
    if (mode != "now") return;
    int mine = ++restartGeneration;
    std::weak_ptr<bool> weak = alive;
    brls::delay(1000, [this, weak, mine]() {
        if (weak.lock() && mine == restartGeneration) restartNow();
    });
}

void PlayerActivity::restartNow() {
    if (!restartPending) return;
    restartPending = false;
    if (!request.live || rewinding) return;
    brls::Logger::info("live: reopening after a settings change");
    reconnectLive();
}

void PlayerActivity::closeSettings() {
    if (!settingsList) return;
    MpvPlayer::instance().setTuning(false);  // bands at 0 out, pink noise off
    restartNow();  // «Після закриття налаштувань» (at once: done already)
    if (keyboard) keyboard->focusKeys();
    else Application::giveFocus(video->getChildren()[0]);
    settingsHolder->clearViews();
    settingsList = nullptr;
    fontMenu = false;
    settingsHolder->setVisibility(Visibility::GONE);
    applyLayout();  // the chat goes back to its side
    updateStickMode();
    if (!keyboard) showOverlay(true);
}

}  // namespace twns
