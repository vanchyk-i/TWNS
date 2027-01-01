# TWNS

Twitch client for Nintendo Switch homebrew: C++17, a borealis fork (`library/borealis`), nanovg, mpv 0.36 with FFmpeg 7.1, libnx. The interface is in Ukrainian or English: every text lives in `resources/i18n/uk/twns.json` and in its `en-US` twin, none in the code.

## Specification

`docs/spec/README.md` (Ukrainian): what each section of the app does, what was decided, what is untested. Read the file of the section you change, not all of them. A change of behaviour updates that file in the same commit.

## Where things are

| Looking for | File |
|---|---|
| Start, main loop, exit | `src/main.cpp` |
| Settings keys and storage | `src/core/settings.*` |
| The two apps, TWNS and «TWNS тест»: folders, logo | `src/core/app_place.hpp` |
| Changes out of a release's text | `src/core/release_notes.hpp` (test: `tests/release_notes_test.cpp`) |
| Endless lists | `src/ui/portions.hpp`, `CardRow` and `CardGrid` in `src/ui/widgets.*` |
| Languages of streams | `src/core/stream_languages.*` |
| Translations, number formats | `src/core/i18n.*` |
| Log, memory and frame statistics | `src/core/log.*`, `src/core/sysstats.*`; is the main loop stuck: `src/core/loop_watch.hpp` (test: `tests/loop_watch_test.cpp`); the first 30 s of the first stream, request by request: `src/core/opening_trace.*`, addresses without keys: `src/core/short_address.hpp` (test: `tests/short_address_test.cpp`) |
| Background work | `src/core/tasks.*`, `src/ui/fetch.hpp` (work in the background, result on the UI thread) |
| Update check, sending logs | `src/core/github.*`, `src/ui/updates.*`, `src/ui/send_logs.cpp` |
| First screen, language | `src/ui/language_activity.*`; how to hold the Joy-Con: `src/ui/grip_activity.*` |
| Sign in (official app and Twitch's TV app) | `src/twitch/auth.*`, `src/ui/login_activity.*` |
| Official Twitch API (streams, channels, search) | `src/twitch/helix.*` |
| Twitch's internal API client | `src/twitch/gql.*` |
| Chat history, replies, person data, rules, live search, following a channel | `src/twitch/social.*` |
| Channel points and rewards | `src/twitch/points.*`, `src/ui/rewards_view.*` |
| Chat connection | `src/twitch/chat.*`; Twitch's notices in our words: `src/twitch/chat_notice.hpp`, who may not write at all: `src/twitch/chat_access.hpp` (test of both: `tests/chat_notice_test.cpp`), its window: `src/ui/chat_rules.*`; redeemed rewards and raids (Hermes): `src/twitch/chat_rewards_feed.cpp` |
| Following a raid | `src/ui/player_raid.cpp`, the event: `src/twitch/raid.hpp` (test: `tests/raid_test.cpp`) |
| Stream addresses and qualities | `src/twitch/playback.*` |
| mpv, sound filters | `src/player/mpv_player.*` |
| Blur of the video under the chat | `src/player/video_blur.*` |
| Low latency, live pieces | `src/player/low_latency.*`; Twitch's "now" and lateness: `src/player/broadcast_clock.hpp` (test: `tests/broadcast_clock_test.cpp`) |
| Docked or handheld, separate values | `src/core/dock.*`, `Settings::isPerMode`; the sound for headphones: `src/core/sound_output.*` |
| Strip of button hints | `src/ui/hint_strip.*` (a screen gives its place with `HintedScreen`) |
| «Керування» page, tutorial | `src/ui/page_guide.cpp`, `src/ui/tutorial.*`, drawing helpers `src/ui/sketch.hpp` |
| Arrows between scattered controls | `Box::setFocusByPlace` (borealis), `nearestFocus` in `application.cpp` |
| Sidebar, tabs, round buttons at the top | `src/ui/main_activity.*` |
| Pages | `src/ui/page_{home,following,browse,search,settings}.cpp`, `src/ui/channel_activity.*` |
| Player screen, rewind, overlay, statistics | `src/ui/player_activity.*`, parts in `src/ui/player_widgets.hpp` |
| Speed of a recording | `src/ui/player_speed.*`, the slider: `src/ui/choice_slider.hpp` |
| Player settings and side panel | `src/ui/player_settings.cpp` |
| Writing, replies, message menu, history in the player | `src/ui/player_chat.cpp` |
| Chat panel / one message | `src/ui/chat_view.*` / `src/ui/chat_line.*` |
| Emote pictures, 7TV, badges, GIFs | `src/ui/emotes.*`, `src/ui/emote_catalog.*`, `src/ui/seventv_cosmetics.*` |
| On-screen keyboard | `src/ui/keyboard/` (`keyboard_pane` is the whole, `key_grid`, `key_layout`, `edit_buffer` (test: `tests/edit_buffer_test.cpp`), `text_field`, `emote_picker` its parts) |
| Panel beside the keyboard | `src/ui/side_list.*`, `src/ui/search_panel.*`, `src/ui/tag_cloud.*` |
| Filter of tags and categories | `src/core/tag_filter.*`, `src/ui/tag_cloud.*` |
| Joy-Con cursor | `src/core/motion_pointer.*` (maths) and `src/core/wrist_lesson.*` («Навчити під руку»; test of both: `tests/motion_pointer_test.cpp`), the lesson's screen `src/ui/wrist_lesson_activity.*`, `src/core/even_motion.*` (drawing it at even times, test: `tests/even_motion_test.cpp`), `src/core/steady_press.*` (still around a press, test: `tests/steady_press_test.cpp`), `src/ui/motion_cursor.*` (sensors, drawing, buttons), `Application::pointAt/scrollAt` (borealis) |
| Recording of Joy-Con movement | `src/ui/motion_recorder.*` (the steps on the screen), `src/core/motion_record.*` (the file); in short, in the usual log: `src/core/motion_trace.hpp` (test: `tests/motion_trace_test.cpp`) |
| Letters and signs on pictures of buttons | `src/ui/button_sign.*`; pictures of buttons inside texts ("[ZR]" in the translations): `src/core/button_names.*`, glyphs made by `scripts/font/button_glyphs.py` |
| Settings lists | `src/ui/settings_items.*` (items), `src/ui/settings_list.*` (view) |
| Colours | `src/ui/theme.*`: take every colour from there |
| Shared views, dialogs, toasts, cards | `src/ui/widgets.*`, `src/ui/sheet.*`, `src/ui/icons.*`, `src/ui/theme.hpp` |
| Files kept on the card (pictures, lists) | `src/core/disk_cache.*`; the list of them, so that the card is not asked file by file: `src/core/cache_index.*` (test: `tests/cache_index_test.cpp`) |
| Sound processing in both settings | `src/ui/audio_settings.cpp` |
| Downloaded pictures | `src/ui/image_loader.*`, `RemoteImage` in `src/ui/widgets.*` |

## Build

Switch, in the devkitPro image that has the patched FFmpeg and mpv (`scripts/switch/build-deps.sh` makes them):

    sudo docker run --rm --network host -v $PWD:/src -w /src -e JOBS=8 twns-dev:9 bash build-switch.sh

The result is `build_switch/TWNS.nro`. With `-e TEST=1` it is «TWNS тест», `build_switch_test/TWNS.nro` (published as `TWNS-test.nro` in the branch `test`). Check it is new: `strings build_switch/TWNS.nro | grep TWNS/<version>`.

Desktop, for looking at screens:

    cmake -S . -B build_desktop -G Ninja -DPLATFORM_DESKTOP=ON -DUSE_SDL2=ON -DUSE_SYSTEM_SDL2=ON && ninja -C build_desktop
    cd build_desktop && TWNS_DEMO=1 ./TWNS        # made-up data, no network needed for the pages

New `.cpp` files are found by a glob: run cmake again after adding one. The version is in `CMakeLists.txt` (`VERSION_*`).

## Rules

- Before changing code, map it with Graphify (`vanchyk-i/TWNS`): where a symbol is defined, who calls it, what a change touches. Make it the first item of the task list. Text search is for literal strings and translation keys, and for commits not pushed yet.
- Never: `thread_local`, `std::thread::detach`, `svcExitProcess`, clock changes through `clkrst`, synchronous mpv calls on the UI thread, a new texture per emote frame. Each of these has crashed or frozen the console.
- No access token in the code or the build. The one for sending logs is read from `token.txt` in the app's folder on the card (`github::hasToken()`). Tools for reports are visible only with it: `Надіслати журнал`.
- Network calls block: use `fetch(alive, work, done)`. A view that starts one owns an `AliveToken`.
- The card is never asked about many files one by one, and never for long at once: that stalls the network too. What lies in the cache: `core/cache_index`.
- A view must not be deleted inside its own handler: wrap that in `brls::sync`.
- `onLayout` can run while a constructor is still adding children: check pointers.
- The screen is drawn only when something asks: `Application::requestFrame()` for animations.
- Every action works with touch and with buttons.
- One commit per change.
- Nothing about people, accounts or conversations goes into the repository.
