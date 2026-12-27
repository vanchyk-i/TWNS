#include "ui/chat_line.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "core/tag_filter.hpp"
#include "ui/emotes.hpp"
#include "ui/icons.hpp"
#include "ui/theme.hpp"

#include <yoga/YGNode.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <unordered_map>
#include <utility>

namespace twns {

using namespace brls;

namespace {

constexpr float LINE_HEIGHT = 1.3f;
constexpr float REPLY_SCALE = 0.8f;  // the reply marker: a few points smaller
constexpr float REPLY_SIGN = 1.15f;  // the arrow and the gap after it, relative to that size
constexpr float REPLY_SPEED = 0.05f;          // running reply line, points per ms (as labels)
constexpr int REPLY_PAUSE_MS = 1500;          // still at the start before it runs
constexpr brls::Time REPLY_FRAME_US = 33000;  // its frames while running
constexpr float EMOTE_SCALE = 1.6f;  // emote height relative to the font size
constexpr float BADGE_SCALE = 1.1f;  // badge size relative to the font size
constexpr float BADGE_GAP = 0.25f;   // space after a badge, relative to the font size
constexpr float BLOCK_OUT = 8;       // how far the ground of a message goes beyond its sides
constexpr float BLOCK_PAD = 0.25f;   // and above and below it, relative to the font size
constexpr float BAR = 3;             // a bar beside a message
constexpr float EVENT_SCALE = 0.9f;  // Twitch's own lines: between a message (1) and a reply line

// Saves the state: the caller restores it.
void clipOverlay(NVGcontext* vg) {
    nvgSave(vg);
    nvgIntersectScissor(vg, 0, 0, 1e5f, ChatLine::overlayLimit);
}

void setupFont(NVGcontext* vg, float size) {
    nvgFontSize(vg, size);
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgTextLineHeight(vg, LINE_HEIGHT);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
}

YGSize measureLine(YGNodeRef node, float width, YGMeasureMode, float, YGMeasureMode) {
    auto* line = static_cast<ChatLine*>(YGNodeGetContext(node));
    if (std::isnan(width) || width <= 0) width = 300;
    // Asked again for a line that was not marked as changed, the answer is the same,
    // even if a picture has come since. Yoga adds up the heights it remembers and then may ask
    // anew: with another answer the lines were longer than their list and ran under the field.
    if (YGNodeIsDirty(node) || width != line->measuredWidth) {
        line->measuredWidth = width;
        line->measured = line->heightAt(Application::getNVGContext(), width);
    }
    return {width, line->measured};
}

// Byte offset of every code point (and one past the end).
std::vector<size_t> codepointOffsets(const std::string& text) {
    std::vector<size_t> offsets;
    for (size_t i = 0; i < text.size(); i++)
        if (((unsigned char)text[i] & 0xC0) != 0x80) offsets.push_back(i);
    offsets.push_back(text.size());
    return offsets;
}


struct {
    std::string icon;
    int cost = 0;
    int version = 0;
} highlightPrice;

}  // namespace

void ChatLine::setHighlightPrice(const std::string& icon, int cost) {
    if (icon == highlightPrice.icon && cost == highlightPrice.cost) return;
    highlightPrice.icon = icon;
    highlightPrice.cost = cost;
    highlightPrice.version++;
}

bool ChatLine::showEmotes = true;
bool ChatLine::animateEmotes = true;
bool ChatLine::use7tv = true;
bool ChatLine::showTime = false;
bool ChatLine::showBadges = true;
bool ChatLine::showRewards = true;
bool ChatLine::highlightForMe = true;
ChatLine* ChatLine::held = nullptr;
ChatLine::Tone ChatLine::main{theme::text()};
ChatLine::Tone ChatLine::grey{theme::faint()};
float ChatLine::overlayLimit = 1e6f;
float ChatLine::stillAbove = 0;

// Under a window, a menu or buttons nothing may be drawn as an overlay: overlays come
// over everything.
bool ChatLine::still(float y) const { return Application::isDrawingCovered() || held || y < stillAbove; }

ChatLine::~ChatLine() {
    if (held == this) held = nullptr;
}

// A nick in its 7TV paint. nanovg draws text in one colour only, so the nick
// is drawn in a few narrow slices, each in the gradient's colour there (left to right).
void ChatLine::drawPainted(NVGcontext* vg, float x, float mid, const Placed& atom, const seventv::Paint& paint) {
    constexpr int SLICES = 8;
    auto rgba = [](uint32_t c) { return nvgRGBA(c >> 24, (c >> 16) & 255, (c >> 8) & 255, c & 255); };
    auto at = [&](float t) {
        const auto& s = paint.stops;
        if (s.size() == 1 || t <= s.front().first) return rgba(s.front().second);
        for (size_t i = 1; i < s.size(); i++)
            if (t <= s[i].first) {
                float span = s[i].first - s[i - 1].first;
                float u = span > 0 ? (t - s[i - 1].first) / span : 0;
                return nvgLerpRGBA(rgba(s[i - 1].second), rgba(s[i].second), u);
            }
        return rgba(s.back().second);
    };
    float w = atom.width / SLICES;
    for (int k = 0; k < SLICES; k++) {
        nvgSave(vg);
        nvgIntersectScissor(vg, x + k * w, mid - fontSize, w + 0.5f, fontSize * 2);
        NVGcolor c = at((k + 0.5f) / SLICES);
        if (c.a < 0.2f) c.a = 1;  // a stop without its alpha set
        nvgFillColor(vg, a(c));
        nvgText(vg, x, mid, atom.start, atom.end);
        nvgRestore(vg);
    }
}

static bool same(NVGcolor a, NVGcolor b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// The outline is the same word, its letters grown by nanovg (one more picture of each,
// not shifted copies), by pixels of the screen it is on, the console's or the TV's.
static void outlineBehind(NVGcontext* vg, float x, float mid, const char* from, const char* to, const ChatLine::Tone& tone, float alpha) {
    if (tone.outline <= 0 || tone.outlineSolid <= 0) return;
    nvgFontDilate(vg, tone.outline);
    nvgFontApart(vg, tone.outlineSolid < 1);  // see-through letters would be darker where they overlap
    nvgFillColor(vg, nvgRGBAf(0, 0, 0, tone.outlineSolid * alpha));
    nvgText(vg, x, mid, from, to);
    nvgFontDilate(vg, 0);
    nvgFontApart(vg, 0);
}

// `outline`: only what lies behind the words.
void ChatLine::drawWords(NVGcontext* vg, float x, float mid, const Placed& atom, bool outline) {
    const Piece* piece = atom.textPiece >= 0 ? &pieces[atom.textPiece] : nullptr;
    const bool faint = same(atom.color, theme::faint());
    const Tone& tone = faint ? grey : main;
    const bool slanted = piece && piece->slanted;
    if (slanted) {
        constexpr float SLANT = -12;  // degrees: the font has no italics
        nvgSave(vg);
        nvgTranslate(vg, x, mid);
        nvgSkewX(vg, nvgDegToRad(SLANT));
        x = mid = 0;
    }
    if (outline) {
        outlineBehind(vg, x, mid, atom.start, atom.end, tone, getAlpha());
    } else if (piece && piece->paint) {
        drawPainted(vg, x, mid, atom, *piece->paint);
    } else {
        nvgFillColor(vg, a(faint ? grey.color : same(atom.color, theme::text()) ? main.color : atom.color));
        nvgText(vg, x, mid, atom.start, atom.end);
    }
    if (slanted) nvgRestore(vg);
}

void ChatLine::addText(const std::string& text, NVGcolor color) {
    if (text.empty()) return;
    // Only onto plain text: a badge or a GIF link has no picture address yet either, and
    // the nick merged into the last badge was drawn as that badge only.
    if (!pieces.empty() && pieces.back().emoteUrl.empty() && pieces.back().badge.empty() && pieces.back().paintUser.empty() &&
        pieces.back().gifLink.empty() && pieces.back().cheer.empty() && pieces.back().color.r == color.r &&
        pieces.back().color.g == color.g && pieces.back().color.b == color.b) {
        pieces.back().text += text;
        return;
    }
    pieces.push_back({text, "", color});
}

// Text with colour emoji as pictures (Twemoji, like Twitch shows them).
void ChatLine::addTextWithEmoji(const std::string& text, NVGcolor color) {
    size_t from = 0, i = 0;
    while (i < text.size()) {
        std::string url;
        size_t n = (unsigned char)text[i] >= 0x80 || text[i] == '#' || text[i] == '*' || (text[i] >= '0' && text[i] <= '9')
                       ? emotes::emojiAt(text, i, url)
                       : 0;
        if (n == 0) {
            i++;
            continue;
        }
        addText(text.substr(from, i - from), color);
        Piece p{text.substr(i, n), url, color};
        p.emoji = true;
        pieces.push_back(p);
        i += n;
        from = i;
    }
    addText(text.substr(from), color);
}

void ChatLine::addMessageText(const std::string& text, NVGcolor color) {
    bool seventv = showEmotes && use7tv;
    if (!seventv && !cheering && text.find("://") == std::string::npos) return addTextWithEmoji(text, color);
    // Words that are 7TV emote names or GIF links become pictures.
    size_t start = 0;
    while (start < text.size()) {
        size_t space = text.find(' ', start);
        size_t end = space == std::string::npos ? text.size() : space;
        std::string word = text.substr(start, end - start);
        std::string url;
        if (seventv && !word.empty()) url = emotes::find7tv(word);
        int bits = 0;
        std::string tierColor;
        if (cheering && !word.empty() && std::isdigit((unsigned char)word.back()) &&
            !emotes::cheerUrl(word, &bits, &tierColor).empty()) {
            // The cheermote's animated picture, then the amount in its colour.
            Piece p{word, "", color};
            p.cheer = word;
            pieces.push_back(p);
            addText(std::to_string(bits) + (space != std::string::npos ? " " : ""), theme::parseHex(tierColor, color));
        } else if (showEmotes && !quoting && !word.empty() && emotes::isGifLink(word)) {
            Piece p{word + (space != std::string::npos ? " " : ""), "", color};
            p.gifLink = word;
            pieces.push_back(p);
            static int logged = 0;  // the first few per run
            if (logged++ < 10) brls::Logger::info("chat gif: link {}", word.substr(0, 200));
        } else if (!url.empty()) {
            pieces.push_back({word, url, color});
            if (space != std::string::npos) addText(" ", color);
        } else {
            addTextWithEmoji(text.substr(start, (space == std::string::npos ? text.size() : space + 1) - start), color);
        }
        if (space == std::string::npos) break;
        start = space + 1;
    }
}

void ChatLine::write() {
    pieces.clear();
    placed.clear();
    first = reply = {};
    heading.reset();
    filledFrom = NOWHERE;
    cacheWidth = -1;
    lookupsSeen = -1;
    listsSeen = emotes::listsVersion();
    if (event) writeEvent();
    else writeMessage();
}

// Twitch's line about a sub, gift, raid, streak…, then the viewer's own words, if any.
void ChatLine::writeEvent() {
    addTextWithEmoji(message.event, theme::faint());
    if (message.text.empty()) return;
    addText("  ", theme::text());
    addEmotedText(theme::text());
}

// Over a highlighted message, what its author took and for how many points.
void ChatLine::writeHeading() {
    twitch::ChatMessage told;
    told.kind = twitch::ChatMessage::Kind::Event;
    told.event = tr("event/highlighted");
    priceSeen = highlightPrice.version;
    if (highlightPrice.cost > 0) told.event += " ";
    heading = std::make_unique<ChatLine>(told, fontSize, false);
    heading->isHeading = true;
    if (highlightPrice.cost <= 0) return;
    if (!highlightPrice.icon.empty()) {
        Piece icon{"", highlightPrice.icon, theme::faint()};
        icon.emoji = true;  // as tall as the text
        heading->pieces.push_back(icon);
        heading->addText(" ", theme::faint());
    }
    heading->addText(fullNumber(highlightPrice.cost), theme::faint());
}

// The nick with its badges and the words, the answered message over them.
void ChatLine::writeMessage() {
    const auto& m = message;
    NVGcolor nameColor = theme::parseHex(m.color, theme::colorFor(m.login.empty() ? m.user : m.login));
    NVGcolor textColor = m.removed ? theme::faint() : m.action ? nameColor : theme::text();
    if (timed) {
        char buf[8];
        std::time_t t = m.time > 0 ? (std::time_t)m.time : std::time(nullptr);
        std::strftime(buf, sizeof(buf), "%H:%M ", std::localtime(&t));
        addText(buf, theme::faint());
    }
    forMe = highlightForMe && m.forMe;
    if (!m.replyUser.empty()) {
        // "@nick text", one "@" whatever the name carries.
        std::string nick = m.replyUser;
        while (!nick.empty() && nick[0] == '@') nick.erase(0, 1);
        // Answering a reply ("@nick2 …"), a colon after the first nick.
        bool chain = !m.replyText.empty() && m.replyText[0] == '@';
        // Its 7TV emotes and emoji are pictures too. Twitch does not say where its own
        // emotes are in a quoted message: they stay words.
        std::swap(pieces, reply.pieces);
        addText("@" + nick + (chain ? ": " : " "), theme::faint());
        quoting = true;
        addMessageText(m.replyText, theme::faint());
        quoting = false;
        std::swap(pieces, reply.pieces);
        reply.arrow = true;
    }
    if (m.first) first.pieces.push_back({tr("event/first_message"), "", theme::faint()});
    if (m.highlighted) writeHeading();
    if (showBadges)
        for (auto& b : m.badges) {
            Piece p{"", "", nameColor};
            p.badge = b;
            pieces.push_back(p);
        }
    // The 7TV badge after Twitch's (shown once 7TV answers, if any).
    if (showBadges && use7tv && !m.userId.empty()) {
        Piece p{"", "", nameColor};
        p.badge = "7tv:" + m.userId;
        pieces.push_back(p);
    }
    // The nick on its own piece, so a 7TV paint colours it and not the colon.
    Piece nick{m.user, "", nameColor};
    if (use7tv) nick.paintUser = m.userId;
    pieces.push_back(nick);
    addText(": ", nameColor);
    if (m.highlighted && !m.removed) {
        filledFrom = pieces.size();
        pieces.push_back({"", "", textColor});  // so that the words do not join the nick's piece
    }
    cheering = m.cheer;
    addEmotedText(textColor);
    cheering = false;
    if (m.removed) {
        const std::string happened = m.muteSeconds == 0                             ? tr("player/chat_deleted")
                                     : m.muteSeconds == twitch::ChatMessage::BANNED ? tr("player/chat_banned")
                                                                                    : tr("player/chat_muted", lengthText(m.muteSeconds));
        Piece what{" ", "", textColor};
        for (char c : happened) what.text += c == ' ' ? "\u00a0" : std::string(1, c);  // all of it in one row
        what.slanted = true;
        pieces.push_back(what);
    }
}

void ChatLine::setRemoved(long long muteSeconds) {
    message.removed = true;
    message.muteSeconds = muteSeconds;
    if (tag_filter::chatText()) return;  // every text is another one
    write();
    YGNodeMarkDirty(getYGNode());
}

ChatLine::ChatLine(const twitch::ChatMessage& shown, float size, bool withTime) : message(shown), fontSize(size) {
    if (const char* other = tag_filter::chatText()) {
        buildInstead(other, size);
        return;
    }
    const auto& m = message;
    setFocusable(false);
    if (m.kind == twitch::ChatMessage::Kind::Event) {
        // A bar on the left like the web chat.
        // Grey and a bit smaller (between a message and a reply line); the
        // bar takes the colour the text had.
        event = true;
        sizeScale = EVENT_SCALE;
        fontSize = size * sizeScale;
        barColor = theme::parseHex(m.color, theme::accentLight());
        write();
    } else if (m.kind == twitch::ChatMessage::Kind::Message) {
        timed = withTime;
        write();
    } else {
        std::string text = m.text == "connected" ? tr("player/chat_connected") : m.text;
        addText(text, m.kind == twitch::ChatMessage::Kind::Notice ? theme::accentLight() : theme::faint());
    }
    // Never squeeze a message when the list is full (that made lines overlap and
    // finally shrink to nothing); old lines just scroll out of the top instead.
    setShrink(0);
    YGNodeSetMeasureFunc(getYGNode(), measureLine);
}

namespace {
// Twitch gives the GIF itself only with live messages; in a chat's history there is just
// its name in brackets. Those seen live since the start are found again by it.
std::unordered_map<std::string, std::string>& gifsByName() {
    static std::unordered_map<std::string, std::string> map;
    return map;
}
}  // namespace

// Every text is another one, the nicks stay.
void ChatLine::buildInstead(const std::string& text, float size) {
    using Kind = twitch::ChatMessage::Kind;
    const auto& m = message;
    if (m.kind == Kind::Message) {
        NVGcolor nameColor = theme::parseHex(m.color, theme::colorFor(m.login.empty() ? m.user : m.login));
        if (!m.replyUser.empty()) {
            reply.pieces.push_back({"@" + m.replyUser.substr(m.replyUser[0] == '@') + " " + text, "", theme::faint()});
            reply.arrow = true;
        }
        addText(m.user + ": ", nameColor);
    } else {
        sizeScale = m.kind == Kind::Event ? EVENT_SCALE : 1;
        fontSize = size * sizeScale;
    }
    addText(text, m.kind == Kind::Message ? theme::text() : theme::faint());
    setFocusable(false);
    setShrink(0);
    YGNodeSetMeasureFunc(getYGNode(), measureLine);
}

// The message's words with Twitch emotes and GIFs (they come as code point ranges).
void ChatLine::addEmotedText(NVGcolor textColor) {
    const std::string& text = message.text;
    if (showEmotes && message.gifs.empty() && !text.empty() && text[0] == '[')
        if (auto seen = gifsByName().find(text); seen != gifsByName().end()) {
            Piece p{text, "", textColor};
            p.gifLink = seen->second;
            pieces.push_back(p);
            return;
        }
    if (!showEmotes || (message.emotes.empty() && message.gifs.empty())) return addMessageText(text, textColor);
    auto offsets = codepointOffsets(text);
    std::vector<twitch::ChatEmote> parts = message.emotes;
    for (auto& g : message.gifs) parts.push_back({"", g.start, g.end});
    std::sort(parts.begin(), parts.end(),
              [](const twitch::ChatEmote& a, const twitch::ChatEmote& b) { return a.start < b.start; });
    size_t pos = 0;  // byte position in the text
    for (auto& e : parts) {
        if (e.start >= offsets.size() - 1 || e.end >= offsets.size() - 1) break;
        size_t from = offsets[e.start], to = offsets[e.end + 1];
        if (from < pos) continue;
        addMessageText(text.substr(pos, from - pos), textColor);
        Piece p{text.substr(from, to - from), "", textColor};
        if (!e.id.empty()) {
            p.emoteUrl = emotes::twitchUrl(e.id);
        } else {
            // A GIF from Twitch's own list; its name in brackets until it loads.
            for (auto& g : message.gifs)
                if (g.start == e.start) p.gifLink = "https://media.giphy.com/media/" + g.id + "/giphy.gif";
            if (gifsByName().size() < 500) gifsByName()[p.text] = p.gifLink;
        }
        pieces.push_back(p);
        pos = to;
    }
    addMessageText(text.substr(pos), textColor);
}

// Measuring every word with nanovg is the costly part, and it used to run for every
// line in every frame (and again for each line when the chat changed size or mode,
// which stalled the video for a moment): the rows are kept until the width, the font
// size or the set of loaded emote pictures changes.
float ChatLine::layout(NVGcontext* vg, float x, float y, float width, bool paint) {
    // 7TV's list came after the message, its emotes stood as words for good.
    if (listsSeen >= 0 && listsSeen != emotes::listsVersion()) write();
    if (heading && priceSeen != highlightPrice.version) writeHeading();
    if (heading) headingHeight = heading->layout(vg, x, y + (first.pieces.empty() ? 0 : smallLineHeight()), width, paint);
    // A badge list or a Tenor page that came after the message: look the pictures up
    // again, once per arrival.
    int version = emotes::lookupsVersion();
    bool lookUp = version != lookupsSeen;
    lookupsSeen = version;
    int ready = 0;
    for (auto& piece : pieces) {
        if (lookUp && piece.emoteUrl.empty()) {
            if (piece.badge.rfind("7tv:", 0) == 0) piece.emoteUrl = seventv::badgeUrl(piece.badge.substr(4));
            else if (!piece.badge.empty()) piece.emoteUrl = emotes::badgeUrl(piece.badge);
            else if (!piece.cheer.empty()) piece.emoteUrl = emotes::cheerUrl(piece.cheer);
            else if (!piece.gifLink.empty()) piece.emoteUrl = emotes::gifUrl(piece.gifLink);
        }
        if (lookUp && !piece.paintUser.empty() && !piece.paint) piece.paint = seventv::paint(piece.paintUser);
        // Only a line on screen starts loading its pictures (a long history holds many).
        if (!piece.emoteUrl.empty() && (paint ? emotes::get(piece.emoteUrl) : emotes::ready(piece.emoteUrl))) ready++;
    }
    if (width != cacheWidth || fontSize != cacheFont || ready != cacheReady) build(vg, width, ready);
    float top = aboveHeight();
    if (paint && !first.pieces.empty()) drawSmall(vg, first, x, y, width);
    if (paint && !reply.pieces.empty()) drawSmall(vg, reply, x, y + top - smallLineHeight(), width);
    y += top;
    // An emote picture arrived: its width may differ, so measure again. The height
    // counts, not the number of pictures. They may leave the memory and come back between two
    // drawings (the keyboard's emotes push them out): the same number, but the line was
    // measured without them, a row shorter, and the chat's last row stuck out below.
    if (paint && !isHeading) {
        bool fits = std::ceil(cacheHeight + top) == measured;
        if (!fits && !askedAgain) invalidate();
        askedAgain = !fits;  // once, not in every frame
    }
    if (paint) {
        setupFont(vg, fontSize);
        const float emoteH = fontSize * EMOTE_SCALE;
        // All the outlines first: a word's would cover the end of the word before it.
        if (main.outline > 0 || grey.outline > 0)
            for (auto& atom : placed)
                if (atom.piece < 0) drawWords(vg, x + atom.x, y + atom.mid, atom, true);
        for (auto& atom : placed) {
            float ax = x + atom.x, mid = y + atom.mid;
            if (atom.piece >= 0) {
                const emotes::Image* image = emotes::get(pieces[atom.piece].emoteUrl);
                if (!image) continue;
                float ph = atom.h > 0 ? atom.h : emoteH;
                float ey = mid - ph / 2, ew = atom.width, alpha = getAlpha();
                if (!pieces[atom.piece].badge.empty()) {
                    float bh = fontSize * BADGE_SCALE;
                    NVGpaint img = emotes::paint(vg, *image, false, ax, mid - bh / 2, bh, bh, alpha);
                    nvgBeginPath(vg);
                    nvgRect(vg, ax, mid - bh / 2, bh, bh);
                    nvgFillPaint(vg, img);
                    nvgFill(vg);
                    continue;
                }
                bool anim = animateEmotes && !still(ey);
                auto drawEmote = [ax, ey, ew, ph, alpha, anim](NVGcontext* vg, const emotes::Image& im) {
                    NVGpaint img = emotes::paint(vg, im, anim, ax, ey, ew, ph, alpha);
                    nvgBeginPath(vg);
                    nvgRect(vg, ax, ey, ew, ph);
                    nvgFillPaint(vg, img);
                    nvgFill(vg);
                };
                // An animated emote over the kept picture of the interface:
                // drawn by itself each frame, from a copy (the cache may drop it meanwhile,
                // which also drops the picture).
                if (anim && image->count > 1 && brls::Application::isDrawingLayer()) {
                    emotes::Image copy = *image;
                    brls::Application::addLayerOverlay(vg, [copy, drawEmote](NVGcontext* vg) {
                        clipOverlay(vg);
                        drawEmote(vg, copy);
                        nvgRestore(vg);
                    });
                } else {
                    drawEmote(vg, *image);
                }
            } else {
                drawWords(vg, ax, mid, atom, false);
            }
        }
    }
    return cacheHeight + top;
}

void ChatLine::askPictures() {
    for (auto* all : {&pieces, &reply.pieces})
        for (auto& piece : *all)
            if (!piece.emoteUrl.empty()) emotes::get(piece.emoteUrl);
    if (heading) heading->askPictures();
}

bool ChatLine::outgrown(NVGcontext* vg) {
    askPictures();
    const float width = getWidth();
    return width > 0 && heightAt(vg, width) != measured;
}

float ChatLine::heightAt(NVGcontext* vg, float width) { return std::ceil(layout(vg, 0, 0, width, false)); }
float ChatLine::gap(float fontSize) { return std::round(fontSize * 0.6f); }

float ChatLine::smallLineHeight() const { return fontSize * REPLY_SCALE * LINE_HEIGHT + 2; }
float ChatLine::aboveHeight() const {
    return (first.pieces.empty() ? 0 : smallLineHeight()) + (heading ? headingHeight : 0) + (reply.pieces.empty() ? 0 : smallLineHeight());
}

void ChatLine::measureSmall(NVGcontext* vg, Small& line) {
    const float size = fontSize * REPLY_SCALE;
    int ready = 0;
    for (auto& piece : line.pieces)
        if (!piece.emoteUrl.empty() && emotes::ready(piece.emoteUrl)) ready++;
    if (line.font == size && line.ready == ready) return;
    line.font = size;
    line.ready = ready;
    line.width = 0;
    line.widths.clear();
    setupFont(vg, size);
    for (auto& piece : line.pieces) {
        const emotes::Image* image = piece.emoteUrl.empty() ? nullptr : emotes::ready(piece.emoteUrl);
        const float height = size * (piece.emoji ? BADGE_SCALE : LINE_HEIGHT);  // of its picture
        float w = height;
        if (image && image->height > 0) w = height * image->width / image->height;
        else if (piece.emoteUrl.empty() || piece.emoji) w = nvgTextBounds(vg, 0, 0, piece.text.c_str(), nullptr, nullptr);
        line.widths.push_back(w);
        line.width += w;
    }
}

// The words of a row that has just been placed, by tone; pictures between them count in.
void ChatLine::findRuns(NVGcontext* vg, size_t first, float size) {
    // A highlighted message's words are filled with the emotes among them.
    bool any = false;
    for (size_t i = first; i < placed.size() && filledFrom != NOWHERE; i++) {
        const Placed& atom = placed[i];
        const int from = atom.piece >= 0 ? atom.piece : atom.textPiece;
        if (atom.alone || from < (int)filledFrom) continue;
        const char* end = atom.end;
        while (end > atom.start && end[-1] == ' ') end--;
        if (atom.piece < 0 && end == atom.start) continue;
        if (!any) filled.push_back({atom.x, atom.x, atom.mid, size, false});
        any = true;
        filled.back().to = atom.x + (atom.piece >= 0 || end == atom.end ? atom.width : nvgTextBounds(vg, 0, 0, atom.start, end, nullptr));
    }
    Run* run = nullptr;
    for (size_t i = first; i < placed.size(); i++) {
        const Placed& atom = placed[i];
        if (atom.piece >= 0) continue;
        const char* end = atom.end;
        while (end > atom.start && end[-1] == ' ') end--;
        if (end == atom.start) continue;
        const float to = atom.x + (end == atom.end ? atom.width : nvgTextBounds(vg, 0, 0, atom.start, end, nullptr));
        const bool faint = same(atom.color, theme::faint());
        if (run && run->grey == faint) {
            run->to = to;
            continue;
        }
        Run next{atom.x, to, atom.mid, size, faint};
        if (run) {
            run->to = next.from;
            run->joinedRight = next.joinedLeft = true;
        }
        runs.push_back(next);
        run = &runs.back();
    }
}

// Words of one tone in a row, on the screen: up to the edge of their plate.
struct ChatLine::Plate {
    float left, right, top, bottom;
    float round, blur;
    bool grey;
    bool joinedLeft = false, joinedRight = false;
};

void ChatLine::addPlates(NVGcontext* vg, Plates& rows, float x, float y, float width) {
    const bool one = main.sameBack(grey);
    auto add = [&](const Run& r, float mid, bool newRow) {
        if (newRow) rows.emplace_back();
        const Tone& tone = r.grey ? grey : main;
        auto& row = rows.back();
        const float pad = tone.backPad * fontSize, half = r.size * 0.5f + pad;
        if (one && !row.empty()) {
            row.back().right = x + r.to + pad;
            return;
        }
        const bool left = r.joinedLeft && !one, right = r.joinedRight && !one;
        row.push_back({x + r.from - (left ? 0 : pad), x + r.to + (right ? 0 : pad), y + mid - half, y + mid + half,
                       fontSize * 0.15f + pad, tone.backBlur * fontSize, r.grey, left, right});
    };
    const float size = fontSize * REPLY_SCALE, middle = size * LINE_HEIGHT / 2;
    auto addSmall = [&](Small& line, float top) {
        measureSmall(vg, line);
        add({0, std::min(width, (line.arrow ? size * REPLY_SIGN : 0) + line.width), 0, size, true}, top + middle, true);
    };
    if (!first.pieces.empty()) addSmall(first, 0);
    if (heading) heading->addPlates(vg, rows, x, y + (first.pieces.empty() ? 0 : smallLineHeight()), width);
    if (!reply.pieces.empty()) addSmall(reply, aboveHeight() - smallLineHeight());
    for (size_t i = 0; i < runs.size(); i++)
        add(runs[i], runs[i].mid + aboveHeight(), i == 0 || runs[i].mid != runs[i - 1].mid);
}

void ChatLine::addFill(Plates& rows) {
    const float x = getX(), y = getY() + aboveHeight();
    const float pad = key::CHAT_BACK_PAD / 100.0f * Tone::PAD_MOST * fontSize;
    const size_t before = rows.size();
    for (auto& r : filled) {
        const float half = r.size * 0.5f + pad;
        rows.push_back({{x + r.from - pad, x + r.to + pad, y + r.mid - half, y + r.mid + half, 0, 0, false}});  // as on the web: a plain box, sharp edges
    }
    // The rows of one message make one shape: each reaches a little into the next. Rows with a GIF
    // between them stay apart.
    constexpr float OVERLAP = 0.5f;
    for (size_t i = before + 1; i < rows.size(); i++) {
        Plate &above = rows[i - 1].front(), &below = rows[i].front();
        if (below.top - above.bottom > fontSize) continue;
        const float middle = (above.bottom + below.top) / 2;
        above.bottom = middle + OVERLAP;
        below.top = middle - OVERLAP;
    }
}

void ChatLine::drawPlates(NVGcontext* vg, const std::vector<ChatLine*>& lines) {
    if (lines.empty()) return;
    const bool plates = main.back > 0 || grey.back > 0;
    const float alpha = lines.front()->getAlpha();
    Plates dark, fill;
    for (auto* line : lines) {
        const float width = line->getWidth();
        if (width <= 0 || (!plates && line->filledFrom == NOWHERE)) continue;
        line->heightAt(vg, width);  // finds the runs if they are not known yet
        if (plates) line->addPlates(vg, dark, line->getX(), line->getY(), width);
        line->addFill(fill);
    }
    if (plates) drawPlates(vg, dark, main, grey, nvgRGB(0, 0, 0), alpha);
    // The whole message on a dark purple block, bright bars at both its sides.
    for (auto* line : lines) {
        if (line->first.pieces.empty()) continue;
        const float x = line->getX() - BLOCK_OUT, width = line->getWidth() + BLOCK_OUT * 2;
        const float pad = line->fontSize * BLOCK_PAD, y = line->getY() - pad, height = line->getHeight() + pad * 2;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, line->a(theme::firstMessage()));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRect(vg, x, y, BAR, height);
        nvgRect(vg, x + width - BAR, y, BAR, height);
        nvgFillColor(vg, line->a(theme::firstMessageBar()));
        nvgFill(vg);
    }
    if (fill.empty()) return;
    Tone whole{theme::text()};
    whole.back = 1;
    drawPlates(vg, fill, whole, whole, theme::highlight(), alpha);
}

// How dark it is falls evenly across an edge, half of the way inside the plate and
// half outside. It is drawn as a map draws heights: the area at least so dark, for a few
// darknesses, each area one path of all the plates, so nothing is dark twice or cut by a
// neighbour. Rows whose edges reach each other get the space between them filled.
void ChatLine::drawPlates(NVGcontext* vg, const Plates& rows, const Tone& main, const Tone& grey, NVGcolor color, float alpha) {
    struct Link {
        const Plate *above, *below;
        float left, right;
        bool joinedLeft, joinedRight;
    };
    std::vector<Link> links;
    for (size_t i = 1; i < rows.size(); i++)
        for (auto& a : rows[i - 1])
            for (auto& b : rows[i]) {
                if (b.top - a.bottom > (a.blur + b.blur) / 2) continue;
                const float left = std::max(a.left, b.left), right = std::min(a.right, b.right);
                if (left >= right) continue;
                links.push_back({&a, &b, left, right, (a.joinedLeft && a.left == left) || (b.joinedLeft && b.left == left),
                                 (a.joinedRight && a.right == right) || (b.joinedRight && b.right == right)});
            }

    // The darknesses of both tones, the palest first.
    constexpr int STEPS = 8;
    std::vector<float> levels;
    auto addLevels = [&](const Tone& tone) {
        const int steps = tone.back <= 0 ? 0 : tone.backBlur > 0 ? STEPS : 1;
        for (int k = 1; k <= steps; k++) levels.push_back(tone.back * k / steps);
    };
    addLevels(main);
    if (!main.sameBack(grey)) addLevels(grey);
    std::sort(levels.begin(), levels.end());

    constexpr float SAME = 0.002f;
    auto reaches = [&](const Plate& p, float level) { return level <= (p.grey ? grey : main).back + SAME; };
    // How far outside its edge a plate is still so dark.
    auto outside = [&](const Plate& p, float level) {
        return p.blur * ((STEPS + 1) / (2.0f * STEPS) - level / (p.grey ? grey : main).back);
    };
    auto roundness = [](const Plate& p, float out) {
        const float w = p.right - p.left + out * 2, h = p.bottom - p.top + out * 2;
        return std::max(0.0f, std::min({p.round + out, w / 2, h / 2}));
    };
    float drawn = 0;
    for (float level : levels) {
        if (level - drawn < SAME) continue;
        bool any = false;
        nvgBeginPath(vg);
        for (auto& row : rows)
            for (auto& p : row) {
                if (!reaches(p, level)) continue;
                const float out = outside(p, level);
                const float left = p.left - (p.joinedLeft ? 0 : out), w = p.right + (p.joinedRight ? 0 : out) - left;
                const float h = p.bottom - p.top + out * 2;
                if (w <= 0 || h <= 0) continue;
                const float round = roundness(p, out);
                const float l = p.joinedLeft ? 0 : round, r = p.joinedRight ? 0 : round;
                nvgRoundedRectVarying(vg, left, p.top - out, w, h, l, r, r, l);
                any = true;
            }
        for (auto& link : links) {
            if (!reaches(*link.above, level) || !reaches(*link.below, level)) continue;
            const float outAbove = outside(*link.above, level), outBelow = outside(*link.below, level);
            const float out = std::min(outAbove, outBelow);
            const float left = link.left - (link.joinedLeft ? 0 : out), w = link.right + (link.joinedRight ? 0 : out) - left;
            // Between the straight parts of their sides only: a side drawn twice is a darker line.
            const float top = link.above->bottom + outAbove - roundness(*link.above, outAbove);
            const float bottom = link.below->top - outBelow + roundness(*link.below, outBelow);
            if (w > 0 && bottom > top) nvgRect(vg, left, top, w, bottom - top);
        }
        if (!any) continue;
        // What is under it already lets through 1 - drawn; together they make `level`.
        nvgFillColor(vg, nvgTransRGBAf(color, (level - drawn) / (1 - drawn) * alpha));
        nvgFill(vg);
        drawn = level;
    }
}

// One row of small grey words and pictures, cut to the width: a longer one runs.
void ChatLine::drawSmall(NVGcontext* vg, Small& line, float x, float y, float width) {
    const float size = fontSize * REPLY_SCALE, mid = y + size * LINE_HEIGHT / 2;
    const NVGcolor color = a(grey.color);
    const Tone tone = grey;
    const float alpha = getAlpha();
    float tx = x;
    if (line.arrow) {
        const float s = size * 0.5f;
        icons::reply(vg, x + s * 0.85f, mid, s * 0.7f, std::max(1.5f, size * 0.09f), color);
        tx += size * REPLY_SIGN;
    }
    const float room = width - (tx - x);
    measureSmall(vg, line);
    // Copies of all of it: drawn again over the kept picture of the interface, when the cache may
    // have dropped a picture and the chat the line.
    struct Bit {
        float x, width, height;
        std::string text;
        emotes::Image image;  // with a texture: instead of the text
    };
    std::vector<Bit> bits;
    bool lively = false;
    float at = 0;
    for (size_t i = 0; i < line.pieces.size(); i++) {
        const Piece& piece = line.pieces[i];
        const emotes::Image* image = piece.emoteUrl.empty() ? nullptr : emotes::get(piece.emoteUrl);
        Bit bit{at, line.widths[i], size * (piece.emoji ? BADGE_SCALE : LINE_HEIGHT)};
        if (image) bit.image = *image;
        else if (piece.emoteUrl.empty() || piece.emoji) bit.text = piece.text;
        lively |= image && image->count > 1;
        bits.push_back(std::move(bit));
        at += line.widths[i];
    }
    const bool stands = still(y), runs = line.width > room && !stands;
    lively = lively && animateEmotes && !stands;
    // Too long for the line, it runs like the titles on the cards: a pause at
    // the start, then it slides left and comes round again.
    if (runs && !line.start) line.start = brls::getCPUTimeUsec();
    const float cycle = line.width + size * 2.5f;
    const float out = tone.outline + 1;  // room for the outline, which the edge cut off
    // Worked out from the clock each time it is drawn: over the kept picture of the
    // interface only this is drawn again, frame after frame (as the animated emotes).
    auto draw = [bits, color, tone, alpha, size, tx, room, out, mid, cycle, runs, lively, since = line.start](NVGcontext* vg) {
        float offset = 0;
        if (runs) {
            const brls::Time pauseUs = REPLY_PAUSE_MS * 1000, slideUs = (brls::Time)(cycle / REPLY_SPEED * 1000);
            brls::Time now = brls::getCPUTimeUsec();
            brls::Time t = (now - since) % (pauseUs + slideUs);
            if (t >= pauseUs) offset = (float)(t - pauseUs) * REPLY_SPEED / 1000;
            brls::Time next = t < pauseUs ? now + (pauseUs - t) : now + REPLY_FRAME_US;
            if (brls::Application::isDrawingOverlays()) brls::Application::requestMovedFrameAt(next);
            else brls::Application::requestFrameAt(next);
        }
        nvgSave(vg);
        const float h = size * LINE_HEIGHT;
        nvgIntersectScissor(vg, tx - out, mid - h / 2 - out, room + out * 2, h + out * 2);
        setupFont(vg, size);
        for (float from : {tx - offset, tx - offset + cycle}) {
            if (from > tx + room || (from > tx && !runs)) continue;
            for (auto& bit : bits)  // all the outlines first: one would cover the word before it
                if (!bit.text.empty()) outlineBehind(vg, from + bit.x, mid, bit.text.c_str(), nullptr, tone, alpha);
            for (auto& bit : bits) {
                const float bx = from + bit.x;
                if (bx > tx + room || bx + bit.width < tx) continue;
                if (bit.image.texture) {
                    NVGpaint img = emotes::paint(vg, bit.image, lively, bx, mid - bit.height / 2, bit.width, bit.height, alpha);
                    nvgBeginPath(vg);
                    nvgRect(vg, bx, mid - bit.height / 2, bit.width, bit.height);
                    nvgFillPaint(vg, img);
                    nvgFill(vg);
                } else if (!bit.text.empty()) {
                    nvgFillColor(vg, color);
                    nvgText(vg, bx, mid, bit.text.c_str(), nullptr);
                }
            }
        }
        nvgRestore(vg);
    };
    if ((runs || lively) && brls::Application::isDrawingLayer())
        brls::Application::addLayerOverlay(vg, [draw](NVGcontext* vg) {
            clipOverlay(vg);
            draw(vg);
            nvgRestore(vg);
        });
    else draw(vg);
}

void ChatLine::build(NVGcontext* vg, float width, int ready) {
    cacheWidth = width;
    cacheFont = fontSize;
    cacheReady = ready;
    placed.clear();
    runs.clear();
    filled.clear();
    setupFont(vg, fontSize);
    const float textH = fontSize * LINE_HEIGHT;
    const float emoteH = fontSize * EMOTE_SCALE;

    // Atoms: words (with their trailing space) and emotes, placed left to right.
    std::vector<Placed> atoms;
    for (size_t n = 0; n < pieces.size(); n++) {
        auto& piece = pieces[n];
        const emotes::Image* image = piece.emoteUrl.empty() ? nullptr : emotes::ready(piece.emoteUrl);
        if (!piece.badge.empty()) {
            // Only once its picture is here (no empty gap before the name).
            if (image) atoms.push_back({nullptr, nullptr, (int)n, fontSize * (BADGE_SCALE + BADGE_GAP), 0, 0, piece.color});
            continue;
        }
        if (!piece.gifLink.empty() && image && image->height > 0) {
            // The GIF in place of its link, on a row of its own as wide as the chat; a tall
            // one no higher than that.
            float w = width, h = w * image->height / image->width;
            if (h > width) {
                w *= width / h;
                h = width;
            }
            Placed atom{nullptr, nullptr, (int)n, w, 0, 0, piece.color};
            atom.h = h;
            atom.alone = true;
            atoms.push_back(atom);
            continue;
        }
        if (!piece.emoteUrl.empty() && piece.gifLink.empty() && (image || !piece.emoji)) {
            // In Twitch's own lines an emoji is as tall as the text.
            float eh = event && piece.emoji ? fontSize * BADGE_SCALE : emoteH;
            float w = eh;
            if (image && image->height > 0) w = eh * image->width / image->height;
            Placed atom{nullptr, nullptr, (int)n, w, 0, 0, piece.color};
            if (eh != emoteH) atom.h = eh;
            atoms.push_back(atom);
            continue;
        }
        const char* p = piece.text.c_str();
        const char* end = p + piece.text.size();
        while (p < end) {
            const char* space = (const char*)memchr(p, ' ', end - p);
            const char* wordEnd = space ? space + 1 : end;
            float w = nvgTextBounds(vg, 0, 0, p, wordEnd, nullptr);
            if (w > width) {
                // A word longer than the line: break it into pieces that fit.
                NVGtextRow rows[16];
                const char* s = p;
                int count;
                while (s < wordEnd && (count = nvgTextBreakLines(vg, s, wordEnd, width, rows, 16)) > 0) {
                    for (int i = 0; i < count; i++)
                        atoms.push_back({rows[i].start, rows[i].end, -1, rows[i].width, 0, 0, piece.color, 0, (int)n});
                    s = rows[count - 1].next;
                }
            } else {
                atoms.push_back({p, wordEnd, -1, w, 0, 0, piece.color, 0, (int)n});
            }
            p = wordEnd;
        }
    }

    // Break into rows; each atom sits centred on its row's height.
    float cy = 0;
    size_t i = 0;
    while (i < atoms.size() || i == 0) {
        size_t j = i;
        float cx = 0;
        bool hasEmote = false;
        float tallest = 0;  // a GIF in the row
        while (j < atoms.size() && (j == i || (cx + atoms[j].width <= width && !atoms[j].alone && !atoms[j - 1].alone))) {
            cx += atoms[j].width;
            tallest = std::max(tallest, atoms[j].h);
            hasEmote |= atoms[j].piece >= 0 && pieces[atoms[j].piece].badge.empty() && atoms[j].h == 0;
            j++;
        }
        float rowH = hasEmote ? std::max(textH, emoteH + 2) : textH;
        if (tallest > 0) rowH = std::max(rowH, tallest + 4);
        float ax = 0;
        const size_t first = placed.size();
        for (size_t k = i; k < j; k++) {
            atoms[k].x = ax;
            atoms[k].mid = cy + rowH / 2;
            ax += atoms[k].width;
            placed.push_back(atoms[k]);
        }
        findRuns(vg, first, fontSize);
        cy += rowH;
        if (j == i) break;
        i = j;
    }
    cacheHeight = cy;
}

void ChatLine::draw(NVGcontext* vg, float x, float y, float width, float height, Style, FrameContext*) {
    if (inThread) {
        constexpr float OUTSIDE = 12;
        float gap = ChatLine::gap(fontSize);  // to the line above: one bar runs along all answers
        nvgBeginPath(vg);
        nvgRect(vg, x - OUTSIDE, y - gap, BAR, height + gap);
        nvgFillColor(vg, a(theme::track()));
        nvgFill(vg);
    }
    // A faint divider above every message but the first one.
    if (divided && hasParent() && getParent()->getChildren().front() != this) {
        float ly = std::round(y - fontSize * 0.3f) - 0.5f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, x, ly);
        nvgLineTo(vg, x + width, ly);
        nvgStrokeColor(vg, a(theme::divider(0.07f)));
        nvgStrokeWidth(vg, 1);
        nvgStroke(vg);
    }
    auto tintBehind = [&](NVGcolor tint) {
        float pad = fontSize * BLOCK_PAD;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x - BLOCK_OUT, y - pad, width + BLOCK_OUT * 2, height + 2 * pad, 6);
        nvgFillColor(vg, a(tint));
        nvgFill(vg);
    };
    if (held == this) tintBehind(nvgRGBAf(1, 1, 1, HELD));  // its menu is open
    else if (Application::getLit() == this) tintBehind(nvgRGBAf(1, 1, 1, UNDER_POINTER));
    if (forMe) tintBehind(nvgTransRGBAf(theme::accent(), 0.22f));  // it mentions or answers me
    // A bar on the left of Twitch's own lines and of highlighted messages. A
    // first message has its own bars.
    if (event || (heading && first.pieces.empty())) {
        nvgBeginPath(vg);
        nvgRect(vg, x - BLOCK_OUT, y, BAR, height);
        nvgFillColor(vg, a(event ? barColor : theme::muted()));
        nvgFill(vg);
    }
    layout(vg, x, y, width, true);
}

}  // namespace twns
