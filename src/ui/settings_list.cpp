#include "ui/settings_list.hpp"

#include "ui/choice_slider.hpp"
#include "core/dock.hpp"
#include "core/button_names.hpp"
#include "core/i18n.hpp"
#include "core/settings.hpp"
#include "ui/hint_strip.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace twns {

using namespace brls;

namespace {

constexpr float DIVIDER_ALPHA = 22 / 255.0f;

class Switch : public View {
public:
    explicit Switch(bool on) : on(on) {
        setWidth(42);
        setHeight(24);
        setFocusable(false);
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, h / 2);
        nvgFillColor(vg, a(on ? theme::accent() : theme::switchOff()));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, on ? x + w - h / 2 : x + h / 2, y + h / 2, h / 2 - 3);
        nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
        nvgFill(vg);
    }
    bool on;
};

// Round arrow next to a slider's title while its value is not the default: a tap (or
// Y on the slider) puts the default back.
class ResetArrow : public Box {
public:
    std::function<void()> onReset;
    View* slider = nullptr;  // while it has the focus, «Y» shows next to the arrow
    ResetArrow() {
        setWidth(hint_strip::on() ? 40 : 64);  // the arrow in the middle, or with «Y» beside it
        setHeight(32);
        setMargins(-6, 0, -6, 6);
        addGestureRecognizer(new TapGestureRecognizer([this](TapGestureStatus st, Sound*) {
            if (st.state == GestureState::END && onReset) onReset();
        }));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style, FrameContext*) override {
        float cx = x + 20, cy = y + h / 2, r = 8;
        if (slider && slider->isFocused() && !hint_strip::on() && Application::getInputType() != InputType::TOUCH) {
            nvgFontSize(vg, 17);
            nvgFontFaceId(vg, Application::getDefaultFont());
            nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, a(theme::faint()));
            nvgText(vg, cx + 16, cy + 1, withButtons("[Y]").c_str(), nullptr);
        }
        float start = -NVG_PI / 2 + 0.5f, end = start + 2 * NVG_PI - 1.2f;
        nvgBeginPath(vg);
        nvgArc(vg, cx, cy, r, start, end, NVG_CW);
        nvgStrokeColor(vg, a(theme::muted()));
        nvgStrokeWidth(vg, 2);
        nvgLineCap(vg, NVG_ROUND);
        nvgStroke(vg);
        // Arrow head at the arc's start, pointing back (anticlockwise).
        float ax = cx + r * std::cos(start), ay = cy + r * std::sin(start);
        nvgBeginPath(vg);
        nvgMoveTo(vg, ax - 5, ay - 1);
        nvgLineTo(vg, ax + 1, ay - 5);
        nvgLineTo(vg, ax + 1.5f, ay + 2.5f);
        nvgClosePath(vg);
        nvgFillColor(vg, a(theme::muted()));
        nvgFill(vg);
    }
};


// As wide as the rows, with the colour of the lines between the rows of the player's panel.
View* groupLine() {
    auto* line = new Box();
    line->setHeight(1);
    line->setMargins(14, 0, 20, 0);  // the row above has 6 px under it
    line->setBackgroundColor(theme::divider(DIVIDER_ALPHA));
    return line;
}

}  // namespace

