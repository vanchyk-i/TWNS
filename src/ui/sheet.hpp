#pragma once

#include <borealis.hpp>

#include <functional>

namespace twns {

/// A card in the middle of the dimmed screen with a cross in its corner. B, the cross and
/// a tap beside the card close it.
class Sheet : public brls::Box {
public:
    Sheet(float width, float height);
    brls::Box* card() const { return content; }
    void open(brls::View* focus);
    /// Closes the sheet, then runs `after`.
    void close(std::function<void()> after = nullptr);
    bool isTranslucent() override { return true; }

private:
    brls::Box* content;
    bool closed = false;
};

}  // namespace twns
