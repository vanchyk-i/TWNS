#include "core/watch_stats.hpp"

#include "core/settings.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <vector>

namespace twns::watch_stats {

namespace {
constexpr const char* KEY = "watch_scores";  // {"day": N, "scores": {login: minutes}}
constexpr double DECAY_PER_DAY = 0.95;       // about half after two weeks
constexpr size_t KEEP = 60;

int today() { return (int)(std::time(nullptr) / 86400); }
}  // namespace

void add(const std::string& login, double seconds) {
    if (login.empty() || seconds < 30) return;  // a quick look is not a preference
    auto& s = Settings::instance();
    nlohmann::json j = s.get<nlohmann::json>(KEY, nlohmann::json::object());
    nlohmann::json scores = j.value("scores", nlohmann::json::object());
    int day = j.value("day", today());
    double decay = std::pow(DECAY_PER_DAY, std::max(0, today() - day));
    std::vector<std::pair<std::string, double>> list;
    for (auto it = scores.begin(); it != scores.end(); ++it)
        if (it->is_number()) list.push_back({it.key(), it->get<double>() * decay});
    bool found = false;
    for (auto& e : list)
        if (e.first == login) e.second += seconds / 60, found = true;
    if (!found) list.push_back({login, seconds / 60});
    std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.second > b.second; });
    if (list.size() > KEEP) list.resize(KEEP);
    nlohmann::json out = nlohmann::json::object();
    for (auto& e : list) out[e.first] = std::round(e.second * 100) / 100;
    s.set<nlohmann::json>(KEY, {{"day", today()}, {"scores", out}});
}

double score(const std::string& login) {
    nlohmann::json j = Settings::instance().get<nlohmann::json>(KEY, nlohmann::json::object());
    auto scores = j.value("scores", nlohmann::json::object());
    auto it = scores.find(login);
    if (it == scores.end() || !it->is_number()) return 0;
    return it->get<double>() * std::pow(DECAY_PER_DAY, std::max(0, today() - j.value("day", today())));
}

}  // namespace twns::watch_stats
