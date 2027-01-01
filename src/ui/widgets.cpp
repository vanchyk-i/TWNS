#include "ui/widgets.hpp"

#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "core/tag_filter.hpp"
#include "ui/haptics.hpp"
#include "ui/hold_button.hpp"
#include "ui/main_activity.hpp"
#include "ui/navigation.hpp"
#include "ui/sorting.hpp"
#include "ui/tag_cloud.hpp"
#include "ui/theme.hpp"

#include <yoga/Yoga.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace twns {

using namespace brls;

float scaledFont(float size) {
    auto& s = Settings::instance();
    int percent = size >= 18 ? s.get<int>(key::FONT_MAIN, 115) : s.get<int>(key::FONT_CAPTION, 115);
    return size * std::clamp(percent, 70, 160) / 100.0f;
}

Label* makeLabel(const std::string& text, float size, NVGcolor color, bool singleLine) {
    auto* label = new Label();
    label->setText(text);
    label->setFontSize(scaledFont(size));
    label->setTextColor(color);
    label->setSingleLine(singleLine);
    if (!singleLine) label->setIsWrapping(true);
    return label;
}

Box* makeBadge(const std::string& text, NVGcolor background, float size, const std::string& icon) {
    auto* box = new Box(Axis::ROW);
    box->setBackgroundColor(background);
    box->setCornerRadius(4);
    box->setShrink(0);
    box->setAlignItems(AlignItems::CENTER);
    box->setPadding(3, 7, 3, 7);
    if (!icon.empty()) {
        auto* img = new Image();
        img->setImageFromRes("icons/" + icon + ".png");
        float s = scaledFont(size) * 1.05f;
        img->setWidth(s);
        img->setHeight(s);
        img->setMarginRight(5);
        box->addView(img);
    }
    box->addView(makeLabel(text, size, nvgRGB(255, 255, 255)));
    return box;
}

Box* hbox() { return new Box(Axis::ROW); }
Box* vbox() { return new Box(Axis::COLUMN); }

void toast(const std::string& text) { Application::notify(text); }

// ---------------------------------------------------------------- PillButton

namespace {
constexpr float HOLD_SECONDS = 0.5f;
bool aDown() { return Application::getControllerState().buttons[BUTTON_A]; }
}  // namespace

void RoundIconButton::onClickOrHold(std::function<void()> tap, std::function<void()> hold) {
    tapped = std::move(tap);
    held = std::move(hold);
    addGestureRecognizer(makeHold(held, HOLD_SECONDS));
    registerClickAction([this](View*) {
        if (aDown()) {
            pressedAt = getCPUTimeUsec();
            Application::requestFrame();
        } else {
            tapped();  // a finger or the pointer: they press no A
        }
        return true;
    });
}

// Runs from draw(): what it starts may change the screen, so not at once.
void RoundIconButton::waitForHold() {
    const bool longEnough = getCPUTimeUsec() - pressedAt >= (Time)(HOLD_SECONDS * 1e6f);
    const bool down = aDown();
    if (isFocused() && down && !longEnough) return Application::requestFrame();
    pressedAt = 0;
    if (!isFocused()) return;
    // Released by now: a tap, even when a late frame makes it look long.
    if (down) haptics::pulse();
    brls::sync(down ? held : tapped);
}

PillButton::PillButton(const std::string& text, bool primary, const std::string& icon) : Box(Axis::ROW) {
    setFocusable(true);
    setShrink(0);
    setCornerRadius(8);
    setHighlightCornerRadius(10);
    // Comfortable for a finger and still compact for the D-pad (HIG: 44 pt hit region).
    setPadding(15, 22, 15, 22);
    setAlignItems(AlignItems::CENTER);
    setHideHighlightBackground(true);
    if (!icon.empty()) {
        auto* img = new Image();
        img->setImageFromRes("icons/" + icon + ".png");
        img->setWidth(18);
        img->setHeight(18);
        img->setMarginRight(9);
        addView(img);
        iconView = img;
    }
    label = makeLabel(text, 20, theme::text());
    addView(label);
    setPrimary(primary);
}

void PillButton::setText(const std::string& text) { label->setText(text); }

void PillButton::setIcon(const std::string& icon) {
    if (iconView) iconView->setImageFromRes("icons/" + icon + ".png");
}

