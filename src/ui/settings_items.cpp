#include <cmath>
#include <memory>
#include "ui/settings_items.hpp"
#include "ui/emotes.hpp"
#include "ui/haptics.hpp"
#include "ui/hold_button.hpp"
#include "ui/login_activity.hpp"

#include "core/app_place.hpp"
#include "core/disk_cache.hpp"
#include "core/i18n.hpp"
#include "core/performance.hpp"
#include "core/settings.hpp"
#include "core/stream_languages.hpp"
#include "core/tag_filter.hpp"
#include "core/tasks.hpp"
#include "player/mpv_player.hpp"
#include "twitch/auth.hpp"
#include "ui/main_activity.hpp"
#include "ui/motion_cursor.hpp"
#include "ui/motion_recorder.hpp"
#include "ui/wrist_lesson_activity.hpp"
#include "ui/navigation.hpp"
#include "ui/tag_cloud.hpp"
#include "ui/theme.hpp"
#include "ui/updates.hpp"
#include "ui/widgets.hpp"

namespace twns::settings_items {

using Kind = SettingItem::Kind;

static SettingItem toggle(const std::string& title, const char* key, bool def, std::function<void()> changed) {
    SettingItem i;
    i.kind = Kind::Toggle;
    i.title = title;
    i.key = key;
    i.boolDefault = def;
    i.onChanged = changed;
    return i;
}

static SettingItem choice(const std::string& title, const char* key, std::vector<SettingOption> options,
                          std::function<void()> changed) {
    SettingItem i;
    i.kind = Kind::Choice;
    i.title = title;
    i.key = key;
    i.options = std::move(options);
    i.onChanged = changed;
    return i;
}

static SettingItem intChoice(const std::string& title, const char* key, int def, std::vector<SettingOption> options,
                             std::function<void()> changed) {
    auto i = choice(title, key, std::move(options), changed);
    i.intValue = true;
    i.intDefault = def;
    return i;
}

static SettingItem asSlider(SettingItem i) {
    i.slider = true;
    return i;
}

static SettingItem info(const std::string& title, const std::string& detail) {
    SettingItem i;
    i.kind = Kind::Info;
    i.title = title;
    i.detail = [detail]() { return detail; };
    return i;
}

static SettingItem described(SettingItem i, const std::string& key) {
    i.description = tr("settings_desc/" + key);
    return i;
}
// A description that names the app's folder on the card.
static SettingItem describedWithFolder(SettingItem i, const std::string& key) {
    i.description = tr("settings_desc/" + key, place::FOLDER);
    return i;
}

SettingItem group(const std::string& title, const std::string& icon, std::function<std::vector<SettingItem>()> items,
                  std::function<std::string()> summary) {
    SettingItem i;
    i.kind = Kind::Group;
    i.title = title;
    i.icon = icon;
    i.children = std::move(items);
    i.detail = std::move(summary);
    return i;
}

SettingItem qualityDefault() {
    auto i = choice(tr("settings/quality_default"), key::QUALITY,
                    {{"audio", tr("quality/audio")},
                     {"360", "360p"},
                     {"480", "480p"},
                     {"720", "720p"},
                     {"1080", "1080p"},
                     {"source", tr("quality/source")}},
                    nullptr);
    i.stringDefault = "720";  // the console's screen is 720 pixels high
    i.slider = true;
    return i;
}

std::vector<SettingItem> video(std::function<void()> changed) {
    auto q = qualityDefault();
    q.onChanged = changed;
    return {described(q, "quality_default")};
}

SettingItem hwdec(std::function<void()> changed) {
    return described(toggle(tr("settings/hwdec"), key::HWDEC, true, changed), "hwdec");
}

std::vector<SettingOption> volumeSteps() {
    std::vector<SettingOption> out;
    // From 100 % (quieter is the console's own volume).
    for (int v = 100; v <= 150; v += 10) out.push_back({std::to_string(v), std::to_string(v) + "%"});
    return out;
}

int volumeDefault() { return std::clamp(Settings::instance().get<int>(key::VOLUME, 140) / 10 * 10, 100, 150); }

std::vector<SettingItem> audio(std::function<void()> changed) {
    // The volume every video starts with (the player's slider changes only the current one).
    SettingItem volume;
    volume.kind = Kind::Choice;
    volume.slider = true;
    volume.title = tr("settings/volume_default");
    volume.options = volumeSteps();
    volume.getValue = []() { return std::to_string(volumeDefault()); };
    volume.setValue = [](const std::string& v) {
        Settings::instance().set<int>(key::VOLUME, std::atoi(v.c_str()));
        MpvPlayer::instance().setVolume(volumeDefault());  // for the pink noise
    };
    volume.onChanged = changed;
    volume.resetTo = []() { return std::to_string(Settings::instance().preset<int>(key::VOLUME, 140)); };
    return {described(volume, "volume_default")};
}

namespace {

/// Which settings a chat place picker edits (over the video; next to it uses the same).
struct ZoneKeys {
    const char* zone;    // "lt","lc","lb","rt","rc","rb"
    const char* height;  // % of the screen height, 100 = full height
    const char* width;   // % of the screen width
};

int pctSetting(const char* key, int def) { return key ? Settings::instance().get<int>(key, def) : def; }

/// One place for the chat: a small screen with the chat block drawn in it. At full
/// height only the side matters (two tiles), otherwise side and row (six tiles).
class ZoneTile : public brls::Box {
public:
    ZoneTile(ZoneKeys keys, std::string zone, std::function<void()> changed) : keys(keys), zone(std::move(zone)) {
        setFocusable(true);
        setWidth(118);
        setHeight(66);
        setCornerRadius(6);
        setHighlightCornerRadius(8);
        registerClickAction([this, changed](brls::View*) {
            std::string value = this->zone;
            if (value.size() == 1) {  // full height: keep the row chosen before
                std::string old = Settings::instance().get<std::string>(this->keys.zone, "lb");
                value += old.size() == 2 ? old[1] : 'b';
            }
            Settings::instance().set<std::string>(this->keys.zone, value);
            if (changed) changed();
            return true;
        });
        addGestureRecognizer(new brls::TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style style,
              brls::FrameContext* ctx) override {
        std::string current = Settings::instance().get<std::string>(keys.zone, "lb");
        bool selected = zone.size() == 1 ? current[0] == zone[0] : current == zone;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, 6);
        nvgFillColor(vg, a(nvgRGB(10, 10, 14)));
        nvgFill(vg);
        nvgStrokeWidth(vg, selected ? 3 : 1);
        nvgStrokeColor(vg, a(selected ? theme::accentLight() : theme::track()));
        nvgStroke(vg);
        // The chat block as wide and tall as the settings make it.
        float pad = 5;
        float bw = (w - 2 * pad) * pctSetting(keys.width, 30) / 100.0f;
        float bh = (h - 2 * pad) * pctSetting(keys.height, keys.height ? 50 : 100) / 100.0f;
        char row = zone.size() == 2 ? zone[1] : 'c';
        float bx = zone[0] == 'l' ? x + pad : x + w - pad - bw;
        float by = row == 't' ? y + pad : row == 'b' ? y + h - pad - bh : y + (h - bh) / 2;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bx, by, bw, bh, 3);
        nvgFillColor(vg, a(selected ? theme::accent() : nvgRGB(90, 90, 100)));
        nvgFill(vg);
        int lines = std::max(1, std::min(3, (int)(bh / 9)));
        for (int i = 0; i < lines; i++) {
            nvgBeginPath(vg);
            nvgRect(vg, bx + 4, by + 5 + i * (bh - 8) / lines, (bw - 8) * (i == 1 ? 0.6f : 0.85f), 2);
            nvgFillColor(vg, a(nvgRGBA(255, 255, 255, 170)));
            nvgFill(vg);
        }
    }

private:
    ZoneKeys keys;
    std::string zone;
};

/// The tiles in a grid (rows of left/right), rebuilt when the height switches between
/// full and partial; the D-pad moves across it like across a grid.
class ZonePicker : public CardGrid {
public:
    ZonePicker(ZoneKeys keys, std::function<void()> changed) : CardGrid(2, 10), keys(keys), changed(std::move(changed)) {
        build();
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style style, brls::FrameContext* ctx) override {
        if (isFull() != full) build();
        CardGrid::draw(vg, x, y, w, h, style, ctx);
    }
    /// Coming from outside: the left tile of the nearest row (the grid's own choice
    /// went by the cursor's x and landed on the right column).
    brls::View* getDefaultFocus() override {
        brls::View* current = brls::Application::getCurrentFocus();
        for (brls::View* v = current; v; v = v->getParent())
            if (v == this) return CardGrid::getDefaultFocus();
        brls::View* best = nullptr;
        float bestDistance = 0;
        for (brls::View* row : getChildren()) {
            auto* box = dynamic_cast<brls::Box*>(row);
            if (!box || box->getChildren().empty()) continue;
            brls::View* first = box->getChildren().front();
            float d = current ? std::fabs(row->getY() + row->getHeight() / 2 - (current->getY() + current->getHeight() / 2)) : 0;
            if (!best || d < bestDistance) best = first, bestDistance = d;
        }
        return best ? best : CardGrid::getDefaultFocus();
    }

private:
    bool isFull() const { return pctSetting(keys.height, keys.height ? 50 : 100) >= 100; }
    void build() {
        full = isFull();
        clear();
        // Left of the left column and right of the right one there is nothing: the
        // cursor stays. The player's settings panel sends Left to the play button
        // (an action on the panel), so the tiles answer Left themselves first:
        // right column → left tile of the same row, left column → stay.
        brls::View* left = nullptr;
        auto tile = [this, &left](const std::string& zone) {
            auto* t = new ZoneTile(keys, zone, changed);
            if (zone[0] == 'l') {
                left = t;
                t->registerAction("", brls::BUTTON_NAV_LEFT, [](brls::View*) { return true; }, true, true);
            } else {
                brls::View* target = left;
                t->registerAction("", brls::BUTTON_NAV_LEFT, [target](brls::View*) {
                    brls::Application::giveFocus(target);
                    return true;
                }, true, true);
                t->setCustomNavigationRoute(brls::FocusDirection::RIGHT, nullptr);
            }
            add(t);
        };
        if (full) {
            for (char side : {'l', 'r'}) tile(std::string(1, side));
            return;
        }
        for (char row : {'t', 'c', 'b'})
            for (char side : {'l', 'r'}) tile(std::string{side, row});
    }
    ZoneKeys keys;
    std::function<void()> changed;
    bool full = true;
};

brls::View* makeZonePicker(ZoneKeys keys, std::function<void()> changed) { return new ZonePicker(keys, changed); }

}  // namespace

