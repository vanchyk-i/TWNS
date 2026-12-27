#include "ui/main_activity.hpp"

#include "core/app_place.hpp"
#include "core/i18n.hpp"
#include "core/performance.hpp"
#include "twitch/auth.hpp"
#include "ui/icons.hpp"
#include "ui/image_loader.hpp"
#include "ui/pages.hpp"
#include "ui/theme.hpp"
#include "ui/tutorial.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>

namespace twns {

using namespace brls;

namespace {

MainActivity* instance = nullptr;

struct NavEntry {
    const char* key;
    const char* icon;
    Page* (*create)();
};

const NavEntry ENTRIES[] = {
    {"nav/home", "home", createHomePage},
    {"nav/following", "heart", createFollowingPage},
    {"nav/browse", "grid", createBrowsePage},
    {"nav/search", "search", createSearchPage},
    {"nav/guide", "gamepad", createGuidePage},
    {"nav/settings", "settings", createSettingsPage},
};
constexpr int GUIDE_INDEX = 4;  // the first at the bottom of the menu
constexpr int SETTINGS_INDEX = 5;
// Position of "Interface" in the settings root (page_settings.cpp).
constexpr int INTERFACE_GROUP = 1;

class NavItem : public Box {
public:
    NavItem(const std::string& text, const std::string& icon) : Box(Axis::ROW) {
        setFocusable(true);
        setAlignItems(AlignItems::CENTER);
        setPadding(14, 18, 14, 18);
        setHighlightCornerRadius(6);
        setHideHighlightBackground(true);
        setLineColor(theme::accentLight());
        auto* img = new Image();
        img->setImageFromRes("icons/" + icon + ".png");
        img->setWidth(24);
        img->setHeight(24);
        img->setMarginRight(14);
        addView(img);
        label = makeLabel(text, 20, theme::muted());
        addView(label);
    }
    void setActive(bool active) {
        setBackgroundColor(active ? theme::selected() : nvgRGBA(0, 0, 0, 0));
        setLineLeft(active ? 4 : 0);
        label->setTextColor(active ? theme::text() : theme::muted());
    }

private:
    Label* label;
};

// Touch-only «Оновити» beside the cross, in the same look; Y does the same.
class RefreshButton : public Box {
public:
    static constexpr float SIZE = 64;
    explicit RefreshButton(std::function<void()> fn) {
        setWidth(SIZE);
        setHeight(SIZE);
        setHighlightCornerRadius(SIZE / 2 + 4);
        addGestureRecognizer(new TapGestureRecognizer(this, [fn]() { fn(); }));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgCircle(vg, x + w / 2, y + h / 2, w / 2);
        nvgFillColor(vg, a(theme::disc()));
        nvgFill(vg);
        icons::reload(vg, x + w / 2, y + h / 2, 11, 3, a(theme::focus()), true);
    }
};

// The menu and the page beside it. Left / right between them goes to what lies at the same
// height, not to what had the focus there the last time.
class MenuAndPage : public Box {
public:
    MenuAndPage() : Box(Axis::ROW) {}

    std::function<void()> beforeFrame;
    void frame(FrameContext* ctx) override {
        if (beforeFrame) beforeFrame();
        Box::frame(ctx);
    }

    View* getNextFocus(FocusDirection direction, View* currentView) override {
        View* from = Application::getCurrentFocus();
        const bool right = direction == FocusDirection::RIGHT;
        auto& parts = getChildren();
        // The page itself, while it loads, is no place to measure from.
        if ((right || direction == FocusDirection::LEFT) && from && parts.size() > 1 && currentView == parts[right ? 0 : 1] &&
            from->getHeight() < parts[1]->getHeight() * 0.9f) {
            Near best;
            look(static_cast<Box*>(parts[right ? 1 : 0]), from->getFrame(), parts[0]->getFrame().getMaxX(), right, best);
            if (best.view) {
                Box* holder = best.view->getParent();
                View* agreed = holder->getParentNavigationDecision(holder, best.view, direction);  // what is cut off slides in
                // A row of cards slides only sideways: the page around it goes up or down.
                for (Box* row = holder; row && row != this; row = row->getParent())
                    if (dynamic_cast<HScrollingFrame*>(row) && row->hasParent())
                        row->getParent()->getParentNavigationDecision(row->getParent(), best.view, direction);
                return agreed ? agreed : best.view;
            }
        }
        return Box::getNextFocus(direction, currentView);
    }

private:
    struct Near {
        View* view = nullptr;
        float cost = 0;
    };

