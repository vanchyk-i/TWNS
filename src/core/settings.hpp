#pragma once

#include <borealis/extern/nlohmann/json.hpp>

#include <atomic>
#include <mutex>
#include <string>

namespace twns {

/// Folder where TWNS keeps its own data (separate from any other app).
std::string configDir();

/// Persistent key/value settings stored as JSON. Only values the user chose are in the
/// file; the rest come from the table of defaults in settings.cpp, and for a key without
/// a line there from the `fallback` of the call.
///
/// Sound, Joy-Con motion, chat and stream quality have separate values for handheld and
/// for the dock (isPerMode()). Callers use the same keys: setDocked() picks which
/// set they read and write. The sound has a third set, for headphones, in the dock
/// and out of it: setHeadphones().
class Settings {
public:
    static Settings& instance();

    void load();
    /// Writes in the background (an SD card write on the UI thread dropped video
    /// frames, e.g. on every chat mode switch); quick changes share one write.
    void save();
    /// Writes now if a background write is still waiting (before the app exits).
    void flush();
    /// Factory reset: forgets every setting and deletes the files in configDir(), all but the logins.
    void reset();

    template <typename T>
    T get(const std::string& key, const T& fallback) {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = data.find(storedAs(key));
        return it == data.end() ? presetLocked(key, fallback) : read(*it, fallback);
    }

    /// The default of the current mode: what a key has until the user changes it.
    template <typename T>
    T preset(const std::string& key, const T& fallback) {
        std::lock_guard<std::mutex> lock(mutex);
        return presetLocked(key, fallback);
    }

    /// Whether the user has a value of their own (for the current mode).
    bool has(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex);
        return data.contains(storedAs(key));
    }

    template <typename T>
    void set(const std::string& key, const T& value) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            data[storedAs(key)] = value;
        }
        save();
    }

    /// Which set of values the per-mode keys use. The first time in the dock takes the
    /// handheld values over once, without the quality and the sound processing (it is tuned
    /// for the console's own speakers); after that the two sets live on their own.
    void setDocked(bool on);
    bool docked() const { return inDock; }
    /// The sound goes to headphones (sound_output): its keys have values of their own then,
    /// which start from the defaults.
    void setHeadphones(bool on) { inHeadphones = on; }
    bool headphones() const { return inHeadphones; }
    /// The sound comes out of the console's own speakers.
    bool ownSpeakers() const { return !inDock && !inHeadphones; }
    static bool isPerMode(const std::string& key);

private:
    void writeNow();
    static bool isSound(const std::string& key) { return key.rfind("audio_", 0) == 0; }
    std::string storedAs(const std::string& key) const {
        if (inHeadphones && isSound(key)) return "headphones:" + key;
        return inDock && isPerMode(key) ? "dock:" + key : key;
    }
    /// `docked`: also the sound of headphones, which starts as plain as that of the TV.
    static const nlohmann::json* defaultOf(const std::string& key, bool docked);
    template <typename T>
    static T read(const nlohmann::json& value, const T& fallback) {
        try {
            return value.get<T>();
        } catch (...) {
            return fallback;
        }
    }
    template <typename T>
    T presetLocked(const std::string& key, const T& fallback) const {
        const auto* value = defaultOf(key, inDock || (inHeadphones && isSound(key)));
        return value ? read(*value, fallback) : fallback;
    }
    std::atomic<bool> inDock{false}, inHeadphones{false};
    std::mutex mutex;
    std::mutex writeMutex;
    std::atomic<bool> queued{false};
    std::atomic<bool> stopped{false};  // after a factory reset nothing is written again
    nlohmann::json data = nlohmann::json::object();
};