// Chat background darkness: 0-100 % in steps of 10.
static std::vector<SettingOption> opacitySteps() {
    std::vector<SettingOption> o;
    for (int v = 0; v <= 100; v += 10) o.push_back({std::to_string(v), std::to_string(v) + "%"});
    return o;
}

namespace {

struct ToneSetting {
    const char* what;
    const char* title;
    int most = 100, step = 5;
};
// Round values, though the chat beside the video has 48 and 94: theme::bright().
constexpr ToneSetting BRIGHT = {key::TONE_BRIGHT, "chat_bright"};
constexpr ToneSetting OUTLINE = {key::TONE_OUTLINE, "chat_outline", 300, 25};
constexpr ToneSetting OUTLINE_CLEAR = {key::TONE_OUTLINE_CLEAR, "chat_outline_clear"};
constexpr ToneSetting BACK = {key::TONE_BACK, "chat_back"};
constexpr ToneSetting BACK_PAD = {key::TONE_BACK_PAD, "chat_back_pad"};
constexpr ToneSetting BACK_BLUR = {key::TONE_BACK_BLUR, "chat_back_blur"};

int dimmingNow() { return Settings::instance().get<int>(key::CHAT_OPACITY, 40); }

// Every dimming has defaults of its own, in the table of settings.cpp.
int tonePreset(const ToneSetting& t, bool grey) {
    return Settings::instance().preset<int>(key::chatTone(dimmingNow(), grey, t.what), 0);
}

int toneNow(const ToneSetting& t, bool grey) {
    auto& s = Settings::instance();
    const std::string own = key::chatTone(dimmingNow(), grey, t.what);
    int value = s.get<int>(own, 0);
    // The one brightness of the grey text chosen before 0.11.14 is where all of them begin.
    const std::string before = t.what != key::TONE_OUTLINE ? key::CHAT_GREY : key::chatTone(dimmingNow(), grey, key::TONE_OUTLINE_BEFORE);
    if (!s.has(own) && ((grey && t.what == key::TONE_BRIGHT) || t.what == key::TONE_OUTLINE) && s.has(before))
        value = s.get<int>(before, 0) * (t.what == key::TONE_OUTLINE ? 4 : 1);
    return (std::clamp(value, 0, t.most) + t.step / 2) / t.step * t.step;  // 48 and 94 of the versions before
}

SettingItem toneSlider(const ToneSetting& t, bool grey, std::function<void()> changed) {
    std::vector<SettingOption> options;
    // The outline in pixels, a bare number: «0», «0,25», «1,5».
    auto pixels = [](int v) { return decimal(v / 100.0, v % 100 == 0 ? 0 : v % 50 == 0 ? 1 : 2); };
    for (int v = 0; v <= t.most; v += t.step)
        options.push_back({std::to_string(v), t.what == key::TONE_OUTLINE ? pixels(v) : std::to_string(v) + "%"});
    auto item = asSlider(choice(tr(std::string("settings/") + t.title), "", options, std::move(changed)));
    item.getValue = [t, grey]() { return std::to_string(toneNow(t, grey)); };
    item.setValue = [t, grey](const std::string& v) { Settings::instance().set<int>(key::chatTone(dimmingNow(), grey, t.what), std::atoi(v.c_str())); };
    item.resetTo = [t, grey]() { return std::to_string(tonePreset(t, grey)); };
    return item;
}

const char* toneSwitch(bool grey) { return grey ? key::CHAT_GREY_STYLED : key::CHAT_MAIN_STYLED; }
bool styled(bool grey) { return Settings::instance().get<bool>(toneSwitch(grey), true); }

// «Оформлення тексту»: every dimming has its own values; the sliders change
// those of the dimming chosen now, so it stands here too.
SettingItem textStyle(SettingItem dimming, std::function<void()> changed) {
    dimming.relayout = true;
    dimming.description += " " + tr("settings_desc/chat_opacity_again");
    auto style = group(tr("settings/chat_text_colour"), "", [=]() {
        std::vector<SettingItem> items = {dimming};
        for (bool grey : {true, false}) {
            const char* name = grey ? "chat_grey_text" : "chat_main_text";
            auto on = described(toggle(tr(std::string("settings/") + name), toneSwitch(grey), true, changed), name);
            on.relayout = true;  // its sliders are under it
            items.push_back(on);
            for (const auto& t : {BRIGHT, OUTLINE, OUTLINE_CLEAR, BACK, BACK_PAD, BACK_BLUR}) {
                items.push_back(toneSlider(t, grey, changed));
                items.back().visible = [grey]() { return styled(grey); };
            }
        }
        return items;
    });
    style.description = tr("settings_desc/chat_text_colour");
    return style;
}

}  // namespace

