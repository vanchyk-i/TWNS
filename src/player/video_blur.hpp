#pragma once

// The blurred video under the chat that lies over it: the part of the screen is
// copied after the video is drawn, shrunk to a quarter, blurred there and drawn back.

namespace twns::video_blur {

struct Area {
    float x, y, width, height;  // pixels of the window, from its top left corner
    float radius[4];            // corners: top left, top right, bottom right, bottom left
    float sigma;                // how wide the blur is, pixels of the window
};

/// Blurs what is on the screen there now. Call after the video and before the interface.
void draw(const Area& area);

/// Frees the textures (the player closed, the blur turned off). draw() makes them again.
void release();

}  // namespace twns::video_blur
