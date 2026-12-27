#pragma once

#include "twitch/auth.hpp"
#include "ui/image_loader.hpp"

#include <borealis.hpp>

namespace twns {

class LoginActivity : public brls::Activity {
public:
    /// twitchApp: the second login, as Twitch's TV app, for channel points and Bits; it closes
    /// itself when done.
    explicit LoginActivity(bool twitchApp = false) : twitchApp(twitchApp) {}
    brls::View* createContentView() override;
    void onContentAvailable() override;
    ~LoginActivity() override;

private:
    void start();
    void poll();
    twitch::Auth& auth();
    bool twitchApp;

    AliveToken alive = makeAlive();
    brls::Label* code = nullptr;
    brls::Label* status = nullptr;
    brls::Label* url = nullptr;
    class QrView* qr = nullptr;
    struct State;
    std::shared_ptr<State> state;
};

}  // namespace twns
