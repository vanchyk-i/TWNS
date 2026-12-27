#include "core/i18n.hpp"
#include "core/performance.hpp"
#include "core/settings.hpp"
#include "core/stream_languages.hpp"
#include "twitch/auth.hpp"
#include "twitch/helix.hpp"
#include "ui/navigation.hpp"
#include "ui/pages.hpp"
#include "ui/portions.hpp"
#include "ui/sorting.hpp"
#include "ui/tag_cloud.hpp"
#include "ui/theme.hpp"

namespace twns {

using namespace brls;

namespace {

class Hero : public Box {
public:
    Hero() : Box(Axis::ROW) {
        setHeight(300);
        setMarginRight(32);
        setAlignItems(AlignItems::CENTER);

        auto* wrap = new HoldableBox(Axis::COLUMN);
        wrap->setWidth(534);
        wrap->setHeight(300);
        wrap->setMarginRight(28);
        // The preview itself plays the stream too (A or touch).
        wrap->setFocusable(true);
        wrap->setHideHighlightBackground(true);
        wrap->setHighlightCornerRadius(12);
        // Held: the tags of this stream, to hide some (the channel has its own button here).
        wrap->onTapOrHold([this]() {
            if (!current.userLogin.empty()) nav::playLive(current);
        }, [this]() { showHideTags(current.tags); });
        preview = new RemoteImage(534, 300, 10);
        wrap->addView(preview);
        badge = makeBadge(tr("common/live"), theme::live(), 13);
        badge->setPositionType(PositionType::ABSOLUTE);
        badge->setPositionTop(12);
        badge->setPositionLeft(12);
        wrap->addView(badge);
        viewers = makeBadge("", theme::overlay(), 16, "viewers");
        viewers->setPositionType(PositionType::ABSOLUTE);
        viewers->setPositionBottom(12);
        viewers->setPositionLeft(12);
        wrap->addView(viewers);
        addView(wrap);

        info = new Box(Axis::COLUMN);
        info->setGrow(1);
        info->setShrink(1);
        info->setJustifyContent(JustifyContent::CENTER);

        // Avatar 10 mm; nick and category 1 mm apart, centred beside it.
        constexpr float AVATAR = 80;
        auto* who = hbox();
        who->setAlignItems(AlignItems::CENTER);
        avatar = new RemoteImage(AVATAR, AVATAR, AVATAR / 2);
        avatar->setMarginRight(12);
        who->addView(avatar);
        auto* names = vbox();
        names->setShrink(1);
        names->setJustifyContent(JustifyContent::CENTER);
        name = makeLabel("", 24, theme::text());
        game = makeLabel("", 18, theme::muted());
        game->setMarginTop(8);
        names->addView(name);
        names->addView(game);
        who->addView(names);
        info->addView(who);

        // The capital letters of the title about 2.5 mm high.
        title = makeLabel("", 22.5f, theme::text(), false);
        title->setMarginTop(14);
        title->setLineHeight(1.15f);
        info->addView(title);

        tags = makeLabel("", 18, theme::muted());  // as big as the category
        tags->setMarginTop(10);
        info->addView(tags);

        auto* buttons = hbox();
        buttons->setMarginTop(18);
        watch = new PillButton(tr("home/watch"), true, "play");
        channel = new PillButton(tr("home/channel"));
        channel->setMarginLeft(12);
        buttons->addView(watch);
        buttons->addView(channel);
        info->addView(buttons);
        addView(info);

        watch->onClick([this]() {
            if (!current.userLogin.empty()) nav::playLive(current);
        });
        channel->onClick([this]() {
            if (!current.userLogin.empty()) nav::openChannel(current.userLogin);
        });
        setVisibility(Visibility::GONE);
    }

    void show(const twitch::Stream& s) {
        current = s;
        setVisibility(Visibility::VISIBLE);
        preview->load(twitch::imageUrl(s.thumbnailUrl, 1068, 600));
        avatar->setPlaceholder(s.userName);
        avatar->load(s.profileImageUrl);
        name->setText(s.userName);
        game->setText(s.gameName);
        fullTitle = s.title;
        fittedWidth = -1;
        fitTitle();
        std::string t;
        for (size_t i = 0; i < s.tags.size() && i < 4; i++) t += (i ? " · " : "") + s.tags[i];
        tags->setText(t);
        viewers->getChildren().back()->setVisibility(Visibility::VISIBLE);
        static_cast<Label*>(viewers->getChildren().back())->setText(compactNumber(s.viewers));
    }

    void onLayout() override {
        Box::onLayout();
        fitTitle();
    }

