#pragma once
#include "viewer.h"

class Loader {
    struct Entry {
        Path path;
        Picture image;
        fs::file_time_type stamp;
    };
    // Worker-owned. The displayed image already has an owner on the UI thread.
    Entry ahead;
    std::atomic_size_t aheadBytes{0};
    void dropAhead() {
        ahead = {};
        aheadBytes = 0;
    }
    std::mutex mutex;
    std::condition_variable_any ready;
    std::stop_source cancel;
    List pending;
    Region region;
    SIZE viewport{};
    using Clock = std::chrono::steady_clock;
    Clock::time_point notBefore{};
    bool trimRequested = false;
    HWND window{};
    std::jthread worker;
    void run(std::stop_token end) {
        Apartment com;
        while (!end.stop_requested()) {
            std::unique_lock lock(mutex);
            auto hasWork = [&] { return trimRequested || !pending.empty(); };
            if (ahead.image && !ready.wait_for(lock, end, std::chrono::milliseconds(900), hasWork)) {
                dropAhead();
                continue;
            }
            if (!ready.wait(lock, end, hasWork))
                return;
            // Only superseded navigation waits for a quiet gap. Stop waiting
            // periodically even when a key stays down or the wheel keeps moving.
            auto limit = Clock::now() + std::chrono::milliseconds(140);
            while (!trimRequested && !pending.empty() && !end.stop_requested() &&
                   Clock::now() < std::min(limit, notBefore)) {
                auto id = serial;
                auto until = std::min(limit, notBefore);
                ready.wait_until(lock, end, until, [&] { return serial != id || trimRequested; });
            }
            if (end.stop_requested())
                return;
            if (trimRequested) {
                dropAhead();
                trimRequested = false;
            }
            auto jobs = std::move(pending);
            auto area = region;
            auto bounds = viewport;
            pending.clear();
            auto token = cancel.get_token();
            lock.unlock();
            for (size_t i = 0; i < jobs.size() && !token.stop_requested(); ++i) {
                bool speculative = i != 0;
                if (speculative) {
                    std::lock_guard guard(mutex);
                    if (trimRequested)
                        break;
                }
                auto &path = jobs[i];
                std::error_code ec;
                auto stamp =
                    (speculative || ahead.image) ? fs::last_write_time(path, ec) : fs::file_time_type{};
                Picture result;
                HRESULT hr = S_OK;
                if (!ec && ahead.image && same(ahead.path, path) && ahead.stamp == stamp)
                    result = std::move(ahead.image);
                dropAhead();
                if (!result) {
                    try {
#ifdef MYPIC_TEST
                        ++decodeStarts;
#endif
                        result = decode(path, token, area, bounds, speculative);
                    } catch (HRESULT error) {
                        hr = error;
                    } catch (...) {
                        hr = E_FAIL;
                    }
                }
                if (speculative) {
                    // If navigation caught up while decoding, hand the completed
                    // preview to the next request instead of decoding it twice.
                    std::lock_guard guard(mutex);
                    bool caughtUp = !pending.empty() && same(pending.front(), path) &&
                                    bounds.cx == viewport.cx && bounds.cy == viewport.cy;
                    if (result && !ec && !trimRequested && (!token.stop_requested() || caughtUp) &&
                        result->frames.size() == 1) {
                        ahead = {path, std::move(result), stamp};
                        aheadBytes = ahead.image->size();
                    }
                } else {
                    std::lock_guard guard(mutex);
                    if (token.stop_requested())
                        break;
                    output = result;
                    error = hr;
                    PostMessage(window, area.w ? detailed : loaded, serial, 0);
                    if (result && result->size() > 128ull << 20)
                        break;
                }
            }
        }
    }
    Picture output;
    HRESULT error{};
    UINT serial = 0;

  public:
#ifdef MYPIC_TEST
    std::atomic_uint decodeStarts{0};
#endif
    size_t prefetchedBytes() const { return aheadBytes.load(); }
    void trim() {
        std::lock_guard guard(mutex);
        trimRequested = true;
        if (pending.size() > 1)
            pending.resize(1);
        ready.notify_one();
    }
    void clear() {
        std::lock_guard guard(mutex);
        ++serial;
        cancel.request_stop();
        pending.clear();
        output.reset();
        ready.notify_one();
    }
    void request(HWND hwnd, List jobs, Region area = {}, SIZE bounds = {}, bool burst = false) {
        std::lock_guard guard(mutex);
        region = area;
        viewport = bounds;
        notBefore = burst ? Clock::now() + std::chrono::milliseconds(42) : Clock::time_point{};
        window = hwnd;
        if (!worker.joinable())
            worker = std::jthread([this](auto stop) { run(stop); });
        cancel.request_stop();
        cancel = std::stop_source{};
        ++serial;
        output.reset();
        pending = std::move(jobs);
        ready.notify_one();
    }
    bool take(UINT id, Picture &pic, HRESULT &hr) {
        std::lock_guard guard(mutex);
        if (serial != id)
            return false;
        pic = std::move(output);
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