void PillButton::setPrimary(bool p) {
    primary = p;
    setBackgroundColor(primary ? theme::accent() : theme::pill());
    label->setTextColor(primary ? theme::onAccent() : theme::text());
}

void PillButton::onClick(std::function<void()> cb) {
    registerClickAction([cb](View*) {
        cb();
        return true;
    });
    addGestureRecognizer(new TapGestureRecognizer(this));
}

// ---------------------------------------------------------------- RemoteImage

RemoteImage::RemoteImage(float width, float height, float radius) : shownWidth(width) {
    setWidth(width);
    setHeight(height);
    setCornerRadius(radius);
    setScalingType(ImageScalingType::FILL);
    setFocusable(false);
    placeholderColor = theme::raised();
    setCulled(false);  // draw() itself skips what is off the screen, after starting the load
}

// A new address replaces the token, so a picture still on its way for the old one is
// dropped instead of landing over the new one (the home banner switched
// streams while the first stream's picture was loading).
void RemoteImage::load(const std::string& url) {
    alive = makeAlive();
    wanted = shown = url;
    Application::requestFrame();
}

std::list<RemoteImage*>& RemoteImage::held() {
    static std::list<RemoteImage*> list;
    return list;
}

RemoteImage::~RemoteImage() {
    if (isHeld) held().erase(place);
}

void RemoteImage::seenNow() {
    lastNear = getCPUTimeUsec();
    if (isHeld) return held().splice(held().end(), held(), place);
    place = held().insert(held().end(), this);
    isHeld = true;
}

void RemoteImage::letGo() {
    held().erase(place);
    isHeld = false;
    alive = makeAlive();  // one still on its way is not shown
    clear();
    wanted = shown;
}

// The lists have no end, so the pictures left far behind go; they load again when
// someone comes back to them.
void RemoteImage::letGoOfUnseen() {
    constexpr size_t MOST = 240;   // several screens of cards with their avatars
    constexpr Time UNSEEN = 3000000;
    auto& list = held();
    while (list.size() > MOST && getCPUTimeUsec() - list.front()->lastNear > UNSEEN) list.front()->letGo();
}

void RemoteImage::setPlaceholder(const std::string& name) {
    placeholderColor = theme::colorFor(name);
    initials.clear();
    if (!name.empty()) {
        // First UTF-8 character, upper-cased if ASCII.
        unsigned char c = name[0];
        size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        initials = name.substr(0, len);
        if (len == 1) initials[0] = static_cast<char>(std::toupper(c));
    }
}

void RemoteImage::draw(NVGcontext* vg, float x, float y, float width, float height, Style style,
                       FrameContext* ctx) {
    // Long rows and pages hold a hundred cards; only those in sight, or a card
    // or two away, load their pictures.
    constexpr float NEAR = 400;
    float right = Application::contentWidth, bottom = Application::contentHeight;
    auto within = [&](float margin) {
        return x < right + margin && x + width > -margin && y < bottom + margin && y + height > -margin;
    };
    if (!wanted.empty() && within(NEAR)) {
        loadImage(this, wanted, alive, shownWidth);
        wanted.clear();
        seenNow();
        letGoOfUnseen();
    } else if (isHeld && within(NEAR)) {
        seenNow();
    }
    if (!within(0)) return;
    if (texture == 0) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, getCornerRadius());
        nvgFillColor(vg, a(placeholderColor));
        nvgFill(vg);
        if (!initials.empty()) {
            nvgFontFaceId(vg, Application::getDefaultFont());
            nvgFontSize(vg, std::min(width, height) * 0.45f);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
            nvgText(vg, x + width / 2, y + height / 2, initials.c_str(), nullptr);
        }
        return;
    }
    Image::draw(vg, x, y, width, height, style, ctx);
}

// ---------------------------------------------------------------- Cards

