#include "ui/tag_cloud.hpp"

#include "core/i18n.hpp"
#include "core/tag_filter.hpp"
#include "ui/hold_button.hpp"
#include "ui/icons.hpp"
#include "ui/image_loader.hpp"
#include "ui/keyboard/keyboard.hpp"
#include "ui/navigation.hpp"
#include "ui/sheet.hpp"
#include "ui/side_list.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <vector>

namespace twns {

using namespace brls;

namespace {

constexpr float GAP = 10, HOLD_SECONDS = 2;
constexpr float STUBBORN_SECONDS = 10, SURE_SECONDS = 10;
constexpr float PANEL_FONT = 17, PANEL_WIDTH = KeyboardPane::SIDE_WIDTH - 32;

float textWidth(const std::string& text, float size) {
    NVGcontext* vg = Application::getNVGContext();
    nvgSave(vg);
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, size);
    float w = nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, nullptr);
    nvgRestore(vg);
    return w;
}

// A tag with a cross; held long enough it is removed. The cross only shows that.
class TagPill : public HoldBox {
public:
    TagPill(const std::string& tag, float fontSize, float maxWidth, std::function<void()> removed)
        : HoldBox(tag_filter::isStubborn(tag) ? STUBBORN_SECONDS : HOLD_SECONDS, std::move(removed)), size(scaledFont(fontSize)) {
        float height = std::round(size * 2.1f);
        radius = 8;
        setHeight(height);
        setHighlightCornerRadius(radius + 2);
        float around = size * 0.8f + crossZone();
        full = std::min(maxWidth, std::ceil(textWidth(tag, size)) + 2 + around);
        setWidth(full);
        setPadding(0, crossZone(), 0, size * 0.8f);
        auto* label = makeLabel(tag, fontSize, theme::text());  // a long one runs while focused
        label->setWidth(full - around);
        addView(label);
        onEarly = []() { toast(tr("tags/hold_hint")); };
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        HoldBox::draw(vg, x, y, w, h, style, ctx);
        icons::cross(vg, x + w - crossZone() / 2, y + h / 2, size * 0.24f, 2, a(theme::muted()));
    }
    float fullWidth() const { return full; }

private:
    float crossZone() const { return size * 1.7f; }
    float size, full;
};