SettingsList::SettingsList(const std::string& title, std::vector<SettingItem> root, bool compact)
    : Box(Axis::COLUMN), compact(compact) {
    setGrow(1);
    titleLabel = makeLabel(title, compact ? 26 : 30, theme::text());
    // «back», the title and «close» on one line. Each button takes only its own
    // 64 px, as far from the edges as from each other.
    constexpr float GAP = 8;
    const float edgeLeft = compact ? 0 : 32;
    header = new Box(Axis::ROW);
    header->setAlignItems(AlignItems::CENTER);
    header->setPadding(GAP, compact ? GAP : 0, GAP, GAP);  // the page: see setHeader()
    backButton = new BackArrow([this]() {
        later([this]() {
            // At the player panel's first page there is nowhere to go back to: it closes.
            if (!back() && this->compact && onCloseRequested) onCloseRequested();
        });
    });
    closeButton = new CloseCross([this]() {
        later([this]() {
            if (onCloseRequested) onCloseRequested();
        });
    });
    for (View* b : {backButton, closeButton}) b->setShrink(0);
    titleLabel->setShrink(1);
    titleLabel->setMargins(0, GAP, 0, GAP);
    if (compact) {
        titleLabel->setGrow(1);
        titleLabel->setHorizontalAlign(HorizontalAlign::CENTER);
    }
    header->setHeight(64 + GAP * 2);
    header->setShrink(0);
    header->addView(backButton);
    header->addView(titleLabel);
    header->addView(closeButton);
    addView(header);
    dockLabel = makeLabel(tr("settings/dock_values"), 18, theme::accentLight());
    dockLabel->setMargins(0, 8, 12, compact ? 22 : edgeLeft);
    dockLabel->setShrink(0);
    dockLabel->setVisibility(Visibility::GONE);
    addView(dockLabel);
    scroll = new ScrollingFrame();
    scroll->setGrow(1);
    scroll->setMarginLeft(edgeLeft);
    scroll->setScrollingIndicatorVisible(false);
    hint_strip::coversEndOf(scroll);
    list = new Box(Axis::COLUMN);
    // Compact (player panel at the screen edge): room for the focus frame on both sides.
    list->setPadding(4, compact ? 8 : 32, 12, compact ? 8 : 0);
    scroll->setContentView(list);
    addView(scroll);
    stack.push_back({title, std::move(root), 0});
    show(0);

    registerAction(tr("common/back"), BUTTON_B, [this](View*) {
        later([this]() {
            if (!back() && onCloseRequested) onCloseRequested();
        });
        return true;
    });
    dockSub = dock::changed().subscribe([this]() { makeAgain(); });
    elsewhereSub = changedElsewhere().subscribe([this]() { makeAgain(); });
    knownSub = valueKnown().subscribe([this]() {
        if (!showsChoices()) makeAgain();
    });
}

SettingsList::~SettingsList() {
    dock::changed().unsubscribe(dockSub);
    changedElsewhere().unsubscribe(elsewhereSub);
    valueKnown().unsubscribe(knownSub);
}

VoidEvent& SettingsList::changedElsewhere() {
    static VoidEvent event;
    return event;
}

VoidEvent& SettingsList::valueKnown() {
    static VoidEvent event;
    return event;
}

bool SettingsList::showsChoices() const {
    if (stack.size() < 2) return false;
    const auto& above = stack[stack.size() - 2];
    return above.focus < above.items.size() && above.items[above.focus].kind != SettingItem::Kind::Group;
}

void SettingsList::setRebuild(std::function<std::vector<SettingItem>()> fn) {
    rebuild = std::move(fn);
    auto& s = Settings::instance();
    const bool phones = s.headphones();
    if (s.docked() || phones) dockLabel->setText(tr(!phones ? "settings/dock_values" : s.docked() ? "settings/dock_phones_values" : "settings/phones_values"));
    dockLabel->setVisibility(s.docked() || phones ? Visibility::VISIBLE : Visibility::GONE);
}

bool SettingsList::holdsFocus() {
    for (View* v = Application::getCurrentFocus(); v; v = v->getParent())
        if (v == this) return true;
    return false;
}

// The same page of the same submenu with the values of now (after docking: the other mode's).
void SettingsList::makeAgain() {
    if (!rebuild) return;
    setRebuild(rebuild);
    size_t row = 0;
    for (View* v = Application::getCurrentFocus(); v; v = v->getParent())
        for (size_t i = 0; i < rows.size(); i++)
            if (rows[i] == v) row = i;
    float y = scroll->getContentOffsetY();
    stack[0].items = rebuild();
    size_t depth = 1;
    while (depth < stack.size()) {
        auto& above = stack[depth - 1];
        if (above.focus >= above.items.size()) break;
        auto& group = above.items[above.focus];
        if (group.kind != SettingItem::Kind::Group || !group.children) break;  // a list of choices: back to its item
        stack[depth].items = group.children();
        depth++;
    }
    bool sameLevel = depth == stack.size();
    stack.resize(depth);
    if (sameLevel) stack.back().scrollY = y;
    show(sameLevel ? row : stack.back().focus, holdsFocus());
}

void SettingsList::push(const std::string& title, std::vector<SettingItem> items) {
    stack.back().scrollY = scroll->getContentOffsetY();
    stack.push_back({title, std::move(items), 0});
    auto before = brls::getCPUTimeUsec();
    show(0);
    // A long freeze came right after opening a submenu; how long it took to build.
    brls::Logger::info("settings: «{}» opened ({} items, {} ms)", title, stack.back().items.size(),
                       (brls::getCPUTimeUsec() - before) / 1000);
}

