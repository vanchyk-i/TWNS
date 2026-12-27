#pragma once

#include "twitch/chat.hpp"
#include "ui/seventv_cosmetics.hpp"

#include <borealis.hpp>

#include <memory>
#include <string>
#include <vector>

namespace twns {

/// One chat message: coloured name followed by wrapped text.
class ChatLine : public brls::View {
public:
    ChatLine(const twitch::ChatMessage& message, float fontSize, bool withTime = showTime);
    ~ChatLine() override;
    /// What it shows; the hold menu works with it (own messages have no id).
    /// Only setRemoved() changes it.
    twitch::ChatMessage message;
    /// A moderator took it away. It stays, in grey, and after its words stands what
    /// happened: deleted, or its author is muted or banned (as ChatMessage::muteSeconds).
    void setRemoved(long long muteSeconds);
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;
    /// Lays the message out in rows (and paints it when paint is true); returns the height.
    float layout(NVGcontext* vg, float x, float y, float width, bool paint);
    /// The height it takes in the chat: whole points. The layout puts every view on a whole one,
    /// so fractions made the lines jump by one as others came above them.
    float heightAt(NVGcontext* vg, float width);
    /// The room above a line of this text size.
    static float gap(float fontSize);
    /// The channel's points picture and what it asks for a highlighted message
    /// (0: not known yet). Lines with one take it when they are next drawn.
    static void setHighlightPrice(const std::string& icon, int cost);
    /// Before the chat is drawn: asks for the pictures of this line and says whether it is now
    /// of another height than the one it was given.
    bool outgrown(NVGcontext* vg);

