#pragma once

#include <borealis/core/event.hpp>

namespace twns::dock {

/// Every main loop iteration, and once before the first screen: tells Settings whether the
/// console is in the dock and whether the sound goes to headphones, and
/// fires changed() when one of them changed.
void update();

/// The console was put into the dock or taken out, headphones came or went: the per-mode settings have other values
/// now. On the UI thread.
brls::Event<>& changed();

}  // namespace twns::dock