void SettingsList::setHeader(const std::string& title) {
    const std::string& shown = title.empty() ? stack.back().title : title;
    titleLabel->setText(shown);
    // The player's panel always has both; the settings page has only «back», in a submenu.
    bool inside = stack.size() > 1 || !title.empty();
    backButton->setVisibility(inside || compact ? Visibility::VISIBLE : Visibility::GONE);
    closeButton->setVisibility(compact ? Visibility::VISIBLE : Visibility::GONE);
    if (compact) return;
    // On the page the arrow itself, or the title without one, begins where the
    // blocks under it do (32 px). The arrow is drawn 25 px inside its 64 px zone. The title
    // is as far from that zone as the zone is from the sidebar.
    constexpr float ZONE_GAP = 7;
    header->setPaddingLeft(inside ? ZONE_GAP : 24);
    titleLabel->setMarginLeft(inside ? ZONE_GAP : 8);
}

bool SettingsList::back() {
    if (onBack && onBack()) return true;
    if (stack.size() <= 1) return false;
    stack.pop_back();
    show(stack.back().focus);
    return true;
}

void SettingsList::openGroup(size_t index, size_t focusItem) {
    auto& level = stack.back();
    if (index >= level.items.size() || level.items[index].kind != SettingItem::Kind::Group) return;
    level.focus = index;
    level.scrollY = scroll->getContentOffsetY();
    auto& item = level.items[index];
    stack.push_back({item.title, item.children ? item.children() : std::vector<SettingItem>{}, focusItem});
    auto before = brls::getCPUTimeUsec();
    show(focusItem);
    brls::Logger::info("settings: «{}» opened ({} items, {} ms)", stack.back().title, stack.back().items.size(),
                       (brls::getCPUTimeUsec() - before) / 1000);
}

std::string SettingsList::valueText(const SettingItem& item) {
    if (item.detail) return item.detail();
    if (item.kind != SettingItem::Kind::Choice) return "";
    std::string current;
    if (item.getValue) current = item.getValue();
    else if (item.intValue) current = std::to_string(Settings::instance().get<int>(item.key, item.intDefault));
    else current = Settings::instance().get<std::string>(item.key, item.stringDefault);
    for (auto& o : item.options)
        if (o.value == current) return o.label;
    return "";
}

void SettingsList::setChoice(SettingItem& item, const std::string& value) {
    if (item.setValue) item.setValue(value);
    else if (item.intValue) Settings::instance().set<int>(item.key, std::atoi(value.c_str()));
    else Settings::instance().set<std::string>(item.key, value);
    if (item.onChanged) item.onChanged();
}

void SettingsList::later(std::function<void()> fn) {
    std::weak_ptr<bool> weak = alive;
    brls::sync([weak, fn]() {
        if (weak.lock()) fn();
    });
}

