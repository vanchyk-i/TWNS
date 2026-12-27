#include "core/i18n.hpp"
#include "core/performance.hpp"
#include "twitch/helix.hpp"
#include "ui/navigation.hpp"
#include "ui/pages.hpp"
#include "ui/portions.hpp"
#include "ui/theme.hpp"

namespace twns {

using namespace brls;

namespace {

class BrowsePage : public Page {
public:
    BrowsePage() {
        setFreedInParts(true);  // the lists have no end
        heading(tr("nav/browse"));
        auto* tabs = hbox();
        tabs->setMarginTop(10);
        tabs->setMarginBottom(18);
        categoriesTab = new PillButton(tr("browse/categories"), true);
        liveTab = new PillButton(tr("browse/live"));
        liveTab->setMarginLeft(12);
        tabs->addView(categoriesTab);
        tabs->addView(liveTab);
        content->addView(tabs);
        grid = new CardGrid(7);
        content->addView(grid);
        categoriesTab->onClick([this]() { show(false); });
        liveTab->onClick([this]() { show(true); });
    }

    void refresh() override {
        loaded = true;
        show(showingLive);
    }

private:
    void show(bool live) {
        showingLive = live;
        categoriesTab->setPrimary(!live);
        liveTab->setPrimary(live);
        grid->setMessage(tr("common/loading"));
        streams.stop();
        games.stop();
        if (live)
            streams.start(
                alive, [](const std::string& after) { return twitch::helix::topStreams(42, "", "", after); },
                [this](const std::vector<twitch::Stream>& list, const std::string& error, bool first) {
                    if (first) perf::pageReady();
                    if (!error.empty()) return grid->setMessage(tr("common/error", error));
                    if (first) rebuild(3, [this]() { streams.more(); });
                    std::vector<View*> cards;
                    for (auto& s : list) {
                        auto* c = new StreamCard(s);
                        c->onOpen = [](const twitch::Stream& st) { nav::playLive(st); };
                        cards.push_back(c);
                    }
                    grid->add(cards);
                    if (first && list.empty()) grid->setMessage(tr("common/empty"));
                });
        else
            games.start(
                alive, [](const std::string& after) { return twitch::helix::topGames(70, after); },
                [this](const std::vector<twitch::Game>& list, const std::string& error, bool first) {
                    if (first) perf::pageReady();
                    if (!error.empty()) return grid->setMessage(tr("common/error", error));
                    if (first) rebuild(7, [this]() { games.more(); });
                    std::vector<View*> cards;
                    for (auto& g : list) {
                        auto* c = new CategoryCard(g);
                        c->onOpen = [](const twitch::Game& game) { nav::openCategory(game); };
                        cards.push_back(c);
                    }
                    grid->add(cards);
                });
    }

    void rebuild(int columns, std::function<void()> nearEnd) {
        // Replace the grid so the number of columns can change.
        auto* fresh = new CardGrid(columns);
        content->removeView(grid);
        grid = fresh;
        grid->onNearEnd = std::move(nearEnd);
        content->addView(grid);
    }

    PillButton* categoriesTab;
    PillButton* liveTab;
    CardGrid* grid;
    bool showingLive = false;
    Portions<twitch::Stream> streams;
    Portions<twitch::Game> games;
};

}  // namespace

Page* createBrowsePage() { return new BrowsePage(); }

}  // namespace twns
