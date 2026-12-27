#pragma once

#include <nanovg.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace twns::emotes {

/// A decoded emote: all frames in ONE nanovg image laid out as a grid (one texture
/// per frame ran the Switch out of video memory: up to 60 per animated emote).
struct Image {
    int texture = 0;
    int count = 0;            // frames
    int cols = 1, rows = 1;   // grid of frames in the texture
    std::vector<int> delaysMs;
    int totalMs = 0;
    float width = 0, height = 0;  // pixels of one frame
};

/// Returns the emote if it is ready; otherwise starts loading it and returns null.
/// Main thread only.
const Image* get(const std::string& url);
/// The same without loading anything (and without counting as a use of it).
const Image* ready(const std::string& url);

/// What the keyboard's emote window has on the screen, from the top; empty when it closes. Loads
/// the first frames of all these, then animates them one by one. To be called with
/// every drawing; ready() gives the pictures. Main thread only.
void windowShows(const std::vector<std::string>& urls);
/// Paint that draws the current frame into the rectangle x, y, w, h (animated emotes
/// change frame over time).
NVGpaint paint(NVGcontext* vg, const Image& image, bool animate, float x, float y, float w, float h, float alpha);

/// URL of a Twitch emote by id (animated if the emote is animated).
std::string twitchUrl(const std::string& id);

/// 7TV emotes: global set plus the channel's set (by Twitch user id).
void load7tvGlobal();
void load7tvChannel(const std::string& twitchUserId);
/// URL of the 7TV emote with this exact name, or "" (thread-safe).
std::string find7tv(const std::string& word);
/// Grows when the lists find7tv() looks in become others: a line written before looks its words
/// up again.
int listsVersion();
/// Loaded 7TV sets with their emotes as (name, url), sorted: the channel's set first
/// (title as 7TV names it, may be empty), then the global one (thread-safe).
struct EmoteSet {
    std::string title;
    std::vector<std::pair<std::string, std::string>> emotes;
};
std::vector<EmoteSet> sets7tv();

/// Chat badges: Twitch's global set (once) plus the channel's own, by
/// the channel's Twitch user id. badgeUrl("subscriber/12") -> picture URL or "".
void loadBadges(const std::string& twitchUserId);
std::string badgeUrl(const std::string& badge);

/// GIF links in chat messages: .gif addresses, Giphy and Tenor pages.
/// gifUrl gives the picture to load ("" while a Tenor page is still being looked
/// at, or when none was found). Main thread.
bool isGifLink(const std::string& word);
std::string gifUrl(const std::string& link);

/// Grows each time badge lists or a Tenor page's GIF arrive: a chat line looks its
/// badges and GIFs up again only when this changed, not in every frame.
int lookupsVersion();
/// Something chat lines look up has arrived (7TV paints and badges).
void markLookup();

/// Bits cheermotes: loaded with the channel's badges. For "Cheer100"-like
/// words gives the tier's animated picture ("" if not a cheer or not loaded yet), the
/// amount and the tier's colour.
std::string cheerUrl(const std::string& word, int* amount = nullptr, std::string* color = nullptr);

/// Colour emoji (Twemoji pictures, like Twitch shows them): if an emoji starts at byte
/// `pos` of `text`, returns its length in bytes and sets `url`; otherwise 0.
size_t emojiAt(const std::string& text, size_t pos, std::string& url);

/// Frees every finished chat picture, so the memory chat emotes and badges
/// took does not stay with the home screen; they load again from the card when needed.
/// Main thread, once nothing draws them (the player closed).
void releaseTextures();

/// Pictures held on the graphics card (for the load statistics in the log); safe
/// from any thread.
int textureCount();
uint64_t textureBytes();

}  // namespace twns::emotes
