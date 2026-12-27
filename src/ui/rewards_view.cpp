#include "ui/rewards_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "core/i18n.hpp"
#include "player/low_latency.hpp"
#include "twitch/auth.hpp"
#include "ui/fetch.hpp"
#include "ui/login_activity.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;
namespace points = twitch::points;

namespace {

// Panel content 404 px wide (420 minus the list's padding): two tiles and a gap.
constexpr float TILE = 190;
constexpr float HERO = 300;  // the reward's picture on its own screen

// Dark text on light tiles (the yellow of Bits rewards), white on dark ones.
NVGcolor textOn(NVGcolor bg) {
    float l = 0.2126f * bg.r + 0.7152f * bg.g + 0.0722f * bg.b;
    return l > 0.6f ? nvgRGB(14, 14, 16) : theme::onAccent();
}

// How far the streak is to its next milestone, as on the web.
class StreakBar : public View {
public:
    explicit StreakBar(float fraction) : fraction(std::clamp(fraction, 0.0f, 1.0f)) { setHeight(6); }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, h / 2);
        nvgFillColor(vg, a(theme::track()));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, std::max(h, w * fraction), h, h / 2);
        nvgFillColor(vg, a(nvgRGB(0, 200, 110)));
        nvgFill(vg);
    }

private:
    float fraction;
};

Image* picture(const std::string& url, float size, const AliveToken& alive) {
    auto* img = new Image();
    img->setWidth(size);
    img->setHeight(size);
    loadImage(img, url, alive, size);
    return img;
}

// The channel's points picture before a number, if the channel has one.
void addPointsIcon(Box* row, const std::string& url, float size, float gap, const AliveToken& alive) {
    if (url.empty()) return;
    auto* img = picture(url, size, alive);
    img->setMarginRight(gap);
    row->addView(img);
}

// A rounded chip: the points picture and a number.
Box* chip(const std::string& iconUrl, const std::string& text, const AliveToken& alive) {
    auto* b = new Box(Axis::ROW);
    b->setAlignItems(AlignItems::CENTER);
    b->setBackgroundColor(theme::pill());
    b->setCornerRadius(16);
    b->setPadding(6, 14, 6, 12);
    b->setMarginRight(10);
    addPointsIcon(b, iconUrl, 22, 8, alive);
    b->addView(makeLabel(text, 18, theme::text()));
    return b;
}

/// How often to ask Twitch whether a reward is back when it does not say when.
constexpr int COOLDOWN_POLL_MS = 15000;

double twitchTime() {
    double now = low_latency::twitchNow();  // the console's clock may be off
    return now > 0 ? now : (double)std::time(nullptr);
}

// "x1.2", or "" without a bonus.
std::string bonusText(float multiplier) {
    if (multiplier <= 1.01f) return "";
    char text[16];
    std::snprintf(text, sizeof(text), "x%.1f", multiplier);
    return text;
}

}  // namespace

std::string rewardTitle(const points::Reward& r) {
    switch (r.kind) {
        case points::Reward::Kind::Highlight: return tr("rewards/highlight");
        case points::Reward::Kind::BypassSubMode: return tr("rewards/bypass");
        case points::Reward::Kind::Custom: break;
    }
    return r.title;
}

std::string rewardAbout(const points::Reward& r) {
    switch (r.kind) {
        case points::Reward::Kind::Highlight: return tr("rewards/highlight_about");
        case points::Reward::Kind::BypassSubMode: return tr("rewards/bypass_about");
        case points::Reward::Kind::Custom: break;
    }
    return r.prompt;
}

// No more of the reward until the next stream.
static bool isLimit(const std::string& code) { return code.find("MAX_PER") != std::string::npos; }

std::string rewardError(const std::string& code) {
    if (code == "NOT_ENOUGH_POINTS") return tr("rewards/not_enough");
    if (isLimit(code)) return tr("rewards/sold_out");
    if (code.find("COOLDOWN") != std::string::npos) return tr("rewards/later");
    if (code == "DISABLED" || code == "PAUSED" || code == "OUT_OF_STOCK" || code == "NOT_FOUND") return tr("rewards/unavailable");
    return tr("rewards/failed", code);
}