Box* SettingsList::makeRow(SettingItem& item, size_t index) {
    // A custom view without a title fills the row itself (e.g. the list of logs).
    if (item.kind == SettingItem::Kind::Custom && item.title.empty() && item.makeView)
        if (auto* box = dynamic_cast<Box*>(item.makeView())) return box;
    // outer: the focusable item; row: title and value on one line;
    // the description goes under them across the full width.
    auto* outer = new Box(Axis::COLUMN);
    // Info rows are focusable too, so a page with only info (About) still has focus.
    outer->setFocusable(true);
    // Nothing to press there, so a pointer passes over it.
    if (item.kind == SettingItem::Kind::Info) outer->setPointing(Pointing::NOT_POINTED);
    outer->setHideHighlightBackground(true);
    outer->setPadding(compact ? 20 : 22, compact ? 22 : 26, compact ? 20 : 22, compact ? 22 : 26);  // rows ~64 px tall
    outer->setCornerRadius(compact ? 0 : 8);
    outer->setHighlightCornerRadius(compact ? 8 : 10);
    if (!compact) outer->setMarginBottom(6);
    // Player panel: thin dividers between the items.
    if (compact) {
        outer->setLineColor(theme::divider(DIVIDER_ALPHA));
        outer->setLineBottom(1);
    }
    if (!compact) outer->setBackgroundColor(theme::surface());
    auto* row = new Box(Axis::ROW);
    row->setAlignItems(AlignItems::CENTER);
    outer->addView(row);

    if (!item.icon.empty()) {
        auto* icon = new Image();
        icon->setImageFromRes("icons/" + item.icon + ".png");
        icon->setWidth(22);
        icon->setHeight(22);
        icon->setMarginRight(14);
        row->addView(icon);
    }
    auto* title = makeLabel(item.title, 20, theme::text());  // same size everywhere
    title->setShrink(1);
    row->addView(title);
    auto* spacer = new Box();
    spacer->setGrow(1);
    row->addView(spacer);

    if (item.kind == SettingItem::Kind::Toggle) {
        bool on = item.getValue ? item.getValue() == "1" : Settings::instance().get<bool>(item.key, item.boolDefault);
        auto* sw = new Switch(on);
        sw->setMarginLeft(12);
        row->addView(sw);
        outer->registerClickAction([this, &item, sw, index, outer](View*) {
            sw->on = !sw->on;
            if (item.setValue) item.setValue(sw->on ? "1" : "0");
            else Settings::instance().set<bool>(item.key, sw->on);
            if (item.onChanged) item.onChanged();
            if (item.relayout) updateVisibility();
            return true;
        });
    } else if (item.kind == SettingItem::Kind::Choice && item.slider) {
        // Title … value on one line, the slider across the full width under them.
        auto* v = makeLabel(valueText(item), 20, theme::accentLight());
        v->setMarginLeft(12);
        v->setShrink(0);
        row->addView(v);
        auto stands = [&item]() {
            std::string current = item.getValue ? item.getValue()
                                  : item.intValue ? std::to_string(Settings::instance().get<int>(item.key, item.intDefault))
                                                  : Settings::instance().get<std::string>(item.key, item.stringDefault);
            for (size_t i = 0; i < item.options.size(); i++)
                if (item.options[i].value == current) return (int)i;
            return 0;
        };
        const int at = stands();
        // The default, for the reset arrow ("" when there is none to go back to).
        // Asked anew each time: the dimming of the chat changes what the others go back to.
        auto defaultAt = [&item]() {
            const std::string def = item.resetTo    ? item.resetTo()
                                    : item.getValue ? ""
                                    : item.intValue ? std::to_string(Settings::instance().preset<int>(item.key, item.intDefault))
                                                    : Settings::instance().preset<std::string>(item.key, item.stringDefault);
            for (size_t i = 0; i < item.options.size(); i++)
                if (item.options[i].value == def) return (int)i;
            return -1;
        };
        ResetArrow* reset = nullptr;
        if (defaultAt() >= 0) {
            reset = new ResetArrow();
            row->addView(reset, item.icon.empty() ? 1 : 2);  // right after the title
        }
        auto* slider = new ChoiceSlider((int)item.options.size(), at, [this, &item, v, reset, defaultAt](int i) {
            v->setText(item.options[i].label);
            setChoice(item, item.options[i].value);
            if (reset) reset->setVisibility(i == defaultAt() ? Visibility::GONE : Visibility::VISIBLE);
            if (item.relayout) {
                updateVisibility();
                for (auto& read : readAgain) read();
            }
        });
        readAgain.push_back([&item, stands, slider, v, reset, defaultAt]() {
            const int i = stands();
            if (reset) reset->setVisibility(i == defaultAt() ? Visibility::GONE : Visibility::VISIBLE);
            if (i == slider->index) return;
            slider->showAt(i);
            v->setText(item.options[i].label);
        });
        if (reset) {
            reset->onReset = [slider, defaultAt]() { slider->set(defaultAt()); };
            reset->slider = slider;
            reset->setVisibility(at == defaultAt() ? Visibility::GONE : Visibility::VISIBLE);
            slider->registerAction(tr("settings/reset_default"), BUTTON_Y, [slider, defaultAt](View*) {
                if (!slider->set(defaultAt())) slider->shakeHighlight(FocusDirection::UP);
                return true;
            });
        }
        slider->setMarginTop(10);
        outer->addView(slider);
        outer->setFocusable(false);
    } else {
        std::string value = valueText(item);
        if (!value.empty()) {
            auto* v = makeLabel(value, 20, theme::muted());
            v->setMarginLeft(12);
            v->setShrink(0);
            row->addView(v);
        }
        if (item.kind == SettingItem::Kind::Choice || item.kind == SettingItem::Kind::Group) {
            auto* chevron = makeLabel("›", 22, theme::faint());
            chevron->setMarginLeft(10);
            row->addView(chevron);
        }
        if (item.kind == SettingItem::Kind::Group) {
            outer->registerClickAction([this, &item, index](View*) {
                stack.back().focus = index;
                auto title = item.title;
                auto children = item.children ? item.children() : std::vector<SettingItem>{};
                later([this, title, children]() { push(title, children); });
                return true;
            });
        } else if (item.kind == SettingItem::Kind::Choice) {
            outer->registerClickAction([this, &item, index](View*) {
                stack.back().focus = index;
                std::string current = valueText(item);
                std::vector<SettingItem> choices;
                for (auto& o : item.options) {
                    SettingItem c;
                    c.kind = SettingItem::Kind::Action;
                    c.title = o.label;
                    c.detail = [current, label = o.label]() { return label == current ? tr("common/selected") : std::string(); };
                    SettingItem parent = item;
                    c.action = [this, parent, value = o.value]() mutable {
                        setChoice(parent, value);
                        later([this]() { back(); });
                    };
                    choices.push_back(c);
                }
                if (!item.optionsNote.empty()) {
                    SettingItem note;  // a Custom without a view: words nobody can press
                    note.kind = SettingItem::Kind::Custom;
                    note.description = item.optionsNote;
                    choices.push_back(note);
                }
                auto title = item.title;
                later([this, title, choices]() { push(title, choices); });
                return true;
            });
        } else if (item.kind == SettingItem::Kind::Action) {
            outer->registerClickAction([&item](View*) {
                if (item.action) item.action();
                return true;
            });
        }
    }
    if (!item.description.empty()) {
        auto* desc = makeLabel(item.description, 16, theme::faint(), false);
        desc->setMarginTop(16);  // 2 mm under the title (1 mm ≈ 8 px on the handheld screen)
        desc->setLineHeight(1.4f);  // about 1 mm between the lines of the description
        outer->addView(desc);
    }
    if (item.kind == SettingItem::Kind::Custom) {
        outer->setFocusable(false);
        if (item.makeView) {
            View* v = item.makeView();
            v->setMarginTop(12);
            outer->addView(v);
        }
        return outer;
    }
    if (item.kind == SettingItem::Kind::Choice && item.slider) return outer;
    outer->addGestureRecognizer(new TapGestureRecognizer(outer));
    return outer;
}