    float measured = 0;     // the height the layout was last told
    float measuredWidth = -1;  // and the width that was for
    bool divided = true;    // a faint line above it, unless it is the first one
    bool inThread = false;  // an answer in a thread: a bar on its left
    float fontSize;
    float sizeScale = 1;  // Twitch's own lines are smaller
    static bool showEmotes;
    static bool animateEmotes;
    static bool use7tv;
    static bool showTime;
    static bool showBadges;
    static bool showRewards;    // lines about channel rewards taken
    static bool highlightForMe;
    /// How words are drawn. The sizes of the plate are parts of the font's size.
    struct Tone {
        NVGcolor color;
        float outline = 0;                 // black, so many pixels of the screen thick, 0: none
        float outlineSolid = 1;            // 0: not there
        float back = 0;                    // how solid the dark plate under the words is, 0: none
        static constexpr float PAD_MOST = 0.33f, BLUR_MOST = 0.5f;  // these at 100 %
        float backPad = 0, backBlur = 0;   // from the letters to its edge; how wide that edge fades, half of it inside
        bool sameBack(const Tone& o) const { return back == o.back && backPad == o.backPad && backBlur == o.backBlur; }
    };
    static Tone main;           // the words, instead of theme::text(); the nicks have its outline and plate too
    /// The plates under the words of these lines, one above another in the chat. All in
    /// one go and before the lines, so that plates that touch are one, also of two messages. Then
    /// the blocks of first messages and the fill of highlighted ones.
    static void drawPlates(NVGcontext* vg, const std::vector<ChatLine*>& lines);
    static Tone grey;           // replies and Twitch's own lines, instead of theme::faint()
    bool lightsUnderPointer() override { return true; }
    static constexpr float UNDER_POINTER = 0.09f;  // white over it: fainter than a held one
    static constexpr float HELD = 0.16f;
    static ChatLine* held;      // lit while its menu is open
    /// What is drawn again over the kept picture of the interface stays above
    /// this height (the «До нових повідомлень» button is in that picture).
    static float overlayLimit;
    /// Buttons lie over the chat down to this height: nothing moves above it.
    static float stillAbove;

private:
    struct Piece {
        std::string text;
        std::string emoteUrl;  // non-empty: an emote picture
        NVGcolor color;
        bool emoji = false;  // a colour emoji picture; its character while not loaded
        std::string badge;   // non-empty: a chat badge ("set/version"), its URL found once known
        std::string gifLink; // non-empty: a GIF link, shown as the picture once loaded
        std::string cheer;   // non-empty: a Bits word ("Cheer100"), its cheermote once known
        std::string paintUser;  // the nick, coloured by this chatter's 7TV paint
        const seventv::Paint* paint = nullptr;  // that paint, once known
        bool slanted = false;                   // what happened to the message
    };
    void write();  // all the pieces, from the message
    void writeMessage();
    void writeEvent();
    void writeHeading();
    bool timed = false;  // the time stands before it
    void addText(const std::string& text, NVGcolor color);
    void addTextWithEmoji(const std::string& text, NVGcolor color);
    void addMessageText(const std::string& text, NVGcolor color);
    void addEmotedText(NVGcolor color);
    bool quoting = false;  // while writing the message a reply answers
    void buildInstead(const std::string& text, float size);
    std::vector<Piece> pieces;
    bool askedAgain = false;  // to measure, as the height drawn was another
    int listsSeen = -1;    // emotes::listsVersion() the words were last looked up at
    int lookupsSeen = -1;  // emotes::lookupsVersion() the badges and GIFs were last looked up at
    bool forMe = false;  // tinted: mentions me or replies to me
    // A smaller grey line over the message, always one row: a longer one runs.
    struct Small {
        std::vector<Piece> pieces;
        bool arrow = false;         // the reply sign before it
        std::vector<float> widths;  // of the pieces, at the font and the pictures of the last measuring
        float width = 0, font = -1;
        int ready = -1;
        brls::Time start = 0;       // when its running started
    };
    Small first;  // «Перше повідомлення в чаті»
    Small reply;  // «@нік текст»
    // «Отримано Виділити моє повідомлення» with its price, a line like Twitch's own.
    std::unique_ptr<ChatLine> heading;
    bool isHeading = false;  // this is one
    int priceSeen = -1;
    float headingHeight = 0;    // as last laid out
    float aboveHeight() const;  // of the lines over the message
    bool still(float y) const;  // covered there: emotes and the small lines stand still
    float smallLineHeight() const;
    void measureSmall(NVGcontext* vg, Small& line);
    void drawSmall(NVGcontext* vg, Small& line, float x, float y, float width);
    void askPictures();
    bool event = false;     // Twitch's own line (sub, gift, raid…): a bar on the left
    NVGcolor barColor{};  // the bar of Twitch's own lines
    bool cheering = false;  // while building a message with Bits
    // Rows as last measured (see layout).
    struct Placed {
        const char* start;
        const char* end;
        int piece;  // >= 0: an emote picture (index into pieces)
        float width;
        float x, mid;
        NVGcolor color;
        float h = 0;  // a picture's height when not an emote's (GIFs)
        int textPiece = -1;  // words: the piece they come from (a painted nick)
        bool alone = false;  // nothing beside it in its row (a GIF)
    };
    void build(NVGcontext* vg, float width, int ready);
    void drawWords(NVGcontext* vg, float x, float mid, const Placed& atom, bool outline);
    // Words of one tone that stand together in a row: what the plate lies under.
    struct Run {
        float from, to, mid, size;
        bool grey;
        bool joinedLeft = false, joinedRight = false;  // to words of the other tone: no margin there
    };
    void findRuns(NVGcontext* vg, size_t first, float fontSize);
    struct Plate;
    using Plates = std::vector<std::vector<Plate>>;  // by rows
    void addPlates(NVGcontext* vg, Plates& rows, float x, float y, float width);
    void addFill(Plates& rows);
    static void drawPlates(NVGcontext* vg, const Plates& rows, const Tone& main, const Tone& grey, NVGcolor color, float alpha);
    std::vector<Run> runs;
    // The pieces from this one on are the words of a highlighted message, and where they
    // stand in the rows.
    static constexpr size_t NOWHERE = (size_t)-1;
    size_t filledFrom = NOWHERE;
    std::vector<Run> filled;
    void drawPainted(NVGcontext* vg, float x, float mid, const Placed& atom, const seventv::Paint& paint);
    std::vector<Placed> placed;
    float cacheWidth = -1, cacheFont = 0, cacheHeight = 0;
    int cacheReady = -1;
};

}  // namespace twns