// Twitch partner mark: a purple badge with a white tick, drawn (no picture file).
class VerifiedMark : public View {
public:
    explicit VerifiedMark(float size) {
        setWidth(size);
        setHeight(size);
        setShrink(0);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        float cx = x + w / 2, cy = y + h / 2, r = w / 2;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r);
        nvgFillColor(vg, a(theme::accentLight()));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx - r * 0.45f, cy + r * 0.02f);
        nvgLineTo(vg, cx - r * 0.1f, cy + r * 0.36f);
        nvgLineTo(vg, cx + r * 0.48f, cy - r * 0.32f);
        nvgStrokeColor(vg, a(nvgRGB(255, 255, 255)));
        nvgStrokeWidth(vg, std::max(1.5f, r * 0.28f));
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStroke(vg);
    }
};

// Height of one text line relative to its font size (for fixed card heights).
static constexpr float CARD_LINE = 1.45f;

namespace {
// Tag pill: a capsule (both ends exact half circles) tall enough for capitals above
// and letter tails (у, р) below, with the same gap at the top and the bottom.
constexpr float TAG_FONT = 14, TAG_GAP_V = 4;

void tagMetrics(NVGcontext* vg, float& ascender, float& descender) {
    nvgFontSize(vg, scaledFont(TAG_FONT));
    nvgFontFaceId(vg, Application::getDefaultFont());
    float lineh;
    nvgTextMetrics(vg, &ascender, &descender, &lineh);  // descender is negative
}

float tagHeight() {
    float asc, desc;
    tagMetrics(Application::getNVGContext(), asc, desc);
    return std::ceil(asc - desc + 2 * TAG_GAP_V);
}

class TagPill : public View {
public:
    explicit TagPill(std::string text) : text(std::move(text)) {
        NVGcontext* vg = Application::getNVGContext();
        float asc, desc;
        tagMetrics(vg, asc, desc);
        float h = tagHeight();
        textW = nvgTextBounds(vg, 0, 0, this->text.c_str(), nullptr, nullptr);
        setHeight(h);
        setWidth(std::ceil(textW + h));  // half a height of room at each end
        setShrink(0);
    }
    static float widthFor(const std::string& t) {
        NVGcontext* vg = Application::getNVGContext();
        float asc, desc;
        tagMetrics(vg, asc, desc);
        return std::ceil(nvgTextBounds(vg, 0, 0, t.c_str(), nullptr, nullptr) + tagHeight());
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, h / 2);
        nvgFillColor(vg, a(theme::chip()));
        nvgFill(vg);
        float asc, desc;
        tagMetrics(vg, asc, desc);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
        nvgFillColor(vg, a(theme::muted()));
        // Ascender-to-descender box centred in the pill.
        float baseline = y + (h - (asc - desc)) / 2 + asc;
        nvgText(vg, x + (w - textW) / 2, baseline, text.c_str(), nullptr);
    }

private:
    std::string text;
    float textW = 0;
};
}  // namespace

static void makeCardFocusable(Box* card) {
    card->setFocusable(true);
    card->setHideHighlightBackground(true);
    card->setHighlightCornerRadius(10);
    card->setHighlightPadding(4);
}

void openStreamMenu(const twitch::Stream& stream, bool withChannel) {
    std::vector<SortChoice> rows;
    std::vector<std::function<void()>> actions;
    if (withChannel) {
        rows.push_back({"channel", tr("common/channel_page"), "", SortIcon::Default, "profile"});
        actions.push_back([login = stream.userLogin]() { nav::openChannel(login); });
    }
    if (std::any_of(stream.tags.begin(), stream.tags.end(), [](const std::string& tag) { return !tag_filter::isStubborn(tag); })) {
        rows.push_back({"tags", tr("tags/hide_title"), "", SortIcon::Default, "filter"});
        actions.push_back([tags = stream.tags]() { showHideTags(tags); });
    }
    if (!stream.gameId.empty()) {
        // Hidden already, and the page not refreshed since: the same row brings it back.
        const bool hidden = tag_filter::hidesCategory(stream.gameId);
        rows.push_back({"category", tr(hidden ? "filter/show_category" : "filter/hide_category"), stream.gameName, SortIcon::Default, "grid"});
        actions.push_back([hidden, category = tag_filter::Category{stream.gameId, stream.gameName}]() {
            if (hidden) tag_filter::removeCategory(category.id);
            else askHideCategory(category);
        });
    }
    if (rows.empty()) return toast(tr("filter/nothing_to_hide"));
    openChoices(rows, "", [actions](int row) { actions[row](); });
}