// Setting keys
namespace key {
inline const char* LANGUAGE = "language";              // "uk" / "en-US"
inline const char* STREAM_LANGUAGE = "stream_language"; // Twitch's code; "": like the interface
inline const char* QUALITY = "video_quality";          // "source", "1080", "720", "480", "360", "audio"
inline const char* CACHE_MB = "cache_mb";              // int 100..300: pictures kept on the card
inline const char* HWDEC = "video_hwdec";              // bool
inline const char* CPU_BOOST = "cpu_boost";            // bool: speed the processor up for heavy work
inline const char* LOW_LATENCY = "video_low_latency";  // bool
inline const char* LIVE_DELAY = "live_delay_pieces";    // int 1..5: pieces (~2 s) behind live
inline constexpr const char* PLAYBACK_STATS = "playback_stats";
// Live fine-tuning (player › Розширене); times in tenths of a second.
inline const char* CATCHUP = "catchup_on";                      // bool
inline const char* CATCHUP_FRAMES = "catchup_frames";            // 1..5 frames skipped per second
inline const char* CATCHUP_FROM = "catchup_from_tenths";        // start when this much over the smallest delay
inline const char* CATCHUP_TO = "catchup_to_tenths";            // stop at this much over it
inline const char* CATCHUP_BUFFER_ON = "catchup_buffer_on_tenths";    // start only with this much buffer
inline const char* CATCHUP_BUFFER_OFF = "catchup_buffer_off_tenths";  // stop below this much buffer
inline const char* RESTART_ON_CHANGE = "restart_on_change";     // "now" / "close" / "off"
inline const char* LIVE_JUMP = "live_jump_s";                   // reconnect this far over the smallest delay; 0 off
// Player › Аудіо: limiter (lets the volume go over 100 % without crackle)
// and compressor; kept for all videos.
inline const char* AUDIO_LIMITER = "audio_limiter";                 // bool, default on
inline const char* LIMITER_LIMIT = "audio_limiter_limit_tenths_db"; // -60..0 (tenths of a dB)
inline const char* LIMITER_ATTACK = "audio_limiter_attack_ms";      // 1..20
inline const char* LIMITER_RELEASE = "audio_limiter_release_ms";    // 20..500
inline const char* AUDIO_COMPRESSOR = "audio_compressor";           // bool
inline const char* COMP_THRESHOLD = "audio_comp_threshold_db";      // -40..-6
inline const char* COMP_RATIO = "audio_comp_ratio_tenths";          // 15..100 (1.5:1 .. 10:1)
inline const char* COMP_ATTACK = "audio_comp_attack_ms";            // 5..100
inline const char* COMP_RELEASE = "audio_comp_release_ms";          // 50..1000
inline const char* COMP_MAKEUP = "audio_comp_makeup_db";            // 0..18
// How smoothly the squeeze starts around the threshold (knee, dB), and quiet
// sounds pulled up (upward compressor) with their own threshold, ratio and knee.
inline const char* COMP_KNEE = "audio_comp_knee_db";                // 0..18
inline const char* COMP_LOW_THRESHOLD = "audio_comp_low_threshold_db";  // -60..-20
inline const char* COMP_LOW_RATIO = "audio_comp_low_ratio_tenths";  // 10..40 (1:1 = nothing)
inline const char* COMP_LOW_KNEE = "audio_comp_low_knee_db";        // 0..18
inline const char* AUDIO_EQ = "audio_eq";                           // bool; bands: "audio_eq_<Hz>" in dB, -12..12
inline const char* AUDIO_EQ_SKIP_ZERO = "audio_eq_skip_zero";       // bool: bands at 0 not processed
inline const char* AUDIO_EQ_SINGLE = "audio_eq_single";             // bool: all bands as one filter
inline const char* AUDIO_HPF = "audio_hpf";                         // bool: cut below AUDIO_HPF_HZ
inline const char* AUDIO_HPF_HZ = "audio_hpf_hz";                   // 100..300, step 20
inline const char* VOLUME = "audio_volume";            // int 0..100
inline const char* AUDIO_STEREO = "audio_stereo";      // bool
inline const char* CHAT_SHOW = "chat_show";            // bool
inline const char* CHAT_MODE = "chat_mode";            // "side" / "overlay"
inline const char* CHAT_EMOTES = "chat_emotes";        // bool
inline const char* CHAT_ANIMATED = "chat_animated";    // bool
inline const char* CHAT_7TV = "chat_7tv";              // bool
inline const char* CHAT_HISTORY = "chat_history_lines"; // 0 (off), 50..200: messages that can be scrolled back
inline const char* CHAT_TIME = "chat_time";            // bool
inline const char* CHAT_BADGES = "chat_badges";        // bool: badges before names
inline const char* CHAT_REWARDS = "chat_rewards";      // bool: lines about rewards taken
inline const char* CHAT_FOR_ME = "chat_for_me";        // bool: tint messages that mention / answer me
inline const char* CHAT_DEFER_HIDDEN = "chat_defer_hidden"; // bool: hidden chat kept as text only
inline const char* CHAT_BUTTON = "plus_action";        // X in the player (was "−" before 0.7.13): "cycle" / "overlay" / "side"
inline const char* CHAT_PANEL_BUTTON = "chat_button_action"; // "Чат" button: same values as CHAT_BUTTON
inline const char* CHAT_SIDE_POS = "chat_side_pos";    // chat next to the video: "right" / "left"
inline const char* CHAT_OVERLAY_STYLE = "chat_overlay_style"; // "full" / "compact"
inline const char* CHAT_OVERLAY_SIDE = "chat_overlay_side";   // full overlay: "right" / "left"
inline const char* CHAT_OVERLAY_ZONE = "chat_overlay_zone";   // compact: "lt","lc","lb","rt","rc","rb"
inline const char* CHAT_OVERLAY_SIZE = "chat_overlay_size";   // compact height: "big" (1/2) / "small" (1/3)
inline const char* CHAT_OVERLAY_WIDTH = "chat_overlay_width"; // int px
inline const char* CHAT_WIDTH = "chat_width";          // int px (next to the video)
inline const char* CHAT_WIDTH_PCT = "chat_width_pct";               // 20..50 (step 5), % of the screen width, next to the video
inline const char* CHAT_OVERLAY_WIDTH_PCT = "chat_overlay_width_pct"; // 20..50 (step 5), over the video
inline const char* CHAT_SIDE_ZONE = "chat_side_zone";                // next to the video: side in [0] ("l"/"r"), always full height
inline const char* CHAT_OVERLAY_HEIGHT = "chat_overlay_height_pct";   // 20..100 (step 5), % of the screen height; 100 = full height
inline const char* CHAT_FONT = "chat_font";            // int px (before 0.7.0: one size for all modes)
inline const char* CHAT_FONT_BESIDE = "chat_font_beside";    // 10..40 (step 2) px, chat next to the video
inline const char* CHAT_FONT_KEYBOARD = "chat_font_keyboard";  // the same, beside the open keyboard
inline const char* CHAT_FONT_FULL = "chat_font_full";        // the same, over the video
inline const char* CHAT_FONT_COMPACT = "chat_font_compact";  // int px, compact overlay
inline const char* CHAT_OPACITY = "chat_opacity";      // int percent (overlay background); default 40
inline const char* EMOTE_STARS = "emote_stars";        // the emote sets with a star, the latest first
inline const char* EMOTE_FAVOURITES = "emote_favourites";  // emotes and emoji, in the order they were chosen
inline const char* CHAT_BLUR = "chat_blur";            // bool, true: the video under the chat over it is blurred
inline const char* CHAT_GREY = "chat_grey";            // int percent, 48: until 0.11.14 how bright the grey text over the video was; now where chat_tone_… begins
/// The words of the chat over the video, for each CHAT_OPACITY its own. All int percent.
inline constexpr const char* TONE_BRIGHT = "bright";        // of white; the defaults of all of these: addChatTones() in settings.cpp
inline constexpr const char* TONE_OUTLINE = "outline_px";   // 0..300 (step 25), hundredths of the console's pixel; 0: none
inline constexpr const char* TONE_OUTLINE_BEFORE = "outline";  // 0.11.15: percent of 4 pixels; TONE_OUTLINE begins from it
inline constexpr const char* TONE_OUTLINE_CLEAR = "outline_clear";  // how see-through, 100: not there
inline constexpr const char* TONE_BACK = "back";            // how solid the plate under the words is; 0: none
inline constexpr const char* TONE_BACK_PAD = "back_pad";    // from the letters to its edge
inline constexpr const char* TONE_BACK_BLUR = "back_blur";  // how wide its edge fades
inline constexpr int CHAT_BACK_PAD = 30, CHAT_BACK_BLUR = 100;  // their defaults; a highlighted message always has this pad
inline std::string chatTone(int opacity, bool grey, const char* what) {
    return "chat_tone_" + std::to_string(opacity) + (grey ? "_grey_" : "_main_") + what;
}
// bool, true: the text over the video as its sliders say; off: like beside the video.
inline const char* CHAT_GREY_STYLED = "chat_grey_styled";
inline const char* CHAT_MAIN_STYLED = "chat_main_styled";
inline const char* CHAT_BLUR_LEVEL = "chat_blur_level";  // 5..100 (step 5), how much; default 20
inline const char* CHAT_TIMESTAMPS = "chat_timestamps";// bool
inline const char* FONT_MAIN = "font_main";            // int percent
inline const char* FONT_CAPTION = "font_caption";      // int percent
inline const char* KEYBOARD_VIBRATION = "keyboard_vibration";  // bool (old, before 0.5.0)
inline const char* KEYBOARD_VIBRATION_LEVEL = "keyboard_vibration_level";  // 0 off … 4 very strong
inline const char* KEYBOARD_VIBRATION_MS = "keyboard_vibration_ms";        // pulse length, ms
inline const char* KEYBOARD_VIBRATION_HZ = "keyboard_vibration_hz";        // pulse pitch, Hz
inline const char* WATCH_HISTORY = "watch_history";      // string, logins of the last watched streams, newest first, comma-separated
inline const char* SLIDER_TAP = "slider_tap_tenths";      // int, 0.1 s: a longer touch does not move a slider
inline const char* HOLD_TO_LEAVE = "hold_to_leave";      // bool, true: the player closes only after B was held for 0.5 s
inline const char* KEY_HOLD = "key_hold_tenths";          // int, 0.1 s: holding a key that long types its extra symbol
inline const char* ERASE_DELAY = "erase_delay_tenths";     // int, 0.1 s: held «Видалити» starts repeating
inline const char* ERASE_RATE = "erase_rate";              // int: characters per second at first
inline const char* ERASE_FAST_RATE = "erase_fast_rate";    // int: characters per second after 1.5 s
inline const char* KEYBOARD = "keyboard";              // "twns" / "system"
inline const char* CHAT_RULES_SEEN = "chat_rules_seen";  // {channel login: Unix time when its rules were accepted}
inline const char* CHAT_HIDE_KEYBOARD = "chat_hide_keyboard";  // bool: the keyboard closes once a message is sent
inline const char* TAG_FILTER = "tag_filter";          // [string]: streams with these tags are not shown
inline const char* CATEGORY_FILTER = "category_filter";  // [[id, name]]: these categories and their streams are not shown
inline const char* KEYBOARD_SIDE = "keyboard_side";    // "right" / "left": where it was last moved to
inline const char* KEYBOARD_HIDES_VIDEO = "keyboard_hides_video";  // bool: no picture of the stream beside the keyboard
inline const char* TUTORIAL_SHOWN = "tutorial_shown";   // bool: the tutorial has opened by itself once
inline const char* GRIP_SHOWN = "grip_shown";           // bool: the picture of how to hold a Joy-Con has been shown
inline const char* BUTTON_HINTS = "button_hints";       // bool: the strip of button hints at the bottom
inline const char* HINTS_PLATE = "hints_plate_clear";   // 0..100 (step 5), % the strip's plate is see-through; default 60
inline const char* HINTS_BUTTONS = "hints_buttons_clear";  // 0..90 (step 5), the same for its buttons and labels; default 50
inline const char* MOTION_CURSOR = "motion_cursor";     // bool: a detached Joy-Con moves a cursor
inline const char* MOTION_SPEED = "motion_speed";       // int, %
inline const char* MOTION_VERTICAL = "motion_vertical"; // int, %: up and down against left and right
inline const char* MOTION_TREMOR = "motion_tremor";     // int, 0.1 °/s: slower movement is weakened; default 5
inline const char* WRIST_AXES = "wrist_axes";           // {left|right: {side, raise}} from the lessons, the same in the dock
inline const char* MOTION_SMOOTH = "motion_smooth";     // int, 1: how calm a slow pointer is; 0 off, 1 weak, 2 usual
inline const char* MOTION_EDGES = "motion_edges";       // bool, true: the hand's way beyond the edge does not count
inline const char* MOTION_LOG = "motion_log";           // bool, false: the pointer's way goes into the log
inline const char* MOTION_STEADY_PRESS = "motion_steady_press";  // bool, true: the pointer stands while ZR or A is pressed
inline const char* MOTION_HIDE = "motion_hide";         // int, s without movement, 0: never hidden
// Tried out on a console: the values of MotionPointer::Tuning and the console's own zero drift mode.
inline const char* MOTION_BASE = "motion_base";         // int, 0: from the horizon; 1: from the pose, as in 0.11.22
inline const char* MOTION_DRIFT = "motion_drift";       // int, 2: HidGyroscopeZeroDriftMode, 0 Loose, 1 Standard, 2 Tight
inline const char* MOTION_GRAVITY = "motion_gravity";   // int, 1: 0 weak, 1 usual, 2 strong; only with the horizon
inline const char* MOTION_TWIST = "motion_twist";       // int, 2: a twist of the wrist is held back; 0 off, 1 weak, 2 usual
inline const char* MOTION_CREEP = "motion_creep";       // bool, true: the creeping of a still hand is taken off
inline const char* VIBRATION = "vibration";            // bool
inline const char* CLOCK = "show_clock";               // bool
}  // namespace key

}  // namespace twns
