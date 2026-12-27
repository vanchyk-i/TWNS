#pragma once

#include <borealis.hpp>

#include <functional>
#include <string>
#include <vector>

namespace twns {

/// The hidden tags as pills in rows, each removed by holding it; with a «+» at
/// the end in the options.
class TagCloud : public brls::Box {
public:
    /// `width`: what the rows may take; `fontSize` before the interface's own scale.
    TagCloud(float width, float fontSize, std::function<void()> onAdd = nullptr);
    /// After the list changed. The focus stays on the pills if it was there.
    void rebuild();
    brls::View* getDefaultFocus() override;
    /// The last pill went away with the focus on it.
    std::function<void()> onEmptied;

private:
    void remove(const std::string& tag);
    float width, fontSize;
    brls::View* add = nullptr;  // «+», one for good: the open keyboard gives the focus back to it
    brls::Box* rows = nullptr;
};

/// Опції › «Фільтр за тегами»: what it does, the tags and «+».
brls::View* createTagFilter(float width);

/// The tags of a stream to mark as hidden. The page does not change: opened
/// again, the menu shows the marks and they can be taken off.
void showHideTags(const std::vector<std::string>& streamTags);

}  // namespace twns
