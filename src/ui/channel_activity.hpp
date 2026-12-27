#pragma once

#include "twitch/types.hpp"
#include "ui/image_loader.hpp"
#include "ui/portions.hpp"

#include <borealis.hpp>

namespace twns {

class ChannelActivity : public brls::Activity {
public:
    explicit ChannelActivity(const std::string& login);
    ~ChannelActivity() override;
    brls::View* createContentView() override;
    void onContentAvailable() override;

private:
    void showTab(int tab);
    void pressFollow();
    void setFollowing(bool on);

    std::string login;
    AliveToken alive = makeAlive();
    twitch::User user;
    bool live = false;
    twitch::Stream stream;

    class Header;
    Header* header = nullptr;
    brls::Box* tabsBox = nullptr;
    std::vector<brls::Box*> tabs;
    brls::Box* body = nullptr;
    brls::ScrollingFrame* scroll = nullptr;
    int currentTab = -1;
    Portions<twitch::Video> videos;
};

class CategoryActivity : public brls::Activity {
public:
    explicit CategoryActivity(const twitch::Game& game);
    ~CategoryActivity() override;
    brls::View* createContentView() override;
    void onContentAvailable() override;

private:
    twitch::Game game;
    AliveToken alive = makeAlive();
    brls::Box* gridHolder = nullptr;
    Portions<twitch::Stream> streams;
};

}  // namespace twns
