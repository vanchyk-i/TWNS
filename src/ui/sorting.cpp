#include "ui/sorting.hpp"

#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "core/watch_stats.hpp"
#include "ui/hint_strip.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace twns {

using namespace brls;

namespace {

class IconView : public View {
public:
    explicit IconView(SortIcon kind, float size = 22) : kind(kind) {
        setWidth(size);
        setHeight(size);
        setFocusable(false);
    }
    SortIcon kind;
    NVGcolor color = theme::focus();
    View* hitTest(Point) override { return nullptr; }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgStrokeColor(vg, a(color));
        nvgFillColor(vg, a(color));
        nvgStrokeWidth(vg, 2);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        float cx = x + w / 2, cy = y + h / 2, s = w / 2;
        switch (kind) {
            case SortIcon::Sparkle: {
                // A four-pointed star and a small one at its top right.
                auto star = [&](float px, float py, float r) {
                    float k = r * 0.28f;
                    nvgBeginPath(vg);
                    nvgMoveTo(vg, px, py - r);
                    nvgQuadTo(vg, px + k, py - k, px + r, py);
                    nvgQuadTo(vg, px + k, py + k, px, py + r);
                    nvgQuadTo(vg, px - k, py + k, px - r, py);
                    nvgQuadTo(vg, px - k, py - k, px, py - r);
                    nvgClosePath(vg);
                };
                star(cx - s * 0.12f, cy + s * 0.12f, s * 0.78f);
                nvgStroke(vg);
                star(cx + s * 0.62f, cy - s * 0.62f, s * 0.3f);
                nvgFill(vg);
                break;
            }
            case SortIcon::Ascending:
            case SortIcon::Descending: {
                // An arrow on the left, three bars on the right (short to long when ascending).
                bool down = kind == SortIcon::Descending;
                float ax = x + w * 0.22f;
                nvgBeginPath(vg);
                nvgMoveTo(vg, ax, y + h * 0.15f);
                nvgLineTo(vg, ax, y + h * 0.85f);
                if (down) {
                    nvgMoveTo(vg, ax - w * 0.16f, y + h * 0.68f);
                    nvgLineTo(vg, ax, y + h * 0.85f);
                    nvgLineTo(vg, ax + w * 0.16f, y + h * 0.68f);
                } else {
                    nvgMoveTo(vg, ax - w * 0.16f, y + h * 0.32f);
                    nvgLineTo(vg, ax, y + h * 0.15f);
                    nvgLineTo(vg, ax + w * 0.16f, y + h * 0.32f);
                }
                float bx = x + w * 0.5f;
                for (int i = 0; i < 3; i++) {
                    float len = w * (down ? 0.48f - i * 0.14f : 0.2f + i * 0.14f);
                    float by = y + h * (0.22f + i * 0.28f);
                    nvgMoveTo(vg, bx, by);
                    nvgLineTo(vg, bx + len, by);
                }
                nvgStroke(vg);
                break;
            }
            case SortIcon::Live:
                nvgBeginPath(vg);
                nvgCircle(vg, cx, cy, s * 0.32f);
                nvgFillColor(vg, a(theme::live()));
                nvgFill(vg);
                nvgBeginPath(vg);
                nvgCircle(vg, cx, cy, s * 0.7f);
                nvgStroke(vg);
                break;
            case SortIcon::Default:
                nvgBeginPath(vg);
                for (int i = 0; i < 3; i++) {
                    float by = y + h * (0.25f + i * 0.25f);
                    nvgMoveTo(vg, x + w * 0.18f, by);
                    nvgLineTo(vg, x + w * 0.82f, by);
                }
                nvgStroke(vg);
                break;
        }
    }
};

// The menu: a dimmed screen with a card of rows; the chosen row has a tick.
class SortMenu : public Box {
public:
    SortMenu(const std::vector<SortChoice>& choices, const std::string& current, std::function<void(int)> chosen)
        : Box(Axis::COLUMN) {
        setWidthPercentage(100);
        setHeightPercentage(100);
        setJustifyContent(JustifyContent::CENTER);
        setAlignItems(AlignItems::CENTER);
        setBackgroundColor(theme::dim());
        auto* card = new Box(Axis::COLUMN);
        card->setWidth(560);
        card->setPadding(10, 10, 10, 10);
        card->setBackgroundColor(theme::sheet());
        card->setCornerRadius(16);
        View* first = nullptr;
        for (size_t i = 0; i < choices.size(); i++) {
            auto& c = choices[i];
            auto* row = new Box(Axis::ROW);
            row->setFocusable(true);
            row->setAlignItems(AlignItems::CENTER);
            row->setPadding(14, 16, 14, 16);
            row->setCornerRadius(10);
            row->setHighlightCornerRadius(10);
            row->setHideHighlightBackground(true);
            if (c.value == current) row->setBackgroundColor(theme::pill());
            View* icon;
            if (c.picture.empty()) {
                icon = new IconView(c.icon);
            } else {
                constexpr float SIZE = 24;
                auto* image = new Image();
                image->setImageFromRes("icons/" + c.picture + ".png");
                image->setWidth(SIZE);
                image->setHeight(SIZE);
                icon = image;
            }
            icon->setMarginRight(16);
            row->addView(icon);
            auto* texts = new Box(Axis::COLUMN);
            texts->setGrow(1);
            texts->setShrink(1);
            texts->addView(makeLabel(c.label, 20, theme::text()));
            if (!c.note.empty()) {
                auto* note = makeLabel(c.note, 16, theme::muted(), false);
                note->setMarginTop(6);
                texts->addView(note);
            }
            row->addView(texts);
            if (c.value == current) row->addView(makeLabel("✓", 20, theme::text()));
            row->registerClickAction([chosen, i](View*) {
                Application::popActivity();
                brls::sync([chosen, i]() { chosen((int)i); });
                return true;
            });
            row->addGestureRecognizer(new TapGestureRecognizer(row));
            card->addView(row);
            if (!first || c.value == current) first = row;
        }
        addView(card);
        focus = first;
        registerAction(tr("common/cancel"), BUTTON_B, [](View*) {
            Application::popActivity();
            return true;
        }, false, false, SOUND_BACK);
        // A tap outside the card closes the menu.
        setPointing(Pointing::NOT_POINTED);
        addGestureRecognizer(new TapGestureRecognizer([](TapGestureStatus st, Sound*) {
            if (st.state == GestureState::END) Application::popActivity();
        }));
    }
    bool isTranslucent() override { return true; }
    View* focus = nullptr;
};

}  // namespace