RewardsView::RewardsView(const std::string& channelLogin)
    : Box(Axis::COLUMN), login(channelLogin), loggedIn(twitch::Auth::twitchApp().loggedIn()) {
    setFocusByPlace(true);  // the tiles are a grid for the arrows
    page = new Box(Axis::COLUMN);
    addView(page);
    status = makeLabel(tr("common/loading"), 17, theme::faint(), false);
    page->addView(status);
    balances = new Box(Axis::ROW);
    balances->setMarginBottom(14);
    page->addView(balances);
    // Focusable parts are made once and never deleted while they may hold the focus.
    loginButton = new PillButton(tr("rewards/login"), true);
    loginButton->setMarginBottom(16);
    loginButton->setVisibility(Visibility::GONE);
    loginButton->onClick([]() { Application::pushActivity(new LoginActivity(true)); });
    page->addView(loginButton);
    streak = new Box(Axis::COLUMN);
    streak->setBackgroundColor(theme::raised());
    streak->setCornerRadius(10);  // as the tiles
    streak->setPadding(10, 14, 12, 14);
    streak->setMarginBottom(14);
    streak->setVisibility(Visibility::GONE);
    page->addView(streak);
    grid = new Box(Axis::COLUMN);
    page->addView(grid);
    confirm = new Box(Axis::COLUMN);
    confirm->setAlignItems(AlignItems::CENTER);
    confirm->setVisibility(Visibility::GONE);
    addView(confirm);
    load();
}

RewardsView::~RewardsView() { *alive = false; }

void RewardsView::load() {
    std::string who = login;
    fetch<points::Channel>(
        alive, [who]() { return points::load(who); },
        [this](const points::Channel& c, const std::string& error) {
            if (!error.empty()) {
                status->setText(tr("rewards/load_failed"));
                return;
            }
            channel = c;
            // Cheapest first in each tab (the order kept for equal prices).
            std::stable_sort(channel.rewards.begin(), channel.rewards.end(),
                             [](const points::Reward& a, const points::Reward& b) { return a.cost < b.cost; });
            showLoaded();
        });
}

void RewardsView::showLoaded() {
    bool logged = twitch::Auth::twitchApp().loggedIn();
    status->setVisibility(logged ? Visibility::GONE : Visibility::VISIBLE);
    if (!logged) {
        // Without the second login only the list can be seen.
        status->setText(tr("rewards/need_login"));
        status->setMarginBottom(12);
        loginButton->setVisibility(Visibility::VISIBLE);
    }
    bool hadFocus = Application::getCurrentFocus() == loginButton;
    showBalances();
    showList();
    // After the list is built again: the focus goes to a new tile, never a deleted one.
    if (logged && loginButton->getVisibility() == Visibility::VISIBLE) {
        loginButton->setVisibility(Visibility::GONE);
        if (hadFocus) {
            if (View* f = page->getDefaultFocus()) Application::giveFocus(f);
        }
    }
}

void RewardsView::showBalances() {
    balances->clearViews();  // chips only: nothing there takes the focus
    if (!twitch::Auth::twitchApp().loggedIn()) return;
    if (channel.points < 0) return;
    // The balance with its bonus (x1.2), as on the web.
    Box* c = chip(channel.pointsIcon, fullNumber((long)channel.points), alive);
    if (std::string x = bonusText(channel.multiplier); !x.empty()) {
        auto* bonus = makeLabel(x, 15, theme::muted());
        bonus->setMarginLeft(10);
        c->addView(bonus);
    }
    balances->addView(c);
}

// A line of text with the channel's points picture and a number after it.
// On two lines, the text and then the points as big as the balance chip's,
// so neither is cut off in the narrow panel.
Box* RewardsView::pointsLine(const std::string& text, int points, const char* after) {
    auto* block = new Box(Axis::COLUMN);
    block->setMarginTop(6);
    block->addView(makeLabel(text, 16, theme::muted()));
    auto* line = new Box(Axis::ROW);
    line->setAlignItems(AlignItems::CENTER);
    line->setMarginTop(4);
    addPointsIcon(line, channel.pointsIcon, 22, 8, alive);
    line->addView(makeLabel(fullNumber((long)points) + after, 18, theme::text()));
    block->addView(line);
    return block;
}

