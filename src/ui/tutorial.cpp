#include "ui/tutorial.hpp"

#include "core/app_place.hpp"
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/button_sign.hpp"
#include "ui/icons.hpp"
#include "ui/keyboard/key_layout.hpp"
#include "ui/sketch.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>

namespace twns {

using namespace brls;

namespace {

constexpr float W = 1280, H = 720;
constexpr float MENU = 207, CHAT = 895;      // where the page and the chat begin
constexpr float CARD_W = 440, CARD_GAP = 18;  // the explaining card and its distance to the lit place
constexpr float DIM = 0.28f;                 // how much of the sketch is seen outside the lit place

struct Area {
    float x, y, w, h;
};

enum class Scene { Home, Player, Recording, Keyboard, Emotes };
enum class Side { Right, Left, Below, Above };

struct Step {
    Scene scene;
    Area lit;
    float radius;
    Side side;        // where the card goes
    const char* key;  // tutorial/<key>, tutorial/<key>_text
};

constexpr Area SORT{604, 346, 190, 42}, CARD{234, 398, 312, 250}, TAGS{284, 612, 196, 32};
constexpr Area FIELD{909, 648, 357, 58};
constexpr float KEYS_X = 400, KEYS_Y = 322;  // the keys, where the player's keyboard has them
constexpr Area KEYS{KEYS_X - 8, KEYS_Y - 8, keys::WIDTH + 16, keys::HEIGHT + 16};
const Step STEPS[] = {
    {Scene::Home, {6, 84, 195, 552}, 12, Side::Right, "menu"},
    {Scene::Home, CARD, 12, Side::Right, "card"},
    {Scene::Home, SORT, 10, Side::Above, "sort"},
    {Scene::Home, TAGS, 10, Side::Above, "tags"},
    {Scene::Home, {MENU, H - hint_strip::HEIGHT - 2, W - MENU - 2, hint_strip::HEIGHT + 2}, 6, Side::Above, "hints"},
    {Scene::Player, {380, 292, 136, 136}, 68, Side::Right, "picture"},
    {Scene::Player, {580, 8, 308, 80}, 40, Side::Below, "buttons"},
    {Scene::Player, {88, 8, 156, 80}, 40, Side::Below, "rewards"},
    {Scene::Player, {CHAT + 4, 4, W - CHAT - 8, 636}, 12, Side::Left, "chat"},
    {Scene::Player, FIELD, 12, Side::Left, "write"},
    {Scene::Keyboard, KEYS, 12, Side::Above, "keyboard"},
    {Scene::Emotes, KEYS, 12, Side::Above, "emotes"},
    {Scene::Player, {504, 8, 80, 80}, 40, Side::Below, "rewind"},
    {Scene::Recording, {258, 292, 380, 136}, 68, Side::Right, "skip"},
    {Scene::Recording, {16, 654, CHAT - 32, 58}, 12, Side::Above, "seek"},
    {Scene::Recording, {504, 8, 80, 80}, 40, Side::Below, "speed"},
};
constexpr int COUNT = sizeof(STEPS) / sizeof(STEPS[0]);

/// The sketch: the same drawing twice, dimmed and, inside the lit place, as it is.
class Sketch : public View {
public:
    int step = 0;

    void draw(NVGcontext* vg, float, float, float, float, Style, FrameContext*) override {
        const Step& s = STEPS[step];
        nvgBeginPath(vg);
        nvgRect(vg, 0, 0, W, H);
        sketch::fill(vg, a(theme::background()));
        nvgSave(vg);
        nvgGlobalAlpha(vg, DIM);
        scene(vg, s.scene, DIM);
        nvgRestore(vg);
        nvgSave(vg);
        nvgIntersectScissor(vg, s.lit.x, s.lit.y, s.lit.w, s.lit.h);
        scene(vg, s.scene, 1);
        // The corners outside the round frame are dimmed again.
        NVGcolor shade = theme::background();
        shade.a = 1 - DIM;
        nvgBeginPath(vg);
        nvgRect(vg, s.lit.x, s.lit.y, s.lit.w, s.lit.h);
        nvgRoundedRect(vg, s.lit.x, s.lit.y, s.lit.w, s.lit.h, s.radius);
        nvgPathWinding(vg, NVG_HOLE);
        sketch::fill(vg, shade);
        nvgRestore(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, s.lit.x, s.lit.y, s.lit.w, s.lit.h, s.radius);
        nvgStrokeColor(vg, a(theme::accentLight()));
        nvgStrokeWidth(vg, 3);
        nvgStroke(vg);
    }

private:
    sketch::Icons pictures;