ChatLine::Tone chatTone(bool grey) {
    if (!styled(grey)) return {grey ? theme::faint() : theme::text()};
    auto part = [grey](const ToneSetting& t) { return toneNow(t, grey) / 100.0f; };
    ChatLine::Tone tone{theme::bright(toneNow(BRIGHT, grey))};
    tone.outline = part(OUTLINE);
    tone.outlineSolid = 1 - part(OUTLINE_CLEAR);
    tone.back = part(BACK);
    tone.backPad = part(BACK_PAD) * ChatLine::Tone::PAD_MOST;
    tone.backBlur = part(BACK_BLUR) * ChatLine::Tone::BLUR_MOST;
    return tone;
}

SettingItem chatFont(const char* key, std::function<void()> changed, const char* title) {
    std::vector<SettingOption> sizes;
    for (int v = 10; v <= 40; v += 2) sizes.push_back({std::to_string(v), std::to_string(v) + " px"});
    return asSlider(intChoice(tr(title), key, 24, sizes, std::move(changed)));
}

std::vector<SettingItem> chat(std::function<void()> changed) {
    std::vector<SettingOption> actions = {{"cycle", tr("settings/plus_cycle")},
                                          {"side", tr("settings/plus_side")},
                                          {"overlay", tr("settings/plus_overlay")}};
    auto minus = choice(tr("settings/plus_action"), key::CHAT_BUTTON, actions, changed);
    minus.stringDefault = "cycle";
    auto chatButton = choice(tr("settings/chat_button"), key::CHAT_PANEL_BUTTON, actions, changed);
    chatButton.stringDefault = "cycle";
    // Sizes in % of the screen.
    std::vector<SettingOption> widths, heights;
    for (int v = 20; v <= 50; v += 5) widths.push_back({std::to_string(v), std::to_string(v) + "%"});
    for (int v = 20; v <= 100; v += 5) heights.push_back({std::to_string(v), std::to_string(v) + "%"});

    auto beside = group(tr("settings/chat_beside_group"), "", [changed, widths]() {
        SettingItem zone;
        zone.kind = Kind::Custom;
        zone.title = tr("settings/overlay_zone");
        zone.makeView = [changed]() {
            // Always the full height here: only the side (two tiles).
            return makeZonePicker({key::CHAT_SIDE_ZONE, nullptr, key::CHAT_WIDTH_PCT}, changed);
        };
        return std::vector<SettingItem>{
            asSlider(intChoice(tr("settings/chat_width"), key::CHAT_WIDTH_PCT, 30, widths, changed)),
            chatFont(key::CHAT_FONT_BESIDE, changed),
            described(zone, "overlay_zone"),
        };
    });
    beside.description = tr("settings_desc/chat_beside_group");

    auto over = group(tr("settings/chat_overlay_group"), "", [changed, widths, heights]() {
        SettingItem zone;
        zone.kind = Kind::Custom;
        zone.title = tr("settings/overlay_zone");
        zone.makeView = [changed]() {
            return makeZonePicker({key::CHAT_OVERLAY_ZONE, key::CHAT_OVERLAY_HEIGHT, key::CHAT_OVERLAY_WIDTH_PCT}, changed);
        };
        auto blur = described(toggle(tr("settings/chat_blur"), key::CHAT_BLUR, true, changed), "chat_blur");
        blur.relayout = true;
        std::vector<SettingOption> levels;
        for (int v = 5; v <= 100; v += 5) levels.push_back({std::to_string(v), std::to_string(v) + "%"});  // 0 % is the switch
        auto level = asSlider(intChoice(tr("settings/chat_blur_level"), key::CHAT_BLUR_LEVEL, 20, levels, changed));
        level.visible = []() { return Settings::instance().get<bool>(key::CHAT_BLUR, true); };
        const auto dimming = described(asSlider(intChoice(tr("settings/chat_opacity"), key::CHAT_OPACITY, 40, opacitySteps(), changed)), "chat_opacity");
        return std::vector<SettingItem>{
            asSlider(intChoice(tr("settings/chat_height"), key::CHAT_OVERLAY_HEIGHT, 50, heights, changed)),
            asSlider(intChoice(tr("settings/chat_width"), key::CHAT_OVERLAY_WIDTH_PCT, 30, widths, changed)),
            chatFont(key::CHAT_FONT_FULL, changed),
            dimming,
            blur,
            level,
            textStyle(dimming, changed),
            described(zone, "overlay_zone"),
        };
    });
    over.description = tr("settings_desc/chat_overlay_group");

    // Which button switches between "next to" and "over the video", and how.
    auto modeGroup = group(tr("settings/chat_mode"), "", [minus, chatButton]() {
        return std::vector<SettingItem>{described(minus, "plus_action"), described(chatButton, "chat_button")};
    });
    modeGroup.description = tr("settings_desc/chat_mode");

    return {
        beside,
        over,
        modeGroup,
        described(toggle(tr("settings/chat_time"), key::CHAT_TIME, false, changed), "chat_time"),
        described(toggle(tr("settings/chat_badges"), key::CHAT_BADGES, true, changed), "chat_badges"),
        described(toggle(tr("settings/chat_for_me"), key::CHAT_FOR_ME, true, changed), "chat_for_me"),
        described(toggle(tr("settings/chat_rewards"), key::CHAT_REWARDS, true, changed), "chat_rewards"),
        described(toggle(tr("settings/chat_animated"), key::CHAT_ANIMATED, true, changed), "chat_animated"),
        described(toggle(tr("settings/chat_7tv"), key::CHAT_7TV, true, changed), "chat_7tv"),
        described(asSlider(intChoice(tr("settings/chat_history"), key::CHAT_HISTORY, 200,
                                     {{"0", tr("settings/off")}, {"50", "50"}, {"100", "100"}, {"150", "150"}, {"200", "200"}},
                                     changed)),
                  "chat_history"),
        chatFont(key::CHAT_FONT_KEYBOARD, changed, "settings/chat_font_keyboard"),
        described(toggle(tr("settings/chat_hide_keyboard"), key::CHAT_HIDE_KEYBOARD, false, nullptr), "chat_hide_keyboard"),
        described(toggle(tr("settings/chat_defer_hidden"), key::CHAT_DEFER_HIDDEN, true, changed), "chat_defer_hidden"),
    };
}