// The watch streak as on the web. At a milestone Twitch lets share:
// the bonus, a full bar and «Поділитися в чаті»; once shared the button turns grey
// («Поширено»); between milestones how many streams are left to the next bonus.
void RewardsView::showStreak() {
    streak->clearViews();
    if (channel.streak <= 0) {
        streak->setVisibility(Visibility::GONE);
        return;
    }
    streak->setVisibility(Visibility::VISIBLE);
    streak->addView(makeLabel(tr("rewards/streak", std::to_string(channel.streak)), 18, theme::text()));
    bool milestone = channel.streakShareable || channel.streakShared;
    if (milestone) {
        if (channel.streakPoints > 0)
            streak->addView(pointsLine(tr("rewards/streak_bonus"), channel.streakPoints, "!"));
    } else if (channel.streakNext > channel.streak && channel.streakNextPoints > 0) {
        int left = channel.streakNext - channel.streak;
        std::string key = left % 10 == 1 && left % 100 != 11                                     ? "rewards/streak_left_1"
                          : left % 10 >= 2 && left % 10 <= 4 && (left % 100 < 12 || left % 100 > 14) ? "rewards/streak_left_2"
                                                                                                   : "rewards/streak_left_5";
        streak->addView(pointsLine(tr(key, std::to_string(left)), channel.streakNextPoints, ""));
    }
    if (milestone || channel.streakNext > 0) {
        auto* bar = new StreakBar(milestone ? 1.0f : (float)channel.streak / channel.streakNext);
        bar->setMarginTop(8);
        streak->addView(bar);
    }
    if (!milestone) return;  // nothing to share now
    Box* share;
    if (channel.streakShareable && !channel.streakId.empty()) {
        auto* button = new PillButton(tr("rewards/share"), true);
        std::string channelId = channel.id, streakId = channel.streakId;
        button->onClick([this, channelId, streakId]() {
            fetch<std::string>(
                alive, [channelId, streakId]() { return points::shareStreak(channelId, streakId); },
                [this](const std::string& code, const std::string& error) {
                    bool ok = error.empty() && code.empty();
                    toast(ok ? tr("rewards/shared") : rewardError(error.empty() ? code : error));
                    if (!ok) return;
                    channel.streakShareable = false;
                    channel.streakShared = true;
                    showStreak();
                    if (View* f = page->getDefaultFocus()) Application::giveFocus(f);
                });
        });
        share = button;
    } else {
        share = new Box(Axis::ROW);
        share->setBackgroundColor(theme::pill());
        share->setCornerRadius(16);
        share->setPadding(8, 16, 8, 16);
        share->addView(makeLabel(tr("rewards/streak_shared"), 17, theme::faint()));
    }
    share->setJustifyContent(JustifyContent::CENTER);
    share->setAlignSelf(AlignSelf::STRETCH);
    share->setMarginTop(10);
    streak->addView(share);
}

// No tabs. The watch streak, then the channel's rewards (Bits ones left out).
void RewardsView::showList() {
    showStreak();
    grid->clearViews();
    tiles.clear();
    Box* row = nullptr;
    for (auto& r : channel.rewards) {
        if (r.bits) continue;  // no Bits in TWNS
        size_t n = tiles.size();
        if (n % 2 == 0) {
            row = new Box(Axis::ROW);
            row->setMarginBottom(side);
            grid->addView(row);
        }
        auto* v = tile(r, n);
        if (n % 2 == 0) v->setMarginRight(side);
        row->addView(v);
        tiles.push_back(v);
    }
    if (tiles.empty()) grid->addView(makeLabel(tr("rewards/none_points"), 17, theme::faint(), false));
}

// The same space left, right and between the tiles; the streak block keeps
// the same sides. Worked out from the panel's width once it is known.
void RewardsView::onLayout() {
    Box::onLayout();
    // Yoga lays the view out while the constructor is still adding its parts.
    if (!page || !streak) return;
    float s = std::max(6.0f, std::floor((getWidth() - 2 * TILE) / 3));
    if (s == side || getWidth() <= 0) return;
    side = s;
    page->setPadding(0, side, 0, side);
    for (size_t n = 0; n < tiles.size(); n++) {
        if (n % 2 == 0) tiles[n]->setMarginRight(side);
        if (auto* row = tiles[n]->getParent()) row->setMarginBottom(side);
    }
    streak->setMarginBottom(side);
}

