#include "ui/search_panel.hpp"

#include "core/i18n.hpp"
#include "ui/fetch.hpp"

namespace twns {

using twitch::social::Suggestion;

SearchPanel::SearchPanel() : SideList(tr("search/results")) { addNote(tr("search/live_hint")); }

void SearchPanel::search(const std::string& typed) {
    std::string text = typed;
    while (!text.empty() && text.back() == ' ') text.pop_back();
    if (text == wanted) return;
    wanted = text;
    if (!busy) request();
}

// One request at a time: letters typed meanwhile go into the next one.
void SearchPanel::request() {
    std::string text = wanted;
    if (text.empty()) return show({});
    busy = true;
    fetch<std::vector<Suggestion>>(
        alive, [text]() { return twitch::social::suggest(text); },
        [this, text](const std::vector<Suggestion>& found, const std::string& error) {
            busy = false;
            if (wanted != text) return request();
            // Someone is already choosing in the list: it must not change under them.
            if (error.empty() && !hasFocus()) show(found);
        });
}

void SearchPanel::show(const std::vector<Suggestion>& found) {
    clear();
    setTitle(wanted.empty() ? tr("search/results") : tr("search/results_for", wanted));
    if (wanted.empty()) return addNote(tr("search/live_hint"));
    if (found.empty()) return addNote(tr("search/nothing"));
    auto section = [&](Suggestion::Kind kind, const char* title) {
        bool any = false;
        for (auto& s : found) {
            if (s.kind != kind) continue;
            if (!any && title) addNote(tr(title));
            any = true;
            Item item;
            item.name = s.name;
            item.imageUrl = s.imageUrl;
            if (kind == Suggestion::Kind::Channel) {
                item.detail = s.viewers < 0 ? tr("search/offline") : tr("search/live_viewers", fullNumber((long)s.viewers));
            } else if (kind == Suggestion::Kind::Category) {
                item.imageWidth = 39;
                item.imageHeight = 52;
                item.imageRadius = 4;
                if (s.viewers >= 0) item.detail = tr("common/viewers", compactNumber((long)s.viewers));
            }
            addItem(item, [this, s]() {
                if (onPick) onPick(s);
            });
        }
    };
    section(Suggestion::Kind::Text, nullptr);
    section(Suggestion::Kind::Channel, "search/channels");
    section(Suggestion::Kind::Category, "search/categories");
}

}  // namespace twns