void HoldableBox::onTapOrHold(std::function<void()> tap, std::function<void()> hold) {
    tapped = std::move(tap);
    held = std::move(hold);
    registerClickAction([this](View*) {
        pressedAt = getCPUTimeUsec();
        playClickAnimation(false);
        Application::requestFrame();
        return true;
    });
    addGestureRecognizer(new TapGestureRecognizer(this, [this]() { tapped(); }));
    addGestureRecognizer(makeHold([this]() { held(); }));
}

// What it starts may change the screen, so not in the middle of drawing it.
void HoldableBox::later(const std::function<void()>& what) {
    pressedAt = 0;
    playClickAnimation(true);
    brls::sync([here = std::weak_ptr<bool>(alive), what]() {
        if (here.lock()) what();
    });
}

void HoldableBox::frame(FrameContext* ctx) {
    Box::frame(ctx);
    if (!pressedAt) return;
    constexpr Time HOLD = 500000;
    if (!isFocused()) {
        pressedAt = 0;
    } else if (!Application::getControllerState().buttons[BUTTON_A]) {
        later(tapped);
    } else if (getCPUTimeUsec() - pressedAt >= HOLD) {
        haptics::pulse();
        later(held);
    } else {
        Application::requestFrame();
    }
}

StreamCard::StreamCard(const twitch::Stream& s, float width) : HoldableBox(Axis::COLUMN), stream(s) {
    makeCardFocusable(this);
    setWidth(width);
    float thumbH = width * 9 / 16;
    setHeight(thumbH + 9 + 6 + CARD_LINE * (scaledFont(20) + scaledFont(17) + scaledFont(16)) + 7 + 6 + tagHeight());

    auto* thumbWrap = new Box(Axis::COLUMN);
    thumbWrap->setWidth(width);
    thumbWrap->setHeight(thumbH);
    auto* thumb = new RemoteImage(width, thumbH, 8);
    thumb->load(twitch::imageUrl(stream.thumbnailUrl, 440, 248));
    thumbWrap->addView(thumb);

    auto* liveBadge = makeBadge(tr("common/live"), theme::live(), 12);
    liveBadge->setPositionType(PositionType::ABSOLUTE);
    liveBadge->setPositionTop(10);
    liveBadge->setPositionLeft(10);
    thumbWrap->addView(liveBadge);

    // Caption size with a "viewers" icon in front.
    auto* viewers = makeBadge(compactNumber(stream.viewers), theme::overlay(), 16, "viewers");
    viewers->setPositionType(PositionType::ABSOLUTE);
    viewers->setPositionBottom(10);
    viewers->setPositionLeft(10);
    thumbWrap->addView(viewers);
    addView(thumbWrap);

    // Caption like on the Twitch website: avatar on the left; title, name (with the
    // verified mark for partners), category, then tags as small pills.
    auto* info = hbox();
    info->setMarginTop(9);
    info->setAlignItems(AlignItems::FLEX_START);
    auto* avatar = new RemoteImage(36, 36, 18);
    avatar->setPlaceholder(stream.userName);
    avatar->load(stream.profileImageUrl);
    avatar->setMarginRight(9);
    info->addView(avatar);
    float textW = width - 46;
    auto* texts = vbox();
    texts->setShrink(1);
    texts->setWidth(textW);
    auto* title = makeLabel(stream.title.empty() ? stream.userName : stream.title, 20, theme::text());
    texts->addView(title);
    auto* nameRow = hbox();
    nameRow->setAlignItems(AlignItems::CENTER);
    nameRow->setMarginTop(3);
    auto* name = makeLabel(stream.userName, 17, theme::muted());
    name->setShrink(1);
    nameRow->addView(name);
    if (stream.partner) {
        auto* mark = new VerifiedMark(scaledFont(15));
        mark->setMarginLeft(5);
        nameRow->addView(mark);
    }
    texts->addView(nameRow);
    auto* game = makeLabel(stream.gameName, 16, theme::muted());
    game->setMarginTop(3);
    texts->addView(game);
    // As many tag pills as fit in one line (widths measured with the caption font).
    if (!stream.tags.empty()) {
        auto* pills = hbox();
        pills->setMarginTop(7);
        float used = 0, gap = 6;
        for (auto& tag : stream.tags) {
            float w = TagPill::widthFor(tag);
            if (used + w > textW) break;
            auto* pill = new TagPill(tag);
            if (used > 0) pill->setMarginLeft(gap);
            pills->addView(pill);
            used += w + gap;
        }
        texts->addView(pills);
    }
    info->addView(texts);
    addView(info);


    onTapOrHold([this]() {
        if (onOpen) onOpen(stream);
    }, [this]() { openStreamMenu(stream); });
}