void RewardsView::draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) {
    if (!loggedIn && twitch::Auth::twitchApp().loggedIn()) {
        loggedIn = true;
        load();
    }
    Box::draw(vg, x, y, w, h, style, ctx);
}

// A square tile in the reward's colour: picture, price, name under it.
View* RewardsView::tile(const points::Reward& r, size_t index) {
    auto* t = new Box(Axis::COLUMN);
    t->setWidth(TILE);
    t->setHeight(TILE);
    t->setAlignItems(AlignItems::CENTER);
    t->setJustifyContent(JustifyContent::CENTER);
    t->setFocusable(true);
    t->setHideHighlightBackground(true);
    t->setCornerRadius(10);
    t->setHighlightCornerRadius(12);
    t->setPadding(10, 10, 10, 10);
    NVGcolor bg = theme::parseHex(r.color, theme::accent());
    NVGcolor fg = textOn(bg);
    if (!r.available) bg.a = 0.35f;
    t->setBackgroundColor(bg);
    t->addView(picture(r.image, 96, alive));
    auto* price = chip(channel.pointsIcon, fullNumber((long)r.cost), alive);
    price->setMarginRight(0);
    price->setMarginTop(8);
    price->setBackgroundColor(nvgRGBA(0, 0, 0, 110));
    t->addView(price);
    auto* name = makeLabel(rewardTitle(r), 15, r.available ? fg : theme::text());
    name->setMarginTop(8);
    t->addView(name);
    points::Reward copy = r;
    t->registerClickAction([this, copy, index](View*) {
        // The reward as it is now (a cooldown may have started since the list was built).
        for (auto& c : channel.rewards)
            if (c.id == copy.id) {
                ask(c, index);
                return true;
            }
        ask(copy, index);
        return true;
    });
    t->addGestureRecognizer(new TapGestureRecognizer(t));
    return t;
}

ScrollingFrame* RewardsView::scroller() {
    for (View* v = getParent(); v; v = v->getParent())
        if (auto* s = dynamic_cast<ScrollingFrame*>(v)) return s;
    return nullptr;
}

// The full-width «Отримати» button with the price, as on the web.
Box* RewardsView::takeButton(const points::Reward& r, bool enabled) {
    auto* b = new Box(Axis::ROW);
    b->setWidthPercentage(100);
    b->setHeight(56);
    b->setMarginTop(18);
    b->setJustifyContent(JustifyContent::CENTER);
    b->setAlignItems(AlignItems::CENTER);
    // Grey and doing nothing while the reward waits out its cooldown.
    b->setBackgroundColor(enabled ? theme::accent() : theme::pill());
    b->setCornerRadius(10);
    b->setHighlightCornerRadius(12);
    b->setFocusable(true);
    b->setHideHighlightBackground(true);
    NVGcolor fg = enabled ? theme::onAccent() : theme::faint();
    auto* label = makeLabel(plusLabel(tr("rewards/take")), 20, fg);
    label->setMarginRight(14);
    b->addView(label);
    addPointsIcon(b, channel.pointsIcon, 22, 6, alive);
    b->addView(makeLabel(fullNumber((long)r.cost), 20, fg));
    if (!enabled) b->setAlpha(0.7f);
    auto pressed = [this, r, enabled](View*) {
        if (busy || !enabled) return true;
        if (!r.needsText) take(r);
        else if (onWrite) onWrite(r);
        return true;
    };
    b->registerClickAction(pressed);
    b->registerAction(tr("rewards/take"), BUTTON_START, pressed);
    b->addGestureRecognizer(new TapGestureRecognizer(b));
    return b;
}

