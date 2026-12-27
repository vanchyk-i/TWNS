#pragma once

#include <functional>

namespace twns {

/// Runs work on a small background worker pool (network requests, image downloads).
/// Use brls::sync() inside to get back to the UI thread.
void runAsync(std::function<void()> work);

/// Separate pool for images so they never delay API requests.
void runImageAsync(std::function<void()> work);

/// Runs work on the UI thread like brls::sync, but spreads a burst over frames: at most
/// ~4 ms of such work per frame (always at least one item), the rest goes to the next
/// frames. For handing finished pictures to the graphics (texture uploads).
void syncPaced(std::function<void()> work);

void stopWorkers();

}  // namespace twns