// Chat sizes moved from pixels and named sizes to % of the screen (0.9.3): carry the
// old choices over once, to the nearest new step.
void migrateChatSettings() {
    auto& s = Settings::instance();
    auto snap = [](float v, int lo, int hi, int step) {
        int r = (int)std::lround(v / step) * step;
        return std::clamp(r, lo, hi);
    };
    // Only for who has the older settings: everybody else gets the defaults.
    auto any = [&s](std::initializer_list<const char*> keys) {
        return std::any_of(keys.begin(), keys.end(), [&s](const char* k) { return s.has(k); });
    };
    if (!s.has(key::CHAT_WIDTH_PCT) && any({key::CHAT_WIDTH, key::CHAT_SIDE_POS})) {
        s.set<int>(key::CHAT_WIDTH_PCT, snap(s.get<int>(key::CHAT_WIDTH, 400) * 100.0f / 1280, 20, 50, 5));
        bool left = s.get<std::string>(key::CHAT_SIDE_POS, "right") == "left";
        s.set<std::string>(key::CHAT_SIDE_ZONE, left ? "lb" : "rb");
    }
    if (!s.has(key::CHAT_OVERLAY_HEIGHT) && any({key::CHAT_OVERLAY_STYLE, key::CHAT_OVERLAY_SIZE, key::CHAT_OVERLAY_WIDTH, key::CHAT_OVERLAY_SIDE,
                                                 key::CHAT_FONT, key::CHAT_FONT_COMPACT})) {
        bool compact = s.get<std::string>(key::CHAT_OVERLAY_STYLE, "full") == "compact";
        s.set<int>(key::CHAT_OVERLAY_WIDTH_PCT, snap(s.get<int>(key::CHAT_OVERLAY_WIDTH, 400) * 100.0f / 1280, 20, 50, 5));
        // A new user (no older chat settings) starts at half the screen height.
        bool fresh = s.get<std::string>(key::CHAT_OVERLAY_STYLE, "").empty();
        int height = fresh ? 50 : !compact ? 100 : s.get<std::string>(key::CHAT_OVERLAY_SIZE, "big") == "small" ? 30 : 50;
        if (!compact) {
            std::string zone = s.has(key::CHAT_OVERLAY_ZONE) ? s.get<std::string>(key::CHAT_OVERLAY_ZONE, "rb") : "rb";
            char row = zone.size() == 2 ? zone[1] : 'b';
            bool left = s.get<std::string>(key::CHAT_OVERLAY_SIDE, "right") == "left";
            s.set<std::string>(key::CHAT_OVERLAY_ZONE, std::string{left ? 'l' : 'r', row});
        }
        int oldFont = s.get<int>(key::CHAT_FONT, 23);
        auto font = [&s, oldFont](const char* k) { return (float)(s.has(k) ? s.get<int>(k, oldFont) : oldFont); };
        s.set<int>(key::CHAT_FONT_FULL, snap(font(compact ? key::CHAT_FONT_COMPACT : key::CHAT_FONT_FULL), 10, 40, 2));
        s.set<int>(key::CHAT_FONT_BESIDE, snap(font(key::CHAT_FONT_BESIDE), 10, 40, 2));
        s.set<int>(key::CHAT_OVERLAY_HEIGHT, height);
    }
}

