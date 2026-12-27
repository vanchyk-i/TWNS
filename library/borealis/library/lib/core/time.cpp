/*
    Copyright 2021 natinusala

    Licensed under the Apache License, Version 2.0 (the "License");
    you may not use this file except in compliance with the License.
    You may obtain a copy of the License at

        http://www.apache.org/licenses/LICENSE-2.0

    Unless required by applicable law or agreed to in writing, software
    distributed under the License is distributed on an "AS IS" BASIS,
    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
    See the License for the specific language governing permissions and
    limitations under the License.
*/

#include <borealis/core/application.hpp>
#include <borealis/core/time.hpp>

#ifdef __SWITCH__
#include <switch.h>
#else
#include <ctime>
#endif

#include <algorithm>

namespace brls
{

Time getThreadTimeUsec()
{
#ifdef __SWITCH__
    u64 ticks = 0;
    // The first is of system 13.0 and newer, the other of the older ones.
    if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, TickCountInfo_Total))
        && R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCountDeprecated, CUR_THREAD_HANDLE, TickCountInfo_Total)))
        return 0;
    return armTicksToNs(ticks) / 1000;
#elif defined(CLOCK_THREAD_CPUTIME_ID)
    timespec now {};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
    return (Time)now.tv_sec * 1000000 + now.tv_nsec / 1000;
#else
    return 0;
#endif
}

void Ticking::updateTickings()
{
    // Update time
    static Time previousTime = 0;

    Time currentTime = getCPUTimeUsec() / 1000;
    Time delta       = previousTime == 0 ? 0 : currentTime - previousTime;

    previousTime = currentTime;

    // Update every running ticking, kill them and execute cb if they are finished
    // We have to clone the running tickings list to avoid altering it while
    // in the for loop (so if another ticking is started in a callback or during onUpdate())
    std::vector<Ticking*> tickings(Ticking::runningTickings);

    // TWNS: a callback can delete views and with them other tickings of
    // this copy (closing the player); a deleted one must not be called (crashed at pc=0).
    auto alive = [](Ticking* t) {
        return std::find(runningTickings.begin(), runningTickings.end(), t) != runningTickings.end();
    };
    for (Ticking* ticking : tickings)
    {
        if (!alive(ticking))
            continue;
        if (ticking->onlyMovesText)
            Application::requestMarqueeFrame();
        else if (ticking->wantsFrames())
            Application::requestFrame();
        bool run = ticking->onUpdate(delta);

        if (!alive(ticking))
            continue;
        ticking->tickCallback();

        if (!run && alive(ticking))
            ticking->stop(true); // will remove the ticking from Ticking::runningTickings
    }
}

void Ticking::start()
{
    if (this->running)
        return;

    Ticking::runningTickings.push_back(this);

    this->running = true;

    this->onStart();
}

void Ticking::stop()
{
    this->stop(false);
}

void Ticking::stop(bool finished)
{
    if (!this->running)
        return;

    Application::requestFrame();  // the end callback may change the screen

    for (size_t i = 0; i < Ticking::runningTickings.size(); i++)
    {
        if (Ticking::runningTickings[i] == this)
        {
            Ticking::runningTickings.erase(Ticking::runningTickings.begin() + i);
            break;
        }
    }

    this->running = false;

    this->onStop();

    this->endCallback(finished);
}

void Ticking::setEndCallback(TickingEndCallback endCallback)
{
    this->endCallback = endCallback;
}

void Ticking::setTickCallback(TickingTickCallback tickCallback)
{
    this->tickCallback = tickCallback;
}

bool Ticking::isRunning()
{
    return this->running;
}

Ticking::~Ticking()
{
    this->stop();
}

void FiniteTicking::rewind()
{
    this->onRewind();
}

void FiniteTicking::reset()
{
    this->stop();
    this->onReset();
}

} // namespace brls
