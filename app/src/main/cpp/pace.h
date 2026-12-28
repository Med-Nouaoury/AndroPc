// When to show a game's pictures if there is one more between every two of them.
#pragma once

#include <algorithm>
#include <chrono>

class Pace {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    struct Times { bool halfway; Time halfwayAt, pictureAt; };

    // The game has finished a picture.
    void picture(Time now) {
        double gap = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        if (gap > kPause) {  // It was loading, or this is the first one.
            count_ = 0;
            gap_ = 0;
            return;
        }
        count_++;
        // One late picture must not slow down the ones after it.
        if (count_ > kLearning) gap = std::min(gap, gap_ * 2);
        gap_ += (gap - gap_) / std::min(count_, kLearning);
    }

    // Whether one more between every two is worth it: the screen has time for both, and things have not moved too far.
    bool doubles(int hertz) {
        if (count_ < kLearning) return doubles_ = false;
        double speed = 1 / gap_, most = hertz / 2.0;
        doubles_ = doubles_ ? speed >= 13 && speed <= most * 1.15 : speed >= 16 && speed <= most * 1.05;
        return doubles_;
    }

    // For the picture that was just finished, and the one between it and the picture before.
    Times next(Time now) {
        auto half = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(gap_ / 2));
        // Too late: what waits has to be shown first, so save the time for one more.
        bool halfway = shown_ <= now + half;
        Times times{halfway, std::max(now, shown_ + half * 3 / 4), {}};
        times.pictureAt = halfway ? std::max(times.halfwayAt + half * 3 / 4, now + half) : shown_ + half * 3 / 4;
        shown_ = times.pictureAt;
        return times;
    }

private:
    static constexpr double kPause = 0.25;
    static constexpr int kLearning = 12;
    Time last_{}, shown_{};
    double gap_ = 0;  // seconds from one picture to the next
    int count_ = 0;
    bool doubles_ = false;
};