std::vector<SettingItem> interfaceFonts() {
    // Stored as the real scale; shown relative to the default (real 115% = «100%»).
    std::vector<SettingOption> sizes = {{"85", "70%"}, {"100", "85%"}, {"115", "100%"}, {"130", "115%"}, {"145", "130%"}};
    // Rebuild every screen with the new size once the slider stops for a moment (a
    // rebuild per step would be slow); the same slider keeps the focus.
    auto after = [](size_t item) {
        return [item]() {
            static int generation = 0;
            int ticket = ++generation;
            brls::delay(700, [ticket, item]() {
                if (ticket != generation) return;
                if (auto* main = MainActivity::current()) main->rebuildForFont(item);
            });
        };
    };
    // Its name in both languages: whoever picked the wrong one still finds it.
    auto language = described(choice("Мова / Language", key::LANGUAGE, {{"uk", "Українська"}, {"en-US", "English"}}, []() {
        setLanguage(Settings::instance().get<std::string>(key::LANGUAGE, "uk"));
        tag_filter::applyLabels();
        brls::sync([]() {
            if (auto* main = MainActivity::current()) main->rebuildForFont(0);
        });
    }), "language");
    std::vector<SettingOption> languages = {{"", tr("settings/stream_language_same")}};
    for (auto& code : stream_languages::byName()) languages.push_back({code, stream_languages::name(code)});
    auto streams = described(choice(tr("settings/stream_language"), key::STREAM_LANGUAGE, std::move(languages), nullptr), "stream_language");
    // The strip on this very page shows the change.
    auto hints = []() { brls::Application::requestFrame(); };
    auto strip = described(toggle(tr("settings/button_hints"), key::BUTTON_HINTS, true, hints), "button_hints");
    strip.relayout = true;
    auto clear = [hints](const char* name, const char* key, int def, int most) {
        std::vector<SettingOption> steps;
        for (int v = 0; v <= most; v += 5) steps.push_back({std::to_string(v), std::to_string(v) + "%"});
        auto item = described(asSlider(intChoice(tr(std::string("settings/") + name), key, def, steps, hints)), name);
        item.visible = []() { return Settings::instance().get<bool>(key::BUTTON_HINTS, true); };
        return item;
    };
    return {
        language,
        streams,
        described(asSlider(intChoice(tr("settings/font_main"), key::FONT_MAIN, 115, sizes, after(2))), "font_main"),
        described(asSlider(intChoice(tr("settings/font_caption"), key::FONT_CAPTION, 115, sizes, after(3))), "font_caption"),
        strip,
        clear("hints_plate", key::HINTS_PLATE, 60, 100),
        clear("hints_buttons", key::HINTS_BUTTONS, 50, 90),
    };
}