    // Hidden until a stream is known: then it must not take the focus (it would sit
    // as a tiny dot at the top of the page).
    View* getDefaultFocus() override {
        return getVisibility() == Visibility::VISIBLE ? preview->getParent() : nullptr;
    }

private:
    // At most 3 lines of title, the last one cut with «…», so the buttons stay
    // within the preview's height. Measured again only when the title or the
    // width changed (layout runs often). Yoga lays the hero out while it is still being
    // built, before `info` and `title` exist.
    static constexpr int TITLE_LINES = 3;
    float fittedWidth = -1;
    void fitTitle() {
        if (!info || !title) return;
        float width = info->getWidth();
        if (width == fittedWidth) return;
        fittedWidth = width;
        NVGcontext* vg = Application::getNVGContext();
        if (width <= 1 || !vg || fullTitle.empty()) {
            title->setText(fullTitle);
            return;
        }
        nvgSave(vg);
        nvgFontFaceId(vg, title->getFont());
        nvgFontSize(vg, title->getFontSize());
        nvgTextLineHeight(vg, title->getLineHeight());
        const char* text = fullTitle.c_str();
        const char* end = text + fullTitle.size();
        NVGtextRow rows[TITLE_LINES + 1];
        int n = nvgTextBreakLines(vg, text, end, width, rows, TITLE_LINES + 1);
        std::string shown = fullTitle;
        if (n > TITLE_LINES) {
            const char* lineStart = rows[TITLE_LINES - 1].start;
            std::string head(text, lineStart);
            std::string last(lineStart, rows[TITLE_LINES].start);
            while (!last.empty() && last.back() == ' ') last.pop_back();
            auto fits = [&](const std::string& line) {
                std::string probe = line + "…";
                return nvgTextBounds(vg, 0, 0, probe.c_str(), nullptr, nullptr) <= width;
            };
            while (!last.empty() && !fits(last)) {
                // Drop one UTF-8 character, then any spaces before it.
                while (!last.empty() && (static_cast<unsigned char>(last.back()) & 0xC0) == 0x80) last.pop_back();
                if (!last.empty()) last.pop_back();
                while (!last.empty() && last.back() == ' ') last.pop_back();
            }
            shown = head + last + "…";
        }
        nvgRestore(vg);
        title->setText(shown);
    }

    twitch::Stream current;
    std::string fullTitle;
    Box* info = nullptr;
    RemoteImage* preview;
    RemoteImage* avatar;
    Box* badge;
    Box* viewers;
    Label* name;
    Label* game;
    Label* title = nullptr;
    Label* tags;
    PillButton* watch;
    PillButton* channel;
};

class HomePage : public Page {
    // The big card: a better source (see heroFrom) replaces a worse one.
    enum HeroSource { NONE, POPULAR, FOLLOWED, HISTORY };

public:
    HomePage() {
        // ~940 views. Only for a page whose parts call nothing outside themselves:
        // they outlive it by a second or two.
        setFreedInParts(true);
        hero = new Hero();
        content->addView(hero);
        followed = new CardRow(tr("home/followed_live"));
        followedSort = new SortButton("sort_home_followed", liveSortChoices(), "recommended",
                                      [this](const std::string&) { showFollowed(); });
        followed->setAccessory(followedSort);
        followedSort->attach(followed);
        inLanguage = new CardRow(stream_languages::liveTitle(stream_languages::current()));
        popular = new CardRow(tr("home/popular"));
        categories = new CardRow(tr("home/categories"));
        inLanguage->onNearEnd = [this]() { languageStreams.more(); };
        popular->onNearEnd = [this]() { popularStreams.more(); };
        categories->onNearEnd = [this]() { games.more(); };
        content->addView(followed);
        content->addView(inLanguage);
        content->addView(popular);
        content->addView(categories);
    }