void SettingsList::show(size_t focusIndex, bool takeFocus) {
    auto& level = stack.back();
    setHeader("");
    list->clearViews();
    rows.assign(level.items.size(), nullptr);
    linesAbove.assign(level.items.size(), nullptr);
    readAgain.clear();
    View* focus = nullptr;
    size_t focusDistance = 0;  // the row asked for may be hidden now: the nearest to it
    // Every row is made; the ones not shown now are hidden (GONE) and shown in place
    // when a switch changes that.
    for (size_t i = 0; i < level.items.size(); i++) {
        auto* row = makeRow(level.items[i], i);
        bool shown = !level.items[i].visible || level.items[i].visible();
        if (!shown) row->setVisibility(Visibility::GONE);
        if (level.items[i].startsGroup && !compact) {
            linesAbove[i] = groupLine();
            if (!shown) linesAbove[i]->setVisibility(Visibility::GONE);
            list->addView(linesAbove[i]);
        }
        list->addView(row);
        rows[i] = row;
        if (!shown) continue;
        View* f = row->getDefaultFocus();
        const size_t distance = i > focusIndex ? i - focusIndex : focusIndex - i;
        if (f && (!focus || distance < focusDistance)) {
            focus = f;
            focusDistance = distance;
        }
    }
    // Back from a submenu: the list where it was (it is laid out on the next frame).
    float y = level.scrollY;
    level.scrollY = 0;
    scroll->setContentOffsetY(0, false);
    if (focus && takeFocus) Application::giveFocus(focus);
    if (y > 0)
        later([this, y]() {
            scroll->setContentOffsetY(y, false);
        });
}

void SettingsList::updateVisibility() {
    auto& level = stack.back();
    for (size_t i = 0; i < level.items.size() && i < rows.size(); i++) {
        if (!level.items[i].visible || !rows[i]) continue;
        Visibility v = level.items[i].visible() ? Visibility::VISIBLE : Visibility::GONE;
        if (rows[i]->getVisibility() != v) rows[i]->setVisibility(v);
        if (linesAbove[i] && linesAbove[i]->getVisibility() != v) linesAbove[i]->setVisibility(v);
    }
}

}  // namespace twns