class AddPill : public Box {
public:
    AddPill(float fontSize, std::function<void()> onAdd) {
        float side = std::round(scaledFont(fontSize) * 2.1f);
        setWidth(side * 1.4f);
        setHeight(side);
        setFocusable(true);
        setCornerRadius(8);
        setHighlightCornerRadius(10);
        setHideHighlightBackground(true);
        setBackgroundColor(theme::accent());
        registerClickAction([onAdd](View*) {
            onAdd();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        Box::draw(vg, x, y, w, h, style, ctx);
        icons::plus(vg, x + w / 2, y + h / 2, h * 0.2f, 2.6f, a(theme::onAccent()));
    }
};

void askTwice(std::function<void()> then) {
    auto ask = [](const std::string& question, std::function<void()> yes) {
        auto* alert = new Alert(question);
        alert->addActionView(new HoldButton(tr("tags/hold_long"), [alert, yes]() {
            alert->close();
            yes();
        }, SURE_SECONDS));
        alert->open();
    };
    ask(tr("tags/really"), [ask, then]() { ask(tr("tags/sure"), then); });
}

}  // namespace

TagCloud::TagCloud(float width, float fontSize, std::function<void()> onAdd)
    : Box(Axis::COLUMN), width(width), fontSize(fontSize) {
    if (onAdd) add = new AddPill(fontSize, std::move(onAdd));
    setWidth(width);
    setFocusByPlace(true);  // up / down to the tag above or below, not to the line's first
    rebuild();
}

View* TagCloud::getDefaultFocus() { return rows ? rows->getDefaultFocus() : nullptr; }

void TagCloud::remove(const std::string& tag) {
    std::function<void()> now = [this, tag]() {
        tag_filter::remove(tag);
        // The stubborn one: the whole app is another at once.
        if (tag_filter::isStubborn(tag)) return nav::openMain();
        rebuild();
    };
    if (tag_filter::isStubborn(tag)) askTwice(now);
    else now();
}

void TagCloud::rebuild() {
    bool focused = false;
    for (View* v = Application::getCurrentFocus(); v; v = v->getParent()) focused |= v == this;
    Box* old = rows;
    rows = new Box(Axis::COLUMN);
    Box* row = nullptr;
    float used = 0;
    auto place = [&](View* pill, float w) {
        if (!row || used + w > width) {
            row = new Box(Axis::ROW);
            row->setMarginBottom(GAP);
            rows->addView(row);
            used = 0;
        }
        pill->setMarginRight(GAP);
        row->addView(pill);
        used += w + GAP;
    };
    for (auto& tag : tag_filter::tags()) {
        auto* pill = new TagPill(tag, fontSize, width, [this, tag]() { remove(tag); });
        place(pill, pill->fullWidth());
    }
    if (add) {
        if (add->hasParent()) add->getParent()->removeView(add, false);
        place(add, scaledFont(fontSize) * 3);
    }
    addView(rows);
    // The focus moves before its old place goes away.
    if (focused) {
        if (View* to = rows->getDefaultFocus()) Application::giveFocus(to);
        else if (onEmptied) onEmptied();
    }
    if (old) removeView(old);
}

namespace {

// The keyboard with the tags beside it; it stays open for the next tag.
void openTagKeyboard(std::function<void()> changed) {
    auto add = [changed](const std::string& typed) {
        std::string tag = tag_filter::clean(typed);
        if (tag.empty()) return false;
        if (!tag_filter::add(tag)) {
            toast(tr("tags/exists"));
            return false;
        }
        changed();
        return true;
    };
    if (useSystemKeyboard())
        return openSystemKeyboard(tr("tags/keyboard_title"), "", tag_filter::MAX_LENGTH, [add](const std::string& t) { add(t); });
    auto* panel = new SideList(tr("tags/panel"));
    auto* cloud = new TagCloud(PANEL_WIDTH, PANEL_FONT);
    cloud->setMargins(6, 8, 0, 8);
    panel->add(cloud);
    auto screen = std::make_shared<KeyboardActivity*>(nullptr);
    KeyboardPane::Options options;
    options.title = tr("tags/keyboard_title");
    options.hint = tr("tags/hint");
    options.maxLength = tag_filter::MAX_LENGTH;
    options.submitIcon = KeyGrid::SubmitIcon::Add;
    options.onSubmit = [screen, cloud, add](const std::string& typed) {
        if (!add(typed)) return;
        (*screen)->keyboard()->setText("");
        cloud->rebuild();
    };
    *screen = new KeyboardActivity(std::move(options), panel);
    cloud->onEmptied = [screen]() { (*screen)->keyboard()->focusKeys(); };
    Application::pushActivity(*screen);
}

class TagFilterView : public Box {
public:
    explicit TagFilterView(float width) : Box(Axis::COLUMN) {
        auto* about = makeLabel(tr("tags/about"), 18, theme::muted(), false);
        about->setLineHeight(1.4f);
        about->setWidth(width);
        about->setMargins(8, 0, 24, 0);
        addView(about);
        cloud = new TagCloud(width, 20, [this]() {
            openTagKeyboard([this, weak = std::weak_ptr<bool>(alive)]() {
                if (weak.lock()) cloud->rebuild();
            });
        });
        addView(cloud);
    }
    // Tags may have been removed beside the keyboard.
    void willAppear(bool reset) override {
        Box::willAppear(reset);
        cloud->rebuild();
    }

private:
    TagCloud* cloud;
    AliveToken alive = makeAlive();
};

}  // namespace

namespace {

class TagRow : public Box {
public:
    explicit TagRow(const std::string& tag) : Box(Axis::ROW), tag(tag), marked(tag_filter::hides({tag})) {
        setFocusable(true);
        setHeight(HEIGHT);
        setAlignItems(AlignItems::CENTER);
        setPadding(0, 52, 0, 16);
        setCornerRadius(8);
        setHighlightCornerRadius(10);
        setHideHighlightBackground(true);
        addView(makeLabel(tag, 20, theme::text()));
        registerClickAction([this](View*) {
            if (marked) tag_filter::remove(this->tag);
            else tag_filter::add(this->tag);
            marked = tag_filter::hides({this->tag});
            Application::requestFrame();
            return true;
        });
        addGestureRecognizer(new TapGestureRecognizer(this));
    }
    void draw(NVGcontext* vg, float x, float y, float w, float h, Style style, FrameContext* ctx) override {
        Box::draw(vg, x, y, w, h, style, ctx);
        icons::tick(vg, x + w - 32, y + h / 2, 12, 2.6f, a(marked ? theme::accent() : theme::pill()), a(marked ? theme::onAccent() : theme::text()), marked);
    }
    static constexpr float HEIGHT = 56;

private:
    std::string tag;
    bool marked;
};

}  // namespace

void showHideTags(const std::vector<std::string>& streamTags) {
    std::vector<std::string> list;
    for (auto& tag : streamTags)
        if (!tag_filter::isStubborn(tag)) list.push_back(tag);
    if (list.empty()) return toast(tr("tags/none_here"));
    constexpr float WIDTH = 520, PAD = 24, HEAD = 104, MOST = 620;
    float rows = TagRow::HEIGHT * list.size();
    auto* sheet = new Sheet(WIDTH, std::min(MOST, HEAD + rows + PAD));
    sheet->card()->setPadding(20, PAD, PAD, PAD);
    sheet->card()->addView(makeLabel(tr("tags/hide_title"), 24, theme::text()));
    auto* note = makeLabel(tr("tags/hide_note"), 16, theme::muted());
    note->setMarginTop(6);
    note->setMarginBottom(14);
    sheet->card()->addView(note);
    auto* box = new Box(Axis::COLUMN);
    View* first = nullptr;
    for (auto& tag : list) {
        auto* row = new TagRow(tag);
        box->addView(row);
        if (!first) first = row;
    }
    if (HEAD + rows + PAD <= MOST) {
        sheet->card()->addView(box);
    } else {
        auto* scroller = new ScrollingFrame();
        scroller->setGrow(1);
        scroller->setScrollingBehavior(ScrollingBehavior::CENTERED);
        scroller->setContentView(box);
        sheet->card()->addView(scroller);
    }
    sheet->open(first);
}

View* createTagFilter(float width) { return new TagFilterView(width); }

}  // namespace twns
