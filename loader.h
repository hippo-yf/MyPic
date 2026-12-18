#pragma once
#include "viewer.h"

class Loader {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        ImageFile path;
        SIZE bounds{};
        fs::file_time_type stamp{};
        Picture image;
        bool matches(const ImageFile &file, SIZE size) const {
            return sameFile(path, file) && bounds.cx == size.cx && bounds.cy == size.cy;
        }
    };
    std::mutex mutex;
    std::condition_variable_any ready;
    std::stop_source cancel;
    Entry pending, output, displayed, previous, ahead;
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
            auto area = region;
            auto token = cancel.get_token();
            bool warm = speculative;
            lock.unlock();

            std::error_code ec;
            // Archive members belong to one open reader. Reopening the archive
            // creates a new identity even if the path and timestamps are unchanged.
            if (!area.w && !job.path.archive)
                job.stamp = fs::last_write_time(job.path.diskPath(), ec);
            if (!warm && !area.w && !ec) {
                std::lock_guard guard(mutex);
                if (token.stop_requested())
                    continue;
                for (auto cache : {&ahead, &previous}) {
                    if (cache->image && cache->matches(job.path, job.bounds) && cache->stamp == job.stamp) {
                        job.image = std::move(cache->image);
#ifdef MYPIC_TEST
                        ++cacheHits;
#endif
                        break;
                    }
                }
            }
            HRESULT hr = S_OK;
            if (!job.image && !token.stop_requested()) {
                try {
#ifdef MYPIC_TEST
                    if (!warm)
                        ++decodeStarts;
                    else
                        ++prefetchStarts;
#endif
                    job.image = decode(job.path, token, area, job.bounds, warm);
                } catch (HRESULT failure) {
                    hr = failure;
                } catch (...) {
                    hr = E_FAIL;
                }
            }
            lock.lock();
            if (token.stop_requested())
                continue;
            if (warm) {
                if (job.image && !ec && job.image->size() <= previewBudget)
                    ahead = std::move(job);
            } else {
                output = std::move(job);
                error = hr;
                PostMessage(window, area.w ? detailed : loaded, serial, 0);
            }
        }
    }
    void enqueue(const ImageFile &path, SIZE bounds, Region area, bool warm, bool burst, bool cached = false) {
        // A foreground request for the preview currently decoding can use its
        // result on the next worker iteration without restarting the decoder.
        if (!(speculative && !warm && !cancel.stop_requested() && pending.matches(path, bounds))) {
            cancel.request_stop();
            cancel = std::stop_source{};
        }
        ++serial;
        pending = {path, bounds};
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
        pending = output = {};
        ready.notify_all();
    }

  public:
#ifdef MYPIC_TEST
    std::atomic_uint decodeStarts{0}, prefetchStarts{0}, cacheHits{0};
    bool hasPreview(const ImageFile &file, SIZE bounds) {
        std::lock_guard guard(mutex);
        return (ahead.image && ahead.matches(file, bounds)) || (previous.image && previous.matches(file, bounds));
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
        previous = ahead = {};
    }
    void clear(bool resetDisplay = false) {
        std::lock_guard guard(mutex);
        cancelPending();
        if (resetDisplay)
            displayed = {};
    }
    void request(HWND hwnd, const ImageFile &path, Region area = {}, SIZE bounds = {}, bool burst = false) {
        std::lock_guard guard(mutex);
        window = hwnd;
        if (!worker.joinable())
            worker = std::jthread([this](auto stop) { run(stop); });
        output = {};
        enqueue(path, bounds, area, false, burst);
    }
    bool usePreview(HWND hwnd, const ImageFile &path, SIZE bounds) {
        std::lock_guard guard(mutex);
        for (auto cache : {&ahead, &previous}) {
            if (!cache->image || !cache->matches(path, bounds))
                continue;
            cancelPending();
            if (!path.archive) {
                // WIC can keep decoding a cancelled RAW. Validate the cached file
                // off the UI thread without waiting for that decode to finish.
                if (!cacheWorker.joinable())
                    cacheWorker = std::jthread([this](auto stop) { run(stop, true); });
                window = hwnd;
                enqueue(path, bounds, {}, false, false, true);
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
        if (!speculative || cancel.stop_requested() || !pending.matches(path, bounds))
            return false;
        window = hwnd;
        enqueue(path, bounds, {}, false, false);
        return true;
    }
    void prefetch(const ImageFile &path, SIZE bounds) {
        std::lock_guard guard(mutex);
        if (previous.image && (previous.bounds.cx != bounds.cx || previous.bounds.cy != bounds.cy))
            previous = {};
        if (ahead.image && ahead.matches(path, bounds))
            return;
        ahead = {};
        if (previous.image && previous.matches(path, bounds))
            return;
        if (speculative && !cancel.stop_requested() && pending.matches(path, bounds))
            return;
        enqueue(path, bounds, {}, true, false);
    }
    bool take(UINT id, Picture &pic, HRESULT &hr, bool retain = false) {
        std::lock_guard guard(mutex);
        if (serial != id)
            return false;
        previous = {};
        if (retain && pic && pic->size() <= previewBudget &&
            (!pic->area.w || pic->area == pic->fittedRegion(output.bounds))) {
            previous = std::move(displayed);
            previous.bounds = output.bounds;
            previous.image = std::move(pic);
        }
        pic = std::move(output.image);
        displayed = std::move(output);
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