// The reward's own screen in place of the list. The panel's arrow and B
// come back to the list at the same tile and scroll.
void RewardsView::ask(const points::Reward& r, size_t index) {
    askedIndex = index;
    askedId = r.id;
    ScrollingFrame* sf = scroller();
    askedScroll = sf ? sf->getContentOffsetY() : 0;
    confirm->clearViews();
    auto* hero = new Box(Axis::COLUMN);
    hero->setWidth(HERO);
    hero->setHeight(HERO);
    hero->setCornerRadius(16);
    hero->setJustifyContent(JustifyContent::CENTER);
    hero->setAlignItems(AlignItems::CENTER);
    hero->setBackgroundColor(theme::parseHex(r.color, theme::accent()));
    hero->addView(picture(r.image, 200, alive));
    confirm->addView(hero);
    if (std::string about = rewardAbout(r); !about.empty()) {
        auto* p = makeLabel(about, 16, theme::muted(), false);
        p->setMarginTop(14);
        p->setHorizontalAlign(HorizontalAlign::CENTER);
        confirm->addView(p);
    }
    std::string note;
    double wait = cooldownLeft(r);
    // A reward waiting out its cooldown is also «not in stock» for Twitch.
    bool cooling = !r.limitReached() && (wait > 0 || r.coolingUnknown());
    if (!twitch::Auth::twitchApp().loggedIn()) note = tr("rewards/need_login");
    else if (r.paused) note = tr("rewards/paused");
    else if (r.limitReached() || (!r.inStock && !cooling)) note = tr("rewards/sold_out");
    else if (!r.available && !cooling) note = tr("rewards/unavailable");
    else if (channel.points >= 0 && channel.points < r.cost) note = tr("rewards/not_enough");
    ++askGeneration;
    if (note.empty() && cooling) {
        // As on the web, the time left counts down and the button wakes up by itself.
        auto* n = makeLabel(tr(wait > 0 ? "rewards/cooldown" : "rewards/cooldown_unknown"), 16, theme::muted(), false);
        n->setMarginTop(16);
        n->setHorizontalAlign(HorizontalAlign::CENTER);
        confirm->addView(n);
        Label* left = nullptr;
        if (wait > 0) {
            left = makeLabel(timeLeft(wait), 20, theme::text());
            left->setMarginTop(6);
            confirm->addView(left);
        }
        watchCooldown(left);
    } else if (!note.empty()) {
        // Why the button does nothing, above it, as on the web.
        auto* n = makeLabel(note, 16, theme::muted(), false);
        n->setMarginTop(16);
        n->setHorizontalAlign(HorizontalAlign::CENTER);
        confirm->addView(n);
    }
    auto* focus = takeButton(r, note.empty() && !cooling);
    confirm->addView(focus);
    // The balance at the bottom: points with the bonus (x1.2).
    auto* balance = new Box(Axis::ROW);
    balance->setAlignItems(AlignItems::CENTER);
    balance->setMarginTop(18);
    if (channel.points >= 0) {
        addPointsIcon(balance, channel.pointsIcon, 20, 8, alive);
        std::string text = fullNumber((long)channel.points);
        if (std::string x = bonusText(channel.multiplier); !x.empty()) text += "  " + x;
        balance->addView(makeLabel(text, 17, theme::muted()));
    }
    confirm->addView(balance);
    // Shown first, then the list hidden: the focus never sits in a hidden view.
    confirm->setVisibility(Visibility::VISIBLE);
    Application::giveFocus(focus);
    page->setVisibility(Visibility::GONE);
    if (sf) sf->setContentOffsetY(0, false);
    if (onTitle) onTitle(rewardTitle(r));
}

// Seconds until the reward can be taken again.
double RewardsView::cooldownLeft(const points::Reward& r) {
    return r.cooldownUntil > 0 ? std::max(0.0, r.cooldownUntil - twitchTime()) : 0;
}

std::string RewardsView::timeLeft(double seconds) {
    long s = (long)std::ceil(seconds);
    if (s >= 3600) return tr("rewards/time_hm", std::to_string(s / 3600), std::to_string(s % 3600 / 60));
    if (s >= 60) return tr("rewards/time_ms", std::to_string(s / 60), std::to_string(s % 60));
    return tr("rewards/time_s", std::to_string(s));
}

