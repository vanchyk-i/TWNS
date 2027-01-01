/*
    Copyright 2019-2021 natinusala
    Copyright 2019 p-sam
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

#pragma once

#include <atomic>

#include <borealis/core/activity.hpp>
#include <borealis/core/audio.hpp>
#include <borealis/core/font.hpp>
#include <borealis/core/frame_context.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/platform.hpp>
#include <borealis/core/style.hpp>
#include <borealis/core/theme.hpp>
#include <borealis/core/view.hpp>
#include <borealis/core/notification_manager.hpp>
#include <borealis/views/label.hpp>
#include <deque>
#include <vector>

#ifdef __WINRT__
#ifdef main
#undef main
#endif
#define main SDL_main
#endif

namespace brls
{

// Input types for entire app
enum class InputType
{
    GAMEPAD, // Gamepad or keyboard
    TOUCH, // Touch screen
};

enum class ContentOrientation
{
    LANDSCAPE,
    PORTRAIT_CLOCKWISE,
    PORTRAIT_COUNTER_CLOCKWISE,
};

class DebugLayer;
class EditTextDialog;

typedef std::function<View*(void)> XMLViewCreator;

// TWNS: what the parts of drawing one frame took (µs, UI thread). A frame over
// Application::SLOW_FRAME_US is told in the log with them.
struct FrameParts
{
    Time begin = 0, video = 0, views = 0, flush = 0, swap = 0; // views: with the video in it
};

class Application
{
  public:
    friend class EditTextDialog;
    friend class View;

    static inline uint32_t ORIGINAL_WINDOW_WIDTH  = 1280;
    static inline uint32_t ORIGINAL_WINDOW_HEIGHT = 720;

    /**
     * Inits the borealis application.
     * Returns true if it succeeded, false otherwise.
     */
    static bool init();

    /**
     * Creates the application window with the given title.
     * Must be called after calling init().
     */
    static void createWindow(std::string title);

    /**
     * Application main loop iteration.
     * Must be called in an infinite loop until it returns false.
     */
    static bool mainLoop();

    static Platform* getPlatform();
    static AudioPlayer* getAudioPlayer();

    static NVGcontext* getNVGContext();
    inline static float contentWidth, contentHeight;

    inline static unsigned windowWidth, windowHeight;

    inline static int windowXPos, windowYPos;

    /**
     * Called by the video context when the content window is resized
     */
    static void onWindowResized(int width, int height);

    /**
     * Do not call this function, use it internally.
     * Called when the video context is ready (to setup the initial content scaling).
     */
    static void setWindowSize(int width, int height);

    static void setContentOrientation(ContentOrientation orientation);
    static ContentOrientation getContentOrientation();

    /**
     * Called by the video context when the content window is Repositioned
     */
    static void onWindowReposition(int xPos, int yPos);

    /**
     * Do not call this function, use it internally.
     * Called when the video context is ready (to setup the initial window position).
     */
    static void setWindowPosition(int xPos, int yPos);

    static std::vector<Activity*> getActivitiesStack();

    /**
     * Pushes a view on this applications's view stack.
     *
     * The view will automatically be resized to take
     * the whole screen.
     *
     * The view will gain focus if applicable.
     *
     * The first activity to be pushed cannot be popped.
     */
    static void pushActivity(Activity* view, TransitionAnimation animation = TransitionAnimation::FADE);

    /**
     * Pops the last pushed activity from the stack
     * and gives focus back where it was before.
     *
     * return false if no actifity to pop.
     */
    static bool popActivity(
        TransitionAnimation animation = TransitionAnimation::FADE, std::function<void(void)> cb = [] {}, bool free = true);

    /**
     * Gives the focus to the given view
     * or clears the focus if given nullptr.
     */
    static void giveFocus(View* view);

    inline static Style getStyle()
    {
        return brls::getStyle();
    }

    static Theme getTheme();
    static ThemeVariant getThemeVariant();

    static ImeManager* getImeManager();

    /**
     * Loads a font from a given file and stores it in the font stash.
     * Returns true if the operation succeeded.
     */
    static bool loadFontFromFile(std::string fontName, std::string filePath);

    /**
     * Loads a font from a given memory buffer and stores it in the font stash.
     * Returns true if the operation succeeded.
     */
    static bool loadFontFromMemory(std::string fontName, void* data, size_t size, bool freeData);

    /**
     * Returns the nanovg handle to the given font name, or FONT_INVALID if
     * no such font is currently loaded.
     */
    static int getFont(std::string fontName);

    static int getDefaultFont();

    static void notify(const std::string& text);

    /**
     * TWNS: frames are drawn only when something may have changed (input, an
     * animation, a task run on the main thread, a layout change, a view that asked).
     * A view that changes by itself over time (a blinking cursor, an animated
     * picture, a smooth scroll) calls this from its draw() while it moves.
     * Without any of these the screen keeps its last picture; a frame is still
     * drawn every IDLE_FRAME_US as a safety net. Safe to call from any thread.
     */
    static void requestFrame();
    /// A frame no later than `usec` (getCPUTimeUsec() time), e.g. an animated
    /// picture's next frame.
    static void requestFrameAt(Time usec);
    /// TWNS: the focus goes to what lies under the pointer; with nothing there
    /// or no pointer (nullptr) its outline is hidden.
    static void pointAt(const Point* point);
    /// What the pointer outlines: the view it gave the focus to or a button for touch only.
    static View* getPointed() { return pointed; }
    /// The view that lights up under the pointer (View::lightsUnderPointer), or nullptr.
    static View* getLit() { return pointerLeads ? lit : nullptr; }
    /// Asked first about every button of a controller; true: it is dealt with.
    inline static std::function<bool(ControllerButton, bool repeating)> firstForButtons;
    /// Scrolls what lies under the pointer (else the page's list, up and down only).
    static bool scrollAt(const Point* point, float dx, float dy);
    /**
     * TWNS: the interface is kept as a picture (the "layer") while only
     * the video or a scrolling text moves: such a frame draws the video, the picture
     * and the scrolling texts, not every view again. Any requestFrame() means the
     * interface may have changed, and it is drawn in full again.
     */
    /// A new video frame only (from any thread).
    static void requestVideoFrame();
    /// Only a scrolling text moved.
    static void requestMarqueeFrame();
    /// Views are being drawn into the kept picture: what moves by itself on its own
    /// (video, scrolling text) is drawn each frame through these instead.
    static bool isDrawingLayer() { return drawingLayer; }
    /** The view being drawn lies under another activity (a window over it): what moves by
        itself must not go to the overlays there, they are drawn over everything. */
    static bool isDrawingCovered() { return drawingCovered; }
    /// Drawn under the picture each frame (the video; direct GL drawing).
    static void addLayerUnderlay(std::function<void()> draw);
    /// Drawn over the picture each frame, with the transform and clipping of now.
    static void addLayerOverlay(NVGcontext* vg, std::function<void(NVGcontext*)> draw);
    /// The overlays are being drawn (over the kept picture).
    static bool isDrawingOverlays() { return drawingOverlays; }
    /// Something drawn as an overlay (an animated picture) changes at `usec`.
    static void requestMovedFrameAt(Time usec);
    /// The kept picture may point at a view that is going away: not used again.
    static void forgetLayer() { layerValid = false; frameRequested = true; }
    /// Whether the last main loop iteration drew a frame (for statistics).
    static bool lastLoopDrew() { return drewLastLoop; }
    /// TWNS: which part of the main loop runs now, read by a watchdog thread
    /// to tell where the interface hangs. Set only from the main loop's thread.
    inline static std::atomic<const char*> loopPhase{"start"};

    inline static FrameParts frameParts {};
    /// TWNS: this loop a finger moved, a stick was held or a direction pressed.
    inline static bool userMoves = false;
    static constexpr Time SLOW_FRAME_US = 200000;
    /// TWNS: a turn of the main loop this long is told too, at most once a second.
    static constexpr Time HICCUP_US = 40000;
    /// Added to that line: what else could have held the frame.
    inline static std::function<std::string()> slowFrameNote;

    static void onControllerButtonPressed(enum ControllerButton button, bool repeating);

    static void onKeyboardPressed(BrlsKeyCombination key, bool repeating);

    /**
     * "Crashes" the app (displays a fullscreen CrashFrame)
     */
    static void crash(std::string text);

    static void quit();
    static void clear();

    /**
     * Blocks any and all user inputs
     */
    static void blockInputs(bool muteSounds = false);

    /**
     * Unblocks inputs after a call to
     * blockInputs()
     */
    static void unblockInputs();

    static bool isInputBlocks();

    static const ControllerState& getControllerState();

    static void setCommonFooter(std::string footer);
    static std::string* getCommonFooter();

    inline static float windowScale;
    inline static ContentOrientation contentOrientation =
        ContentOrientation::LANDSCAPE;

    /**
     * Sets whether BUTTON_START will globally be used to close the application.
     */
    static void setGlobalQuit(bool enabled);

    static void setFPSStatus(bool enabled);
    static bool getFPSStatus();
    static size_t getFPS();

    /**
     * Set the FPS limit
     * @param fps 0 to disable limit
     */
    static void setLimitedFPS(size_t fps);

    /**
     * Set the swap interval
     * Must be called after createWindow. On some platforms, it is impossible to set it back
     * to 0 after setting it to a non-zero values, so you can use
     * `VideoContext::swapInterval = 0;` (#include "borealis/core/video.hpp") before creating the window.
     *
     * Test results:
     *
     * ## Platforms that always vsync (interval: 1):
     * iOS18/GLES3/SDL
     * PS4/GLES2/SDL
     *
     * ## Platforms that only support enable and disable vsync (interval: 0,1):
     * Android9/GLES2/SDL
     * macOS13.0+/GL3.2/GLFW (will fixed to 120fps with vsync enabled, https://github.com/glfw/glfw/pull/2277)
     * Windows11/GL3.2/GLFW
     * Linux Wayland/GL3.2/GLFW
     *
     * ## Platforms that not support disable vsync (interval: 1,2,3,4):
     * Windows11/D3D11/GLFW
     * Switch/DEKO3D
     *
     * ## Platforms that support arbitrary values (interval: 0,1,2,3,4):
     * PsVita/GXM
     * PsVita/GLES2/SDL
     * macOS13.0+/GL3.2/SDL
     * Linux X11/GL3.2/GLFW
     * Linux X11/GL3.2/SDL
     * Linux Wayland/GL3.2/SDL
     * Switch/GL4.3/GLFW
     * Switch/GL4.3/SDL
     *
     * @param interval 0 to disable vsync
     */
    static void setSwapInterval(int interval);

    /**
     * If the value is set to true, the program will limit FPS to Application::DeactivatedFPS
     * after Application::DeactivatedTime milliseconds of inactivity.
     *
     * default is false;
     */
    static void setAutomaticDeactivation(bool value);
    static bool getAutomaticDeactivation();
    static bool hasActiveEvent();
    static void setActiveEvent(bool value);
    static void setDeactivatedTime(int millisecond);
    static void setDeactivatedFPS(int value);
    static int getDeactivatedFPS();
    static double getDeactivatedFrameTime();

    static GenericEvent* getGlobalFocusChangeEvent();
    static VoidEvent* getGlobalHintsUpdateEvent();
    static Event<InputType>* getGlobalInputTypeChangeEvent();
    static VoidEvent* getRunLoopEvent();
    static VoidEvent* getExitEvent();
    static VoidEvent* getExitDoneEvent();
    static VoidEvent* getWindowSizeChangedEvent();
    static VoidEvent* getWindowCreationDoneEvent();
    static VoidEvent* getWindowShouldCloseEvent();
    static Event<bool>* getWindowFocusChangedEvent();

    static View* getCurrentFocus();

    static std::string getTitle();

    /**
     * Registers a view to be created from XML. You must give the name of the XML node as well
     * as a function that creates the view.
     *
     * If you need attributes, register them with the given functions in the view
     * class constructor directly. They will be called one by one after the view is instantiated.
     *
     * You should not add any children in the function, it is already taken care of.
     */
    static void registerXMLView(std::string name, XMLViewCreator creator);

    static bool XMLViewsRegisterContains(std::string name);
    static XMLViewCreator getXMLViewCreator(std::string name);

    /**
     * Returns the current system locale.
     */
    static std::string getLocale();

    static void addToFreeQueue(View* view);

    /**
     * TWNS: while a view freed in parts is being deleted, its children are handed
     * over here instead of being deleted with it. Returns false at any other time.
     */
    static bool takeOrphan(View* view);

    /**
     * TWNS: the buttons lead from now on: the focus is outlined at once and the first press
     * counts (otherwise a press after a touch or a pointer only brings the outline back).
     */
    static void leadByButtons()
    {
        setInputType(InputType::GAMEPAD);
    }

    /**
     * Returns the current input type.
     */
    inline static InputType getInputType()
    {
        return inputType;
    }

    inline static void enableDebuggingView(bool enable)
    {
        debuggingViewEnabled = enable;
    }

    inline static bool isDebuggingViewEnabled()
    {
        return debuggingViewEnabled;
    }

    static void setSwapInputKeys(bool swap);

    inline static bool isSwapInputKeys()
    {
        return swapInputKeys;
    }

    inline static void setDrawCoursor(bool draw)
    {
        drawCoursor = draw;
    }

    /// TWNS: drawn over every screen, also over the kept picture of the interface.
    inline static void (*topDrawer)(NVGcontext* vg) = nullptr;
    /// TWNS: drawn right over a screen that has a window over it, under the window.
    inline static void (*coveredDrawer)(NVGcontext* vg, Activity* screen) = nullptr;

    inline static bool isDrawCursor()
    {
        return drawCoursor;
    }

    inline static bool isHintsLiteMode()
    {
        return hintsLiteMode;
    }

    // Set hints lite mode, which will only show hints for A button and B button
    inline void static setHintsLiteMode(const bool value)
    {
        hintsLiteMode = value;
    }

    static void tryDeinitFirstResponder(View* view);
    /// TWNS: the fingers now on the screen do nothing more until each is lifted. For a view
    /// that goes while it is held: otherwise the one behind it gets the rest of the touch.
    static void dropTouches();
    /// TWNS: another screen lies over the one this view is on.
    static bool isCovered(View* view);
    /// TWNS: for the log, what was let go or pressed last: «finger 1 of 2» (fingers then on the
    /// screen), «the pointer of 1», «button 11» (ControllerButton).
    static const std::string& getLastPress() { return lastPress; }

    static void addToWatchedKeys(const BrlsKeyCombination key);

    static void removeWatchedKeys(const BrlsKeyCombination key);

  private:
    inline static bool inited               = false;
    inline static bool quitRequested        = false;
    inline static bool debuggingViewEnabled = false;
    inline static bool swapInputKeys        = false;
    inline static bool drawCoursor          = false;
    inline static std::string lastPress; // TWNS: getLastPress()

    inline static Platform* platform = nullptr;

    inline static std::string title;

    inline static FontStash fontStash;

    inline static std::vector<Activity*> activitiesStack;
    inline static std::vector<View*> focusStack;
    inline static std::deque<View*> deletionPool;
    inline static std::deque<View*> orphans;  // to be deleted a few at a time
    inline static Time orphansFrom   = 0;     // not before this moment
    /// They wait until the next screen is shown and the video is closed.
    static constexpr Time ORPHANS_WAIT_US = 1000000;
    inline static bool takingOrphans = false;
    static void deleteOrphans(Time budget);
    static void letGo(View* view);

    inline static View* currentFocus = nullptr;
    inline static std::vector<TouchState> currentTouchState;
    inline static MouseState currentMouseState;
    inline static NotificationManager* notificationManager;

    // Return true if input type was changed
    static bool setInputType(InputType type);

    inline static InputType inputType = InputType::GAMEPAD;
    inline static std::vector<BrlsKeyState> watchedKeys;
    inline static std::vector<BrlsKeyState> oldWatchedKeys;
    inline static std::unordered_map<int, int> watchedKeysMap;
    inline static ControllerState controllerState = {};

    inline static void processInput();
    inline static bool internalMainLoop();

    inline static void updateFPS();

    inline static View* pointed = nullptr;
    inline static View* lit     = nullptr;
    inline static unsigned blockInputsTokens = 0; // any value > 0 means inputs are blocked
    inline static bool muteSounds            = false;

    inline static std::string commonFooter;

    inline static bool globalQuitEnabled                = false;
    inline static ActionIdentifier gloablQuitIdentifier = ACTION_NONE;
    inline static bool globalFPSToggleEnabled           = false;
    inline static size_t globalFPS                      = 60;
    inline static Time limitedFrameTime                 = 0;
    inline static Time frameStartTime                   = 0;
    inline static std::atomic<bool> frameRequested{true};  // set from any thread
    inline static bool drewLastLoop                     = false;
    inline static Time lastFrameTime                    = 0;
    inline static Time frameDeadline                    = 0;
    inline static std::atomic<bool> videoFrameRequested{false};
    inline static bool marqueeFrameRequested            = false;
    inline static bool drawingLayer                     = false;
    inline static bool drawingCovered                   = false;
    inline static bool drawingOverlays                  = false;
    inline static Time movedDeadline                    = 0;
    inline static bool layerValid                       = false;
    inline static void* layerBuffer                     = nullptr;  // NVGLUframebuffer
    inline static int layerWidth = 0, layerHeight = 0;
    inline static unsigned int layerTiles[9] = {};  // where the picture has something (NVG_DRAWN_ROWS)
    inline static std::vector<std::function<void()>> layerUnderlays;
    inline static std::vector<std::function<void(NVGcontext*)>> layerOverlays;
    static void drawViews(FrameContext* frameContext);
    static bool layerPays();
    inline static float layerCaptures   = 0.5f;  // share of picture frames that drew it again
    inline static Time layerProbeAt     = 0;
    inline static int layerProbeFrames  = 0;
    static bool drawLayer(FrameContext* frameContext);
    static void frameFromLayer(FrameContext* frameContext);
    inline static bool hintsLiteMode                    = false;

    inline static bool deactivatedBehavior = false;
    inline static bool activeEvent         = false;
    inline static Time lastActiveTime      = 0;
    inline static int deactivatedFPS       = 5; // FPS 5
    inline static int deactivatedTime      = 5000000; // 5s

    inline static View* repetitionOldFocus = nullptr;

    inline static GenericEvent globalFocusChangeEvent;
    inline static VoidEvent globalHintsUpdateEvent;
    inline static Event<InputType> globalInputTypeChangeEvent;
    inline static VoidEvent runLoopEvent;
    inline static VoidEvent exitEvent;
    inline static VoidEvent exitDoneEvent;
    inline static VoidEvent windowSizeChangedEvent;
    inline static VoidEvent windowCreationDoneEvent;
    inline static VoidEvent windowShouldCloseEvent;
    inline static Event<bool> windowFocusChangedEvent;

    inline static std::unordered_map<std::string, XMLViewCreator> xmlViewsRegister;

    static void navigate(FocusDirection direction, bool repeating);

    static void frame(bool interfaceChanged);
    static void exit();

    /**
     * Handles actions for the currently focused view and
     * the given button
     * Returns true if at least one action has been fired
     */
    static bool handleAction(ActionType type, int button, bool repeating);

    static void registerBuiltInXMLViews();

    inline static DebugLayer* debugLayer = nullptr;
};

} // namespace brls