void StreamCard::onFocusGained() {
    Box::onFocusGained();
    if (onFocused) onFocused(stream);
}

CategoryCard::CategoryCard(const twitch::Game& g, float width) : Box(Axis::COLUMN), game(g) {
    makeCardFocusable(this);
    setWidth(width);
    float h = width * 4 / 3;
    setHeight(h + 7 + CARD_LINE * (scaledFont(16) + scaledFont(14)));
    auto* art = new RemoteImage(width, h, 8);
    art->setPlaceholder(game.name);
    art->load(twitch::imageUrl(game.boxArtUrl, 188, 250));
    addView(art);
    auto* name = makeLabel(game.name, 20, theme::text());
    name->setMarginTop(7);
    addView(name);
    if (game.viewers >= 0) addView(makeLabel(tr("common/viewers", compactNumber(game.viewers)), 16, theme::muted()));
    registerClickAction([this](View*) {
        if (onOpen) onOpen(game);
        return true;
    });
    addGestureRecognizer(new TapGestureRecognizer(this));
}

float channelCardWidth() { return std::floor((MainActivity::pageWidth() - 4 * CHANNEL_GAP) / 5); }

ChannelCard::ChannelCard(const twitch::Channel& c, float width) : Box(Axis::COLUMN), channel(c) {
    makeCardFocusable(this);
    setWidth(width);
    setAlignItems(AlignItems::CENTER);
    // The frame's gap under the last text line equals the gap above the avatar: no
    // bottom padding and the last line counted without its spare line height.
    setPadding(10, 0, 0, 0);
    // Avatar 15 mm; the gap under it equals the gap between neighbouring cards' texts
    // (CHANNEL_GAP); nick and category are 2 mm apart, like a setting's title and its
    // description. Text too long for the card ends with "…" and scrolls while the card
    // is selected.
    constexpr float AVATAR = 125;
    std::string sub = channel.isLive ? tr("common/live_now") : channel.gameName;
    float h = 10 + AVATAR + CHANNEL_GAP;
    if (sub.empty()) h += scaledFont(20) + 6;
    else h += CARD_LINE * scaledFont(20) + 16 + scaledFont(16);
    setHeight(h);
    auto* avatar = new RemoteImage(AVATAR, AVATAR, AVATAR / 2);
    avatar->setPlaceholder(channel.displayName);
    avatar->load(channel.thumbnailUrl);
    addView(avatar);
    auto* name = makeLabel(channel.displayName, 20, theme::text());
    name->setMarginTop(CHANNEL_GAP);
    name->setWidth(width);
    name->setHorizontalAlign(HorizontalAlign::CENTER);
    addView(name);
    if (!sub.empty()) {
        auto* s = makeLabel(sub, 16, channel.isLive ? theme::live() : theme::muted());
        s->setMarginTop(16);
        s->setWidth(width);
        s->setHorizontalAlign(HorizontalAlign::CENTER);
        addView(s);
    }
    registerClickAction([this](View*) {
        if (onOpen) onOpen(channel);
        return true;
    });
    addGestureRecognizer(new TapGestureRecognizer(this));
}

