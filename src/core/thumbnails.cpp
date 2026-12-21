// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "core/thumbnails.h"

#include "base/event_loop.h"
#include "base/paths.h"
#include "base/thread_pool.h"

#include "cutefish/files/thumbnails/thumbnail_cache.h"

#include <deque>
#include <map>
#include <tuple>

namespace fm::thumbnails {

bool canThumbnail(const std::string& mimeType)
{
    return files::ThumbnailCache::self()->canThumbnail(mimeType);
}

bool isOnMount(const std::string& path)
{
    static const std::string mounts = base::paths::runtimeDirectory() + "/mounts/";
    return path.starts_with(mounts);
}

namespace {

struct Key
{
    std::string path;
    int64_t modified;
    int width;
    int height;

    auto tie() const { return std::tie(path, modified, width, height); }
    bool operator<(const Key& other) const { return tie() < other.tie(); }
};

struct Cache
{
    std::map<Key, ui::Bitmap> images;
    std::deque<Key> order;
    size_t bytes = 0;
    std::map<Key, base::Signal<const ui::Bitmap&>> waiting;
    std::deque<Key> queued;
    int active = 0;
    bool scheduled = false;
};

} // namespace

static constexpr size_t kCacheBytes = 50 * 1024 * 1024;
static constexpr size_t kCacheSize = 200;
static constexpr int kWorkers = 2;

static Cache& cache()
{
    static Cache instance;
    return instance;
}

static base::ThreadPool& pool()
{
    static base::ThreadPool threads(kWorkers);
    return threads;
}

static void remember(const Key& key, const ui::Bitmap& image)
{
    Cache& c = cache();
    if (!c.images.emplace(key, image).second)
        return;
    c.bytes += image.sizeInBytes();
    c.order.push_back(key);
    while (c.bytes > kCacheBytes || c.order.size() > kCacheSize) {
        const auto oldest = c.images.find(c.order.front());
        c.bytes -= oldest->second.sizeInBytes();
        c.images.erase(oldest);
        c.order.pop_front();
    }
}

ui::Bitmap cached(const std::string& path, int64_t modified, int width, int height)
{
    const Key key {path, modified, width, height};
    if (const auto found = cache().images.find(key); found != cache().images.end())
        return found->second;

    files::ThumbnailCache* thumbnails = files::ThumbnailCache::self();
    const base::Size size(width, height);
    if (!thumbnails->hasCachedThumbnail(path, size))
        return {};
    ui::Bitmap image = thumbnails->cachedThumbnail(path, size).image;
    if (!image.isNull())
        remember(key, image);
    return image;
}

static void dispatch()
{
    Cache& c = cache();
    if (c.scheduled) {
        c.scheduled = false;
        std::erase_if(c.queued, [&](const Key& key) {
            const auto request = c.waiting.find(key);
            if (!request->second.isEmpty())
                return false;
            c.waiting.erase(request);
            return true;
        });
    }

    const base::LoopHandle loop = base::EventLoop::current()->handle();
    while (c.active < kWorkers && !c.queued.empty()) {
        const Key key = std::move(c.queued.front());
        c.queued.pop_front();
        const auto request = c.waiting.find(key);
        if (request->second.isEmpty()) {
            c.waiting.erase(request);
            continue;
        }

        ++c.active;
        pool().post([key, loop] {
            ui::Bitmap image =
                    files::ThumbnailCache::self()->requestThumbnail(key.path, base::Size(key.width, key.height)).image;
            loop.post([key, image] {
                Cache& c = cache();
                --c.active;
                if (!image.isNull())
                    remember(key, image);
                auto request = c.waiting.extract(key);
                request.mapped().emit(image);
                if (!c.scheduled && !c.queued.empty())
                    dispatch();
            });
        });
    }
}

base::Subscription load(const std::string& path, int64_t modified, int width, int height,
                        std::function<void(const ui::Bitmap&)> done)
{
    const Key key {path, modified, width, height};
    Cache& c = cache();
    if (const auto found = c.images.find(key); found != c.images.end()) {
        done(found->second);
        return {};
    }

    auto [request, added] = c.waiting.try_emplace(key);
    if (added) {
        c.queued.push_back(key);
        if (!c.scheduled) {
            c.scheduled = true;
            base::EventLoop::current()->post(dispatch);
        }
    }
    return request->second.connect(std::move(done));
}

} // namespace fm::thumbnails
