// The socket through which Windows programs reach the app's screen.
#pragma once

#include <errno.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace screen {

/**
 * A socket lives as long as the app, but its file does not have to: Android empties an app's cache when the phone is full, also
 * while the app runs. Then no program reaches the screen any more, and a game waits for ever with a message that nobody sees.
 * So [open] looks at every start of a game whether the file is still ours, and otherwise makes a new one.
 */
class Door {
public:
    /** [visit] gets every connection, on a thread that must not wait. */
    explicit Door(std::function<void(int)> visit) : visit_(std::move(visit)) {}

    bool open(const std::string& path) {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (path.size() >= sizeof(address.sun_path)) return false;
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        std::lock_guard<std::mutex> guard(lock_);
        struct stat now{};
        bool there = stat(path.c_str(), &now) == 0;
        if (listener_ >= 0 && there && S_ISSOCK(now.st_mode) && now.st_ino == made_.st_ino && now.st_dev == made_.st_dev) return true;
        // Its thread closes it. Programs that are connected already stay connected.
        if (listener_ >= 0) shutdown(listener_, SHUT_RDWR);
        listener_ = -1;
        unlink(path.c_str());
        int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        if (listener < 0) return false;
        if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || listen(listener, 4) || stat(path.c_str(), &made_)) {
            close(listener);
            return false;
        }
        listener_ = listener;
        std::thread(&Door::wait, visit_, listener).detach();
        return true;
    }

private:
    static void wait(const std::function<void(int)> visit, int listener) {
        while (true) {
            int found = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
            if (found >= 0) {
                visit(found);
            } else if (errno == EINVAL || errno == EBADF) {
                break;  // shut down by open()
            } else if (errno != EINTR) {
                usleep(100'000);  // too many files are open
            }
        }
        close(listener);
    }

    std::mutex lock_;
    std::function<void(int)> visit_;
    int listener_ = -1;
    struct stat made_{};
};

}  // namespace screen