VideoCard::VideoCard(const twitch::Video& v, float width) : Box(Axis::COLUMN), video(v) {
    makeCardFocusable(this);
    setWidth(width);
    float thumbH = width * 9 / 16;
    setHeight(thumbH + 9 + 3 + CARD_LINE * (scaledFont(20) + scaledFont(16)));
    auto* thumbWrap = new Box(Axis::COLUMN);
    thumbWrap->setWidth(width);
    thumbWrap->setHeight(thumbH);
    auto* thumb = new RemoteImage(width, thumbH, 8);
    thumb->load(twitch::imageUrl(video.thumbnailUrl, 440, 248));
    thumbWrap->addView(thumb);
    auto* duration = makeBadge(twitch::formatDuration(video.duration), theme::overlay(), 12);
    duration->setPositionType(PositionType::ABSOLUTE);
    duration->setPositionBottom(10);
    duration->setPositionLeft(10);
    thumbWrap->addView(duration);
    addView(thumbWrap);
    auto* title = makeLabel(video.title, 20, theme::text());
    title->setMarginTop(9);
    addView(title);
    std::string date = video.createdAt.size() >= 10 ? video.createdAt.substr(8, 2) + "." + video.createdAt.substr(5, 2) + "." +
                                                          video.createdAt.substr(0, 4)
                                                    : "";
    addView(makeLabel(date + " · " + tr("common/views", compactNumber(video.views)), 16, theme::muted()));
    getChildren().back()->setMarginTop(3);
    registerClickAction([this](View*) {
        if (onOpen) onOpen(video);
        return true;
    });
    addGestureRecognizer(new TapGestureRecognizer(this));
}

// ---------------------------------------------------------------- CardRow

namespace {
// Cards farther than this outside the screen are not gone through at every frame. More than the
// distance at which their pictures start to load (RemoteImage::draw).
constexpr float DRAWN_AROUND = 480;
// The next portion is asked for when the end is this far outside the screen: about three cards.
constexpr float NEAR_END = 1000;

bool aroundScreen(float y, float height) { return y < Application::contentHeight + DRAWN_AROUND && y + height > -DRAWN_AROUND; }

class CardStrip : public Box {
public:
    CardStrip() : Box(Axis::ROW) {}
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        if (!aroundScreen(y, h)) return;
        for (View* card : getChildren()) {
            const float left = card->getX();
            if (left < Application::contentWidth + DRAWN_AROUND && left + card->getWidth() > -DRAWN_AROUND) card->frame(ctx);
        }
    }
};
}  // namespace

CardRow::CardRow(const std::string& text) : Box(Axis::COLUMN) {
    setFreedInParts(true);  // the lists have no end
    title = makeLabel(text, 25, theme::text());
    title->setMarginBottom(12);
    title->setMarginTop(22);
    addView(title);
    message = makeLabel(tr("common/loading"), 16, theme::muted());
    addView(message);
    scroller = new HScrollingFrame();
    scroller->setScrollingIndicatorVisible(false);
    // A horizontal scroller does not take its height from the content.
    scroller->setHeight(rowHeight);
    // Room for the focus highlight around the cards.
    scroller->setMarginLeft(-6);
    items = new CardStrip();
    items->setPadding(6, 32, 6, 6);
    scroller->setContentView(items);
    addView(scroller);
    scroller->setVisibility(Visibility::GONE);
}

void CardRow::setAccessory(View* view) {
    removeView(title, false);
    auto* row = new Box(Axis::ROW);
    row->setAlignItems(AlignItems::CENTER);
    row->setMarginTop(22);  // as the title had (see the constructor)
    row->setMarginBottom(12);
    title->setMarginTop(0);
    title->setMarginBottom(0);
    row->addView(title);
    view->setMarginLeft(16);
    row->addView(view);
    addView(row, 0);
}

void CardRow::add(View* card) {
    if (items->getChildren().size() > 0) card->setMarginLeft(16);
    // The scroller is as tall as its tallest card (+ room for the focus frame).
    float h = YGNodeStyleGetHeight(card->getYGNode()).value;
    if (h == h && h + 12 > rowHeight) {
        rowHeight = h + 12;
        scroller->setHeight(rowHeight);
    }
    items->addView(card);
    message->setVisibility(Visibility::GONE);
    scroller->setVisibility(Visibility::VISIBLE);
}

void CardRow::add(const std::vector<View*>& cards) {
    {
        View::LayoutHold hold;
        for (View* card : cards) add(card);
    }
    items->invalidate();  // what scrolls is laid out apart from the page
    invalidate();
}

void CardRow::frame(FrameContext* ctx) {
    Box::frame(ctx);
    if (!onNearEnd || items->getChildren().empty() || !aroundScreen(getY(), getHeight())) return;
    if (items->getChildren().back()->getX() < Application::contentWidth + NEAR_END) onNearEnd();
}

