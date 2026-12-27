#include "ui/person_card.hpp"

#include "core/i18n.hpp"
#include "twitch/social.hpp"
#include "ui/chat_view.hpp"
#include "ui/fetch.hpp"
#include "ui/sheet.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <ctime>
#include <set>

namespace twns::person_card {

using namespace brls;
using twitch::social::Person;

namespace {

constexpr float WIDTH = 760, HEIGHT = 620, PAD = 28;
constexpr size_t BADGES_SHOWN = 8;
constexpr float LINE_GAP = 6, WRAPPED_LINE = 1.32f;  // the same step between separate and wrapped lines
constexpr float BADGE_GAP = 12;

// 1754006400 -> «1 серпня 2025».
std::string date(double unixTime) {
    std::time_t t = (std::time_t)unixTime;
    std::tm tm{};
    localtime_r(&t, &tm);
    return tr("date/day_month_year", std::to_string(tm.tm_mday), tr("date/month_" + std::to_string(tm.tm_mon + 1)),
              std::to_string(tm.tm_year + 1900));
}

// 1754006400 -> «14:05».
std::string clock(double unixTime) {
    std::time_t t = (std::time_t)unixTime;
    std::tm tm{};
    localtime_r(&t, &tm);
    char out[8];
    std::strftime(out, sizeof out, "%H:%M", &tm);
    return out;
}

// Twitch's common badges by their Ukrainian names; the special ones (games,
// events) keep the title Twitch gives them.
std::string badgeName(const twitch::social::Badge& b) {
    static const std::set<std::string> NAMED = {
        "admin", "ambassador", "anonymous-cheerer", "artist-badge", "bot-badge", "broadcaster", "founder", "game-developer",
        "global_mod", "lead_moderator", "moderator", "no_audio", "no_video", "partner", "staff", "turbo", "twitchbot",
        "user-anniversary", "vip"};
    if (NAMED.count(b.set)) return tr("badge/" + b.set);
    if (b.set == "bits") return tr("badge/bits", b.version);
    if (b.set == "sub-gifter") return tr("badge/sub-gifter", b.version);
    if (b.set == "subscriber") {
        // Twitch's title comes in any language or in the channel's own words, so
        // the name is made from the version: months, plus 2000 or 3000 for these tiers.
        int version = std::atoi(b.version.c_str());
        int months = version % 1000, tier = version / 1000;
        std::string name = months < 2         ? tr("badge/subscriber")
                           : months % 12 == 0 ? tr("badge/subscriber_years", months / 12)
                           : months > 12 && months % 6 == 0 ? tr("badge/subscriber_years", decimal(months / 12.0))
                                                            : tr("badge/subscriber_months", months);
        return tier == 2 || tier == 3 ? tr("badge/subscriber_tier", name, tier) : name;
    }
    return b.title;
}

constexpr size_t MOST_MESSAGES = 5000;        // of one person in one stream
constexpr int SEARCH_TRIES = 3, SEARCH_RETRY_MS = 2000;

class Card : public Sheet {
public:
    explicit Card(Request r) : Sheet(WIDTH, HEIGHT), request(std::move(r)) {
        head = hbox();
        head->setShrink(0);  // the messages take what is left, not the other way round
        head->setPadding(PAD, PAD + 40, 14, PAD);
        avatar = new RemoteImage(96, 96, 48);
        avatar->setPlaceholder(request.login);
        avatar->setMarginRight(20);
        head->addView(avatar);
        facts = vbox();
        facts->setGrow(1);
        facts->setShrink(1);
        head->addView(facts);
        card()->addView(head);
        line(request.messages.empty() ? request.login : request.messages.back().user, 26, theme::text());
        line(tr("common/loading"), 17, theme::muted());

        messages = new ChatPanel();
        messages->setGrow(1);
        messages->setMargins(0, 12, 14, 12);
        messages->setFontSize(20);
        messages->setOverlay(false, 0);
        messages->withTime = true;
        messages->deferHidden = false;
        messages->historyLines = MOST_MESSAGES;
        messages->setBare(true, tr("person/messages"));
        messages->onOlderRequested = [this]() {
            failures = 0;
            loadOlder();
        };
        card()->addView(messages);
        for (auto& m : request.messages) messages->add(m);
        if (request.canLoadOlder) loadOlder();
        else if (request.messages.empty()) messages->setOlder(ChatPanel::Older::None);

        // One focus for the whole card: the D-pad scrolls the messages.
        setFocusable(true);
        setHideHighlight(true);
        for (auto [button, way] : {std::pair(BUTTON_NAV_UP, 1), {BUTTON_NAV_DOWN, -1}})
            registerAction("", button, [this, way = way](View*) {
                messages->step(way);
                return true;
            }, true, true);
        fetch<Person>(
            alive, [login = request.login, channel = request.channelId]() { return twitch::social::person(login, channel); },
            [this](const Person& p, const std::string& error) {
                if (error.empty()) return showPerson(p);
                facts->removeView(facts->getChildren().back());
                line(tr("common/error", error), 17, theme::muted());
            });
    }

private:
    Label* line(const std::string& text, float size, NVGcolor color, bool singleLine = true) {
        auto* label = makeLabel(text, size, color, singleLine);
        label->setMarginBottom(LINE_GAP);
        if (!singleLine) label->setLineHeight(WRAPPED_LINE);
        facts->addView(label);
        return label;
    }

