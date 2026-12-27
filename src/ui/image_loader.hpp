#pragma once

#include <borealis.hpp>

#include <memory>
#include <string>
#include <utility>

namespace twns {

/// Lifetime token: views own one and loaders check it before touching the view.
using AliveToken = std::shared_ptr<bool>;
inline AliveToken makeAlive() { return std::make_shared<bool>(true); }

/// Downloads an image in the background and shows it in the view (if it still exists).
/// `shownWidth`: the width it takes on the screen; a much bigger picture is made smaller
/// before it goes to the graphics (0: as it is).
void loadImage(brls::Image* image, const std::string& url, const AliveToken& alive, float shownWidth = 0);

/// The previews of live streams are downloaded again from here on. Called before a page
/// loads its streams.
void forgetLivePreviews();
/// How many of them are kept in memory now, and their bytes (they never go to the card).
std::pair<int, size_t> livePreviews();

}  // namespace twns