void CardRow::clear() {
    items->clearViews();
    scroller->setVisibility(Visibility::GONE);
}

// From a row above or below: the card under the focused one, like in a grid.
// From the side menu, or before the first layout, the row's own choice.
View* CardRow::getDefaultFocus() {
    if (scroller->getVisibility() != Visibility::VISIBLE) return Box::getDefaultFocus();
    View* current = Application::getCurrentFocus();
    bool inside = false;
    for (View* v = current; v; v = v->getParent()) inside |= v == this;
    if (current && !inside && getWidth() > 0 && current->getX() + current->getWidth() / 2 > getX()) {
        View* best = nullptr;
        float bestDistance = 0;
        for (View* child : items->getChildren()) {
            View* f = child->getDefaultFocus();
            if (!f) continue;
            float x = child->getX() + child->getWidth() / 2;
            float d = std::max({0.0f, current->getX() - x, x - current->getX() - current->getWidth()});
            if (!best || d < bestDistance) best = f, bestDistance = d;
        }
        if (best) return best;
    }
    if (View* v = scroller->getDefaultFocus()) return v;
    return Box::getDefaultFocus();
}

View* CardRow::card(size_t index) const { return items->getChildren()[index]; }

size_t CardRow::count() const { return items->getChildren().size(); }

brls::View* CardRow::firstCard() const { return items->getChildren().empty() ? nullptr : items->getChildren()[0]; }

void CardRow::setMessage(const std::string& text) {
    message->setText(text);
    message->setVisibility(Visibility::VISIBLE);
    if (items->getChildren().empty()) scroller->setVisibility(Visibility::GONE);
}

// ---------------------------------------------------------------- CardGrid

// Grid navigation: no remembered position per row. Up/Down lands on the card nearest
// (by its centre) to the one that had the focus; entering the grid from above or below
// picks the nearest row the same way.
namespace {
float centreX(View* v) { return v->getX() + v->getWidth() / 2; }
float centreY(View* v) { return v->getY() + v->getHeight() / 2; }

class GridRow : public Box {
public:
    GridRow() : Box(Axis::ROW) {}
    View* getDefaultFocus() override {
        View* current = Application::getCurrentFocus();
        View* best = nullptr;
        float bestDistance = 0;
        for (View* child : getChildren()) {
            View* f = child->getDefaultFocus();
            if (!f) continue;
            if (!current) return f;
            float d = std::fabs(centreX(child) - centreX(current));
            if (!best || d < bestDistance) best = f, bestDistance = d;
        }
        return best;
    }
};
}  // namespace

CardGrid::CardGrid(int cols, float g) : Box(Axis::COLUMN), columns(cols), gap(g) { setFreedInParts(true); }

View* CardGrid::getDefaultFocus() {
    View* current = Application::getCurrentFocus();
    if (current && centreX(current) < getX()) current = nullptr;  // from the side menu: first row
    View* best = nullptr;
    float bestDistance = 0;
    for (View* row : getChildren()) {
        View* f = row->getDefaultFocus();
        if (!f) continue;
        if (!current) return f;
        float d = std::fabs(centreY(row) - centreY(current));
        if (!best || d < bestDistance) best = f, bestDistance = d;
    }
    return best;
}

void CardGrid::add(View* card) {
    if (message) message->setVisibility(Visibility::GONE);
    if (!currentRow || inRow >= columns) {
        currentRow = new GridRow();
        if (!getChildren().empty()) currentRow->setMarginTop(gap + 4);
        addView(currentRow);
        inRow = 0;
    }
    if (inRow > 0) card->setMarginLeft(gap);
    currentRow->addView(card);
    inRow++;
}

void CardGrid::add(const std::vector<View*>& cards) {
    {
        View::LayoutHold hold;
        for (View* card : cards) add(card);
    }
    invalidate();
}

void CardGrid::frame(FrameContext* ctx) {
    Box::frame(ctx);
    if (onNearEnd && currentRow && getVisibility() == Visibility::VISIBLE && currentRow->getY() < Application::contentHeight + NEAR_END) onNearEnd();
}

void CardGrid::draw(NVGcontext* vg, float x, float y, float width, float height, Style style, FrameContext* ctx) {
    for (View* row : getChildren())
        if (aroundScreen(row->getY(), row->getHeight())) row->frame(ctx);
}