// Counts the asked reward's cooldown down in `left`; without it (Twitch did not say when
// it ends) looks at the reward again every while.
void RewardsView::watchCooldown(Label* left) {
    std::weak_ptr<bool> weak = alive;
    brls::delay(left ? 1000 : COOLDOWN_POLL_MS, [this, weak, left, generation = askGeneration]() {
        auto a = weak.lock();
        if (!a || !*a || generation != askGeneration) return;  // view gone or another screen
        if (!left) return reloadAsked();
        for (auto& r : channel.rewards) {
            if (r.id != askedId) continue;
            if (double wait = cooldownLeft(r); wait > 0) {
                left->setText(timeLeft(wait));
                return watchCooldown(left);
            }
            // Over: the reward's screen again, now with the active button. One with a limit
            // for the stream may be used up as well: Twitch is asked.
            r.cooldownUntil = 0;
            if (!r.inStock && (r.maxPerStream || r.maxPerUser)) return reloadAsked();
            r.available = r.inStock = true;
            return askAgain();
        }
    });
}

void RewardsView::reloadAsked() {
    fetch<points::Channel>(
        alive, [login = login]() { return points::load(login); },
        [this, generation = askGeneration](const points::Channel& fresh, const std::string& error) {
            if (generation != askGeneration) return;
            if (!error.empty()) return watchCooldown(nullptr);
            channel = fresh;
            showBalances();
            for (auto& r : channel.rewards)
                if (r.id == askedId) return r.coolingUnknown() ? watchCooldown(nullptr) : askAgain();
        });
}

// The open reward's screen built anew; the focus stays where it is unless it was there.
void RewardsView::askAgain() {
    float scroll = askedScroll;  // ask() reads it from the hidden list
    View* was = Application::getCurrentFocus();
    bool inside = false;
    for (View* v = was; v; v = v->getParent()) inside |= v == confirm;
    for (auto& r : channel.rewards)
        if (r.id == askedId) {
            points::Reward now = r;
            ask(now, askedIndex);
            break;
        }
    askedScroll = scroll;
    if (!inside && was) Application::giveFocus(was);
}

void RewardsView::take(const points::Reward& r) {
    if (busy) return;
    busy = true;
    fetch<std::string>(
        alive, [channelId = channel.id, r]() { return points::redeem(channelId, r, ""); },
        [this, r](const std::string& code, const std::string& error) {
            busy = false;
            points::Reward* taken = nullptr;
            for (auto& c : channel.rewards)
                if (c.id == r.id) taken = &c;
            if (!error.empty() || !code.empty()) {
                toast(rewardError(error.empty() ? code : "FAILED"));
                if (!taken || !isLimit(code)) return;
                taken->refused = true;
                taken->available = false;
                if (askedId == r.id) askAgain();
                return;
            }
            toast(tr("rewards/taken", rewardTitle(r)));
            if (channel.points >= r.cost) channel.points -= r.cost;
            showBalances();
            // Twitch starts the reward's cooldown now.
            if (taken) {
                if (r.cooldownSeconds > 0) taken->cooldownUntil = twitchTime() + r.cooldownSeconds;
                taken->takenByMe++;
                taken->takenThisStream++;
                taken->available = taken->available && !taken->limitReached();
            }
            // Only this reward's screen closes: the viewer may have opened another one.
            if (askedId == r.id) closeAsk();
        });
}

bool RewardsView::back() {
    if (confirm->getVisibility() != Visibility::VISIBLE) return false;
    closeAsk();
    return true;
}

void RewardsView::closeAsk() {
    if (confirm->getVisibility() != Visibility::VISIBLE) return;
    page->setVisibility(Visibility::VISIBLE);
    if (askedIndex < tiles.size()) Application::giveFocus(tiles[askedIndex]);
    else Application::giveFocus(page);
    confirm->setVisibility(Visibility::GONE);
    confirm->clearViews();
    askedId.clear();
    askGeneration++;  // stops a running countdown
    if (onTitle) onTitle("");
    // The list where it was, once it is laid out again on the next frame.
    float y = askedScroll;
    std::weak_ptr<bool> weak = alive;
    brls::sync([this, weak, y]() {
        auto a = weak.lock();
        if (!a || !*a) return;
        if (auto* sf = scroller()) sf->setContentOffsetY(y, false);
    });
}

}  // namespace twns