// Key-press vibration: how much weaker it is with both Joy-Con on the console, its length and
// pitch; each change plays the click as a preview.
SettingItem vibrationAttached() {
    std::vector<SettingOption> times;
    for (int v = 10; v <= 20; v++) times.push_back({std::to_string(v), decimal(v / 10.0, v % 10 ? 1 : 0) + "×"});
    return described(asSlider(intChoice(tr("settings/vibration_attached"), key::ATTACHED_VIBRATION, 20, times,
                                        []() { haptics::pulse(); })),
                     "vibration_attached");
}

SettingItem vibrationLength() {
    std::vector<SettingOption> ms;
    for (int v : {5, 10, 15, 20, 25, 30, 40, 50, 60}) ms.push_back({std::to_string(v), tr("common/milliseconds", v)});
    return described(asSlider(intChoice(tr("settings/vibration_ms"), key::KEYBOARD_VIBRATION_MS, 30, ms,
                                        []() { haptics::pulse(); })),
                     "vibration_ms");
}

SettingItem vibrationPitch() {
    std::vector<SettingOption> hz;
    for (int v = 100; v <= 325; v += 25) hz.push_back({std::to_string(v), tr("common/hertz", v)});
    return described(asSlider(intChoice(tr("settings/vibration_hz"), key::KEYBOARD_VIBRATION_HZ, 125, hz,
                                        []() { haptics::pulse(); })),
                     "vibration_hz");
}

static SettingItem factoryReset();

// Hold times, 0.1–1 s: a slider touch longer than this does not move it; a key held
// this long types its extra symbol.
static SettingItem holdTime(const std::string& title, const char* key, int def, const char* description) {
    std::vector<SettingOption> tenths;
    for (int v = 1; v <= 10; v++) tenths.push_back({std::to_string(v), tr("common/seconds", v == 10 ? "1" : decimal(v / 10.0))});
    return described(asSlider(intChoice(title, key, def, tenths, nullptr)), description);
}

// Held «Видалити»: after how long it repeats, 0.3–1 s.
static SettingItem eraseDelay() {
    std::vector<SettingOption> tenths;
    for (int v = 3; v <= 10; v++) tenths.push_back({std::to_string(v), tr("common/seconds", v == 10 ? "1" : decimal(v / 10.0))});
    return described(asSlider(intChoice(tr("settings/erase_delay"), key::ERASE_DELAY, 5, tenths, nullptr)), "erase_delay");
}

// ... and how fast: characters per second.
static SettingItem eraseRate(const std::string& title, const char* key, int def, int from, int to, const char* description) {
    std::vector<SettingOption> rates;
    for (int v = from; v <= to; v += 5) rates.push_back({std::to_string(v), std::to_string(v) + " " + tr("settings/per_second")});
    return described(asSlider(intChoice(title, key, def, rates, nullptr)), description);
}

// Опції › «Рух Joy-Con» › «Розширене»: for trying the pointer's mathematics on a
// console. The best values stay as the defaults.
static std::vector<SettingItem> motionTuning() {
    auto choice = [](const char* title, const char* key, int def, std::vector<std::string> names) {
        std::vector<SettingOption> options;
        for (size_t i = 0; i < names.size(); i++) options.push_back({std::to_string(i), tr("settings/" + names[i])});
        return described(asSlider(intChoice(tr(std::string("settings/") + title), key, def, options, motion_cursor::applySettings)), title);
    };
    auto base = choice("motion_base", key::MOTION_BASE, 0, {"motion_base_horizon", "motion_base_pose"});
    base.relayout = true;
    auto gravity = choice("motion_gravity", key::MOTION_GRAVITY, 1, {"motion_gravity_weak", "motion_gravity_usual", "motion_gravity_strong"});
    gravity.visible = []() { return Settings::instance().get<int>(key::MOTION_BASE, 0) == 0; };
    return {
        base,
        gravity,
        choice("motion_drift", key::MOTION_DRIFT, 2, {"motion_drift_loose", "motion_drift_standard", "motion_drift_tight"}),
        choice("motion_twist", key::MOTION_TWIST, 2, {"off", "motion_twist_weak", "motion_twist_usual"}),
        described(toggle(tr("settings/motion_creep"), key::MOTION_CREEP, true, motion_cursor::applySettings), "motion_creep"),
    };
}

