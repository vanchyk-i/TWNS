#pragma once

#include "twitch/helix.hpp"
#include "ui/fetch.hpp"

#include <chrono>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace twns {

/// A list that Twitch gives in portions, up to its very end. A row or a grid calls more() from its
/// onNearEnd. The owner of the token holds this object too.
template <typename T>
class Portions {
public:
    using Load = std::function<twitch::helix::Found<T>(const std::string& after)>;
    /// What came, without what is there already (the order at Twitch moves between two portions).
    /// `first`: in place of what was shown before; an error comes only with the first.
    using Show = std::function<void(const std::vector<T>& fresh, const std::string& error, bool first)>;

    void start(const AliveToken& token, Load how, Show what) {
        alive = token;
        load = std::move(how);
        show = std::move(what);
        run++;
        seen.clear();
        next.clear();
        started = loading = false;
        ask();
    }
    void more() {
        if (started && !next.empty() && std::chrono::steady_clock::now() >= notBefore) ask();
    }
    /// Forgets the list: answers on their way are not shown.
    void stop() {
        run++;
        next.clear();
        loading = false;
    }

private:
    static const std::string& idOf(const twitch::Stream& s) { return s.userId; }
    static const std::string& idOf(const twitch::Game& g) { return g.id; }
    static const std::string& idOf(const twitch::Channel& c) { return c.id; }
    static const std::string& idOf(const twitch::Video& v) { return v.id; }

    void ask() {
        if (loading) return;
        loading = true;
        using Found = twitch::helix::Found<T>;
        fetch<Found>(
            alive, [how = load, after = next]() { return how(after); },
            [this, asked = run](const Found& portion, const std::string& error) {
                if (asked != run) return;
                loading = false;
                const bool first = !started;
                if (!error.empty()) {
                    // The end stays near, so without a pause every frame would ask again.
                    constexpr std::chrono::seconds PAUSE{10};
                    notBefore = std::chrono::steady_clock::now() + PAUSE;
                    if (first) show({}, error, true);
                    return;
                }
                started = true;
                next = portion.next;
                std::vector<T> fresh;
                for (auto& item : portion.list)
                    if (seen.insert(idOf(item)).second) fresh.push_back(item);
                if (first || !fresh.empty()) show(fresh, "", first);
                else brls::Application::requestFrame();  // nothing new in it: the end is still near
            });
    }

    AliveToken alive;
    Load load;
    Show show;
    int run = 0;
    std::set<std::string> seen;
    std::string next;
    bool started = false, loading = false;
    std::chrono::steady_clock::time_point notBefore;
};

}  // namespace twns
