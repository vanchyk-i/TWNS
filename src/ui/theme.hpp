#pragma once

#include <borealis.hpp>

#include <string>

namespace twns::theme {

/// The page.
inline NVGcolor background() { return nvgRGB(14, 14, 18); }
/// Full-height parts of the screen: the menu, the chat, the player's settings.
inline NVGcolor panel() { return nvgRGB(24, 24, 29); }
/// Blocks on a page: rows of settings.
inline NVGcolor surface() { return nvgRGB(24, 24, 29); }
inline NVGcolor raised() { return nvgRGB(38, 38, 44); }
/// Windows over the page.
inline NVGcolor sheet() { return nvgRGB(38, 38, 44); }
/// Controls: buttons, fields, letter keys.
inline NVGcolor pill() { return nvgRGB(47, 47, 53); }
/// What rises from a key under a finger, and its edge.
inline NVGcolor bubble() { return nvgRGB(63, 62, 71); }
inline NVGcolor bubbleEdge() { return nvgRGB(90, 90, 102); }
/// Round touch buttons of the main screen.
inline NVGcolor disc() { return nvgRGBA(0, 0, 0, 140); }
/// Tags: not pressable, so quieter than buttons.
inline NVGcolor chip() { return nvgRGB(47, 47, 53); }
/// The open section in the menu, the chosen line of a list.
inline NVGcolor selected() { return nvgRGB(38, 38, 44); }
/// Slider track, progress line, thread bar.
inline NVGcolor track() { return nvgRGB(47, 47, 53); }
inline NVGcolor switchOff() { return nvgRGB(58, 58, 66); }
inline NVGcolor accent() { return nvgRGB(145, 71, 255); }
/// Text and signs on accent(), on dark badges and on coloured tiles.
inline NVGcolor onAccent() { return nvgRGB(239, 239, 241); }
/// Accent as text and thin lines.
inline NVGcolor accentLight() { return nvgRGB(169, 112, 255); }
inline NVGcolor text() { return nvgRGB(239, 239, 241); }
inline NVGcolor muted() { return nvgRGB(173, 173, 184); }
inline NVGcolor faint() { return nvgRGB(122, 122, 133); }
inline constexpr int FAINT_PERCENT = 48;  // how bright faint() is
inline constexpr int TEXT_PERCENT = 94;   // and text()
/// A grey for words, `percent` of white: faint() and text() stand where they are.
NVGcolor bright(int percent);
inline NVGcolor live() { return nvgRGB(235, 4, 0); }
inline NVGcolor starred() { return nvgRGB(255, 200, 40); }  // a favourite
inline NVGcolor ready() { return nvgRGB(0, 170, 90); }  // something to take: the chest with points
/// Lines between parts; some places have their own shade.
inline NVGcolor line(NVGcolor shade = nvgRGB(38, 38, 44)) { return shade; }
/// Thin dividers between rows and messages.
inline NVGcolor divider(float strength) { return nvgRGBAf(1, 1, 1, strength); }
/// The focus frame and plain signs: always the strongest contrast on the screen.
inline NVGcolor focus() { return nvgRGB(255, 255, 255); }
/// The strip of button hints.
inline NVGcolor strip() { return nvgRGB(16, 16, 20); }
/// Something to know about, not an error.
inline NVGcolor caution() { return nvgRGB(255, 190, 60); }
/// The words of a button that takes something away for good.
inline NVGcolor danger() { return nvgRGB(255, 92, 88); }
/// Chat, as Twitch's: the ground and side bars of someone's first message, the fill
/// of a highlighted one.
inline NVGcolor firstMessage() { return nvgRGB(51, 29, 54); }
inline NVGcolor firstMessageBar() { return nvgRGB(205, 56, 205); }
inline NVGcolor highlight() { return nvgRGB(117, 94, 188); }
/// Texts right on the video.
inline NVGcolor mediaText() { return nvgRGB(239, 239, 241); }
inline NVGcolor mediaAccent() { return nvgRGB(169, 112, 255); }
inline NVGcolor mediaMuted() { return nvgRGB(173, 173, 184); }
inline NVGcolor overlay(float a = 0.7f) { return nvgRGBAf(0, 0, 0, a); }
/// Dims the screen behind a window.
inline NVGcolor dim() { return overlay(0.6f); }

/// Gives these colours to borealis (focus highlight, backgrounds).
void apply();

/// A stable colour for a name (used for avatars without pictures and chat names without colour).
NVGcolor colorFor(const std::string& seed);
/// Very dark colours are made lighter to read on the dark background.
NVGcolor parseHex(const std::string& hex, NVGcolor fallback);

}  // namespace twns::theme
