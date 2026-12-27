#pragma once

#include "twitch/types.hpp"

#include <string>

namespace twns::nav {

void openChannel(const std::string& login);
void openCategory(const twitch::Game& game);
void playLive(const twitch::Stream& stream);
void playVideo(const twitch::Video& video);
/// The recording of a stream that is still running, from its beginning.
void playRecording(const twitch::Stream& stream, const twitch::Video& video);
void openLogin();
void openMain();
/// The sign-in or the main screen, whichever this console needs, and the check for a new version.
void openFirst();

}  // namespace twns::nav
