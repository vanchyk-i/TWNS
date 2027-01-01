/*
    Copyright 2019-2020 natinusala
    Copyright 2019 p-sam
    Copyright 2020 WerWolv
    Copyright 2021 XITRIX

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

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <yoga/YGNode.h>
#include <yoga/event/event.h>

#include <algorithm>
#include <limits>
#include <borealis/core/application.hpp>
#include <borealis/core/gpu_timer.hpp>

#ifdef BOREALIS_USE_OPENGL
#include <glad/glad.h>
#include <nanovg_gl_utils.h>
#endif
#include <borealis/core/font.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/thread.hpp>
#include <borealis/core/time.hpp>
#include <borealis/core/util.hpp>
#include <borealis/views/bottom_bar.hpp>
#include <borealis/views/button.hpp>
#include <borealis/views/cells/cell_bool.hpp>
#include <borealis/views/cells/cell_input.hpp>
#include <borealis/views/cells/cell_radio.hpp>
#include <borealis/views/cells/cell_selector.hpp>
#include <borealis/views/cells/cell_slider.hpp>
#include <borealis/views/h_scrolling_frame.hpp>
#include <borealis/views/header.hpp>
#include <borealis/views/hint.hpp>
#include <borealis/views/image.hpp>
#include <borealis/views/progress_spinner.hpp>
#include <borealis/views/rectangle.hpp>
#include <borealis/views/recycler.hpp>
#include <borealis/views/sidebar.hpp>
#include <borealis/views/slider.hpp>
#include <borealis/views/tab_frame.hpp>
#include <borealis/views/widgets/account.hpp>
#include <borealis/views/widgets/battery.hpp>
#include <borealis/views/widgets/wireless.hpp>
#include <borealis/views/debug_layer.hpp>
#include <stdexcept>
#include <string>

#ifndef YG_ENABLE_EVENTS
#error Please enable Yoga events with the YG_ENABLE_EVENTS define
#endif

#include <chrono>
#include <set>
#include <thread>
#include <typeinfo>

#define BUTTOM_REPEAT_TRIGGER 250000 // 250ms
#define BUTTON_REPEAT_DELAY   100000 // 100 ms

namespace brls
{

bool Application::init()
{
    Application::inited        = false;
    Application::quitRequested = false;

    if (Application::ORIGINAL_WINDOW_WIDTH == 0)
        Application::ORIGINAL_WINDOW_WIDTH = 1280;
    if (Application::ORIGINAL_WINDOW_HEIGHT == 0)
        Application::ORIGINAL_WINDOW_HEIGHT = 720;

    // Init platform
    Application::platform = Platform::createPlatform();
    Application::notificationManager = new NotificationManager();

    if (!Application::platform)
    {
        fatal("Did not find a valid platform");
        return false;
    }

    Logger::info("Using platform {}", platform->getName());

    // Init i18n
    loadTranslations();

    Threading::start();

    Application::inited = true;

    return true;
}

void Application::createWindow(std::string windowTitle)
{
    if (!Application::inited)
    {
        fatal("Please call brls::Application::init() before calling brls::Application::createWindow().");
        return;
    }

    if (VideoContext::sizeW == 0 || VideoContext::sizeH == 0)
    {
        // Create a window with a default size and position
        Application::getPlatform()->createWindow(windowTitle, ORIGINAL_WINDOW_WIDTH, ORIGINAL_WINDOW_HEIGHT);
    }
    else
    {
        // Creates a window based on the window position and size data from the last non-full-screen mode
        Application::getPlatform()->createWindow(windowTitle, VideoContext::sizeW, VideoContext::sizeH,
            VideoContext::posX, VideoContext::posY);
    }

    // Load most commonly used sounds
    AudioPlayer* audioPlayer = Application::getAudioPlayer();
    for (enum Sound sound : {
             SOUND_FOCUS_CHANGE,
             SOUND_FOCUS_ERROR,
             SOUND_CLICK,
         })
        audioPlayer->load(sound);

    // Init rng
    std::srand(std::time(nullptr));

    // Init static variables
    Application::currentFocus = nullptr;
    Application::title        = windowTitle;

    // Init yoga
    YGConfig* defaultConfig       = YGConfigGetDefault();
    defaultConfig->setUseWebDefaults(true);
    using namespace facebook;

    facebook::yoga::Event::subscribe([](const YGNode& node, facebook::yoga::Event::Type eventType, facebook::yoga::Event::Data eventData)
        {
        View* view = (View*)node.getContext();

        if (!view)
            return;

        if (eventType == facebook::yoga::Event::NodeLayout)
            view->onLayout(); });

    // Load fonts and setup fallbacks
    Application::platform->getFontLoader()->loadFonts();

    // Register built-in XML views
    Application::registerBuiltInXMLViews();

    Application::getWindowCreationDoneEvent()->fire();
}

bool Application::mainLoop()
{
    return Application::platform->runLoop(internalMainLoop);
}

void Application::requestFrame()
{
    frameRequested = true;
}

void Application::requestVideoFrame()
{
    videoFrameRequested = true;
}

void Application::requestMarqueeFrame()
{
    marqueeFrameRequested = true;
}

void Application::addLayerUnderlay(std::function<void()> draw)
{
    layerUnderlays.push_back(std::move(draw));
}

void Application::addLayerOverlay(NVGcontext* vg, std::function<void(NVGcontext*)> draw)
{
    float xform[6], scissor[6], extent[2];
    nvgCurrentTransform(vg, xform);
    nvgCurrentScissor(vg, scissor, extent);
    layerOverlays.push_back([=](NVGcontext* vg)
        {
        nvgResetTransform(vg);
        nvgSetScissorState(vg, scissor, extent);
        nvgTransform(vg, xform[0], xform[1], xform[2], xform[3], xform[4], xform[5]);
        draw(vg); });
}

void Application::requestMovedFrameAt(Time usec)
{
    if (movedDeadline == 0 || usec < movedDeadline)
        movedDeadline = usec;
}

void Application::requestFrameAt(Time usec)
{
    if (frameDeadline == 0 || usec < frameDeadline)
        frameDeadline = usec;
}

// TWNS: one turn of the main loop took long enough to be seen or felt under a
// moving pointer. The log tells which part did, at most once a second (the longest always).
using LoopPhases = std::vector<std::pair<const char*, Time>>;

static void tellHiccup(const LoopPhases& phases, Time drawing)
{
    static Time toldAt = 0;
    Time whole         = 0;
    for (auto& phase : phases)
        whole += phase.second;
    const Time now = getCPUTimeUsec();
    if (whole <= Application::HICCUP_US || (whole <= Application::SLOW_FRAME_US && now - toldAt < 1000000))
        return;
    toldAt = now;
    std::string parts;
    for (auto& [name, took] : phases)
        if (took >= 1000)
            parts += fmt::format("{}{} {}", parts.empty() ? "" : ", ", name, took / 1000);
    if (drawing >= 1000)
    {
        const FrameParts& p = Application::frameParts;
        parts += fmt::format(" (of drawing: begin {}, views {}, video {}, sending {}, display {})", p.begin / 1000, (p.views - p.video) / 1000,
            p.video / 1000, p.flush / 1000, p.swap / 1000);
    }
    Logger::info("ui: one turn took {} ms: {}", whole / 1000, parts);
}

bool Application::internalMainLoop()
{
    Application::updateFPS();
    Application::frameStartTime = getCPUTimeUsec();
    Application::setActiveEvent(false);

    // Main loop callback
    LoopPhases phases;
    phases.reserve(7);
    auto phaseOver = [&phases, last = Application::frameStartTime](const char* name) mutable
    {
        const Time now = getCPUTimeUsec();
        phases.push_back({ name, now - last });
        last = now;
    };
    loopPhase = "platform";
    if (!Application::platform->mainLoopIteration() || Application::quitRequested)
    {
        Application::getWindowShouldCloseEvent()->fire();
        Application::exit();
        return false;
    }

    phaseOver("platform");

    // Mouse and touch
    loopPhase = "input";
    if (Application::blockInputsTokens == 0)
    {
        Application::processInput();
    }
    else
    {
        Logger::verbose("input blocked (tokens={})", Application::blockInputsTokens);
        if (!muteSounds)
            Application::getAudioPlayer()->play(Sound::SOUND_CLICK_ERROR);
    }

    phaseOver("input");

    // Animations
#ifndef SIMPLE_HIGHLIGHT
    updateHighlightAnimation();
    Application::requestFrame();  // the highlight shimmers all the time
#endif
    loopPhase = "animations";
    Ticking::updateTickings();
    phaseOver("animations");

    // Render, only when something may have changed (see requestFrame())
    constexpr Time IDLE_FRAME_US = 1000000;
    Time now = getCPUTimeUsec();
    bool changed = frameRequested || now - lastFrameTime >= IDLE_FRAME_US || (frameDeadline && now >= frameDeadline);
    bool moved   = videoFrameRequested.exchange(false) || marqueeFrameRequested || (movedDeadline && now >= movedDeadline);
    drewLastLoop = changed || moved;
    Time drawing = 0;
    if (drewLastLoop)
    {
        frameRequested        = false;
        marqueeFrameRequested = false;
        if (movedDeadline && now >= movedDeadline)
            movedDeadline = 0;
        if (changed)
        {
            frameDeadline = 0;
            lastFrameTime = now;
        }
        loopPhase    = "drawing";
        frameParts   = FrameParts();
        Time started = getCPUTimeUsec();
        Application::frame(changed);
        Time took = getCPUTimeUsec() - started;
        drawing   = took;
        if (took > SLOW_FRAME_US)
            Logger::warning("ui: a frame took {} ms: begin {}, views {} (video {}), sending {}, display {}{}", took / 1000,
                frameParts.begin / 1000, (frameParts.views - frameParts.video) / 1000, frameParts.video / 1000,
                frameParts.flush / 1000, frameParts.swap / 1000, slowFrameNote ? "; " + slowFrameNote() : "");
    }

    phaseOver("drawing");

    // Run sync functions
    loopPhase = "sync tasks";
    Threading::performSyncTasks();
    phaseOver("sync tasks");

    // Trigger RunLoop subscribers
    loopPhase = "run loop event";
    runLoopEvent.fire();
    phaseOver("run loop event");
    loopPhase = "deleting views";

    // Free views deletion pool.
    // A view deletion might inserts other views to deletionPool
    std::deque<View*> undeletedViews;
    // TWNS: closing the player stops the screen here for up to a second. The log
    // tells which view took it and whether the thread worked or waited.
    constexpr Time SLOW_DELETION_US = 50000;
    // What is inside a screen freed in parts takes this much of a turn.
    constexpr Time ORPHANS_BUDGET_US = 2000;
    for (auto view : Application::deletionPool)
    {
        if (!view->isPtrLocked())
        {
            const std::type_info& kind = typeid(*view);
            const size_t before        = View::deletedViews;
            const Time began = getCPUTimeUsec(), worked = getThreadTimeUsec();
            if (view->isFreedInParts())
            {
                letGo(view);
                forgetLayer();
                takingOrphans = true;
                delete view;
                takingOrphans = false;
                orphansFrom   = getCPUTimeUsec() + ORPHANS_WAIT_US;
            }
            else
            {
                delete view;
            }
            const Time took = getCPUTimeUsec() - began;
            if (took >= SLOW_DELETION_US)
                Logger::info("ui: deleting {} took {} ms, {} ms of them work; {} views", kind.name(), took / 1000,
                    (getThreadTimeUsec() - worked) / 1000, View::deletedViews - before);
        }
        else
        {
            undeletedViews.push_back(view);
            brls::Logger::verbose("Application: will delete view: {}", view->describe());
        }
    }
    Application::deletionPool = undeletedViews;
    deleteOrphans(ORPHANS_BUDGET_US);

    phaseOver("deleting views");
    tellHiccup(phases, drawing);

    // Without a frame nothing waits for the display: keep polling input at ~60 Hz.
    if (!drewLastLoop)
    {
        Time spent = getCPUTimeUsec() - frameStartTime;
        if (spent < 16000)
            std::this_thread::sleep_for(std::chrono::microseconds(16000 - spent));
    }
    else if (Application::limitedFrameTime > 0)
    {
        Time deltaTime = getCPUTimeUsec() - frameStartTime;
        Time interval  = Application::limitedFrameTime - deltaTime;
        if (interval > 0)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(interval));
        }
    }

    return true;
}

void Application::updateFPS()
{
    static Time start = getCPUTimeUsec();
    static size_t index = 0;

    index++;
    // update FPS every second
    if (Application::frameStartTime - start > 1000000) {
        Application::globalFPS = index;
        start = Application::frameStartTime;
        index = 0;
    }
}

const ControllerState& Application::getControllerState()
{
    return controllerState;
}

void Application::processInput()
{
    static ControllerState oldControllerState = {};

    // Input
    std::vector<RawTouchState> rawTouch;
    RawMouseState rawMouse;

    InputManager* inputManager = Application::platform->getInputManager();
    inputManager->runloopStart();
    inputManager->updateTouchStates(&rawTouch);
    inputManager->updateMouseStates(&rawMouse);
    inputManager->updateUnifiedControllerState(&controllerState);

    if (isSwapInputKeys())
    {
        bool swapKeys[ControllerButton::_BUTTON_MAX];
        for (int i = 0; i < ControllerButton::_BUTTON_MAX; i++)
            swapKeys[i] = controllerState.buttons[InputManager::mapControllerState((ControllerButton)i)];

        for (int i = 0; i < ControllerButton::_BUTTON_MAX; i++)
            controllerState.buttons[i] = swapKeys[i];
    }

    if (handInput)
        handInput(&controllerState, &rawTouch);

    // TWNS: buttons already held on the first frame (the A that launched the app from
    // the HOME menu) are not a new press; otherwise it opened the first stream.
    static bool firstFrame = true;
    if (firstFrame)
    {
        firstFrame        = false;
        oldControllerState = controllerState;
    }

    constexpr float FINGER_MOVED = 2; // px
    userMoves = false;
    std::vector<TouchState> touchState;
    for (auto& i : rawTouch)
    {
        auto old = std::find_if(std::begin(currentTouchState), std::end(currentTouchState), [rawTouch, &i](TouchState touch)
            { return touch.fingerId == i.fingerId; });

        if (old != std::end(currentTouchState))
        {
            userMoves |= std::fabs(i.position.x - old->position.x) + std::fabs(i.position.y - old->position.y) > FINGER_MOVED;
            touchState.push_back(InputManager::computeTouchState(i, *old));
        }
        else
        {
            TouchState state;
            state.fingerId = i.fingerId;
            touchState.push_back(InputManager::computeTouchState(i, state));
        }
    }

    for (auto& i : currentTouchState)
    {
        if (i.phase == TouchPhase::NONE)
            continue;

        auto old = std::find_if(std::begin(rawTouch), std::end(rawTouch), [&i](RawTouchState touch)
            { return touch.fingerId == i.fingerId; });

        if (old == std::end(rawTouch))
        {
            touchState.push_back(InputManager::computeTouchState(RawTouchState(), i));
        }
    }

    for (auto& i : touchState)
    {
        if (i.phase == TouchPhase::NONE)
        {
            // Other fingers still need handling this frame (fast two-finger typing).
            i.view = nullptr;
            continue;
        }
        if (i.phase == TouchPhase::START)
            i.dropped = false;
        if (i.dropped) // TWNS: dropTouches()
            continue;
        // TWNS: the screen this touch began on is covered by another one (a second finger opened it,
        // or this one by holding). The touch ends there undone: lifted, it would press what nobody sees.
        if (i.view && i.phase != TouchPhase::START && isCovered(i.view))
        {
            View* view = i.view;
            view->interruptGestures(false);
            TouchState end = i;
            end.phase      = TouchPhase::END;
            view->gestureRecognizerRequest(end, MouseState(), view);
            i.view    = nullptr;
            i.dropped = true;
            continue;
        }
        if (!i.view || i.phase == TouchPhase::START)
        {
            Point position = i.position;
            if (i.fingerId != HAND_FINGER)
                Application::setInputType(InputType::TOUCH);
            Application::setDrawCoursor(false);

            // Search for first responder, which will be the root of recognition tree
            if (!Application::activitiesStack.empty())
                i.view = Application::activitiesStack[Application::activitiesStack.size() - 1]
                             ->getContentView()
                             ->hitTest(position);
        }

        if (i.phase == TouchPhase::END)
            lastPress = fmt::format("{} of {}", i.fingerId == HAND_FINGER ? "the pointer" : fmt::format("finger {}", i.fingerId), touchState.size());

        if (i.view && i.phase != TouchPhase::NONE)
        {
            Sound sound = i.view->gestureRecognizerRequest(i, MouseState(), i.view);
            float pitch = 1;
            if (sound == SOUND_TOUCH)
            {
                // Play touch sound with random pitch
                pitch = (rand() % 10) / 10.0f + 1.0f;
            }
            Application::getAudioPlayer()->play(sound, pitch);
        }
    }
    currentTouchState = touchState;

    MouseState mouseState = InputManager::computeMouseState(rawMouse, currentMouseState);

    if (mouseState.offset.x != 0 || mouseState.offset.y != 0 || mouseState.scroll.x != 0 || mouseState.scroll.y != 0 || mouseState.leftButton != TouchPhase::NONE || mouseState.middleButton != TouchPhase::NONE || mouseState.rightButton != TouchPhase::NONE)
    {
        Application::setInputType(InputType::TOUCH);
        Application::setDrawCoursor(true);
    }

    if (mouseState.scroll.x == 0 && mouseState.scroll.y == 0 && mouseState.leftButton == TouchPhase::NONE && mouseState.middleButton == TouchPhase::NONE && mouseState.rightButton == TouchPhase::NONE)
        mouseState.view = nullptr;
    else if (mouseState.view == nullptr)
    {
        Point position = mouseState.position;

        // Search for first responder, which will be the root of recognition tree
        if (!Application::activitiesStack.empty())
            mouseState.view = Application::activitiesStack[Application::activitiesStack.size() - 1]
                                  ->getContentView()
                                  ->hitTest(position);
    }
    currentMouseState = mouseState;

    if (mouseState.view)
    {
        Sound sound = mouseState.view->gestureRecognizerRequest(TouchState(), mouseState, mouseState.view);
        float pitch = 1;
        if (sound == SOUND_TOUCH)
        {
            // Play touch sound with random pitch
            pitch = (rand() % 10) / 10.0f + 1.0f;
        }
        Application::getAudioPlayer()->play(sound, pitch);
    }

    // Trigger controller events
    bool repeating                  = false;
    Time cpuTime = getCPUTimeUsec();

    for (int i = 0; i < _BUTTON_MAX; i++)
    {
        if (controllerState.buttons[i])
        {
            repeating = controllerState.repeatingButtonStop[i] > 0 && cpuTime > controllerState.repeatingButtonStop[i];

            if (repeating)
                controllerState.repeatingButtonStop[i] = cpuTime + BUTTON_REPEAT_DELAY;

            if (!oldControllerState.buttons[i])
                controllerState.repeatingButtonStop[i] = cpuTime + BUTTOM_REPEAT_TRIGGER;

            if (!oldControllerState.buttons[i])
                lastPress = fmt::format("button {}", i);

            if (!oldControllerState.buttons[i] || repeating)
                Application::onControllerButtonPressed((enum ControllerButton)i, repeating);
        } else {
            controllerState.repeatingButtonStop[i] = 0;
        }
    }

    // Anything held or touched may change the screen (scrolling, held buttons).
    bool active = !touchState.empty() || mouseState.offset.x != 0 || mouseState.offset.y != 0 || mouseState.scroll.x != 0 || mouseState.scroll.y != 0;
    for (int i = 0; i < _BUTTON_MAX && !active; i++)
        active = controllerState.buttons[i] || oldControllerState.buttons[i];
    for (int i = 0; i < _AXES_MAX && !active; i++)
        active = std::fabs(controllerState.axes[i]) > 0.2f;
    for (int i = 0; i < _AXES_MAX && !userMoves; i++)
        userMoves = std::fabs(controllerState.axes[i]) > 0.2f;
    for (int i : { BUTTON_NAV_UP, BUTTON_NAV_DOWN, BUTTON_NAV_LEFT, BUTTON_NAV_RIGHT })
        userMoves |= controllerState.buttons[i];
    userMoves |= mouseState.scroll.x != 0 || mouseState.scroll.y != 0;
    if (active)
        Application::requestFrame();

    oldControllerState = controllerState;

    // Trigger keyboard events
    const bool ctrlPressed  = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_CONTROL) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_CONTROL);
    const bool altPressed   = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_ALT) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_ALT);
    const bool shiftPressed = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_SHIFT) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_SHIFT);
    const bool metaPressed  = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_SUPER) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_SUPER);
    for (size_t i = 0; i < watchedKeys.size(); i++)
    {
        auto& watchedKey    = watchedKeys[i];
        auto& oldWatchedKey = oldWatchedKeys[i];

        const BrlsKeyboardScancode scancode = watchedKey.getScancode();
        if (scancode == BRLS_KBD_KEY_UNKNOWN)
        {
            continue;
        }

        watchedKey.pressed = inputManager->getKeyboardKeyState(scancode);
        if (static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_SHIFT) != shiftPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_CTRL) != ctrlPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_ALT) != altPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_META) != metaPressed)
        {
            // If the key is pressed but the modifiers are not, unpressed it
            watchedKey.pressed = false;
        }

        if (watchedKey.pressed)
        {
            repeating = watchedKey.repeatingStop > 0 && cpuTime > watchedKey.repeatingStop;

            if (repeating)
                watchedKey.repeatingStop = cpuTime + BUTTON_REPEAT_DELAY;

            if (!oldWatchedKey.pressed)
                watchedKey.repeatingStop = cpuTime + BUTTOM_REPEAT_TRIGGER;

            if (!oldWatchedKey.pressed || repeating)
                onKeyboardPressed(watchedKey.key, repeating);
        }
        else
        {
            watchedKey.repeatingStop = 0;
        }

        oldWatchedKeys[i] = watchedKeys[i];
    }
}

void Application::addToWatchedKeys(const BrlsKeyCombination key)
{
    if (key.code == BRLS_KBD_KEY_UNKNOWN)
        return;
    if (watchedKeysMap.count(key) == 0 || watchedKeysMap[key] <= 0)
    {
        watchedKeysMap[key] = 0;
        watchedKeys.emplace_back(key);
        oldWatchedKeys.emplace_back(key);
    }
    watchedKeysMap[key] = watchedKeysMap[key] + 1;
}

void Application::removeWatchedKeys(const BrlsKeyCombination key)
{
    if (key.code == BRLS_KBD_KEY_UNKNOWN)
        return;
    if (watchedKeysMap.count(key) == 0 || watchedKeysMap[key] <= 0)
    {
        // Key is not watched, nothing to do
        return;
    }
    watchedKeysMap[key] = watchedKeysMap[key] - 1;
    if (watchedKeysMap[key] > 0)
    {
        // Key is still watched, nothing to do
        return;
    }

    // Key is not watched anymore, remove it from the lists
    for (auto it = watchedKeys.begin(); it != watchedKeys.end(); ++it)
    {
        if (it->key == key)
        {
            watchedKeys.erase(it);
            break;
        }
    }
    for (auto it = oldWatchedKeys.begin(); it != oldWatchedKeys.end(); ++it)
    {
        if (it->key == key)
        {
            oldWatchedKeys.erase(it);
            break;
        }
    }
}

Platform* Application::getPlatform()
{
    return Application::platform;
}

AudioPlayer* Application::getAudioPlayer()
{
    return Application::platform->getAudioPlayer();
}

void Application::quit()
{
    Application::quitRequested = true;
}

// TWNS: the views of `box` that can take the focus, with the nearest one in the
// asked direction kept in `best`. Hidden parts and the 1 px focus holders don't count.
static void nearestFocus(Box* box, View* from, FocusDirection direction, View*& best, float& bestCost)
{
    const Rect a = from->getFrame();
    for (View* view : box->getChildren())
    {
        if (view->getVisibility() != Visibility::VISIBLE)
            continue;
        const Rect b = view->getFrame();
        if (view != from && view->isFocusable() && b.getWidth() > 1 && b.getHeight() > 1)
        {
            bool across = direction == FocusDirection::LEFT || direction == FocusDirection::RIGHT;
            bool back   = direction == FocusDirection::LEFT || direction == FocusDirection::UP;
            float ahead = across ? b.getMidX() - a.getMidX() : b.getMidY() - a.getMidY();
            float gap   = across ? (back ? a.getMinX() - b.getMaxX() : b.getMinX() - a.getMaxX())
                                 : (back ? a.getMinY() - b.getMaxY() : b.getMinY() - a.getMaxY());
            float side  = across ? std::max(a.getMinY() - b.getMaxY(), b.getMinY() - a.getMaxY())
                                 : std::max(a.getMinX() - b.getMaxX(), b.getMinX() - a.getMaxX());
            float off   = across ? std::fabs(b.getMidY() - a.getMidY()) : std::fabs(b.getMidX() - a.getMidX());
            // Left / right stays on the line; what overlaps by more than a few pixels isn't ahead.
            if (back) ahead = -ahead;
            if (ahead > 0 && gap > -8 && !(across && side >= 0))
            {
                float cost = std::max(gap, 0.0f) + 2 * std::max(side, 0.0f) + 0.1f * off;
                if (!best || cost < bestCost)
                    best = view, bestCost = cost;
            }
        }
        if (auto* inner = dynamic_cast<Box*>(view))
            if (!inner->closesFocus())
                nearestFocus(inner, from, direction, best, bestCost);
    }
}

// The next view by place when the focus is in a box that asks for it, else by the tree.
static View* nextFocus(View* from, FocusDirection direction)
{
    for (Box* box = from->getParent(); box && !box->closesFocus(); box = box->getParent())
    {
        if (!box->isFocusByPlace())
            continue;
        View* best = nullptr;
        float cost = 0;
        nearestFocus(box, from, direction, best, cost);
        if (best)
        {
            // TWNS: as when going by the tree, a scrolling frame around it
            // slides to it; without that the focus came back to what was on screen.
            Box* holder = best->getParent();
            View* agreed = holder->getParentNavigationDecision(holder, best, direction);
            return agreed ? agreed : best;
        }
        return box->hasParent() ? box->getParent()->getNextFocus(direction, box) : nullptr;
    }
    return from->getNextFocus(direction, from);
}

void Application::navigate(FocusDirection direction, bool repeating)
{
    // Dismiss if repeating the same
    if (repeating && Application::repetitionOldFocus == Application::currentFocus)
        return;

    Application::repetitionOldFocus = Application::currentFocus;

    // Dismiss navigation if input type was changed
    if (Application::setInputType(InputType::GAMEPAD))
        return;

    View* currentFocus = Application::currentFocus;

    // Do nothing if there is no current focus
    if (!currentFocus)
        return;

    View* nextFocus = nullptr;

    // Handle custom navigation routes
    // By View ptr
    if (currentFocus->hasCustomNavigationRouteByPtr(direction))
    {
        nextFocus = currentFocus->getCustomNavigationRoutePtr(direction);

        if (!nextFocus)
            Logger::warning("Tried to follow a navigation route that leads to a nullptr view! (from=\"{}\", direction={})", currentFocus->describe(), std::to_string((int)direction));
    }
    // By ID
    else if (currentFocus->hasCustomNavigationRouteById(direction))
    {
        std::string id = currentFocus->getCustomNavigationRouteId(direction);
        nextFocus      = currentFocus->getNearestView(id);

        if (!nextFocus)
            Logger::warning("Tried to follow a navigation route that leads to an unknown view ID! (from=\"{}\", direction={}, targetId=\"{}\")", currentFocus->describe(), std::to_string((int)direction), id);
    }
    // Do nothing if current focus doesn't have a parent
    // (in which case there is nothing to traverse)
    else if (currentFocus->hasParent())
    {
        // Get next view to focus by traversing the views tree upwards
        nextFocus = brls::nextFocus(currentFocus, direction);
    }

    // No view to focus at the end of the traversal: wiggle and return
    if (!nextFocus)
    {
        Application::getAudioPlayer()->play(SOUND_FOCUS_ERROR);
        Application::currentFocus->shakeHighlight(direction);
        return;
    }

    // If new focus not the same as now, play sound and give it focus
    if (nextFocus->getDefaultFocus() && Application::getCurrentFocus() != nextFocus->getDefaultFocus() && nextFocus->getVisibility() == Visibility::VISIBLE)
    {
        enum Sound focusSound = nextFocus->getFocusSound();
        Application::getAudioPlayer()->play(focusSound);
        Application::giveFocus(nextFocus);
    }
    else
    {
        Application::currentFocus->shakeHighlight(direction);
    }
}

void Application::onControllerButtonPressed(enum ControllerButton button, bool repeating)
{

    // Actions
    if (Application::handleAction(ACTION_GAMEPAD, button, repeating))
        return;

    // Navigation
    // Only navigate if the button hasn't been consumed by an action
    // (allows overriding DPAD buttons using actions)
    switch (button)
    {
        case BUTTON_NAV_DOWN:
            Application::navigate(FocusDirection::DOWN, repeating);
            return;
        case BUTTON_NAV_UP:
            Application::navigate(FocusDirection::UP, repeating);
            return;
        case BUTTON_NAV_LEFT:
            Application::navigate(FocusDirection::LEFT, repeating);
            return;
        case BUTTON_NAV_RIGHT:
            Application::navigate(FocusDirection::RIGHT, repeating);
            return;
        default:
            break;
    }

    // Only play the error sound if no action applied
    Application::getAudioPlayer()->play(SOUND_CLICK_ERROR);
}

void Application::onKeyboardPressed(BrlsKeyCombination key, bool repeating)
{
    Application::handleAction(ACTION_KEYBOARD, key, repeating);
}

static View* viewUnder(Activity* activity, const Point* point)
{
    return point && activity->getContentView() ? activity->getContentView()->hitTest(*point) : nullptr;
}

void Application::pointAt(const Point* point)
{
    View* target = activitiesStack.empty() ? nullptr : viewUnder(activitiesStack.back(), point);
    View* lights = target && target->lightsUnderPointer() ? target : nullptr;
    // A view that cannot take the focus is not found by touch: its box is.
    if (auto* box = lights ? nullptr : dynamic_cast<Box*>(target))
        for (View* child : box->getChildren())
            if (child->lightsUnderPointer() && child->getVisibility() == Visibility::VISIBLE && child->getFrame().pointInside(*point))
                lights = child;
    if (lights != lit)
    {
        lit = lights;
        requestFrame();
    }
    auto takesFocus = [](View* view) { return view->isFocusable() && view->isPointable(); };
    while (target && !takesFocus(target) && !target->isTouchTarget())
        target = target->getParent();
    if (target && !target->onPointer(*point))
        target = nullptr;
    if (target != pointed)
    {
        pointed = target;
        requestFrame();
    }
    if (target && takesFocus(target))
    {
        if (target != currentFocus)
            giveFocus(target);
        if (setInputType(InputType::GAMEPAD))
            requestFrame();
    }
    else if (setInputType(InputType::TOUCH))
    {
        requestFrame();
    }
}

// The first view on screen that scrolls up and down.
static bool scrollFirst(View* view, float dy)
{
    if (!view || view->getVisibility() != Visibility::VISIBLE || view->getAlpha() == 0)
        return false;
    if (view->stickScroll(0, dy))
        return true;
    if (auto* box = dynamic_cast<Box*>(view))
        for (View* child : box->getChildren())
            if (scrollFirst(child, dy))
                return true;
    return false;
}

bool Application::scrollAt(const Point* point, float dx, float dy)
{
    if (activitiesStack.empty())
        return false;
    for (View* view = viewUnder(activitiesStack.back(), point); view; view = view->getParent())
        if (view->stickScroll(dx, dy))
            return true;
    // In the player with a chat the stick scrolls that (rightStickNavigation is off then).
    return dy != 0 && rightStickNavigation && scrollFirst(activitiesStack.back()->getContentView(), dy);
}

bool Application::setInputType(InputType type)
{
    if (type == Application::inputType)
        return false;

    Application::inputType = type;
    globalInputTypeChangeEvent.fire(type);

    if (type == InputType::GAMEPAD)
    {
        Application::setDrawCoursor(false);
        if (Application::currentFocus)
            Application::currentFocus->onFocusGained();
    }

    return true;
}

View* Application::getCurrentFocus()
{
    return Application::currentFocus;
}

void Application::setAutomaticDeactivation(bool value)
{
    Application::deactivatedBehavior = value;
}

bool Application::getAutomaticDeactivation()
{
    return Application::deactivatedBehavior;
}

bool Application::hasActiveEvent()
{
#if defined(__SWITCH__) || defined(__PS4__)
    // Switch and PS4 do not support waiting for events - always render
    return true;
#else
    if (!Application::deactivatedBehavior || activeEvent || Application::frameStartTime - lastActiveTime < Application::deactivatedTime)
        return true;
    return false;
#endif
}

void Application::setActiveEvent(bool value)
{
#ifndef __SWITCH__
    Application::activeEvent = value;
    if (value)
    {
        lastActiveTime = getCPUTimeUsec();
    }
#endif
}

void Application::setDeactivatedTime(int millisecond)
{
    Application::deactivatedTime = millisecond * 1000;
}

void Application::setDeactivatedFPS(int value)
{
    Application::deactivatedFPS = value;
}

int Application::getDeactivatedFPS()
{
    return Application::deactivatedFPS;
}

double Application::getDeactivatedFrameTime()
{
    return 1.0 / Application::deactivatedFPS;
}

bool Application::handleAction(const ActionType type, const int button, const bool repeating)
{
    // Dismiss if input type was changed
    if (type == ACTION_GAMEPAD && button == BUTTON_A && setInputType(InputType::GAMEPAD))
        return false;

    if (Application::activitiesStack.empty())
        return false;

    if (type == ACTION_GAMEPAD && firstForButtons && firstForButtons((ControllerButton)button, repeating))
        return true;

    View* hintParent = Application::currentFocus;
    std::set<int> consumedButtons;

    if (!hintParent)
        hintParent = Application::activitiesStack[Application::activitiesStack.size() - 1]->getContentView();

    while (hintParent)
    {
        for (auto& action : hintParent->getActions())
        {
            if (action->getType() != type)
                continue;

            if (action->getButton() != button)
                continue;

            if (consumedButtons.find(action->getButton()) != consumedButtons.end())
                continue;

            if (action->isAvailable() && (!repeating || action->isAllowRepeating()))
            {
                if (action->getActionListener()(hintParent))
                {
                    if (!pointerLeads)  // its buttons do not bring the outline of the focus
                        setInputType(InputType::GAMEPAD);
                    if (type == ACTION_GAMEPAD && button == BUTTON_A)
                        hintParent->playClickAnimation();

                    getAudioPlayer()->play(action->getSound());

                    consumedButtons.insert(action->getButton());
                }
            }
        }

        hintParent = hintParent->getParent();
    }

    return !consumedButtons.empty();
}

// Runs one part of drawing a frame under its own name and adds up its time.
template <typename Fn>
static void timedPart(const char* name, Time& sum, Fn part)
{
    const char* outer      = Application::loopPhase;
    Application::loopPhase = name;
    Time before            = getCPUTimeUsec();
    part();
    sum += getCPUTimeUsec() - before;
    Application::loopPhase = outer;
}

void Application::frame(bool interfaceChanged)
{
    VideoContext* videoContext = Application::platform->getVideoContext();

    // Frame context
    FrameContext frameContext = FrameContext();

    frameContext.pixelRatio = Application::contentWidth / Application::contentHeight;
    frameContext.vg         = Application::getNVGContext();
    frameContext.fontStash  = &Application::fontStash;
    frameContext.theme      = Application::getTheme();

    // TWNS: only the video or a scrolling text moved: the interface
    // is taken from the kept picture (drawn now if it is not there).
    if (interfaceChanged)
    {
        layerValid    = false;
        movedDeadline = 0;  // asked again by what is drawn now
    }
    else if (layerPays())
    {
        bool captured = !layerValid;
        if (layerValid || drawLayer(&frameContext))
        {
            GpuTimer::setFrameKind(captured ? 1 : 2);
            layerCaptures = layerCaptures * 0.95f + (captured ? 0.05f : 0.0f);
            frameFromLayer(&frameContext);
            return;
        }
    }

    // Begin frame and clear
    timedPart("beginning a frame", frameParts.begin, [&] { videoContext->beginFrame(); });
    GpuTimer::mark(GpuTimer::UI);
    videoContext->clear(Application::getTheme().getColor("brls/clear"));
    float scaleFactor = videoContext->getScaleFactor();

    nvgBeginFrame(frameContext.vg, Application::windowWidth, Application::windowHeight, scaleFactor);
    timedPart("drawing the views", frameParts.views, [&] { drawViews(&frameContext); });
    timedPart("sending the drawing", frameParts.flush, [&] { nvgEndFrame(Application::getNVGContext()); });
    GpuTimer::endFrame();

    timedPart("waiting for the display", frameParts.swap, [&] { videoContext->endFrame(); });
}

// Whether the kept picture costs the graphics chip less than drawing the interface in
// full (a near-empty interface over the video: no; a settings list or a chat: yes). Both
// ways are measured; the other way is tried again now and then, as the screen changes.
bool Application::layerPays()
{
    if (!GpuTimer::available())
        return true;
    float direct = GpuTimer::recentUiMs(0), again = GpuTimer::recentUiMs(1), kept = GpuTimer::recentUiMs(2);
    Time now = getCPUTimeUsec();
    if (direct < 0 || again < 0 || kept < 0 || GpuTimer::measured(2) < 30)
        return true;  // not known yet
    if (layerProbeFrames > 0)
    {
        layerProbeFrames--;
        return true;
    }
    float withLayer = layerCaptures * again + (1 - layerCaptures) * kept;
    // TWNS: a change of the way of drawing is an event of its own in the log.
    static int lastDecision = -1;
    int decision = withLayer < direct * 0.9f ? 1 : 0;
    if (decision != lastDecision)
    {
        lastDecision = decision;
        Logger::info("ui: drawing {} (gpu per frame: in full {:.2f} ms, with the kept picture {:.2f} ms)",
            decision ? "from the kept picture" : "in full", direct, withLayer);
    }
    if (decision)
        return true;
    if (now - layerProbeAt > 8000000)
    {
        layerProbeAt     = now;
        layerProbeFrames = 30;  // measured again for a moment
    }
    return false;
}

// Everything on screen, in content coordinates (between nvgBeginFrame and nvgEndFrame).
void Application::drawViews(FrameContext* ctx)
{
    NVGcontext* vg = ctx->vg;
    nvgScale(vg, Application::windowScale, Application::windowScale);

    if (Application::contentOrientation == ContentOrientation::PORTRAIT_CLOCKWISE)
    {
        nvgTranslate(vg, Application::contentHeight, 0.0f);
        nvgRotate(vg, NVG_PI / 2.0f);
    }
    else if (Application::contentOrientation == ContentOrientation::PORTRAIT_COUNTER_CLOCKWISE)
    {
        nvgTranslate(vg, 0.0f, Application::contentWidth);
        nvgRotate(vg, -NVG_PI / 2.0f);
    }

    std::vector<Activity*> screens;

    // Draw all activities in the stack
    // until we find one that's not translucent
    for (size_t i = 0; i < Application::activitiesStack.size(); i++)
    {
        Activity* activity = Application::activitiesStack[Application::activitiesStack.size() - 1 - i];

        if (activity->getContentView())
            screens.push_back(activity);

        if (!activity->isTranslucent())
            break;
    }

    for (size_t i = 0; i < screens.size(); i++)
    {
        Activity* screen = screens[screens.size() - 1 - i];
        drawingCovered   = i + 1 < screens.size();
        screen->getContentView()->frame(ctx);
        if (drawingCovered && coveredDrawer)
            coveredDrawer(vg, screen);
    }
    drawingCovered = false;

    if (pointerLeads)
    {
        if (pointed)
            pointed->frameHighlight(ctx);
    }
    else if (currentFocus && Application::getInputType() != InputType::TOUCH)
    {
        currentFocus->frameHighlight(ctx);
    }

    // Notifications
    if (drawingLayer)
        // Over the moving texts and emotes, which are overlays too.
        addLayerOverlay(vg, [pixelRatio = ctx->pixelRatio, fontStash = ctx->fontStash, theme = ctx->theme](NVGcontext* vg)
            {
            FrameContext ctx;
            ctx.vg         = vg;
            ctx.pixelRatio = pixelRatio;
            ctx.fontStash  = fontStash;
            ctx.theme      = theme;
            Application::notificationManager->frame(&ctx); });
    else
        Application::notificationManager->frame(ctx);

    if (topDrawer)
    {
        if (drawingLayer)
            addLayerOverlay(vg, topDrawer);
        else
            topDrawer(vg);
    }

    if (isDrawCursor())
    {
        if (drawingLayer)
            addLayerOverlay(vg, [](NVGcontext* vg) { getPlatform()->getInputManager()->drawCursor(vg); });
        else
            getPlatform()->getInputManager()->drawCursor(vg);
    }

    if (debuggingViewEnabled)
    {
        if (!debugLayer)
            debugLayer = new DebugLayer();

        debugLayer->frame(ctx);
    }

    nvgResetTransform(vg); // scale
}

// Draws the interface into the kept picture. false: no picture (not possible here).
bool Application::drawLayer(FrameContext* ctx)
{
#ifdef BOREALIS_USE_OPENGL
    if (debuggingViewEnabled)
        return false;
    VideoContext* videoContext = Application::platform->getVideoContext();
    float scaleFactor          = videoContext->getScaleFactor();
    int w = (int)(Application::windowWidth * scaleFactor), h = (int)(Application::windowHeight * scaleFactor);
    static bool failed = false;
    if (failed)
        return false;
    auto* fb = (NVGLUframebuffer*)layerBuffer;
    if (fb && (w != layerWidth || h != layerHeight))
    {
        nvgluDeleteFramebuffer(fb);
        fb = nullptr;
    }
    if (!fb)
    {
        fb = nvgluCreateFramebuffer(ctx->vg, w, h, 0);
        if (!fb)
        {
            failed = true;
            Logger::warning("ui: no framebuffer for the interface picture, drawing it in full");
            return false;
        }
        layerWidth  = w;
        layerHeight = h;
    }
    layerBuffer = fb;

    GpuTimer::mark(GpuTimer::UI);
    nvgluBindFramebuffer(fb);
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    layerUnderlays.clear();
    layerOverlays.clear();
    movedDeadline = 0;
    drawingLayer  = true;
    nvgBeginFrame(ctx->vg, Application::windowWidth, Application::windowHeight, scaleFactor);
    nvgResetDrawnTiles(ctx->vg, Application::windowWidth, Application::windowHeight);
    timedPart("drawing the views", frameParts.views, [&] { drawViews(ctx); });
    // Only the parts with something on them are put on screen (over the video, little).
    nvgDrawnTiles(ctx->vg, layerTiles);
    timedPart("sending the drawing", frameParts.flush, [&] { nvgEndFrame(ctx->vg); });
    drawingLayer = false;

    nvgluBindFramebuffer(nullptr);
    glViewport(0, 0, w, h);
    layerValid = true;
    return true;
#else
    (void)ctx;
    return false;
#endif
}

// A frame from the kept picture: video under it, scrolling texts over it.
void Application::frameFromLayer(FrameContext* ctx)
{
#ifdef BOREALIS_USE_OPENGL
    VideoContext* videoContext = Application::platform->getVideoContext();
    auto* fb                   = (NVGLUframebuffer*)layerBuffer;
    timedPart("beginning a frame", frameParts.begin, [&] { videoContext->beginFrame(); });
    GpuTimer::mark(GpuTimer::UI);
    videoContext->clear(Application::getTheme().getColor("brls/clear"));
    timedPart("drawing the views", frameParts.views, [&] {
        for (auto& draw : layerUnderlays)
            draw();
    });

    float scaleFactor = videoContext->getScaleFactor();
    float w = Application::windowWidth, h = Application::windowHeight;
    nvgBeginFrame(ctx->vg, w, h, scaleFactor);
    // The tiles with something on them, one rectangle per run in a row.
    NVGpaint picture = nvgImagePattern(ctx->vg, 0, 0, w, h, 0, fb->image, 1.0f);
    float tileW = w / NVG_DRAWN_COLS, tileH = h / NVG_DRAWN_ROWS;
    bool any    = false;
    nvgBeginPath(ctx->vg);
    for (int row = 0; row < NVG_DRAWN_ROWS; row++)
    {
        unsigned int bits = layerTiles[row];
        for (int col = 0; col < NVG_DRAWN_COLS;)
        {
            if (!(bits & (1u << col)))
            {
                col++;
                continue;
            }
            int end = col;
            while (end < NVG_DRAWN_COLS && (bits & (1u << end)))
                end++;
            nvgRect(ctx->vg, col * tileW, row * tileH, (end - col) * tileW, tileH);
            any = true;
            col = end;
        }
    }
    if (any)
    {
        nvgFillPaint(ctx->vg, picture);
        nvgFill(ctx->vg);
    }
    drawingOverlays = true;
    for (auto& draw : layerOverlays)
    {
        nvgSave(ctx->vg);
        draw(ctx->vg);
        nvgRestore(ctx->vg);
    }
    drawingOverlays = false;
    timedPart("sending the drawing", frameParts.flush, [&] { nvgEndFrame(ctx->vg); });
    GpuTimer::endFrame();
    timedPart("waiting for the display", frameParts.swap, [&] { videoContext->endFrame(); });
#else
    (void)ctx;
#endif
}

void Application::exit()
{

    exitEvent.fire();
    Logger::info("Exiting...");

    Application::clear();

    // Free views deletion pool
    for (auto view : Application::deletionPool)
        delete view;

    Application::deletionPool.clear();
    orphansFrom = 0;
    constexpr int DEEPEST = 64;  // each time one level of the trees goes
    for (int level = 0; level < DEEPEST && !orphans.empty(); level++)
        deleteOrphans(std::numeric_limits<Time>::max());

    Threading::stop();

    exitDoneEvent.fire();

    delete Application::notificationManager;
    delete Application::platform;
}

void Application::setGlobalQuit(bool enabled)
{
    Application::globalQuitEnabled = enabled;
    for (auto it = Application::activitiesStack.begin(); it != Application::activitiesStack.end(); ++it)
    {
        if (enabled)
            Application::gloablQuitIdentifier = (*it)->registerExitAction();
        else
            (*it)->unregisterAction(Application::gloablQuitIdentifier);
    }
}

void Application::setFPSStatus(bool enabled)
{
    Application::globalFPSToggleEnabled = enabled;
    if (!enabled)
        Application::globalFPS = 60;
}

bool Application::getFPSStatus()
{
    return Application::globalFPSToggleEnabled;
}

size_t Application::getFPS()
{
    return Application::globalFPS;
}

void Application::setLimitedFPS(size_t fps)
{
    Application::limitedFrameTime = fps == 0 ? 0 : 1000000.0f / fps;
}

void Application::setSwapInterval(int interval)
{
    Application::platform->getVideoContext()->setSwapInterval(interval);
}

void Application::notify(const std::string& text)
{
    Application::requestFrame();
    Application::notificationManager->notify(text);
}

void Application::giveFocus(View* view)
{
    Application::requestFrame();
    View* oldFocus = Application::currentFocus;
    View* newFocus = view ? view->getDefaultFocus() : nullptr;

    if (oldFocus != newFocus && newFocus != nullptr)
    {
        if (oldFocus)
            oldFocus->onFocusLost();

        Application::currentFocus = newFocus;
        Application::globalFocusChangeEvent.fire(newFocus);

        if (newFocus)
        {
            newFocus->onFocusGained();
            Logger::debug("Giving focus to {}", newFocus->describe());
        }

        Application::globalHintsUpdateEvent.fire();
    }
}

bool Application::popActivity(TransitionAnimation animation, std::function<void(void)> cb, bool free)
{
    Application::requestFrame();
    if (Application::activitiesStack.size() <= 1) // never pop the first activity
        return false;

    Application::blockInputs();

    Activity* last = Application::activitiesStack[Application::activitiesStack.size() - 1];
    last->willDisappear(true);

    last->setInFadeAnimation(true);

    bool fade = animation == TransitionAnimation::FADE;

    Activity* toShow = nullptr;
    // Animate the old activity immediately
    if (Application::activitiesStack.size() > 1)
    {
        toShow = Application::activitiesStack[Application::activitiesStack.size() - 2];
        toShow->hide([]() {}, false, 0);
        toShow->onResume();
        toShow->show([]() {}, false, 0);
    }

    // Focus
    if (!Application::focusStack.empty())
    {
        View* newFocus = Application::focusStack[Application::focusStack.size() - 1];

        if (newFocus && (!toShow || newFocus->getParentActivity() == toShow))
        {
            Logger::debug("Giving focus to {}, and removing it from the focus stack", newFocus->describe());
            Application::giveFocus(newFocus);
        }
        else if (toShow)
        {
            Application::giveFocus(toShow->getContentView());
        }

        Application::focusStack.pop_back();
    }

    // Hide animation (and show previous activity, if any)
    last->hide([last, cb, free]()
        {
        // last is not always the top of the stack, for example, during the animation, another activity is pushed
        for (auto i = activitiesStack.begin(); i != activitiesStack.end(); ++i) {
            if ( *i == last ) {
                Application::activitiesStack.erase(i);
                break;
            }
        }
        cb();
        brls::Logger::debug("Start delete top activity");
        if(free) delete last;
        brls::Logger::debug("Top activity deleted");

        Application::unblockInputs(); },
        fade, last->getShowAnimationDuration(animation));

    return true;
}

std::vector<Activity*> Application::getActivitiesStack()
{
    return activitiesStack;
}

void Application::pushActivity(Activity* activity, TransitionAnimation animation)
{
    Application::requestFrame();
    Application::blockInputs();

    // Focus
    if (!Application::activitiesStack.empty() && Application::currentFocus != nullptr)
    {
        Logger::debug("Pushing {} to the focus stack", Application::currentFocus->describe());
        Application::focusStack.push_back(Application::currentFocus);
    }

    // Create the activity content view
    activity->setContentView(activity->createContentView());
    activity->onContentAvailable();
    activity->resizeToFitWindow();

    if (!Application::activitiesStack.empty())
    {
        Activity* last = Application::activitiesStack[Application::activitiesStack.size() - 1];
        last->onPause();
    }

    bool fadeIn = animation == TransitionAnimation::FADE || animation == TransitionAnimation::SLIDE_LEFT || animation == TransitionAnimation::SLIDE_RIGHT; // wait for the old activity animation to be done before showing the new one?

    if (Application::globalQuitEnabled)
        Application::gloablQuitIdentifier = activity->registerExitAction();

    // Layout and prepare activity
    activity->willAppear(true);
    Application::giveFocus(activity->getDefaultFocus());

    if (!fadeIn) // No animations
    {
        brls::Logger::debug("push activity to the stack");
        Application::activitiesStack.push_back(activity);
        Application::unblockInputs();
    }
    else
    {
        activity->hide([]() {}, false, 0);

        brls::Logger::debug("push activity to the stack");
        Application::activitiesStack.push_back(activity);
        float duration = activity->getShowAnimationDuration(animation);
        activity->show([]()
            { Application::unblockInputs(); },
            duration > 0, duration);
    }
}

void Application::clear()
{
    for (Activity* activity : Application::activitiesStack)
    {
        activity->willDisappear(true);
        delete activity;
    }

    Application::focusStack.clear();
    Application::activitiesStack.clear();
    // TWNS: an animation that was to unblock the input goes with its activity.
    Application::blockInputsTokens = 0;
    Application::muteSounds        = false;
}

Theme Application::getTheme()
{
    if (Application::getThemeVariant() == ThemeVariant::LIGHT)
        return Theme::getLightTheme();
    else
        return Theme::getDarkTheme();
}

ThemeVariant Application::getThemeVariant()
{
    return Application::platform->getThemeVariant();
}

ImeManager* Application::getImeManager()
{
    return Application::platform->getImeManager();
}

std::string Application::getLocale()
{
    return Application::getPlatform()->getLocale();
}

void Application::addToFreeQueue(View* view)
{
    if (std::binary_search(deletionPool.cbegin(), deletionPool.cend(), view))
        return;

    brls::Logger::verbose("Application::addToFreeQueue {}", view->describe());

    Application::deletionPool.push_back(view);
}

bool Application::takeOrphan(View* view)
{
    if (!takingOrphans)
    {
        // A part of a screen that goes at once (the player's chat).
        if (!view->isFreedInParts())
            return false;
        letGo(view);
        forgetLayer();
        orphansFrom = getCPUTimeUsec() + ORPHANS_WAIT_US;
    }
    orphans.push_back(view);
    return true;
}

// From the top down, as when a whole tree is deleted: whoever could call into its children
// goes before them.
void Application::deleteOrphans(Time budget)
{
    const Time began = getCPUTimeUsec();
    if (orphans.empty() || began < orphansFrom)
        return;
    takingOrphans = true;
    // Not longer than the queue is now: a view that something still holds goes to its end.
    for (size_t left = orphans.size(); left > 0 && getCPUTimeUsec() - began < budget; left--)
    {
        View* view = orphans.front();
        orphans.pop_front();
        if (view->isPtrLocked())
            orphans.push_back(view);
        else
            delete view;
    }
    takingOrphans = false;
}

// Nothing may be focused, pointed at or touched in a tree that waits to be deleted.
void Application::letGo(View* view)
{
    if (currentFocus == view)
        currentFocus = nullptr;
    if (pointed == view)
        pointed = nullptr;
    if (lit == view)
        lit = nullptr;
    for (auto& entry : focusStack)
        if (entry == view)
            entry = nullptr;
    tryDeinitFirstResponder(view);
    if (auto* box = dynamic_cast<Box*>(view))
        for (View* child : box->getChildren())
            letGo(child);
}

bool Application::isCovered(View* view)
{
    Activity* of = view->getParentActivity();
    return of && !Application::activitiesStack.empty() && of != Application::activitiesStack.back();
}

void Application::dropTouches()
{
    for (auto& touch : currentTouchState)
    {
        if (touch.phase == TouchPhase::NONE)
            continue;
        if (touch.view)
            touch.view->interruptGestures(false);
        touch.view    = nullptr;
        touch.dropped = true;
    }
}

void Application::tryDeinitFirstResponder(View* view)
{
    if (!view)
        return;

    // Interrupt current gestures if presented
    for (size_t i = 0; i < currentTouchState.size(); i++)
    {
        if (currentTouchState[i].view == view)
        {
            currentTouchState[i].view->interruptGestures(false);
            currentTouchState[i].view = nullptr;
        }
    }

    if (currentMouseState.view == view)
    {
        currentMouseState.view->interruptGestures(false);
        currentMouseState.view = nullptr;
    }
}

bool Application::loadFontFromFile(std::string fontName, std::string filePath)
{
    int handle = nvgCreateFont(Application::getNVGContext(), fontName.c_str(), filePath.c_str());

    if (handle == FONT_INVALID)
    {
        Logger::warning("Could not load the font \"{}\"", fontName);
        return false;
    }

    Application::fontStash[fontName] = handle;
    return true;
}

bool Application::loadFontFromMemory(std::string fontName, void* address, size_t size, bool freeData)
{
    int handle = nvgCreateFontMem(Application::getNVGContext(), fontName.c_str(), (unsigned char*)address, size, freeData);

    if (handle == FONT_INVALID)
    {
        Logger::warning("Could not load the font \"{}\"", fontName);
        return false;
    }

    Application::fontStash[fontName] = handle;
    return true;
}

void Application::crash(std::string text)
{
    // To be implemented
}

void Application::blockInputs(bool muteSounds)
{
    Application::muteSounds |= muteSounds;
    Application::blockInputsTokens += 1;
    getGlobalHintsUpdateEvent()->fire();
    Logger::debug("Adding an inputs block token (tokens={})", Application::blockInputsTokens);
}

void Application::unblockInputs()
{
    // Input is handled only at exactly 0: one unblock too many must not freeze it.
    if (Application::blockInputsTokens > 0)
        Application::blockInputsTokens -= 1;

    if (Application::blockInputsTokens <= 0)
        muteSounds = false;

    getGlobalHintsUpdateEvent()->fire();
    Logger::debug("Removing an inputs block token (tokens={})", Application::blockInputsTokens);
}

bool Application::isInputBlocks()
{
    return Application::blockInputsTokens > 0;
}

void Application::setSwapInputKeys(bool swap)
{
    swapInputKeys = swap;
    getGlobalHintsUpdateEvent()->fire();
}

NVGcontext* Application::getNVGContext()
{
    return Application::platform->getVideoContext()->getNVGContext();
}

void Application::setCommonFooter(std::string footer)
{
    Application::commonFooter = footer;
}

std::string* Application::getCommonFooter()
{
    return &Application::commonFooter;
}

void Application::setWindowSize(int width, int height)
{
    Application::windowWidth  = width;
    Application::windowHeight = height;

    // Rescale UI. Portrait keeps the physical framebuffer unchanged and
    // exposes a rotated 720 x 1280 logical canvas to Yoga/NanoVG.
    if (Application::contentOrientation == ContentOrientation::LANDSCAPE)
    {
        Application::windowScale = (float)width / (float)ORIGINAL_WINDOW_WIDTH;
        Application::contentWidth = (float)ORIGINAL_WINDOW_WIDTH;
        Application::contentHeight = std::ceil((float)height / Application::windowScale);
    }
    else
    {
        Application::windowScale = (float)height / (float)ORIGINAL_WINDOW_HEIGHT;
        Application::contentWidth = std::ceil((float)height / Application::windowScale);
        Application::contentHeight = std::ceil((float)width / Application::windowScale);
    }

    for (Activity* activity : Application::activitiesStack)
        activity->onWindowSizeChanged();

    brls::Application::setActiveEvent(true);
}

void Application::setContentOrientation(ContentOrientation orientation)
{
    if (Application::contentOrientation == orientation)
        return;

    Application::contentOrientation = orientation;
    Application::setWindowSize(Application::windowWidth, Application::windowHeight);
    Application::getWindowSizeChangedEvent()->fire();
}

ContentOrientation Application::getContentOrientation()
{
    return Application::contentOrientation;
}

void Application::onWindowResized(int width, int height)
{
    // Trigger event when Window size is stable
    static size_t iter = 0;
    brls::cancelDelay(iter);
    iter = brls::delay(100, [width, height]()
        {
            Application::setWindowSize(width, height);
            Application::getWindowSizeChangedEvent()->fire();

            Logger::info("Window size changed to {}x{}, content size: {}x{} windowScale: {}",
                width, height, contentWidth, contentHeight, Application::windowScale);
            brls::Logger::info("scale factor: {}",
                Application::getPlatform()->getVideoContext()->getScaleFactor());
        });
}

void Application::setWindowPosition(int x, int y)
{
    Application::windowXPos = x;
    Application::windowYPos = y;
}

void Application::onWindowReposition(int x, int y)
{
    static size_t iter = 0;
    brls::cancelDelay(iter);
    iter = brls::delay(500, [x, y]()
        {
            Logger::info("Window position changed to {}x{}", x, y);
            Application::setWindowPosition(x, y); });
}

std::string Application::getTitle()
{
    return Application::title;
}

GenericEvent* Application::getGlobalFocusChangeEvent()
{
    return &Application::globalFocusChangeEvent;
}

VoidEvent* Application::getGlobalHintsUpdateEvent()
{
    return &Application::globalHintsUpdateEvent;
}

Event<InputType>* Application::getGlobalInputTypeChangeEvent()
{
    return &Application::globalInputTypeChangeEvent;
}

VoidEvent* Application::getRunLoopEvent()
{
    return &Application::runLoopEvent;
}

VoidEvent* Application::getExitEvent()
{
    return &Application::exitEvent;
}

VoidEvent* Application::getExitDoneEvent()
{
    return &Application::exitDoneEvent;
}

VoidEvent* Application::getWindowSizeChangedEvent()
{
    return &Application::windowSizeChangedEvent;
}

VoidEvent* Application::getWindowCreationDoneEvent()
{
    return &Application::windowCreationDoneEvent;
}

VoidEvent* Application::getWindowShouldCloseEvent()
{
    return &Application::windowShouldCloseEvent;
}

Event<bool>* Application::getWindowFocusChangedEvent()
{
    return &Application::windowFocusChangedEvent;
}

int Application::getFont(std::string fontName)
{
    if (Application::fontStash.count(fontName) == 0)
        return FONT_INVALID;

    return Application::fontStash[fontName];
}

int Application::getDefaultFont()
{
#ifdef __SWITCH__
    static int regular = Application::getFont(FONT_CYRILLIC) != FONT_INVALID ? Application::getFont(FONT_CYRILLIC)
                                                                              : Application::getFont(FONT_CHINESE_SIMPLIFIED);
#else
    static int regular = Application::getFont(FONT_REGULAR);
#endif
    return regular;
}

bool Application::XMLViewsRegisterContains(std::string name)
{
    return Application::xmlViewsRegister.count(name) > 0;
}

XMLViewCreator Application::getXMLViewCreator(std::string name)
{
    return Application::xmlViewsRegister[name];
}

void Application::registerBuiltInXMLViews()
{
    Application::registerXMLView("brls:Box", Box::create);
    Application::registerXMLView("brls:Rectangle", Rectangle::create);
    Application::registerXMLView("brls:AppletFrame", AppletFrame::create);
    Application::registerXMLView("brls:Label", Label::create);
    Application::registerXMLView("brls:TabFrame", TabFrame::create);
    Application::registerXMLView("brls:Sidebar", Sidebar::create);
    Application::registerXMLView("brls:Header", Header::create);
    Application::registerXMLView("brls:ScrollingFrame", ScrollingFrame::create);
    Application::registerXMLView("brls:HScrollingFrame", HScrollingFrame::create);
    Application::registerXMLView("brls:RecyclerFrame", RecyclerFrame::create);
    Application::registerXMLView("brls:Image", Image::create);
    Application::registerXMLView("brls:Padding", Padding::create);
    Application::registerXMLView("brls:Button", Button::create);
    Application::registerXMLView("brls:CheckBox", CheckBox::create);
    Application::registerXMLView("brls:Hints", Hints::create);
    Application::registerXMLView("brls:Slider", Slider::create);
    Application::registerXMLView("brls:BottomBar", BottomBar::create);
    Application::registerXMLView("brls:ProgressSpinner", ProgressSpinner::create);

    // Cells
    Application::registerXMLView("brls:DetailCell", DetailCell::create);
    Application::registerXMLView("brls:RadioCell", RadioCell::create);
    Application::registerXMLView("brls:BooleanCell", BooleanCell::create);
    Application::registerXMLView("brls:SelectorCell", SelectorCell::create);
    Application::registerXMLView("brls:InputCell", InputCell::create);
    Application::registerXMLView("brls:InputNumericCell", InputNumericCell::create);
    Application::registerXMLView("brls:SliderCell", SliderCell::create);

    // Widgets
    Application::registerXMLView("brls:Account", AccountWidget::create);
    Application::registerXMLView("brls:Battery", BatteryWidget::create);
    Application::registerXMLView("brls:Wireless", WirelessWidget::create);
}

void Application::registerXMLView(std::string name, XMLViewCreator creator)
{
    Application::xmlViewsRegister[name] = creator;
}

} // namespace brls
