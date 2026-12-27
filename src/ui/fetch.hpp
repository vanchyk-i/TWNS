#pragma once

#include "core/tasks.hpp"
#include "ui/image_loader.hpp"

#include <borealis.hpp>

#include <functional>
#include <string>

namespace twns {

/// Runs `work` in the background and `done(result, error)` on the UI thread,
/// but only if the owner (alive token) still exists.
template <typename T>
void fetch(const AliveToken& alive, std::function<T()> work, std::function<void(const T&, const std::string&)> done) {
    std::weak_ptr<bool> weak = alive;
    runAsync([weak, work, done]() {
        T result{};
        std::string error;
        try {
            result = work();
        } catch (const std::exception& e) {
            error = e.what();
            if (error.empty()) error = "error";
            brls::Logger::warning("request failed: {}", error);
        }
        brls::sync([weak, done, result, error]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            done(result, error);
        });
    });
}

}  // namespace twns
