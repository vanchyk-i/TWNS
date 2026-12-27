#pragma once

#include <borealis.hpp>
#include <string>
#include <vector>

#include "core/qrcodegen/qrcodegen.hpp"

namespace twns {

/// A QR code of a link, drawn as one white card and one dark path.
class QrView : public brls::View {
public:
    explicit QrView(float size) {
        setWidth(size);
        setHeight(size);
    }

    void setText(const std::string& text) {
        modules.clear();
        count = 0;
        if (text.empty()) return;
        try {
            auto qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            count = qr.getSize();
            modules.resize(count * count);
            for (int y = 0; y < count; y++)
                for (int x = 0; x < count; x++) modules[y * count + x] = qr.getModule(x, y);
        } catch (const std::exception& e) {
            brls::Logger::warning("qr: {}", e.what());
        }
    }

    void draw(NVGcontext* vg, float x, float y, float w, float h, brls::Style, brls::FrameContext*) override {
        if (count == 0) return;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, 12);
        nvgFillColor(vg, nvgRGB(255, 255, 255));
        nvgFill(vg);
        // A quiet zone of 2 modules around the code, as phone cameras need.
        float cell = std::floor(w / (count + 4));
        float ox = std::floor(x + (w - cell * count) / 2), oy = std::floor(y + (h - cell * count) / 2);
        nvgBeginPath(vg);
        for (int r = 0; r < count; r++) {
            int c = 0;
            while (c < count) {
                if (!modules[r * count + c]) {
                    c++;
                    continue;
                }
                int start = c;
                while (c < count && modules[r * count + c]) c++;
                nvgRect(vg, ox + start * cell, oy + r * cell, (c - start) * cell, cell);
            }
        }
        nvgFillColor(vg, nvgRGB(14, 14, 16));
        nvgFill(vg);
    }

private:
    std::vector<bool> modules;
    int count = 0;
};

}  // namespace twns
