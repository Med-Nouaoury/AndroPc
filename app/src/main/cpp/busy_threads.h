// A game's threads hand work to each other and each waits a little in between. Android takes that
// for a light load and slows the processor down, which makes every wait longer. This finds the
// game's busiest threads and tells Android how fast they need to be.
#pragma once

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

class BusyThreads {
public:
    // Call with every finished picture.
    void picture() {
        static const bool wanted = clamp() > 0 || target() > 0;
        if (!wanted) return;
        std::call_once(started_, [this] { std::thread(&BusyThreads::watch, this).detach(); });
        if (target() <= 0) return;
        auto now = std::chrono::steady_clock::now();
        int64_t took = std::chrono::duration_cast<std::chrono::nanoseconds>(now - last_).count();
        last_ = now;
        std::lock_guard<std::mutex> guard(lock_);
        if (session_ && took > 0 && took < 1'000'000'000) report_(session_, took);
    }

private:
    struct Attributes {  // sched_attr of Linux
        uint32_t size = sizeof(Attributes), policy = 0;
        uint64_t flags = 0;
        int32_t nice = 0;
        uint32_t priority = 0;
        uint64_t runtime = 0, deadline = 0, period = 0;
        uint32_t least = 0, most = 1024;
    };

    // The least speed for busy threads, where 1024 is the fastest core at full speed.
    static int clamp() {
        static const int value = number("ANDROPC_BOOST");
        return value;
    }
    // How long a picture may take, in nanoseconds.
    static int64_t target() {
        static const int64_t value = int64_t{1000} * number("ANDROPC_HINT");
        return value;
    }
    static int number(const char* name) {
        const char* text = getenv(name);
        return text ? atoi(text) : 0;
    }

    static void setLeast(int thread, uint32_t least) {
        Attributes a;
        a.flags = 0x08 | 0x10 | 0x20;  // keep policy, keep priority, change the least speed
        a.least = least;
        syscall(SYS_sched_setattr, thread, &a, 0);
    }

    // Processor time of each thread of the game so far, in hundredths of a second.
    static std::map<int, long> times() {
        std::map<int, long> found;
        DIR* folder = opendir("/proc/self/task");
        if (!folder) return found;
        while (dirent* entry = readdir(folder)) {
            int thread = atoi(entry->d_name);
            if (thread <= 0) continue;
            char path[64], text[512];
            snprintf(path, sizeof(path), "/proc/self/task/%d/stat", thread);
            int file = open(path, O_RDONLY | O_CLOEXEC);
            if (file < 0) continue;
            ssize_t size = read(file, text, sizeof(text) - 1);
            close(file);
            if (size <= 0) continue;
            text[size] = 0;
            const char* rest = strrchr(text, ')');
            long user = 0, system = 0;
            if (rest && sscanf(rest + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %ld %ld", &user, &system) == 2) {
                found[thread] = user + system;
            }
        }
        closedir(folder);
        return found;
    }

    void watch() {
        std::map<int, long> before = times();
        std::set<int> chosen;
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            std::map<int, long> now = times();
            std::vector<std::pair<long, int>> used;
            for (auto [thread, time] : now) {
                auto old = before.find(thread);
                long part = time - (old == before.end() ? 0 : old->second);
                // Threads that were chosen stay longer, so that they do not come and go.
                if (part >= (chosen.count(thread) ? 5 : 10)) used.push_back({part, thread});
            }
            before = std::move(now);
            std::sort(used.rbegin(), used.rend());
            if (used.size() > 6) used.resize(6);
            std::set<int> next;
            for (auto [part, thread] : used) next.insert(thread);
            if (next == chosen) continue;
            if (clamp() > 0) {
                for (int thread : chosen) if (!next.count(thread)) setLeast(thread, 0);
                for (int thread : next) if (!chosen.count(thread)) setLeast(thread, static_cast<uint32_t>(clamp()));
            }
            if (target() > 0) hint({next.begin(), next.end()});
            chosen = std::move(next);
        }
    }

    // Android's own way: it learns how long pictures take and how long they may take.
    void hint(const std::vector<int32_t>& threads) {
        static void* library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
        if (!library || threads.empty()) return;
        static const auto manager = reinterpret_cast<void* (*)()>(dlsym(library, "APerformanceHint_getManager"));
        static const auto create = reinterpret_cast<void* (*)(void*, const int32_t*, size_t, int64_t)>(dlsym(library, "APerformanceHint_createSession"));
        static const auto end = reinterpret_cast<void (*)(void*)>(dlsym(library, "APerformanceHint_closeSession"));
        report_ = reinterpret_cast<int (*)(void*, int64_t)>(dlsym(library, "APerformanceHint_reportActualWorkDuration"));
        if (!manager || !create || !end || !report_) return;
        static void* const service = manager();
        void* session = service ? create(service, threads.data(), threads.size(), target()) : nullptr;
        fprintf(stderr, "AndroPC: hint for %zu threads %s\n", threads.size(), session ? "accepted" : "refused");
        std::lock_guard<std::mutex> guard(lock_);
        if (session_) end(session_);
        session_ = session;
    }

    std::once_flag started_;
    std::mutex lock_;
    void* session_ = nullptr;
    int (*report_)(void*, int64_t) = nullptr;
    std::chrono::steady_clock::time_point last_{};
};