    void look(Box* box, const Rect& from, float menuEnd, bool right, Near& best) {
        for (View* view : box->getChildren()) {
            if (view->getVisibility() != Visibility::VISIBLE) continue;
            const Rect r = view->getFrame();
            const bool onScreen = r.getMidY() > 0 && r.getMidY() < getHeight() && (!right || r.getMinX() > menuEnd - 8);
            // A scrolling area would hand the focus to what had it the last time.
            const bool scrolls = dynamic_cast<ScrollingFrame*>(view) || dynamic_cast<HScrollingFrame*>(view);
            if (view->isFocusable() && !scrolls && onScreen && r.getWidth() > 1 && r.getHeight() > 1) {
                float apart = std::max({from.getMinY() - r.getMaxY(), r.getMinY() - from.getMaxY(), 0.0f});
                float cost = 8 * apart + std::fabs(r.getMidY() - from.getMidY()) + (right ? r.getMinX() - menuEnd : 0);
                if (!best.view || cost < best.cost) best = {view, cost};
            }
            if (auto* inner = dynamic_cast<Box*>(view))
                if (!inner->closesFocus()) look(inner, from, menuEnd, right, best);
        }
    }
};

}  // namespace

static void askToQuit() {
    auto* alert = new Alert(tr("common/exit_confirm", appName()));
    alert->addAction(tr("common/exit"), []() { Application::quit(); });
    alert->open();
}

MainActivity::MainActivity() { instance = this; }

MainActivity* MainActivity::current() { return instance; }

static float menuWidth = 207;

float MainActivity::pageWidth() { return 1280 - menuWidth - 32 - 32; }

// The main text size (20) at the default «100%» setting (real 115%).
constexpr float DEFAULT_MAIN_FONT = 20 * 1.15f;

View* MainActivity::createContentView() {
    // No fill of its own: the screen is cleared with the same colour every frame.
    auto* root = new MenuAndPage();
    root->setWidthPercentage(100);
    root->setHeightPercentage(100);

    // Menu width: 2.5 cm (~207 px) at the default text size, growing and shrinking with
    // the text, but never narrower than the longest item; the gap after its text equals
    // the gap before the icons (sidebar padding 10 + item padding 18).
    constexpr float EDGE = 10 + 18, ICON = 24 + 14;
    float longest = 0;
    {
        NVGcontext* vg = Application::getNVGContext();
        nvgSave(vg);
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, scaledFont(20));
        for (auto& e : ENTRIES) {
            std::string text = tr(e.key);
            longest = std::max(longest, nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, nullptr));
        }
        nvgRestore(vg);
    }
    float sidebarW = std::round(std::max(207.0f * scaledFont(20) / DEFAULT_MAIN_FONT, EDGE + ICON + longest + EDGE));
    menuWidth = sidebarW;
    sidebar = new Box(Axis::COLUMN);
    sidebar->setWidth(sidebarW);
    sidebar->setBackgroundColor(theme::panel());
    sidebar->setPadding(24, 10, 18, 10);
    sidebar->setLineColor(theme::line());
    sidebar->setLineRight(1);

    auto* brand = hbox();
    brand->setJustifyContent(JustifyContent::CENTER);  // the logo in the middle of the menu
    brand->setMarginBottom(24);
    auto* logo = new Image();
    logo->setImageFromRes(std::string("icons/") + place::LOGO + ".png");
    float logoW = std::min(168.0f, sidebarW - 20 - 2 * 18);
    logo->setWidth(logoW);
    logo->setHeight(std::round(logoW * 64 / 168));
    logo->setCornerRadius(10);
    brand->addView(logo);
    sidebar->addView(brand);

    for (int i = 0; i < (int)(sizeof(ENTRIES) / sizeof(ENTRIES[0])); i++) {
        if (i == GUIDE_INDEX) {
            auto* spacer = new Box();
            spacer->setGrow(1);
            sidebar->addView(spacer);
        }
        auto* item = new NavItem(tr(ENTRIES[i].key), ENTRIES[i].icon);
        item->setMarginBottom(4);
        item->registerClickAction([this, i](View*) {
            brls::sync([this, i]() {
                // Pressing "Settings" again returns from a sub-menu to the settings root.
                if (i == SETTINGS_INDEX && i == selected) selected = -1;
                select(i, true);
            });
            return true;
        });
        item->addGestureRecognizer(new TapGestureRecognizer(item));
        navItems.push_back(item);
        sidebar->addView(item);
    }

    auto session = twitch::Auth::instance().session();
    auto* profile = hbox();
    profile->setAlignItems(AlignItems::CENTER);
    profile->setPadding(10, 14, 0, 14);
    auto* avatar = new RemoteImage(30, 30, 15);
    avatar->setPlaceholder(session.displayName);
    avatar->load(session.profileImageUrl);
    avatar->setMarginRight(10);
    profile->addView(avatar);
    auto* name = makeLabel(session.displayName, 16, theme::muted());
    name->setShrink(1);
    profile->addView(name);
    sidebar->addView(profile);
    root->addView(sidebar);

    contentArea = new Box(Axis::COLUMN);
    contentArea->setGrow(1);
    root->addView(contentArea);

    // B inside a page goes back to the menu; on the menu it asks to quit.
    contentArea->registerAction(tr("nav/menu"), BUTTON_B, [this](View*) {
        // On another tab B goes straight to Home (and its menu item).
        if (selected != 0) {
            brls::sync([this]() {
                select(0, false);
                focusSidebar();
            });
            return true;
        }
        if (leavesFromPage()) askToQuit();
        else focusSidebar();
        return true;
    });
    root->beforeFrame = [this]() { nameBack(); };
    sidebar->registerAction(tr("common/exit"), BUTTON_B, [this](View*) {
        // From any other tab B first goes to Home; only on Home it asks to quit.
        if (selected != 0) {
            brls::sync([this]() {
                select(0, false);
                focusSidebar();
            });
            return true;
        }
        askToQuit();
        return true;
    });
    // Top right on every tab: a touch-only cross that quits to the console's Home
    // menu, after the same question as B on the menu.
    quitCross = new CloseCross([]() {
        brls::sync(askToQuit);
    }, true);  // round, like the player's top buttons
    quitCross->setPositionType(PositionType::ABSOLUTE);
    quitCross->setPositionTop(8);
    root->addView(quitCross);
    refreshButton = new RefreshButton([this]() { brls::sync([this]() { refreshCurrent(); }); });
    refreshButton->setPositionType(PositionType::ABSOLUTE);
    refreshButton->setPositionTop(8);
    refreshButton->setPositionRight(8 + RefreshButton::SIZE + 8);
    root->addView(refreshButton);

    root->registerAction(tr("common/refresh"), BUTTON_Y, [this](View*) {
        if (!page || !page->pressedY()) refreshCurrent();
        return true;
    });
    return root;
}

