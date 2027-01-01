#pragma once
#include "viewer.h"

// One scan in progress and at most one replacement. A new open invalidates
// both the unfinished enumeration and any result already posted to the HWND.
class ImageScanner {
  public:
    enum class Kind { File, Folder, Archive };
    void start(HWND window, Path path, Kind kind, UINT depth = 0, bool archives = false);
    void cancel();
    bool take(UINT id, List &files);
    ~ImageScanner();

  private:
    struct Request {
        HWND window{};
        Path path;
        Kind kind{};
        UINT depth{};
        bool archives{};
    };
    std::mutex mutex;
    std::condition_variable_any ready;
    std::stop_source stop;
    Request pending;
    List found;
    UINT generation = 0;
    std::jthread worker;
    void run(std::stop_token end);
};