    /// `seen` is the alpha that is set now: nanovg cannot be asked for it.
    void scene(NVGcontext* vg, Scene which, float seen) {
        switch (which) {
            case Scene::Home: home(vg, seen); break;
            case Scene::Player: player(vg, false); break;
            case Scene::Recording: player(vg, true); break;
            case Scene::Keyboard: keyboard(vg, false); break;
            case Scene::Emotes: keyboard(vg, true); break;
        }
    }

    // Blocks of one colour are one drawing.
    static void blocks(NVGcontext* vg, NVGcolor color, std::initializer_list<Area> list, float radius) {
        nvgBeginPath(vg);
        for (auto& b : list) nvgRoundedRect(vg, b.x, b.y, b.w, b.h, radius);
        sketch::fill(vg, color);
    }

    void home(NVGcontext* vg, float seen) {
        blocks(vg, theme::background(), {{0, 0, W, H}}, 0);
        blocks(vg, theme::surface(), {{0, 0, MENU, H}}, 0);
        blocks(vg, theme::raised(), {{10, 90, 187, 50}}, 0);
        pictures.draw(vg, place::LOGO, MENU / 2, 48, 150, 57);
        const std::pair<const char*, const char*> entries[] = {{"home", "nav/home"}, {"heart", "nav/following"}, {"grid", "nav/browse"},
                                                               {"search", "nav/search"}, {"gamepad", "nav/guide"}, {"settings", "nav/settings"}};
        for (int i = 0; i < 6; i++) {
            float y = i < 4 ? 115 + i * 54 : 555 + (i - 4) * 54;
            pictures.draw(vg, entries[i].first, 40, y, 24, 24, theme::text());
            sketch::line(vg, tr(entries[i].second), 66, y, 21, theme::text());
        }
        // The big picture, the channel beside it, the cards.
        blocks(vg, theme::raised(), {{240, 28, 540, 300}, {240, 404, 300, 170}, {556, 404, 300, 170}, {872, 404, 300, 170}, {1188, 404, 300, 170}}, 8);
        blocks(vg, theme::accent(), {{804, 236, 190, 52}}, 8);
        nvgBeginPath(vg);
        nvgCircle(vg, 838, 110, 36);
        for (float x : {258.0f, 574.0f, 890.0f, 1206.0f}) nvgCircle(vg, x, 594, 15);
        sketch::fill(vg, theme::pill());
        std::initializer_list<Area> names = {{890, 92, 160, 14},  {890, 118, 100, 10}, {804, 172, 330, 14}, {804, 200, 240, 10}, {244, 360, 340, 14},
                                             {284, 584, 190, 12}, {600, 584, 210, 12}, {916, 584, 170, 12}, {1232, 584, 190, 12}};
        blocks(vg, theme::faint(), names, 5);
        blocks(vg, theme::pill(), {{1010, 236, 110, 52}, {608, 350, 182, 34}}, 8);
        blocks(vg, theme::pill(), {{288, 616, 92, 24}, {388, 616, 88, 24}, {600, 616, 100, 24}, {916, 616, 96, 24}, {1232, 616, 90, 24}}, 12);
        sketch::line(vg, tr("sort/recommended"), 699, 367, 17, theme::text(), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        sketch::line(vg, tr("tutorial/tag_1"), 334, 628, 15, theme::text(), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        sketch::line(vg, tr("tutorial/tag_2"), 432, 628, 15, theme::text(), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        pictures.draw(vg, "play", 390, 489, 44, 44, theme::text());
        // The strip of button hints, as it is drawn by hint_strip.
        const float top = H - hint_strip::HEIGHT, middle = top + hint_strip::HEIGHT / 2;
        NVGcolor plate = theme::strip();
        plate.a = hint_strip::plateAlpha();
        blocks(vg, plate, {{MENU, top, W - MENU, hint_strip::HEIGHT}}, 0);
        const std::pair<const char*, std::string> hints[] = {{"B", tr("nav/menu")}, {"Y", tr("common/refresh")}, {"A", tr("common/choose")}};
        float x = W - 20;
        nvgSave(vg);
        nvgGlobalAlpha(vg, seen * hint_strip::buttonsAlpha());
        for (auto& [letter, label] : hints) {
            sketch::font(vg, 15, theme::text(), NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
            x -= nvgTextBounds(vg, 0, 0, label.c_str(), nullptr, nullptr);
            nvgText(vg, x, middle, label.c_str(), nullptr);
            x -= 16.5f;
            nvgBeginPath(vg);
            nvgCircle(vg, x, middle, 9.5f);
            sketch::fill(vg, theme::text());
            button_sign::draw(vg, {{letter, x, middle, button_sign::heightIn(9.5f)}}, theme::strip());
            x -= 29.5f;
        }
        nvgRestore(vg);
    }

    void player(NVGcontext* vg, bool recording) {
        blocks(vg, nvgRGB(38, 38, 44), {{0, 0, CHAT, H}}, 0);  // the video
        blocks(vg, theme::surface(), {{CHAT, 0, W - CHAT, H}}, 0);
        blocks(vg, nvgRGB(8, 8, 10), {{0, 572, CHAT, H - 572}}, 0);
        nvgBeginPath(vg);
        for (float x : {52.0f, 128.0f, 204.0f, 544.0f, 620.0f, 696.0f, 772.0f, 844.0f}) nvgCircle(vg, x, 48, 32);
        nvgCircle(vg, 448, 360, 52);
        if (recording)
            for (float x : {318.0f, 578.0f}) nvgCircle(vg, x, 360, 42);
        sketch::fill(vg, nvgRGB(12, 12, 15));
        const NVGcolor white = nvgRGB(255, 255, 255);
        nvgBeginPath(vg);
        nvgMoveTo(vg, 58, 36);
        nvgLineTo(vg, 46, 48);
        nvgLineTo(vg, 58, 60);
        nvgStrokeColor(vg, white);
        nvgStrokeWidth(vg, 4);
        nvgStroke(vg);
        pictures.draw(vg, "rewards", 128, 48, 41, 41);
        blocks(vg, white, {{188, 51, 7, 11}, {200, 43, 7, 19}, {212, 35, 7, 27}}, 2);
        icons::reload(vg, 620, 48, 14, 4, white, true);
        if (recording) {
            sketch::line(vg, tr("player/speed", "1"), 544, 49, 24, white, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            icons::reload(vg, 318, 360, 22, 4, white, false);
            icons::reload(vg, 578, 360, 22, 4, white, true);
            sketch::line(vg, "10", 318, 361, 22, white, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            sketch::line(vg, "20", 578, 361, 22, white, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        } else {
            pictures.draw(vg, "rewind", 544, 48, 42, 42);
        }
        pictures.draw(vg, "volume_on", 696, 51, 45, 45);
        pictures.draw(vg, "chat", 772, 48, 45, 45);
        pictures.draw(vg, "settings", 844, 48, 37, 37);
        blocks(vg, white, {{429, 336, 13, 48}, {455, 336, 13, 48}}, 0);
        nvgBeginPath(vg);
        nvgCircle(vg, recording ? 60 : 80, recording ? 614 : 640, recording ? 32 : 46);
        sketch::fill(vg, theme::pill());
        const float words = recording ? 108 : 152, lines = recording ? 592 : 612;
        blocks(vg, theme::faint(), {{words, lines, 220, 14}, {words, lines + 32, 420, 14}}, 5);
        if (recording) seekBar(vg);
        messages(vg, CHAT + 18, 24, 8);
        icons::move(vg, W - 32, 32, 14, 2.4f, theme::text());
        blocks(vg, theme::pill(), {{FIELD.x + 4, FIELD.y + 4, FIELD.w - 8, FIELD.h - 8}}, 8);
        sketch::line(vg, tr("player/chat_send_hint"), FIELD.x + 22, FIELD.y + FIELD.h / 2, 20, theme::muted());
    }

    /// Messages: a coloured name and the text after and under it.
    static void messages(NVGcontext* vg, float x, float y, int count) {
        nvgBeginPath(vg);
        for (int i = 0; i < count; i++) nvgRoundedRect(vg, x, y + i * 76, 70 + i * 37 % 50, 14, 5);
        sketch::fill(vg, theme::accentLight());
        nvgBeginPath(vg);
        for (int i = 0; i < count; i++) {
            nvgRoundedRect(vg, x + 82 + i * 37 % 50, y + i * 76, 150 + i * 53 % 70, 14, 5);
            nvgRoundedRect(vg, x, y + 26 + i * 76, 180 + i * 71 % 140, 14, 5);
        }
        sketch::fill(vg, theme::faint());
    }

    /// The bar of a rewound stream, as the player's SeekBar, and the way back beside it.
    static void seekBar(NVGcontext* vg) {
        constexpr float LEFT = 36, WIDTH = 660, KNOB = 470, Y = 672;
        blocks(vg, theme::track(), {{LEFT, Y - 3, WIDTH, 6}}, 3);
        blocks(vg, theme::mediaAccent(), {{LEFT, Y - 3, KNOB, 6}}, 3);
        nvgBeginPath(vg);
        nvgCircle(vg, LEFT + KNOB, Y, 9);
        sketch::fill(vg, theme::mediaText());
        sketch::line(vg, "1:24:10", LEFT, Y + 22, 16, theme::mediaText());
        sketch::line(vg, "−0:34:05", LEFT + WIDTH, Y + 22, 16, theme::mediaText(), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
        blocks(vg, theme::pill(), {{716, 662, 150, 42}}, 21);
        sketch::line(vg, "● " + tr("player/to_live"), 791, 683, 18, theme::text(), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    }

    /// The keyboard beside the video and the chat; with `emotes`, its other page.
    void keyboard(NVGcontext* vg, bool emotes) {
        blocks(vg, theme::background(), {{0, 0, W, H}}, 0);
        blocks(vg, nvgRGB(38, 38, 44), {{0, 0, 384, 216}}, 0);  // the video
        blocks(vg, theme::surface(), {{0, 216, 384, H - 216}}, 0);
        messages(vg, 16, 240, 6);
        sketch::line(vg, tr("player/write_title"), KEYS_X, 35, 25, theme::text());
        blocks(vg, theme::surface(), {{KEYS_X, 74, keys::WIDTH, 236}}, 12);
        nvgBeginPath(vg);
        nvgCircle(vg, 1178, 36, 26);
        nvgCircle(vg, 1242, 36, 26);
        sketch::fill(vg, theme::pill());
        icons::moveAside(vg, 1178, 36, 11, 3, theme::text());
        icons::cross(vg, 1242, 36, 8, 3, theme::text());

        if (keyRows.empty()) {
            keyRows = keys::rows(letterPage(), true);
            emoteKeys = keys::rows(keys::Page::Emotes, true);
        }
        for (auto& row : emotes ? emoteKeys : keyRows)
            for (auto& k : row) drawKey(vg, k);
        if (emotes) emoteList(vg);
    }

    std::vector<std::vector<keys::Key>> keyRows, emoteKeys;

    static keys::Page letterPage() { return english() ? keys::Page::English : keys::Page::Ukrainian; }

    static void drawKey(NVGcontext* vg, const keys::Key& k) {
        using keys::Kind;
        const float x = KEYS_X + k.x, y = KEYS_Y + k.y, cx = x + k.w / 2, cy = y + k.h / 2;
        const bool typed = k.kind == Kind::Text || k.kind == Kind::Space, submit = k.kind == Kind::Submit;
        blocks(vg, submit ? theme::accent() : typed ? theme::pill() : theme::raised(), {{x, y, k.w, k.h}}, 8);
        const NVGcolor color = submit ? theme::onAccent() : theme::text();
        const bool ukrainian = letterPage() == keys::Page::Ukrainian;
        auto word = [&](const std::string& text, float size) { sketch::line(vg, text, cx, cy, size, color, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE); };
        switch (k.kind) {
            case Kind::Text:
                word(k.text, 34);
                if (!k.variants.empty())
                    sketch::line(vg, k.variants[0], x + k.w - 7, y + 13, 18, theme::muted(), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
                break;
            case Kind::Shift: icons::shift(vg, cx, cy, 14, 3, color, false, false); break;
            case Kind::Erase: icons::backspace(vg, cx, cy, 17, 3, color); break;
            case Kind::Space:
                nvgBeginPath(vg);
                nvgMoveTo(vg, cx - 13, cy - 3);
                nvgLineTo(vg, cx - 13, cy + 5);
                nvgLineTo(vg, cx + 13, cy + 5);
                nvgLineTo(vg, cx + 13, cy - 3);
                nvgStrokeColor(vg, color);
                nvgStrokeWidth(vg, 3);
                nvgStroke(vg);
                break;
            case Kind::Symbols: word("#+=", 24); break;
            case Kind::Letters: word(ukrainian ? "АБВ" : "ABC", 24); break;
            case Kind::Language: word(ukrainian ? "УКР" : "ENG", 24); break;
            case Kind::Emotes: icons::smile(vg, cx, cy, 14, 3, color); break;
            case Kind::Submit: icons::send(vg, cx, cy, 15, color); break;
        }
    }

    // The tabs and the emotes under them, sized as in EmotePicker.
    static void emoteList(NVGcontext* vg) {
        constexpr float TAB = keys::EMOTE_TAB_W, TILE = 80, STEP = 92, LEFT = KEYS_X + 24, TOP = KEYS_Y + 70;
        const char* names[] = {"keyboard/emotes_favourites", "keyboard/emotes_channel", "keyboard/emotes_twitch", "keyboard/emotes_7tv", "keyboard/emotes_emoji"};
        for (int i = 0; i < keys::EMOTE_TABS; i++) {
            const float x = KEYS_X + i * (TAB + keys::GAP);
            blocks(vg, i != 1 ? theme::raised() : theme::accent(), {{x, KEYS_Y, TAB, keys::DIGIT_HEIGHT}}, 8);
            sketch::line(vg, tr(names[i]), x + TAB / 2, KEYS_Y + keys::DIGIT_HEIGHT / 2, 22, i != 1 ? theme::text() : theme::onAccent(),
                         NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        }
        nvgBeginPath(vg);
        for (int i = 0; i < 27; i++) nvgRoundedRect(vg, LEFT + i % 9 * STEP, TOP + i / 9 * STEP, TILE, TILE, 8);
        sketch::fill(vg, theme::raised());
        for (int i = 0; i < 27; i++) icons::smile(vg, LEFT + i % 9 * STEP + TILE / 2, TOP + i / 9 * STEP + TILE / 2, 21, 3, theme::muted());
    }
};

class TutorialView : public Box {
public:
    TutorialView() : Box(Axis::COLUMN) {
        setWidth(W);
        setHeight(H);
        picture = new Sketch();
        picture->setPositionType(PositionType::ABSOLUTE);
        picture->setWidth(W);
        picture->setHeight(H);
        addView(picture);

        card = new Box(Axis::COLUMN);
        card->setPositionType(PositionType::ABSOLUTE);
        card->setWidth(CARD_W);
        card->setPadding(8, 8, 20, 24);
        card->setCornerRadius(14);
        card->setBackgroundColor(theme::raised());
        auto* head = hbox();
        head->setAlignItems(AlignItems::CENTER);
        title = makeLabel(" ", 24, theme::text());
        title->setGrow(1);
        title->setShrink(1);
        head->addView(title);
        auto* cross = new CloseCross([this]() { close(); });
        cross->setShrink(0);
        head->addView(cross);
        card->addView(head);
        text = makeLabel(" ", 19, theme::text(), false);
        text->setLineHeight(1.35f);
        text->setMarginRight(16);
        card->addView(text);
        auto* buttons = hbox();
        buttons->setAlignItems(AlignItems::CENTER);
        buttons->setJustifyContent(JustifyContent::SPACE_BETWEEN);
        buttons->setMargins(18, 16, 0, 0);
        back = new PillButton(tr("common/back"));
        back->onClick([this]() { show(picture->step - 1); });
        place = makeLabel(" ", 17, theme::muted());
        next = new PillButton(tr("tutorial/next"), true);
        next->onClick([this]() {
            if (picture->step + 1 < COUNT) show(picture->step + 1);
            else close();
        });
        buttons->addView(back);
        buttons->addView(place);
        buttons->addView(next);
        card->addView(buttons);
        addView(card);
        registerAction(tr("tutorial/close"), BUTTON_B, [this](View*) {
            close();
            return true;
        }, false, false, SOUND_BACK);
        show(0);
    }

    View* getDefaultFocus() override { return next; }

    void onLayout() override {
        Box::onLayout();
        placeCard();
    }

private:
    Sketch* picture;
    Box* card = nullptr;
    Label* title;
    Label* text;
    Label* place;
    PillButton* back;
    PillButton* next = nullptr;
    bool closing = false;

    void show(int step) {
        const Step& s = STEPS[step];
        picture->step = step;
        title->setText(tr(std::string("tutorial/") + s.key));
        text->setText(tr(std::string("tutorial/") + s.key + "_text"));
        place->setText(tr("tutorial/step", std::to_string(step + 1), std::to_string(COUNT)));
        next->setText(tr(step + 1 < COUNT ? "tutorial/next" : "tutorial/done"));
        if (step == 0 && Application::getCurrentFocus() == back) Application::giveFocus(next);
        back->setVisibility(step ? Visibility::VISIBLE : Visibility::INVISIBLE);
        back->setFocusable(step > 0);
        placeCard();
        Application::requestFrame();
    }

    // Beside the lit place, within the screen.
    void placeCard() {
        if (!card || !next) return;
        const Step& s = STEPS[picture->step];
        float h = card->getHeight();
        float x = s.lit.x + s.lit.w / 2 - CARD_W / 2, y = s.lit.y + s.lit.h / 2 - h / 2;
        if (s.side == Side::Right) x = s.lit.x + s.lit.w + CARD_GAP;
        if (s.side == Side::Left) x = s.lit.x - CARD_GAP - CARD_W;
        if (s.side == Side::Below) y = s.lit.y + s.lit.h + CARD_GAP;
        if (s.side == Side::Above) y = s.lit.y - CARD_GAP - h;
        x = std::round(std::clamp(x, 20.0f, W - 20 - CARD_W));
        y = std::round(std::clamp(y, 20.0f, std::max(20.0f, H - 20 - h)));
        if (x == cardX && y == cardY) return;  // setting it lays the screen out again
        cardX = x;
        cardY = y;
        card->setPositionLeft(x);
        card->setPositionTop(y);
    }
    float cardX = -1, cardY = -1;

    void close() {
        if (closing) return;
        closing = true;
        brls::sync([]() { Application::popActivity(); });
    }
};

}  // namespace

View* TutorialActivity::createContentView() { return new TutorialView(); }

void TutorialActivity::openOnce() {
    auto& settings = Settings::instance();
    if (settings.get<bool>(key::TUTORIAL_SHOWN, false)) return;
    settings.set<bool>(key::TUTORIAL_SHOWN, true);
    Application::pushActivity(new TutorialActivity());
}

}  // namespace twns
