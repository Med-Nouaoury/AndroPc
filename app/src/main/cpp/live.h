// What the app may change while a game runs. The app (Live.kt) and the library in the game's process share one small file.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace live {

struct Orders {
    std::atomic<uint32_t> limit;     // pictures per second, 0 for the usual limit
    std::atomic<uint32_t> shading;   // how many pixels get one color: 0 for one, 1 for 2x1, 2 for 2x2
    std::atomic<uint32_t> canShade;  // set by the game's side when the graphics chip can do the latter
};
static_assert(sizeof(Orders) == 12 && std::atomic<uint32_t>::is_always_lock_free);

#ifdef _WIN32
Orders& orders();  // tests on a PC bring their own
#else
inline Orders& orders() {
    static Orders& shared = *[] {
        static Orders none{};
        const char* path = getenv("ANDROPC_LIVE");
        int file = path ? open(path, O_RDWR | O_CLOEXEC) : -1;
        if (file < 0) return &none;
        void* memory = lseek(file, 0, SEEK_END) >= off_t{sizeof(Orders)} ? mmap(nullptr, sizeof(Orders), PROT_READ | PROT_WRITE, MAP_SHARED, file, 0)
                                                                         : MAP_FAILED;
        close(file);
        return memory == MAP_FAILED ? &none : static_cast<Orders*>(memory);
    }();
    return shared;
}
#endif

}  // namespace live