// Опції › «Рух Joy-Con»: the values are read again after every change, so they
// can be tried while the panel is open.
SettingItem motion() {
    auto percent = [](const char* title, const char* key, int def, int from, int to, int step) {
        std::vector<SettingOption> options;
        for (int v = from; v <= to; v += step) options.push_back({std::to_string(v), std::to_string(v) + " %"});
        return described(asSlider(intChoice(tr(std::string("settings/") + title), key, def, options, motion_cursor::applySettings)), title);
    };
    return group(tr("settings/motion"), "motion", [percent]() {
        auto on = described(toggle(tr("settings/motion_cursor"), key::MOTION_CURSOR, true, motion_cursor::applySettings), "motion_cursor");
        on.relayout = true;
        SettingItem teach;
        teach.kind = Kind::Action;
        teach.title = tr("settings/motion_teach");
        teach.description = tr("settings_desc/motion_teach");
        teach.action = []() {
            brls::Application::pushActivity(new WristLessonActivity([]() {
                brls::Application::popActivity(brls::TransitionAnimation::FADE, []() { SettingsList::changedElsewhere().fire(); });
            }));
        };
        // The TV itself may show everything late.
        auto tv = described(info(tr("settings/motion_tv"), ""), "motion_tv");
        tv.visible = []() { return Settings::instance().docked() && Settings::instance().get<bool>(key::MOTION_CURSOR, true); };
        std::vector<SettingOption> steady;
        for (int v = 0; v <= 50; v += 5)
            steady.push_back({std::to_string(v), v == 0 ? tr("settings/off") : tr("common/degrees", decimal(v / 10.0))});
        std::vector<SettingOption> hide;
        for (int s : {2, 4, 8, 10, 12}) hide.push_back({std::to_string(s), tr("common/seconds", s)});
        hide.push_back({"0", tr("settings/motion_hide_never")});  // after the longest time
        const std::vector<SettingOption> smooth = {{"0", tr("settings/off")}, {"1", tr("settings/smooth_weak")}, {"2", tr("settings/smooth_usual")}};
        std::vector<SettingItem> items = {
            teach,
            percent("motion_speed", key::MOTION_SPEED, 100, 20, 300, 20),
            percent("motion_vertical", key::MOTION_VERTICAL, 100, 50, 150, 10),
            described(asSlider(intChoice(tr("settings/motion_tremor"), key::MOTION_TREMOR, 5, steady, motion_cursor::applySettings)), "motion_tremor"),
            described(asSlider(intChoice(tr("settings/motion_smooth"), key::MOTION_SMOOTH, 1, smooth, motion_cursor::applySettings)), "motion_smooth"),
            described(toggle(tr("settings/motion_steady_press"), key::MOTION_STEADY_PRESS, true, motion_cursor::applySettings), "motion_steady_press"),
            described(toggle(tr("settings/motion_edges"), key::MOTION_EDGES, true, motion_cursor::applySettings), "motion_edges"),
            described(asSlider(intChoice(tr("settings/motion_hide"), key::MOTION_HIDE, 8, hide, motion_cursor::applySettings)),
                      "motion_hide"),
        };
        items.push_back(tv);
        auto advanced = group(tr("settings/advanced"), "", motionTuning);
        advanced.description = tr("settings_desc/motion_advanced");
        advanced.startsGroup = true;
        items.push_back(advanced);
        for (auto& i : items)
            if (!i.visible) i.visible = []() { return Settings::instance().get<bool>(key::MOTION_CURSOR, true); };
        items.insert(items.begin(), on);
        return items;
    });
}

// Опції › «Записати рухи», under «Надіслати журнал».
SettingItem recordMotion() {
    SettingItem recording;
    recording.kind = Kind::Action;
    recording.icon = "motion";
    recording.title = tr("settings/motion_record");
    recording.action = []() { brls::Application::pushActivity(new MotionRecorderActivity()); };
    recording.visible = []() { return github::hasToken() && Settings::instance().get<bool>(key::MOTION_CURSOR, true); };
    return recording;
}

// Опції › «Фільтр за тегами».
SettingItem tagFilter() {
    SettingItem list;
    list.kind = Kind::Custom;
    list.makeView = []() { return createTagFilter(MainActivity::pageWidth()); };
    return group(tr("tags/title"), "filter", [list]() { return std::vector<SettingItem>{list}; });
}

// Опції › «Надіслати журнал», under «Про програму»: only with a key on the card.
SettingItem sendLogs() {
    SettingItem logs;
    logs.kind = Kind::Custom;
    logs.makeView = []() { return (brls::View*)updates::createSendLogs(); };
    auto send = group(tr("report/title"), "send", [logs]() { return std::vector<SettingItem>{logs}; });
    send.visible = []() { return github::hasToken(); };
    return send;
}

// Функції › Додатково: the log and the reset.
static std::vector<SettingItem> more() {
    auto log = describedWithFolder(toggle(tr("settings/log"), "log_enabled", false, nullptr), "log");
    log.relayout = true;
    auto motion = described(toggle(tr("settings/motion_log"), key::MOTION_LOG, false, motion_cursor::applySettings), "motion_log");
    motion.visible = []() { return Settings::instance().get<bool>("log_enabled", false); };
    return {log, motion, described(factoryReset(), "factory_reset")};
}

