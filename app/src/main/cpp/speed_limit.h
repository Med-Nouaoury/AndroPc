// Slows a game down to the wanted speed. DXVK and VKD3D-Proton do that for DirectX, but nothing does for games that use
// OpenGL or Vulkan themselves.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <thread>

#include "live.h"

namespace side {

/**
 * Called for every picture, by one thread at a time. limitsItself: the usual limit is kept elsewhere, so only a lower one
 * that the app asks for while the game runs is kept here.
 */
inline void keepSpeedLimit(bool limitsItself = false) {
    using Clock = std::chrono::steady_clock;
    static const int usual = [] {
        const char* limit = getenv("ANDROPC_SPEED_LIMIT");
        return limit ? std::max(atoi(limit), 0) : 0;
    }();
    const int asked = static_cast<int>(live::orders().limit.load(std::memory_order_relaxed));
    const bool lower = asked > 0 && (!usual || asked < usual);
    if (!lower && limitsItself) return;
    const int speed = lower ? asked : usual;
    const auto least = std::chrono::nanoseconds(speed ? 1'000'000'000 / speed : 0);
    static Clock::time_point next{};
    auto now = Clock::now();
    // The limit may just have been raised.
    next = std::min(next, now + least);
    if (now < next) std::this_thread::sleep_until(next);
    // A slow picture is not made up for with faster ones, but small delays of the sleep are.
    next = std::max(next + least, now - least / 4);
}

}  // namespace side
