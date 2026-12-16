#pragma once
#include "viewer.h"

class Loader {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        Path path;
        SIZE bounds{};
        fs::file_time_type stamp{};
        Picture image;
        bool matches(const Path &file, SIZE size) const {
            return same(path, file) && bounds.cx == size.cx && bounds.cy == size.cy;
        }
    };
    std::mutex mutex;
    std::condition_variable_any ready;
    std::stop_source cancel;
    Entry pending, output, displayed, previous, ahead;
    Region region;
    Clock::time_point notBefore{};
    bool queued = false, speculative = false;
    HRESULT error{};
    UINT serial = 0;
    HWND window{};
    std::jthread worker;

    void run(std::stop_token end) {
        Apartment com;
        while (!end.stop_requested()) {
            std::unique_lock lock(mutex);
            if (!ready.wait(lock, end, [&] { return queued; }))
                return;
            auto limit = Clock::now() + std::chrono::milliseconds(140);
            while (queued && !end.stop_requested() && Clock::now() < std::min(limit, notBefore)) {
                auto id = serial;
                auto until = std::min(limit, notBefore);
                ready.wait_until(lock, end, until, [&] { return serial != id; });
            }
            if (end.stop_requested())
                return;
            if (!queued)
                continue;
            queued = false;
            auto job = pending;
            auto area = region;
            auto token = cancel.get_token();
            bool warm = speculative;
            lock.unlock();

            std::error_code ec;
            if (!area.w)
                job.stamp = fs::last_write_time(job.path, ec);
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
                if (job.image && !ec && job.image->frames.size() == 1)
                    ahead = std::move(job);
            } else {
                output = std::move(job);
                error = hr;
                PostMessage(window, area.w ? detailed : loaded, serial, 0);
            }
        }
    }
    void enqueue(const Path &path, SIZE bounds, Region area, bool warm, bool burst) {
        // A foreground request for the preview currently decoding can use its
        // result on the next worker iteration without restarting the decoder.
        if (!(speculative && !warm && !cancel.stop_requested() && pending.matches(path, bounds))) {
            cancel.request_stop();
            cancel = std::stop_source{};
        }
        ++serial;
        pending = {path, bounds};
        speculative = warm;
        region = area;
        notBefore = burst ? Clock::now() + std::chrono::milliseconds(42) : Clock::time_point{};
        queued = true;
        ready.notify_one();
    }
    void cancelPending() {
        ++serial;
        cancel.request_stop();
        queued = false;
        output = {};
        ready.notify_one();
    }

  public:
#ifdef MYPIC_TEST
    std::atomic_uint decodeStarts{0}, cacheHits{0};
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
    void clear() {
        std::lock_guard guard(mutex);
        cancelPending();
    }
    void request(HWND hwnd, const Path &path, Region area = {}, SIZE bounds = {}, bool burst = false) {
        std::lock_guard guard(mutex);
        window = hwnd;
        if (!worker.joinable())
            worker = std::jthread([this](auto stop) { run(stop); });
        output = {};
        enqueue(path, bounds, area, false, burst);
    }
    void prefetch(const Path &path, SIZE bounds) {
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
        if (retain && pic && pic->area.w && pic->frames.size() == 1 && pic->size() <= previewBudget &&
            pic->area == pic->fittedRegion(output.bounds)) {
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
        if (worker.joinable()) {
            worker.request_stop();
            worker.join();
        }
    }
};
