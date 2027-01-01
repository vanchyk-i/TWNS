#pragma once

#include "ui/chat_line.hpp"
#include "ui/settings_list.hpp"

#include <functional>

namespace twns::settings_items {

SettingItem qualityDefault();
std::vector<SettingOption> volumeSteps();
int volumeDefault();  // 100..150, step 10
std::vector<SettingItem> video(std::function<void()> changed = nullptr);
/// «Аудіо»: the limiter, the compressor, the equalizer and the pink noise, for all
/// videos, under this volume. The settings that show it call MpvPlayer::setTuning().
SettingItem audioProcessing(const SettingItem& volume);
/// The same rows without a submenu of their own.
std::vector<SettingItem> audioRows(const SettingItem& volume);
/// A slider over whole steps of a value kept as an integer (tenths of a second, percent);
/// `label` writes a value for the screen.
SettingItem tenthsSlider(const std::string& name, const char* key, int from, int to, int step, int def,
                         std::function<std::string(int)> label, std::function<bool()> visible);
SettingItem hwdec(std::function<void()> changed = nullptr);
std::vector<SettingItem> audio(std::function<void()> changed = nullptr);
std::vector<SettingItem> chat(std::function<void()> changed = nullptr);
/// «Розмір шрифту» of one place of the chat, in pixels.
SettingItem chatFont(const char* key, std::function<void()> changed = nullptr, const char* title = "settings/chat_font");
/// Once: old chat sizes (pixels, named sizes) to the % settings of 0.9.3.
void migrateChatSettings();
std::vector<SettingItem> interfaceFonts();
/// Key-press vibration length and pitch (general settings › Функції).
SettingItem vibrationAttached();
SettingItem vibrationLength();
SettingItem vibrationPitch();
std::vector<SettingItem> features(std::function<void()> changed = nullptr);
std::vector<SettingItem> account();
std::vector<SettingItem> about();
SettingItem motion();
SettingItem tagFilter();
SettingItem sendLogs();
SettingItem recordMotion();
/// How the words of the chat over the video are drawn at the dimming chosen now.
ChatLine::Tone chatTone(bool grey);

SettingItem group(const std::string& title, const std::string& icon, std::function<std::vector<SettingItem>()> items,
                  std::function<std::string()> summary = nullptr);

}  // namespace twns::settings_items
