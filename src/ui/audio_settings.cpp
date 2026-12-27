#include "ui/settings_items.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "player/mpv_player.hpp"

namespace twns::settings_items {

SettingItem tenthsSlider(const std::string& name, const char* key, int from, int to, int step, int def,
                         std::function<std::string(int)> label, std::function<bool()> visible) {
    SettingItem i;
    i.kind = SettingItem::Kind::Choice;
    i.slider = true;
    i.title = tr("settings/" + name);
    i.description = tr("settings_desc/" + name);
    i.key = key;
    i.intValue = true;
    i.intDefault = def;
    for (int v = from; v <= to; v += step) i.options.push_back({std::to_string(v), label(v)});
    i.visible = std::move(visible);
    return i;
}

std::vector<SettingItem> audioRows(const SettingItem& volume) {
    auto apply = []() { MpvPlayer::instance().applyAudioFilters(); };
    auto toggle = [apply](const char* name, const char* key, bool on = false) {
        SettingItem t;
        t.kind = SettingItem::Kind::Toggle;
        t.title = tr(std::string("settings/") + name);
        t.description = tr(std::string("settings_desc/") + name);
        t.key = key;
        t.boolDefault = on;
        t.relayout = true;  // its sliders appear under it
        t.onChanged = apply;
        return t;
    };
    auto limOn = []() { return Settings::instance().get<bool>(key::AUDIO_LIMITER, true); };
    auto compOn = []() { return Settings::instance().get<bool>(key::AUDIO_COMPRESSOR, false); };
    auto ms = [](int v) { return std::to_string(v) + " " + tr("common/ms"); };
    auto db = [](int v) { return std::to_string(v) + " " + tr("common/db"); };
    std::vector<SettingItem> list;
    list.push_back(toggle("audio_limiter", key::AUDIO_LIMITER, true));  // on unless turned off
    list.push_back(tenthsSlider("limiter_limit", key::LIMITER_LIMIT, -60, 0, 5, 0,
                                [](int t) { return decimal(t / 10.0) + " " + tr("common/db"); }, limOn));
    list.push_back(tenthsSlider("limiter_attack", key::LIMITER_ATTACK, 1, 20, 1, 5, ms, limOn));
    list.push_back(tenthsSlider("limiter_release", key::LIMITER_RELEASE, 20, 500, 20, 60, ms, limOn));
    list.push_back(toggle("audio_compressor", key::AUDIO_COMPRESSOR));
    // Loud sounds pressed down, quiet ones pulled up, each with its own
    // threshold, strength and smoothness; attack, release and gain for both.
    auto ratio = [](int t) { return decimal(t / 10.0) + ":1"; };
    list.push_back(tenthsSlider("comp_threshold", key::COMP_THRESHOLD, -40, -6, 2, -10, db, compOn));
    list.push_back(tenthsSlider("comp_ratio", key::COMP_RATIO, 10, 100, 5, 40, ratio, compOn));
    list.push_back(tenthsSlider("comp_knee", key::COMP_KNEE, 0, 18, 3, 9, db, compOn));
    list.push_back(tenthsSlider("comp_low_threshold", key::COMP_LOW_THRESHOLD, -60, -20, 2, -40, db, compOn));
    list.push_back(tenthsSlider("comp_low_ratio", key::COMP_LOW_RATIO, 10, 100, 5, 10, ratio, compOn));
    list.push_back(tenthsSlider("comp_low_knee", key::COMP_LOW_KNEE, 0, 18, 3, 9, db, compOn));
    list.push_back(tenthsSlider("comp_attack", key::COMP_ATTACK, 5, 100, 5, 20, ms, compOn));
    list.push_back(tenthsSlider("comp_release", key::COMP_RELEASE, 50, 1000, 50, 250, ms, compOn));
    list.push_back(tenthsSlider("comp_makeup", key::COMP_MAKEUP, 0, 18, 1, 1, db, compOn));
    for (auto& i : list)
        if (!i.onChanged) i.onChanged = apply;
    list.insert(list.begin(), volume);  // the same «Гучність» as on the first page, first here
    // Last in the list, switched on like the others with its bands
    // under it.
    auto eqOn = []() { return Settings::instance().get<bool>(key::AUDIO_EQ, true); };
    list.push_back(toggle("audio_eq_on", key::AUDIO_EQ, true));
    auto single = toggle("audio_eq_single", key::AUDIO_EQ_SINGLE);
    single.boolDefault = true;
    single.visible = eqOn;
    list.push_back(single);
    auto skipZero = toggle("audio_eq_skip_zero", key::AUDIO_EQ_SKIP_ZERO);
    skipZero.boolDefault = true;
    skipZero.relayout = false;
    skipZero.visible = []() {
        auto& s = Settings::instance();
        return s.get<bool>(key::AUDIO_EQ, true) && !s.get<bool>(key::AUDIO_EQ_SINGLE, true);
    };
    list.push_back(skipZero);
    // The low end cut, before the bands; its frequency shows when it is on.
    auto hpf = toggle("audio_hpf", key::AUDIO_HPF, true);
    hpf.visible = eqOn;
    list.push_back(hpf);
    auto hpfHz = tenthsSlider("audio_hpf_hz", key::AUDIO_HPF_HZ, 100, 300, 20, 100,
                              [](int hz) { return std::to_string(hz) + " " + tr("common/hz"); }, []() {
                                  auto& s = Settings::instance();
                                  return s.get<bool>(key::AUDIO_EQ, true) && s.get<bool>(key::AUDIO_HPF, true);
                              });
    hpfHz.onChanged = apply;
    list.push_back(hpfHz);
    for (int hz : MpvPlayer::eqBands()) {
        auto band = tenthsSlider("eq_band", MpvPlayer::eqKey(hz).c_str(), -12, 12, 1, 0,
                                 [](int g) { return (g > 0 ? "+" : "") + std::to_string(g) + " " + tr("common/db"); }, eqOn);
        band.title = hz >= 1000 ? (hz % 1000 ? decimal(hz / 1000.0) : std::to_string(hz / 1000)) + " " + tr("common/khz") : std::to_string(hz) + " " + tr("common/hz");
        band.description.clear();
        band.onChanged = apply;
        list.push_back(band);
    }
    // Off again when the settings close. Its own switch, shown with the
    // equalizer off too, last in the list.
    SettingItem noise;
    noise.kind = SettingItem::Kind::Toggle;
    noise.title = tr("settings/pink_noise");
    noise.description = tr("settings_desc/pink_noise");
    noise.getValue = []() { return MpvPlayer::instance().pinkNoise() ? std::string("1") : std::string("0"); };
    noise.setValue = [](const std::string& v) { MpvPlayer::instance().setPinkNoise(v == "1"); };
    noise.startsGroup = true;
    list.push_back(noise);
    list.front().startsGroup = true;  // the volume
    for (auto& i : list)
        if (i.key == key::AUDIO_LIMITER || i.key == key::AUDIO_COMPRESSOR || i.key == key::AUDIO_EQ) i.startsGroup = true;
    return list;
}

SettingItem audioProcessing(const SettingItem& volume) {
    auto audio = group(tr("settings/player_audio"), "volume", [volume]() { return audioRows(volume); });
    audio.description = tr("settings_desc/player_audio");
    return audio;
}

}  // namespace twns::settings_items
