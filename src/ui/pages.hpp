#pragma once

#include "ui/widgets.hpp"

#include <borealis.hpp>

namespace twns {

/// A page shown to the right of the sidebar.
class Page : public brls::Box {
public:
    Page();
    ~Page() override;
    /// Called the first time the page is shown and when the user asks to refresh.
    virtual void refresh() {}
    /// False: nothing to load again (no «refresh» button, and the player leaves it as it was).
    virtual bool reloads() const { return true; }
    /// Y on the page or in the menu beside it; false: it refreshes the page.
    virtual bool pressedY() { return false; }
    /// What the strip of button hints says about Y ("": nothing).
    virtual std::string hintY() const { return reloads() ? brls::getStr("twns/common/refresh") : ""; }
    bool loaded = false;
    /// The page was opened to be used (focus goes into it once something is loaded).
    bool wantsFocus = false;

protected:
    AliveToken alive = makeAlive();
    brls::ScrollingFrame* scroll;
    brls::Box* content;
    brls::Label* heading(const std::string& text);
};

Page* createHomePage();
Page* createFollowingPage();
Page* createBrowsePage();
Page* createSearchPage();
Page* createGuidePage();
Page* createSettingsPage();
/// The next settings page opens this root group (index) right away (used after a rebuild).
void setPendingSettingsGroup(int index, size_t focusItem = 0);

}  // namespace twns
