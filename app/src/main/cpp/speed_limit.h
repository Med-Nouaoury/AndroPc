// Slows a game down to the wanted speed. DXVK and VKD3D-Proton do that for DirectX, but nothing does for games that use
// OpenGL or Vulkan themselves.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <thread>

namespace side {

/** Called for every picture, by one thread at a time. */
inline void keepSpeedLimit() {
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    static const auto least = [] {
        const char* limit = getenv("ANDROPC_SPEED_LIMIT");
        int speed = limit ? atoi(limit) : 0;
        return speed > 0 ? std::chrono::nanoseconds(1'000'000'000 / speed) : 0ns;
    }();
    static Clock::time_point next{};
    auto now = Clock::now();
    if (now < next) std::this_thread::sleep_until(next);
    // A slow picture is not made up for with faster ones, but small delays of the sleep are.
    next = std::max(next + least, now - least / 4);
}

}  // namespace side