std::vector<SettingItem> features(std::function<void()> changed) {
    auto keyboard = choice(tr("settings/keyboard"), key::KEYBOARD,
                           {{"twns", tr("settings/keyboard_twns")}, {"system", tr("settings/keyboard_system")}}, changed);
    keyboard.stringDefault = "twns";
    auto vibration = asSlider(intChoice(tr("settings/keyboard_vibration"), key::KEYBOARD_VIBRATION_LEVEL, 4,
                               {{"0", tr("settings/vibration_off")},
                                {"1", tr("settings/vibration_weak")},
                                {"2", tr("settings/vibration_medium")},
                                {"3", tr("settings/vibration_strong")},
                                {"4", tr("settings/vibration_xstrong")}},
                               [changed]() {
                                   if (changed) changed();
                                   haptics::pulse();
                               }));
    // Emote cache on the card: its size, and a button that deletes it.
    SettingItem cache;
    cache.kind = Kind::Action;
    cache.title = tr("settings/clear_cache");
    cache.detail = []() {
        const auto bytes = disk_cache::bytes();
        return bytes ? tr("common/megabytes", decimal(*bytes / 1048576.0)) : tr("settings/cache_counting");
    };
    cache.action = []() {
        auto* alert = new Alert(tr("settings/clear_cache_title"), tr("settings/clear_cache_confirm"));
        alert->addAction(tr("settings/clear_cache"), []() {
            disk_cache::clear();
            SettingsList::changedElsewhere().fire();  // the size beside the button
            toast(tr("settings/cache_cleared"));
        }, true);
        alert->open();
    };
    // How big the cache may grow.
    std::vector<SettingOption> sizes;
    for (int mb = 100; mb <= 300; mb += 50) sizes.push_back({std::to_string(mb), tr("common/megabytes", mb)});
    auto cacheSize = asSlider(intChoice(tr("settings/cache_size"), key::CACHE_MB, 200, sizes, []() {
        disk_cache::trim();
    }));
    return {
        described(keyboard, "keyboard"),
        described(vibration, "keyboard_vibration"),
        vibrationAttached(),
        vibrationLength(),
        vibrationPitch(),
        holdTime(tr("settings/key_hold"), key::KEY_HOLD, 5, "key_hold"),
        holdTime(tr("settings/slider_tap"), key::SLIDER_TAP, 4, "slider_tap"),
        eraseDelay(),
        eraseRate(tr("settings/erase_rate"), key::ERASE_RATE, 10, 5, 20, "erase_rate"),
        eraseRate(tr("settings/erase_fast_rate"), key::ERASE_FAST_RATE, 25, 10, 40, "erase_fast_rate"),
        described(toggle(tr("settings/hold_to_leave"), key::HOLD_TO_LEAVE, true, nullptr), "hold_to_leave"),
        described(toggle(tr("settings/cpu_boost"), key::CPU_BOOST, true,
                         []() { perf::setBoostEnabled(Settings::instance().get<bool>(key::CPU_BOOST, true)); }),
                  "cpu_boost"),
        described(cacheSize, "cache_size"),
        describedWithFolder(cache, "clear_cache"),
        group(tr("settings/more"), "", []() { return more(); }),
    };
}

std::vector<SettingItem> account() {
    auto s = twitch::Auth::instance().session();
    SettingItem logout;
    logout.kind = Kind::Action;
    logout.title = tr("settings/logout");
    logout.action = []() {
        auto* alert = new Alert(tr("settings/logout_title"), tr("settings/logout_confirm"));
        alert->addAction(tr("settings/logout"), []() {
            twitch::Auth::instance().logout();
            twitch::Auth::twitchApp().logout();
            nav::openLogin();
        }, true);
        alert->open();
    };
    // The second login, as Twitch's TV app, for channel points and Bits.
    SettingItem second;
    second.kind = Kind::Action;
    second.title = tr("settings/points_login");
    second.description = tr("settings_desc/points_login");
    second.getValue = []() {
        auto t = twitch::Auth::twitchApp().session();
        return t.valid() ? t.displayName : tr("settings/points_login_none");
    };
    second.action = []() {
        if (!twitch::Auth::twitchApp().loggedIn()) {
            brls::Application::pushActivity(new LoginActivity(true));
            return;
        }
        auto* alert = new Alert(tr("settings/points_login"), tr("settings/points_logout_confirm"));
        alert->addAction(tr("settings/logout"), []() { twitch::Auth::twitchApp().logout(); }, true);
        alert->open();
    };
    return {info(tr("settings/logged_in_as"), s.displayName), second, described(logout, "logout")};
}

// Every setting back to its default; the Twitch logins stay. The app closes. The
// button must be held for 2 s so it cannot happen by accident.
static SettingItem factoryReset() {
    SettingItem reset;
    reset.kind = Kind::Action;
    reset.title = tr("settings/factory_reset");
    reset.action = []() {
        auto* alert = new Alert(tr("settings/factory_reset_title"),
                                tr("settings/factory_reset_confirm") + "\n" + tr("settings/factory_reset_hold"));
        alert->addActionView(new HoldButton(tr("settings/factory_reset_do"), []() {
            Settings::instance().reset();
            brls::Application::quit();
        }));
        alert->open();
    };
    return reset;
}

std::vector<SettingItem> about() {
    return {
        info(tr("settings/about_line"), tr("settings/version") + " " + TWNS_VERSION),
        [] {
            SettingItem check;
            check.kind = Kind::Action;
            check.title = tr("update/check");
            check.action = []() { updates::checkNow(); };
            return check;
        }(),
        info(tr("settings/license"), "GPL-3.0"),
        described(info(tr("settings/emoji_credit"), "Twemoji, CC-BY 4.0"), "emoji_credit"),
        described(info(tr("settings/qr_credit"), "Nayuki, MIT"), "qr_credit"),
    };
}

}  // namespace twns::settings_items
