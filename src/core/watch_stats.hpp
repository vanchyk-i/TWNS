#pragma once

#include <string>

namespace twns::watch_stats {

/// Adds viewing time of a channel (the «Рекомендовано» order is TWNS's own guess:
/// channels watched more and more recently come first). Kept on the console only.
void add(const std::string& login, double seconds);

/// The channel's weight: minutes watched, older viewing counting less (halves in ~2 weeks).
double score(const std::string& login);

}  // namespace twns::watch_stats
