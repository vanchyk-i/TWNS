#include "core/settings.hpp"

#include "core/app_place.hpp"
#include "core/tasks.hpp"

#include <borealis/core/logger.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

namespace twns {

std::string configDir() {
#ifdef __SWITCH__
    return place::configFolder();
#else
    return "./twns-config";
#endif
}

// Login.json and login-twitch.json outlive a factory reset (the names: twitch/auth.cpp).
static const std::string LOGIN_FILES = "login";

// The equalizer for the console's own speakers, tuned by ear (dB); a band not
// named here is at 0.
static const std::map<int, int> SPEAKER_EQ = {
    {200, 10}, {300, 7}, {400, 3}, {500, 6}, {800, -3}, {1000, -2}, {1400, 4}, {2000, 3},
    {5000, -2}, {6000, -5}, {7000, -2}, {8000, 5}, {11000, 4}, {12000, 12}, {13000, 12}, {16000, -5}};

static const char* const EQ_BAND = "audio_eq_";

// "audio_eq_200", but not "audio_eq_single".
static bool isEqBand(const std::string& key) {
    return key.rfind(EQ_BAND, 0) == 0 && key.size() > std::strlen(EQ_BAND) && std::isdigit((unsigned char)key[std::strlen(EQ_BAND)]);
}

// The dock and headphones: the sound goes out as it is, and the picture is as good
// as it gets. The TV is big, so the chat is narrower and its text smaller.
static const std::map<std::string, nlohmann::json>& dockDefaults() {
    static const std::map<std::string, nlohmann::json> d = {
        {key::QUALITY, "source"},
        {key::VOLUME, 100},
        {key::AUDIO_LIMITER, false},
        {key::AUDIO_EQ, false},
        {key::AUDIO_HPF, false},
        {key::CHAT_WIDTH_PCT, 25},
        {key::CHAT_FONT_BESIDE, 16},
        {key::CHAT_FONT_KEYBOARD, 16},
        {key::CHAT_OVERLAY_WIDTH_PCT, 25},
        {key::CHAT_OVERLAY_ZONE, "lb"},
        {key::CHAT_FONT_FULL, 16},
    };
    return d;
}

// The words of the chat over the video, for every dimming (0, 10 … 100 %).
static void addChatTones(std::map<std::string, nlohmann::json>& d) {
    static constexpr int GREY_BRIGHT[] = {65, 65, 60, 55, 55, 50, 50, 50, 50, 50, 50};
    static constexpr int GREY_BACK[] = {40, 35, 30, 25, 20, 10, 0, 0, 0, 0, 0};
    static constexpr int MAIN_BACK[] = {15, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    constexpr int OUTLINED_UP_TO = 50;  // darker than that, the words read well without it
    for (int i = 0; i <= 10; i++) {
        const int dimming = i * 10;
        const bool outlined = dimming <= OUTLINED_UP_TO;
        auto put = [&](bool grey, const char* what, int value) { d[key::chatTone(dimming, grey, what)] = value; };
        put(true, key::TONE_BRIGHT, GREY_BRIGHT[i]);
        put(true, key::TONE_BACK, GREY_BACK[i]);
        put(false, key::TONE_BRIGHT, 100);
        put(false, key::TONE_BACK, MAIN_BACK[i]);
        put(true, key::TONE_OUTLINE, 0);
        put(true, key::TONE_OUTLINE_CLEAR, 0);
        put(false, key::TONE_OUTLINE, outlined ? 100 : 0);
        put(false, key::TONE_OUTLINE_CLEAR, outlined ? 75 : 0);
        for (bool grey : {true, false}) {
            put(grey, key::TONE_BACK_PAD, key::CHAT_BACK_PAD);
            put(grey, key::TONE_BACK_BLUR, key::CHAT_BACK_BLUR);
        }
    }
}

// Not taken over from the handheld values: the dock has a default of its own.
static bool startsPlainInDock(const std::string& key) {
    return dockDefaults().count(key) || key == key::AUDIO_COMPRESSOR || isEqBand(key);
}

const nlohmann::json* Settings::defaultOf(const std::string& key, bool docked) {
    static const std::map<std::string, nlohmann::json> handheld = [] {
        std::map<std::string, nlohmann::json> d = {

            {key::VOLUME, 140},
            {key::AUDIO_LIMITER, true},
            {key::LIMITER_LIMIT, 0},
            {key::AUDIO_COMPRESSOR, false},
            {key::COMP_THRESHOLD, -10},
            {key::COMP_RATIO, 40},
            {key::COMP_LOW_RATIO, 10},
            {key::COMP_MAKEUP, 1},
            {key::AUDIO_EQ, true},
            {key::AUDIO_HPF, true},
            {key::AUDIO_HPF_HZ, 100},
            // The other values, found by trying them on a console.
            {key::QUALITY, "720"},  // the console's screen is 720 pixels high
            {key::CACHE_MB, 200},
            {key::CHAT_MODE, "overlay"},
            {key::CHAT_SIDE_ZONE, "lb"},
            {key::CHAT_WIDTH_PCT, 30},
            {key::CHAT_FONT_BESIDE, 24},
            {key::CHAT_FONT_KEYBOARD, 24},
            {key::CHAT_OVERLAY_ZONE, "lc"},
            {key::CHAT_OVERLAY_HEIGHT, 50},
            {key::CHAT_OVERLAY_WIDTH_PCT, 30},
            {key::CHAT_FONT_FULL, 24},
            {key::CHAT_OPACITY, 40},
            {key::CHAT_BLUR, true},
            {key::CHAT_BLUR_LEVEL, 20},
            {key::KEYBOARD_VIBRATION_LEVEL, 4},
            {key::ATTACHED_VIBRATION, 20},
            {key::KEYBOARD_VIBRATION_MS, 30},
            {key::KEYBOARD_VIBRATION_HZ, 125},
            {key::HOLD_TO_LEAVE, true},
            {key::MOTION_SMOOTH, 1},
            {key::MOTION_EDGES, true},
        };
        addChatTones(d);
        for (auto [hz, db] : SPEAKER_EQ) d[EQ_BAND + std::to_string(hz)] = db;
        return d;
    }();
    const auto& dock = dockDefaults();
    if (docked) {
        if (isEqBand(key)) return nullptr;  // 0
        if (auto it = dock.find(key); it != dock.end()) return &it->second;
    }
    auto it = handheld.find(key);
    return it == handheld.end() ? nullptr : &it->second;
}

// An equalizer the user made before 0.11.4 sounds as it did: the bands they never moved were
// at 0 then and must not come from the new preset.
static void keepOldSound(nlohmann::json& data) {
    bool own = false;
    for (auto& [key, value] : data.items()) own = own || isEqBand(key);
    if (!own) return;
    // The lowest band was at 250 Hz once (MpvPlayer::eqBands moves it only while 200 is free).
    if (data.contains(EQ_BAND + std::string("250")) && !data.contains(EQ_BAND + std::string("200")))
        data[EQ_BAND + std::string("200")] = data[EQ_BAND + std::string("250")];
    if (!data.contains(key::AUDIO_HPF_HZ)) data[key::AUDIO_HPF_HZ] = 200;  // the default then
    for (auto [hz, db] : SPEAKER_EQ)
        if (std::string band = EQ_BAND + std::to_string(hz); !data.contains(band)) data[band] = 0;
    for (const char* key : {key::AUDIO_EQ, key::AUDIO_HPF})
        if (!data.contains(key)) data[key] = false;
}

// Before 0.11.9 100 % of blur was stronger (its 60 % is the most now), and
// the chat's text went by 5 px. For both modes, handheld and the dock.
static void moveToNewSteps(nlohmann::json& data) {
    constexpr double OLD_FULL = 24, FULL = 14.4;
    for (const std::string mode : {"", "dock:"}) {
        if (auto it = data.find(mode + key::CHAT_BLUR_LEVEL); it != data.end() && it->is_number())
            *it = std::clamp((int)std::lround(it->get<double>() * OLD_FULL / FULL / 5) * 5, 5, 100);
        for (const char* key : {key::CHAT_FONT_BESIDE, key::CHAT_FONT_FULL})
            if (auto it = data.find(mode + key); it != data.end() && it->is_number())
                *it = std::clamp((int)std::ceil(it->get<double>() / 2 - 0.5) * 2, 10, 40);  // 25 becomes 24
    }
}

// Before 0.11.11 «Тремтіння руки» could be learned (-1).
static void setTremorPlainly(nlohmann::json& data) {
    for (const std::string mode : {"", "dock:"})
        if (auto it = data.find(mode + key::MOTION_TREMOR); it != data.end() && (!it->is_number() || it->get<double>() < 0)) *it = 5;
}

// Before 0.11.13 «Згладжування» was on or off. And the wrist's axis was
// learned in the background, worse than the one everybody starts with.
static void setMotionPlainly(nlohmann::json& data) {
    for (const std::string mode : {"", "dock:"}) {
        if (auto it = data.find(mode + key::MOTION_SMOOTH); it != data.end() && it->is_boolean()) *it = it->get<bool>() ? 2 : 0;
        data.erase(mode + "motion_adapt");
    }
    data.erase("hand_habits");
}

// Before 0.11.19 the cache was 50 to 200 MB in steps of 25; now 100 to 300 in steps of 50.
static void setCachePlainly(nlohmann::json& data) {
    constexpr int STEP = 50;
    if (auto it = data.find(key::CACHE_MB); it != data.end() && it->is_number())
        *it = std::clamp((int)std::lround(it->get<double>() / STEP) * STEP, 100, 300);
}

// Before 0.11.13 the dock took the handheld quality over. One that is still the same
// was not chosen for the dock.
static void freeDockQuality(nlohmann::json& data) {
    const std::string docked = std::string("dock:") + key::QUALITY;
    if (data.contains(docked) && data.contains(key::QUALITY) && data[docked] == data[key::QUALITY]) data.erase(docked);
}

// Before 0.5.0 the vibration was on or off; switched off, it stays so.
static void setVibrationPlainly(nlohmann::json& data) {
    auto old = data.find(key::KEYBOARD_VIBRATION);
    if (old == data.end()) return;
    if (old->is_boolean() && !old->get<bool>() && !data.contains(key::KEYBOARD_VIBRATION_LEVEL)) data[key::KEYBOARD_VIBRATION_LEVEL] = 0;
    data.erase(key::KEYBOARD_VIBRATION);
}

bool Settings::isPerMode(const std::string& key) {
    if (key == key::CHAT_RULES_SEEN) return false;  // whose rules were accepted, not a setting
    if (key == key::MOTION_LOG) return false;       // like the log itself
    if (key == key::QUALITY || key == key::CHAT_BUTTON) return true;
    for (const char* prefix : {"audio_", "motion_", "chat_"})
        if (key.rfind(prefix, 0) == 0) return true;
    return false;
}

void Settings::setDocked(bool on) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        inDock = on;
        const char* taken = "dock_values_taken";
        if (!on || data.contains(taken)) return;
        nlohmann::json copies = nlohmann::json::object();
        for (auto& [key, value] : data.items())
            if (isPerMode(key) && !startsPlainInDock(key)) copies["dock:" + key] = value;
        data.update(copies);
        data[taken] = true;
    }
    save();
}

