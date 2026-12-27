#include <borealis/core/gpu_timer.hpp>

#include <mutex>

#ifdef BOREALIS_USE_OPENGL
#include <glad/glad.h>
#endif

namespace brls
{

namespace
{
    constexpr int SLOTS  = 4;  // frames in flight
    constexpr int PIECES = 6;  // pieces per frame (ui, video, ui, ...)

    struct Slot
    {
        unsigned queries[PIECES] = {};
        int parts[PIECES]        = {};
        int count                = 0;
        int kind                 = 0;
        bool pending             = false;
    };

    Slot slots[SLOTS];
    int current   = 0;   // the slot of the frame being drawn
    int open      = -1;  // the part being timed, -1 none
    int state     = 0;   // 0 not tried, 1 working, -1 not available
    std::mutex totalsMutex;
    GpuTimer::Totals totals;
    constexpr int KINDS = 3;
    float recent[KINDS]      = { -1, -1, -1 };
    uint32_t kindCount[KINDS] = { 0, 0, 0 };
    int frameKind            = 0;

#ifdef BOREALIS_USE_OPENGL
    bool ready()
    {
        if (state == 0)
        {
            state = (glGenQueries && glBeginQuery && glEndQuery && glGetQueryObjectiv && glGetQueryObjectui64v) ? 1 : -1;
            if (state == 1)
            {
                for (auto& s : slots)
                    glGenQueries(PIECES, s.queries);
                if (glGetError() != GL_NO_ERROR)
                    state = -1;
            }
        }
        return state == 1;
    }

    // Reads a finished frame, without waiting. false: not ready yet.
    bool harvest(Slot& s)
    {
        if (!s.pending)
            return true;
        GLint done = 0;
        glGetQueryObjectiv(s.queries[s.count - 1], GL_QUERY_RESULT_AVAILABLE, &done);
        if (!done)
            return false;
        uint64_t us[GpuTimer::PARTS] = { 0, 0 };
        bool seen[GpuTimer::PARTS]   = { false, false };
        for (int i = 0; i < s.count; i++)
        {
            GLuint64 ns = 0;
            glGetQueryObjectui64v(s.queries[i], GL_QUERY_RESULT, &ns);
            if (ns > 1000000000ull)
                ns = 0;  // nonsense (seen in the first frames on a computer)
            us[s.parts[i]] += ns / 1000;
            seen[s.parts[i]] = true;
        }
        s.pending = false;
        {
            float ms = us[GpuTimer::UI] / 1000.0f;
            float& r = recent[s.kind];
            r        = r < 0 ? ms : r * 0.9f + ms * 0.1f;
            kindCount[s.kind]++;
        }
        std::lock_guard<std::mutex> lock(totalsMutex);
        totals.allFrames++;
        totals.kinds[s.kind]++;
        for (int p = 0; p < GpuTimer::PARTS; p++)
        {
            totals.us[p] += us[p];
            if (seen[p])
                totals.frames[p]++;
        }
        return true;
    }
#endif
} // namespace

void GpuTimer::mark(Part part)
{
#ifdef BOREALIS_USE_OPENGL
    if (!ready() || open == part)
        return;
    Slot& s = slots[current];
    if (open >= 0)
        glEndQuery(GL_TIME_ELAPSED);
    open = -1;
    if (s.count >= PIECES)
        return;
    glBeginQuery(GL_TIME_ELAPSED, s.queries[s.count]);
    s.parts[s.count++] = part;
    open               = part;
#else
    (void)part;
#endif
}

void GpuTimer::endFrame()
{
#ifdef BOREALIS_USE_OPENGL
    if (state != 1)
        return;
    if (open >= 0)
        glEndQuery(GL_TIME_ELAPSED);
    open = -1;
    if (slots[current].count > 0)
    {
        slots[current].pending = true;
        slots[current].kind    = frameKind;
    }
    frameKind = 0;
    // Earlier frames whose answers are in by now.
    for (int i = 1; i < SLOTS; i++)
        harvest(slots[(current + i) % SLOTS]);
    current = (current + 1) % SLOTS;
    if (!harvest(slots[current]))
        slots[current].pending = false;  // still not in after a whole ring: dropped, reused
    slots[current].count = 0;
#endif
}

GpuTimer::Totals GpuTimer::take()
{
    std::lock_guard<std::mutex> lock(totalsMutex);
    Totals t = totals;
    totals   = Totals();
    return t;
}

bool GpuTimer::available()
{
    return state == 1;
}

void GpuTimer::setFrameKind(int kind)
{
    frameKind = kind;
}

float GpuTimer::recentUiMs(int kind)
{
    return recent[kind];
}

uint32_t GpuTimer::measured(int kind)
{
    return kindCount[kind];
}

} // namespace brls
