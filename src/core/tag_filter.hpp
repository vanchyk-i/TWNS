#pragma once

#include <string>
#include <vector>

/// Streams with a tag or of a category of these lists are not shown on any page, nor are these
/// categories in «Огляд». Safe to call from any thread.
namespace twns::tag_filter {

constexpr size_t MAX_LENGTH = 25;  // Twitch's own limit for a tag

std::vector<std::string> tags();
/// Without «#» and spaces, as Twitch writes tags.
std::string clean(const std::string& typed);
/// False when it is there already (in any letter case) or empty.
bool add(const std::string& tag);
void remove(const std::string& tag);
/// One of a stream's tags is in the list.
bool hides(const std::vector<std::string>& streamTags);

struct Category {
    std::string id, name;
};
std::vector<Category> categories();
/// Does nothing when it is there already or has no id.
void addCategory(const Category& category);
void removeCategory(const std::string& id);
bool hidesCategory(const std::string& id);

/// The tag TWNS comes with does not let go easily.
bool isStubborn(const std::string& tag);
/// While it is not in the list the labels on the screen say something else: Label::draw
/// asks here through this function (null: labels draw their own text).
void applyLabels();
/// The same for the chat: what every message says instead of its own text, or null.
const char* chatText();

}  // namespace twns::tag_filter