    void showPerson(const Person& p) {
        facts->clearViews();
        avatar->load(p.avatarUrl);
        line(p.name, 26, theme::text());
        if (p.months > 0 && p.tier > 0) line(tr("person/subscribed", std::to_string(p.tier), std::to_string(p.months)), 17, theme::muted());
        else if (p.months > 0) line(tr("person/was_subscribed", std::to_string(p.months)), 17, theme::muted());
        if (p.followedAt > 0) line(tr("person/follows", date(p.followedAt)), 17, theme::muted());
        if (p.createdAt > 0) line(tr("person/created", date(p.createdAt)), 17, theme::muted());
        if (!p.about.empty()) line(p.about, 17, theme::text(), false);
        if (p.badges.empty()) return;
        // Pictures with their names, as many as fit in two rows.
        Box* row = nullptr;
        for (size_t i = 0; i < p.badges.size() && i < BADGES_SHOWN; i++) {
            if (i % 2 == 0) {
                row = hbox();
                row->setMarginTop(i == 0 ? BADGE_GAP - LINE_GAP : BADGE_GAP);
                facts->addView(row);
            }
            auto* badge = hbox();
            badge->setWidth(250);
            badge->setMarginRight(BADGE_GAP);
            badge->setAlignItems(AlignItems::CENTER);
            auto* image = new RemoteImage(24, 24, 4);
            image->load(p.badges[i].imageUrl);
            image->setMarginRight(10);
            badge->addView(image);
            auto* title = makeLabel(badgeName(p.badges[i]), 16, theme::muted());
            title->setGrow(1);
            title->setShrink(1);
            badge->addView(title);
            row->addView(badge);
        }
    }

    // Everything the person wrote during this stream. The chat is searched back
    // to its start in steps, by itself, as long as the card is open.
    void loadOlder() {
        if (loading || !request.canLoadOlder) return;
        loading = true;
        messages->setOlder(ChatPanel::Older::Loading);
        fetch<twitch::social::History>(
            alive,
            [channel = request.channelLogin, login = request.login, before = request.searchedTo]() {
                return twitch::social::history(channel, before, MOST_MESSAGES, login);
            },
            [this](const twitch::social::History& h, const std::string& error) {
                loading = false;
                if (!error.empty()) return searchFailed();
                failures = 0;
                messages->addOlder(h.messages);
                found += h.messages.size();
                if (h.more && h.reached > 0 && found < MOST_MESSAGES) {
                    request.searchedTo = h.reached;
                    messages->setBare(true, tr("person/searching", clock(h.reached)));
                    return loadOlder();
                }
                messages->setBare(true, tr("person/messages"));
                messages->setOlder(ChatPanel::Older::None);
            });
    }

    // The connection broke: a few more tries, then the button to go on from the same place.
    void searchFailed() {
        if (++failures >= SEARCH_TRIES) return messages->setOlder(ChatPanel::Older::Ready);
        brls::delay(SEARCH_RETRY_MS, [this, weak = std::weak_ptr<bool>(alive)]() {
            if (weak.lock()) loadOlder();
        });
    }

    Request request;
    Box* head;
    Box* facts;
    RemoteImage* avatar;
    ChatPanel* messages;
    bool loading = false;
    int failures = 0;  // in a row
    size_t found = 0;
    AliveToken alive = makeAlive();
};

}  // namespace

void show(Request request) {
    auto* card = new Card(std::move(request));
    card->open(card);
}

}  // namespace twns::person_card