Settings& Settings::instance() {
    static Settings settings;
    return settings;
}

void Settings::load() {
    std::error_code ec;
    std::filesystem::create_directories(configDir(), ec);
    // Set once the values from before 0.11.4 are looked at, see keepOldSound().
    const char* soundKept = "old_sound_kept";
    const char* stepsMoved = "new_chat_steps";  // the same for moveToNewSteps()
    const char* qualityFreed = "dock_quality_freed";  // and for freeDockQuality()
    std::ifstream in(configDir() + "/settings.json");
    if (!in) {
        std::lock_guard<std::mutex> lock(mutex);
        data[soundKept] = data[stepsMoved] = data[qualityFreed] = true;  // nothing older to keep
        return;
    }
    try {
        nlohmann::json parsed;
        in >> parsed;
        if (parsed.is_object()) {
            std::lock_guard<std::mutex> lock(mutex);
            data = parsed;
            if (!data.contains(soundKept)) keepOldSound(data);
            if (!data.contains(stepsMoved)) moveToNewSteps(data);
            if (!data.contains(qualityFreed)) freeDockQuality(data);
            setTremorPlainly(data);
            setMotionPlainly(data);
            setVibrationPlainly(data);
            setCachePlainly(data);
        }
    } catch (const std::exception& e) {
        brls::Logger::error("settings: {}", e.what());
    }
    // After an unreadable file too: what is chosen from now on is new.
    std::lock_guard<std::mutex> lock(mutex);
    data[soundKept] = data[stepsMoved] = data[qualityFreed] = true;
}

void Settings::save() {
    if (!queued.exchange(true)) runAsync([this]() { writeNow(); });
}

void Settings::flush() {
    writeNow();  // also waits for a write that a worker has begun: the program may end after this
}

void Settings::writeNow() {
    std::lock_guard<std::mutex> writing(writeMutex);
    if (!queued.exchange(false) || stopped) return;
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mutex);
        text = data.dump(2);
    }
    std::error_code ec;
    std::filesystem::create_directories(configDir(), ec);
    std::ofstream out(configDir() + "/settings.json", std::ios::trunc);
    out << text;
}

void Settings::reset() {
    {
        std::lock_guard<std::mutex> writing(writeMutex);
        stopped = true;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        data = nlohmann::json::object();
    }
    std::error_code ec;
    for (auto& entry : std::filesystem::directory_iterator(configDir(), ec))
        if (entry.path().filename().string().rfind(LOGIN_FILES, 0) != 0) std::filesystem::remove_all(entry.path(), ec);
}

}  // namespace twns
