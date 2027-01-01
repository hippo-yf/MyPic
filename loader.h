#pragma once
#include "viewer.h"

class Loader {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        ImageFile path;
        SIZE bounds{};
        RawMode rawMode = RawMode::Preview;
        Picture image;
        bool fits(SIZE size) const {
            // A change on the letterboxed axis need not change a single
            // preview pixel. In-flight jobs still require the exact bounds.
            return (bounds.cx == size.cx && bounds.cy == size.cy) ||
                   (image && (!image->area.w || image->area == image->fittedRegion(size)));
        }
        bool matches(const ImageFile &file, SIZE size, RawMode mode) const {
            return sameFile(path, file) && fits(size) && (mode == rawMode || !cameraRaw(path.path));
        }
    };
    std::mutex mutex;
    std::condition_variable_any ready;
    std::stop_source cancel;
    Entry pending, output, displayed, previous, ahead;
    // A folder can contain many comics. Only retain the active read-ahead
    // batch, even if image entries for older archives are still in the list.
    std::shared_ptr<ArchiveBatch> archiveBatch;
    std::shared_ptr<AnimationStream> stream;
    UINT frameIndex = 0;
    Bytes framePixels;
    std::shared_ptr<const Image> reference;
    Region region;
    Clock::time_point notBefore{};
    bool queued = false, speculative = false, validateCache = false;
    HRESULT error{};
    UINT serial = 0;
    HWND window{};
    std::jthread worker, cacheWorker;

    void run(std::stop_token end, bool cached = false) {
        Apartment com;
        while (!end.stop_requested()) {
            std::unique_lock lock(mutex);
            if (!ready.wait(lock, end, [&] { return queued && validateCache == cached; }))
                return;
            auto limit = Clock::now() + std::chrono::milliseconds(140);
            while (queued && !end.stop_requested() && Clock::now() < std::min(limit, notBefore)) {
                auto id = serial;
                auto until = std::min(limit, notBefore);
                ready.wait_until(lock, end, until, [&] { return serial != id; });
            }
            if (end.stop_requested())
                return;
            if (!queued || validateCache != cached)
                continue;
            queued = false;
            auto job = pending;
            auto base = std::move(reference);
            auto area = region;
            auto movie = std::move(stream);
            auto reuse = std::move(framePixels);
            UINT index = frameIndex;
            auto token = cancel.get_token();
            bool warm = speculative;
            lock.unlock();

            // Archive members belong to one open reader. Reopening the archive
            // creates a new identity even if the path and timestamps are unchanged.
            auto stamp = job.path.archive || movie ? std::nullopt : fileStamp(job.path.path);
            bool cacheable = job.path.archive || stamp.has_value();
            if (!warm && !area.w && cacheable) {
                std::lock_guard guard(mutex);
                if (token.stop_requested())
                    continue;
                for (auto cache : {&ahead, &previous}) {
                    if (cache->image && cache->matches(job.path, job.bounds, job.rawMode) &&
                        cache->image->stamp == stamp) {
                        job.image = std::move(cache->image);
#ifdef MYPIC_TEST
                        ++cacheHits;
#endif
                        break;
                    }
                }
            }
            HRESULT hr = S_OK;
            Bytes pixels;
            if (!job.image && !token.stop_requested()) {
                try {
                    if (movie) {
                        pixels = movie->decodeFrame(index, token, std::move(reuse));
                    } else {
#ifdef MYPIC_TEST
                        if (!warm)
                            ++decodeStarts;
                        else
                            ++prefetchStarts;
#endif
                        if (base && base->stamp && stamp != base->stamp)
                            throw HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
                        auto image = decode(job.path, token, area, job.bounds, warm, base.get(), job.rawMode,
                                            stamp ? &*stamp : nullptr);
                        // A slow decoder may have opened a different file after the first check.
                        if (stamp && !token.stop_requested() && fileStamp(job.path.path) != stamp)
                            throw HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
                        image->stamp = stamp;
                        job.image = std::move(image);
                    }
                } catch (HRESULT failure) {
                    hr = failure;
                } catch (const std::bad_alloc &) {
                    hr = E_OUTOFMEMORY;
                } catch (...) {
                    hr = E_FAIL;
                }
            }
            lock.lock();
            if (token.stop_requested())
                continue;
            if (movie) {
                framePixels = std::move(pixels);
                PostMessage(window, frameReady, serial, index);
            } else if (warm) {
                if (job.image && cacheable && job.image->size() <= previewBudget)
                    ahead = std::move(job);
            } else {
                output = std::move(job);
                error = hr;
                PostMessage(window, area.w ? detailed : loaded, serial, 0);
            }
        }
    }
    void enqueue(const ImageFile &path, SIZE bounds, RawMode mode, Region area, bool warm, bool burst,
                 bool cached = false) {
        // A foreground request for the preview currently decoding can use its
        // result on the next worker iteration without restarting the decoder.
        if (!(speculative && !warm && !cancel.stop_requested() && pending.matches(path, bounds, mode))) {
            cancel.request_stop();
            cancel = std::stop_source{};
        }
        ++serial;
        pending = {path, bounds, mode};
        speculative = warm;
        validateCache = cached;
        region = area;
        notBefore = burst ? Clock::now() + std::chrono::milliseconds(42) : Clock::time_point{};
        queued = true;
        ready.notify_all();
    }
    void cancelPending() {
        ++serial;
        cancel.request_stop();
        queued = false;
        reference.reset();
        stream.reset();
        framePixels = Bytes{};
        pending = output = {};
        ready.notify_all();
    }

  public:
#ifdef MYPIC_TEST
    std::atomic_uint decodeStarts{0}, prefetchStarts{0}, cacheHits{0};
    bool hasPreview(const ImageFile &file, SIZE bounds, RawMode mode = RawMode::Preview) {
        std::lock_guard guard(mutex);
        return (ahead.image && ahead.matches(file, bounds, mode)) ||
               (previous.image && previous.matches(file, bounds, mode));
    }
    size_t prefetchedBytes() {
        std::lock_guard guard(mutex);
        return (ahead.image ? ahead.image->size() : 0) + (previous.image ? previous.image->size() : 0);
    }
#endif
    void trim() {
        std::lock_guard guard(mutex);
        if (speculative)
            cancelPending();
        displayed.image.reset();
        archiveBatch.reset();
        previous = ahead = {};
    }
    void clear(bool resetDisplay = false) {
        std::lock_guard guard(mutex);
        cancelPending();
        if (resetDisplay)
            displayed = {};
    }
    // Animation frame requests share the otherwise idle detail worker. A new
    // seek supersedes queued work and invalidates any outstanding notification.
    void requestFrame(HWND hwnd, const std::shared_ptr<AnimationStream> &movie, UINT index, Bytes reuse) {
        std::lock_guard lock(mutex);
        window = hwnd;
        if (!worker.joinable())
            worker = std::jthread([this](auto stop) { run(stop); });
        framePixels = std::move(reuse);
        stream = movie;
        frameIndex = index;
        enqueue({}, {}, RawMode::Preview, {}, false, false);
    }
    bool takeFrame(UINT id, Bytes &pixels) {
        std::lock_guard lock(mutex);
        if (serial != id)
            return false;
        pixels = std::move(framePixels);
        return true;
    }
    void request(HWND hwnd, const ImageFile &path, RawMode mode, Region area = {}, SIZE bounds = {},
                 bool burst = false, const Picture &base = {}) {
        std::lock_guard guard(mutex);
        window = hwnd;
        if (!worker.joinable())
            worker = std::jthread([this](auto stop) { run(stop); });
        output = {};
        stream.reset();
        reference = base;
        enqueue(path, bounds, mode, area, false, burst);
    }
    bool usePreview(HWND hwnd, const ImageFile &path, SIZE bounds, RawMode mode) {
        std::lock_guard guard(mutex);
        for (auto cache : {&ahead, &previous}) {
            if (!cache->image || !cache->matches(path, bounds, mode))
                continue;
            cancelPending();
            if (!path.archive) {
                // WIC can keep decoding a cancelled RAW. Validate the cached file
                // off the UI thread without waiting for that decode to finish.
                if (!cacheWorker.joinable())
                    cacheWorker = std::jthread([this](auto stop) { run(stop, true); });
                window = hwnd;
                enqueue(path, bounds, mode, {}, false, false, true);
                return true;
            }
            speculative = false;
            output = std::move(*cache);
            error = S_OK;
#ifdef MYPIC_TEST
            ++cacheHits;
#endif
            PostMessage(hwnd, loaded, serial, 0);
            return true;
        }
        // Reuse any matching in-flight decode or archive extraction.
        if (!speculative || cancel.stop_requested() || !pending.matches(path, bounds, mode))
            return false;
        window = hwnd;
        enqueue(path, bounds, mode, {}, false, false);
        return true;
    }
    void prefetch(const ImageFile &path, SIZE bounds, RawMode mode, int direction) {
        std::lock_guard guard(mutex);
        archiveBatch = retainArchiveBatch(path, direction);
        if (previous.image && !previous.fits(bounds))
            previous = {};
        if (ahead.image && ahead.matches(path, bounds, mode))
            return;
        ahead = {};
        if (previous.image && previous.matches(path, bounds, mode))
            return;
        if (speculative && !cancel.stop_requested() && pending.matches(path, bounds, mode))
            return;
        enqueue(path, bounds, mode, {}, true, false);
    }
    bool take(UINT id, Picture &pic, HRESULT &hr, bool retain = false) {
        std::lock_guard guard(mutex);
        if (serial != id)
            return false;
        previous = {};
        // A large animation replaces its fitted cover during playback. Keep
        // only that cover for back navigation, never the full animation.
        auto back = displayed.image ? std::move(displayed.image) : std::move(pic);
        if (retain && back && back->size() <= previewBudget &&
            (!back->area.w || back->area == back->fittedRegion(output.bounds))) {
            previous = std::move(displayed);
            previous.bounds = output.bounds;
            previous.image = std::move(back);
        }
        pic = std::move(output.image);
        displayed = std::move(output);
        if (retain && pic && pic->animationPreview)
            displayed.image = pic;
        hr = error;
        return true;
    }
    ~Loader() {
        {
            std::lock_guard guard(mutex);
            cancel.request_stop();
        }
        worker.request_stop();
        cacheWorker.request_stop();
        if (worker.joinable())
            worker.join();
        if (cacheWorker.joinable())
            cacheWorker.join();
    }
};