void openChoices(const std::vector<SortChoice>& choices, const std::string& current, std::function<void(int)> chosen) {
    auto* menu = new SortMenu(choices, current, std::move(chosen));
    Application::pushActivity(new Activity(menu));
    if (menu->focus) Application::giveFocus(menu->focus);
}

SortButton::SortButton(std::string settingsKey, std::vector<SortChoice> list, std::string fallback,
                       std::function<void(const std::string&)> onChanged)
    : Box(Axis::ROW), key(std::move(settingsKey)), choices(std::move(list)), changed(std::move(onChanged)) {
    current = Settings::instance().get<std::string>(key, fallback);
    if (std::none_of(choices.begin(), choices.end(), [&](const SortChoice& c) { return c.value == current; }))
        current = fallback;
    setFocusable(false);  // touch only; buttons use X (see attach)
    setAlignItems(AlignItems::CENTER);
    pill = new Box(Axis::ROW);
    pill->setAlignItems(AlignItems::CENTER);
    pill->setPadding(8, 14, 8, 12);
    pill->setCornerRadius(8);
    pill->setBackgroundColor(theme::pill());
    icon = new IconView(SortIcon::Default, 20);
    icon->setMarginRight(10);
    pill->addView(icon);
    label = makeLabel("", 16, theme::text());
    pill->addView(label);
    pill->addGestureRecognizer(new TapGestureRecognizer(pill, [this]() { open(); }));
    addView(pill);
    hint = makeLabel(tr("sort/press_x"), 16, theme::muted());
    hint->setMarginLeft(12);
    hint->setVisibility(Visibility::GONE);
    addView(hint);
    show();
}

SortButton::~SortButton() {
    if (watching) {
        Application::getGlobalFocusChangeEvent()->unsubscribe(focusWatch);
        Application::getGlobalInputTypeChangeEvent()->unsubscribe(inputWatch);
    }
}

void SortButton::attach(View* sorted) {
    area = sorted;
    area->registerAction(tr("sort/action"), BUTTON_X, [this](View*) {
        open();
        return true;
    });
    focusWatch = Application::getGlobalFocusChangeEvent()->subscribe([this](View* v) { focusMoved(v); });
    // A touch hides the cursor: the note goes with it.
    inputWatch = Application::getGlobalInputTypeChangeEvent()->subscribe([this](InputType) { showHint(); });
    watching = true;
}

void SortButton::focusMoved(View* focus) {
    bool inside = false;
    for (View* v = focus; v; v = v->getParent())
        if (v == area) {
            inside = true;
            break;
        }
    focusInside = inside;
    showHint();
}

void SortButton::showHint() {
    bool show = focusInside && !hint_strip::on() && Application::getInputType() != InputType::TOUCH;
    if (show) hint->setText(tr("sort/press_x"));
    hint->setVisibility(show ? Visibility::VISIBLE : Visibility::GONE);
}

void SortButton::open() {
    openChoices(choices, current, [this](int i) {
        current = choices[i].value;
        Settings::instance().set<std::string>(key, current);
        show();
        if (changed) changed(current);
    });
}

void SortButton::show() {
    for (auto& c : choices)
        if (c.value == current) {
            label->setText(c.label);
            static_cast<IconView*>(icon)->kind = c.icon;
        }
}

std::vector<SortChoice> liveSortChoices() {
    return {
        {"recommended", tr("sort/recommended"), tr("sort/recommended_note"), SortIcon::Sparkle},
        {"viewers_asc", tr("sort/viewers_asc"), "", SortIcon::Ascending},
        {"viewers_desc", tr("sort/viewers_desc"), "", SortIcon::Descending},
    };
}

void sortStreams(std::vector<twitch::Stream>& streams, const std::string& order) {
    if (order == "viewers_asc") {
        std::stable_sort(streams.begin(), streams.end(), [](auto& a, auto& b) { return a.viewers < b.viewers; });
    } else if (order == "recommended") {
        std::map<std::string, double> score;
        for (auto& s : streams) score[s.userLogin] = watch_stats::score(s.userLogin);
        std::stable_sort(streams.begin(), streams.end(), [&](auto& a, auto& b) {
            double sa = score[a.userLogin], sb = score[b.userLogin];
            return sa != sb ? sa > sb : a.viewers > b.viewers;
        });
    } else {
        std::stable_sort(streams.begin(), streams.end(), [](auto& a, auto& b) { return a.viewers > b.viewers; });
    }
}

Box* headingWithSort(Label* title, SortButton* button) {
    auto* row = new Box(Axis::ROW);
    row->setAlignItems(AlignItems::CENTER);
    row->addView(title);
    button->setMarginLeft(16);
    row->addView(button);
    return row;
}

}  // namespace twns
