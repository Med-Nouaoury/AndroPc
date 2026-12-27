// What the parts of the library that Wine loads share: windows_vulkan.cpp, windows_opengl.cpp and windows_screen.cpp.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "busy_threads.h"
#include "screen_protocol.h"

namespace side {

using Clock = std::chrono::steady_clock;

// Writes a line into the game's log.
__attribute__((format(printf, 1, 2))) void say(const char* format, ...);

// Opens a connection to the app. Returns -1 when there is none.
int connectScreen();

// Keeps what the player did until Windows asks for it.
void takeInput(const screen::Message& message);

BusyThreads& busyThreads();

// Pictures whose pixels are written by the processor: red, green, blue, alpha; the row at the top first.
class PixelPictures {
public:
    // [changed] is called from another thread when the app says something. It must not destroy this.
    PixelPictures(uint32_t width, uint32_t height, uint32_t count, uint32_t flags, std::function<void()> changed = {});
    ~PixelPictures();
    PixelPictures(const PixelPictures&) = delete;

    const uint32_t width, height;

    // False when the app cannot be reached any more.
    bool works();
    // Waits for a picture that nobody uses, which the caller then may write. Returns -1 after [limit].
    int take(std::chrono::milliseconds limit);
    uint32_t* pixels(int index) const { return pictures_[index].pixels; }
    void show(int index, bool toFront = false);
    // Gives back a picture without showing it.
    void drop(int index);
    // The last picture that the app did not show because something else was in front, once. Otherwise -1.
    int refused();
    // Whether the app asked to see the picture again, once.
    bool again();

private:
    struct Picture {
        uint32_t* pixels = nullptr;
        bool free = true;
    };

    void listen();
    size_t bytes() const { return size_t{width} * height * 4; }

    int socket_ = -1;
    std::mutex lock_;
    std::condition_variable wake_;
    std::vector<Picture> pictures_;
    int refused_ = -1;
    bool again_ = false, connected_ = false;
    std::function<void()> changed_;
    std::thread listener_;
};

}  // namespace side