// The menu's dividing line lies in the pixel right after it and goes down to the edge.
HintZone MainActivity::hintZone() { return {menuWidth + 1, 1280, 1}; }

void MainActivity::onContentAvailable() {
    select(0, true);
    brls::sync([]() { TutorialActivity::openOnce(); });
}

void MainActivity::select(int index, bool focusContent) {
    if (index != selected) {
        if (selected >= 0) perf::boostForPage(1500, "page");  // else the start's own boost goes on
        if (index == SETTINGS_INDEX && selected >= 0 && selected != SETTINGS_INDEX) beforeSettings = selected;
        selected = index;
        brls::Logger::info("page: {}", ENTRIES[index].icon);
        for (size_t i = 0; i < navItems.size(); i++) static_cast<NavItem*>(navItems[i])->setActive((int)i == index);
        Application::giveFocus(navItems[index]);
        contentArea->clearViews();
        page = ENTRIES[index].create();
        refreshButton->setVisibility(index != SETTINGS_INDEX && page->reloads() ? Visibility::VISIBLE : Visibility::GONE);
        // Over the plain settings the cross has no disc and ends where the blocks do.
        bool plain = index == SETTINGS_INDEX || index == GUIDE_INDEX;
        quitCross->setRound(!plain);
        quitCross->setPositionRight(plain ? 11 : 8);
        contentArea->addView(page);
        // What B and Y do depends on the page.
        backNamed.reset();
        nameBack();
        sidebar->updateActionHint(BUTTON_B, tr(index == 0 ? "common/exit" : "nav/home"));
        getContentView()->updateActionHint(BUTTON_Y, page->hintY());
        page->wantsFocus = focusContent;
        forgetLivePreviews();
        page->refresh();
        if (plain || !page->reloads()) perf::pageReady();  // nothing to wait for
    }
    if (focusContent) {
        View* focus = page->getDefaultFocus();
        if (focus) Application::giveFocus(focus);
    }
}

// The pointer takes the focus back to the card under it at once, so on Home the way
// to the menu led nowhere. B asks to quit from the page itself then.
bool MainActivity::leavesFromPage() const { return selected == 0 && brls::pointerLeads; }

void MainActivity::nameBack() {
    if (backNamed == leavesFromPage()) return;
    backNamed = leavesFromPage();
    contentArea->updateActionHint(BUTTON_B, tr(*backNamed ? "common/exit" : selected == 0 ? "nav/menu" : "nav/home"));
}

void MainActivity::leaveSettings() { select(beforeSettings, false); }

void MainActivity::focusSidebar() {
    if (selected >= 0) Application::giveFocus(navItems[selected]);
}

void MainActivity::rebuildForFont(size_t focusItem) {
    navItems.clear();
    page = nullptr;
    selected = -1;
    setContentView(createContentView());
    getContentView()->willAppear(true);
    setPendingSettingsGroup(INTERFACE_GROUP, focusItem);
    select(SETTINGS_INDEX, true);
}

void MainActivity::refreshCurrent(bool focusContent) {
    if (!page) return;
    int index = selected;
    selected = -1;
    select(index, focusContent);
}

// Back from the player: the page's channels and streams load again.
void MainActivity::refreshAfterPlayer() {
    if (selected == SETTINGS_INDEX || !page || !page->reloads()) return;
    refreshCurrent(true);
}

}  // namespace twns
