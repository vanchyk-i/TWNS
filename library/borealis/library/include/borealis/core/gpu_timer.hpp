#pragma once

#include <cstdint>

namespace brls
{

/// TWNS: how long the graphics chip worked on each part of a frame.
/// Each frame is cut into pieces (video, interface); every piece gets a GL timer query.
/// The answers are read a few frames later, when they are ready, so the drawing never
/// waits for the graphics chip.
class GpuTimer
{
  public:
    enum Part
    {
        UI    = 0,
        VIDEO = 1,
        PARTS = 2,
    };

    /// From here on the graphics chip works on this part (ends the piece before it).
    static void mark(Part part);
    /// The frame is over (ends the last piece).
    static void endFrame();

    /// Sums since the last take: µs per part and frames in which that part was drawn.
    struct Totals
    {
        uint64_t us[PARTS]     = { 0, 0 };
        uint32_t frames[PARTS] = { 0, 0 };
        uint32_t allFrames     = 0;
        uint32_t kinds[3]      = { 0, 0, 0 };  // frames per kind (see setFrameKind())
    };
    static Totals take();
    /// false where the graphics driver gives no timer queries.
    static bool available();

    /// What kind of frame this is (Application's kept interface picture):
    /// 0 drawn in full, 1 the picture drawn again, 2 taken from the picture.
    static void setFrameKind(int kind);
    /// Interface time of recent frames of that kind, ms (moving average); -1: none yet.
    /// Main thread.
    static float recentUiMs(int kind);
    /// Frames of that kind measured so far.
    static uint32_t measured(int kind);
};

} // namespace brls
