#include "ui/image_loader.hpp"

#include "core/disk_cache.hpp"
#include "core/http.hpp"
#include "core/sysstats.hpp"
#include "core/tasks.hpp"

#include <borealis/extern/nanovg/stb_image.h>

#include <algorithm>
#include <list>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace twns {

namespace {

// Small in-memory cache of downloaded image bytes.
class ImageCache {
public:
    /// A live preview keeps its address while its picture changes.
    void forgetPreviews() {
        std::lock_guard<std::mutex> lock(mutex);
        timesForgotten++;
        for (auto it = order.begin(); it != order.end();) {
            if (!isLivePreview(*it)) {
                ++it;
                continue;
            }
            bytes -= items[*it].first.size();
            items.erase(*it);
            it = order.erase(it);
        }
    }
    bool get(const std::string& url, std::string& out) {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = items.find(url);
        if (it == items.end()) return false;
        order.splice(order.begin(), order, it->second.second);
        out = it->second.first;
        return true;
    }
    /// How many live previews it holds, and their size.
    std::pair<int, size_t> previews() {
        std::lock_guard<std::mutex> lock(mutex);
        std::pair<int, size_t> out;
        for (auto& [url, item] : items)
            if (isLivePreview(url)) out.first++, out.second += item.first.size();
        return out;
    }
    int forgotten() {
        std::lock_guard<std::mutex> lock(mutex);
        return timesForgotten;
    }
    /// `asked`: forgotten() when the download began. A preview from before the last
    /// forgetPreviews() is old already.
    void put(const std::string& url, const std::string& data, int asked) {
        std::lock_guard<std::mutex> lock(mutex);
        if (items.count(url) || (asked != timesForgotten && isLivePreview(url))) return;
        order.push_front(url);
        items[url] = {data, order.begin()};
        bytes += data.size();
        while (bytes > LIMIT && !order.empty()) {
            auto& last = order.back();
            bytes -= items[last].first.size();
            items.erase(last);
            order.pop_back();
        }
    }

private:
    static bool isLivePreview(const std::string& url) { return url.find("/previews-ttv/live_user_") != std::string::npos; }
    // 8 MB (was 24). Avatars and covers are also kept on the card; live
    // previews change every few minutes anyway.
    static constexpr size_t LIMIT = 8 * 1024 * 1024;
    std::mutex mutex;
    std::list<std::string> order;
    std::unordered_map<std::string, std::pair<std::string, std::list<std::string>::iterator>> items;
    size_t bytes = 0;
    int timesForgotten = 0;
};

ImageCache& cache() {
    static ImageCache c;
    return c;
}

}  // namespace

// Decoded pixels, ready to become a texture.
struct Pixels {
    int width = 0, height = 0;
    std::vector<unsigned char> rgba;
};

// A 300 px avatar shown 40 px wide took 360 KB. Whole blocks of pixels are put
// together, down to no less than the console's 1080p on a TV can show.
static void shrink(const stbi_uc* px, Pixels& out, float shownWidth) {
    constexpr float TV_SCALE = 1.5f;
    int w = out.width, h = out.height;
    int block = shownWidth > 0 ? std::max(1, (int)(w / (shownWidth * TV_SCALE))) : 1;
    if (block == 1 || h < block) {
        out.rgba.assign(px, px + (size_t)w * h * 4);
        return;
    }
    out.width = w / block;
    out.height = h / block;
    out.rgba.resize((size_t)out.width * out.height * 4);
    unsigned char* to = out.rgba.data();
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++) {
            unsigned sum[4] = {0, 0, 0, 0};
            for (int by = 0; by < block; by++) {
                const stbi_uc* from = px + ((size_t)(y * block + by) * w + x * block) * 4;
                for (int bx = 0; bx < block; bx++)
                    for (int c = 0; c < 4; c++) sum[c] += *from++;
            }
            for (unsigned s : sum) *to++ = (unsigned char)(s / (block * block));
        }
}

// Decodes on the worker thread (JPEG / PNG decoding is the slow part), so the UI thread
// only hands the pixels to the graphics, a few pictures per frame.
static void decodeAndShow(brls::Image* image, const std::string& data, const std::weak_ptr<bool>& weak, float shownWidth) {
    auto pixels = std::make_shared<Pixels>();
    int comp = 0;
    stbi_uc* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data.data()), (int)data.size(),
                                        &pixels->width, &pixels->height, &comp, 4);
    if (!px) return;
    shrink(px, *pixels, shownWidth);
    stbi_image_free(px);
    syncPaced([image, weak, pixels]() {
        auto alive = weak.lock();
        if (!alive || !*alive) return;
        int tex = nvgCreateImageRGBA(brls::Application::getNVGContext(), pixels->width, pixels->height, 0,
                                     pixels->rgba.data());
        sysstats::pictureUploaded(pixels->rgba.size());
        if (tex > 0) image->innerSetImage(tex);
    });
}

std::pair<int, size_t> livePreviews() { return cache().previews(); }

void forgetLivePreviews() { cache().forgetPreviews(); }

void loadImage(brls::Image* image, const std::string& url, const AliveToken& alive, float shownWidth) {
    if (!image || url.empty()) return;
    std::weak_ptr<bool> weak = alive;
    runImageAsync([image, url, weak, shownWidth]() {
        std::string data;
        const int asked = cache().forgotten();
        if (cache().get(url, data)) {
            decodeAndShow(image, data, weak, shownWidth);
            return;
        }
        // Kept on the card: avatars and banners (a new picture always gets a new
        // address) and category covers (same address, so fetched again after a week).
        // Live previews change under the same address every few minutes: never kept there, and
        // in memory only until a page is loaded again (forgetLivePreviews).
        bool user = url.find("/jtv_user_pictures/") != std::string::npos;
        bool boxArt = url.find("/ttv-boxart/") != std::string::npos;
        const auto group = boxArt ? disk_cache::Group::Covers : disk_cache::Group::Avatars;
        if ((user || boxArt) && disk_cache::picture(group, url, boxArt ? 7 : 0, data)) {
        } else {
            try {
                auto r = http::get(url, {}, 20000);
                if (!r.ok() || r.body.empty()) return;
                data = std::move(r.body);
            } catch (...) {
                return;
            }
            if (user || boxArt) disk_cache::savePicture(group, url, data);
        }
        cache().put(url, data, asked);
        decodeAndShow(image, data, weak, shownWidth);
    });
}

}  // namespace twns