void CardGrid::clear() {
    clearViews();
    currentRow = nullptr;
    message = nullptr;
    inRow = 0;
}

void CardGrid::setMessage(const std::string& text) {
    clear();
    message = makeLabel(text, 16, theme::muted());
    addView(message);
}

// ---- Alert ---------------------------------------------------------------------------

namespace {
constexpr float ALERT_PAD = 28, ALERT_GAP = 12;
}  // namespace

std::string plusLabel(const std::string& label) { return withButtons("[+] ") + label; }

std::string backLabel(const std::string& label) { return withButtons("[B] ") + label; }

static View* alertMessage(const std::string& message) {
    auto* text = makeLabel(message, 17, theme::muted(), false);
    text->setHorizontalAlign(HorizontalAlign::CENTER);
    text->setWidthPercentage(100);
    text->setMarginTop(12);
    return text;
}

Alert::Alert(const std::string& title, const std::string& message, float width)
    : Box(Axis::COLUMN), buttonWidth((width - 2 * ALERT_PAD - ALERT_GAP) / 2) {
    setWidthPercentage(100);
    setHeightPercentage(100);
    setJustifyContent(JustifyContent::CENTER);
    setAlignItems(AlignItems::CENTER);
    setBackgroundColor(theme::dim());
    card = new Box(Axis::COLUMN);
    card->setWidth(width);
    card->setPadding(30, ALERT_PAD, ALERT_PAD, ALERT_PAD);
    card->setAlignItems(AlignItems::CENTER);
    card->setBackgroundColor(theme::sheet());
    card->setCornerRadius(20);
    head = makeLabel(title, 23, theme::text(), false);
    head->setHorizontalAlign(HorizontalAlign::CENTER);
    head->setWidthPercentage(100);
    card->addView(head);
    if (!message.empty()) card->addView(alertMessage(message));
    buttons = new Box(Axis::ROW);
    buttons->setMarginTop(26);
    cancel = new PillButton(backLabel(tr("common/cancel")));
    cancel->setWidth(buttonWidth);
    cancel->setJustifyContent(JustifyContent::CENTER);
    cancel->onClick([this]() { dismiss(); });
    buttons->addView(cancel);
    card->addView(buttons);
    addView(card);
    registerAction(tr("common/cancel"), BUTTON_B, [this](View*) {
        dismiss();
        return true;
    }, false, false, SOUND_BACK);
}

void Alert::dismiss() {
    if (closed) return;
    auto fn = onCancel;
    close();
    if (fn) fn();
}

void Alert::addContent(View* view) {
    view->setMarginTop(18);
    card->addView(view, card->getChildren().size() - 1);  // above the buttons
}

void Alert::showResult(const std::string& title, const std::string& message) {
    while (card->getChildren().size() > 2) card->removeView(card->getChildren()[1]);  // all but the title and the buttons
    head->setText(title);
    card->addView(alertMessage(message), 1);
    cancel->setText(backLabel(tr("common/close")));
    updateActionHint(BUTTON_B, tr("common/close"));
}

void Alert::setCancelText(const std::string& text) { cancel->setText(backLabel(text)); }

void Alert::addAction(const std::string& label, std::function<void()> cb, bool destructive) {
    auto* button = new PillButton(plusLabel(label), !destructive);
    if (destructive) button->setPrimary(true), button->setBackgroundColor(nvgRGB(224, 49, 49));
    button->setWidth(buttonWidth);
    button->setJustifyContent(JustifyContent::CENTER);
    auto act = [this, cb]() {
        if (closed) return;
        close();
        if (cb) brls::sync(cb);
    };
    button->onClick(act);
    registerAction(label, BUTTON_START, [act](View*) {
        act();
        return true;
    });
    addActionView(button);
}

void Alert::addActionView(View* view) {
    view->setMarginLeft(ALERT_GAP);
    view->setWidth(buttonWidth);
    buttons->addView(view);
    focus = view;
}

void Alert::open() {
    Application::pushActivity(new Activity(this));
    Application::giveFocus(focus ? focus : cancel);
}

void Alert::close() {
    if (closed) return;
    closed = true;
    Application::popActivity();
}

}  // namespace twns