    void refresh() override {
        loaded = true;
        // Rows arrive later; until then the focus stays where it is (the sidebar).
        // Once something to focus is loaded, move there, unless the user moved on.
        parked = Application::getCurrentFocus();
        pending = 4;
        // The hero: the most recently watched channel that is live now.
        std::vector<std::string> history;
        {
            std::string list = Settings::instance().get<std::string>(key::WATCH_HISTORY, "");
            size_t pos = 0;
            while (!list.empty() && pos <= list.size()) {
                size_t comma = list.find(',', pos);
                history.push_back(list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
        if (!history.empty())
            fetch<std::vector<twitch::Stream>>(
                alive, [history]() { return twitch::helix::streamsByLogin(history); },
                [this, history](const std::vector<twitch::Stream>& list, const std::string&) {
                    for (auto& login : history)
                        for (auto& s : list)
                            if (s.userLogin == login) return heroFrom(s, HISTORY);
                });
        fetch<std::vector<twitch::Stream>>(
            alive, []() { return twitch::helix::followedStreams(); },
            [this](const std::vector<twitch::Stream>& list, const std::string& error) {
                answered();
                followed->clear();
                if (!error.empty()) return followed->setMessage(tr("common/error", error));
                if (list.empty()) return followed->setMessage(tr("home/no_followed_live"));
                followedStreams = list;
                showFollowed();
                heroFrom(followedStreams.front(), FOLLOWED);
                claimFocus();
            });
        loadStreams(inLanguage, languageStreams, stream_languages::current(), NONE);
        loadStreams(popular, popularStreams, "", POPULAR);
        games.start(
            alive, [](const std::string& after) { return twitch::helix::topGames(30, after); },
            [this](const std::vector<twitch::Game>& list, const std::string& error, bool first) {
                if (first) {
                    answered();
                    categories->clear();
                    if (!error.empty()) return categories->setMessage(tr("common/error", error));
                }
                std::vector<View*> cards;
                for (auto& g : list) {
                    auto* c = new CategoryCard(g);
                    c->onOpen = [](const twitch::Game& game) { nav::openCategory(game); };
                    cards.push_back(c);
                }
                categories->add(cards);
                if (first) claimFocus();
            });
    }

private:
    // The most watched streams, in one language or ("") in any.
    void loadStreams(CardRow* row, Portions<twitch::Stream>& portions, const std::string& language, HeroSource source) {
        portions.start(
            alive, [language](const std::string& after) { return twitch::helix::topStreams(20, "", language, after); },
            [this, row, source](const std::vector<twitch::Stream>& list, const std::string& error, bool first) {
                if (first) {
                    answered();
                    row->clear();
                    if (!error.empty()) return row->setMessage(tr("common/error", error));
                    if (list.empty()) return row->setMessage(tr("common/empty"));
                    heroFrom(list.front(), source);
                }
                std::vector<View*> cards;
                for (auto& s : list) cards.push_back(card(s));
                row->add(cards);
                if (first) claimFocus();
            });
    }

    // One of the four rows has its answer; with the last one the page is there.
    void answered() {
        if (--pending == 0) perf::pageReady();
    }
    void claimFocus() {
        View* now = Application::getCurrentFocus();
        // The focus may also have gone to the page itself (its scrolling frame, while
        // nothing in it could take the focus): move on from there too.
        if (!wantsFocus || !parked || (now != parked && now != scroll)) return;
        // Picked by hand: the layout of the new rows is not known yet, so the
        // page's own choice (by position on screen) would be wrong.
        View* target = hero->getDefaultFocus();
        // The big picture comes first: while the rows that may fill it are on their
        // way, do not settle on a card below it.
        if (!target && pending > 0) return;
        for (CardRow* row : {followed, inLanguage, popular, categories})
            if (!target) target = row->firstCard();
        if (!target) return;
        parked = nullptr;
        Application::giveFocus(target);
    }

    View* parked = nullptr;
    int pending = 0;  // rows still loading (the followed and popular ones fill the hero)

    void showFollowed() {
        if (followedStreams.empty()) return;
        sortStreams(followedStreams, followedSort->value());
        followed->clear();
        std::vector<View*> cards;
        for (auto& s : followedStreams) cards.push_back(card(s));
        followed->add(cards);
    }
    std::vector<twitch::Stream> followedStreams;
    SortButton* followedSort;

    StreamCard* card(const twitch::Stream& s) {
        auto* c = new StreamCard(s);
        c->onOpen = [](const twitch::Stream& st) { nav::playLive(st); };
        return c;
    }

    // The hero shows the most recently watched channel that is live, otherwise the
    // first followed live channel, otherwise the most popular stream (whichever of
    // the three answers arrives first, a better one replaces it).
    void heroFrom(const twitch::Stream& s, HeroSource source) {
        if (source <= heroSource) return;
        heroSource = source;
        hero->show(s);
    }

    Hero* hero;
    HeroSource heroSource = NONE;
    CardRow* followed;
    CardRow* inLanguage;  // streams in the language of the settings
    CardRow* popular;
    CardRow* categories;
    Portions<twitch::Stream> languageStreams, popularStreams;
    Portions<twitch::Game> games;
};

}  // namespace

Page* createHomePage() { return new HomePage(); }

}  // namespace twns
