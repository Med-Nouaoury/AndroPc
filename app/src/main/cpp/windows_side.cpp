#include "windows_side.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/un.h>

#include <algorithm>
#include <string>

using screen::Kind;
using screen::Message;

namespace side {

void say(const char* format, ...) {
    va_list values, again;
    va_start(values, format);
    va_copy(again, values);
    std::string text(static_cast<size_t>(std::max(vsnprintf(nullptr, 0, format, values), 0)) + 1, 0);
    vsnprintf(text.data(), text.size(), format, again);
    va_end(again);
    va_end(values);
    fprintf(stderr, "screen: %s\n", text.c_str());
}

int connectScreen() {
    const char* path = getenv("ANDROPC_SCREEN");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (!path || strlen(path) >= sizeof(address.sun_path)) return -1;
    strcpy(address.sun_path, path);
    int fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address))) {
        // Some callers try it again and again.
        static std::atomic<int> told{0};
        if (int error = errno; told.exchange(error) != error) say("cannot reach the app's screen, error %d", error);
        close(fd);
        return -1;
    }
    return fd;
}

BusyThreads& busyThreads() {
    static BusyThreads& threads = *new BusyThreads;
    return threads;
}

PixelPictures::PixelPictures(uint32_t w, uint32_t h, uint32_t count, uint32_t flags, std::function<void()> changed)
    : width(w), height(h), socket_(connectScreen()), pictures_(count), changed_(std::move(changed)) {
    if (socket_ < 0 || !screen::send(socket_, {Kind::Create, width, height, count, flags | screen::kPixels})) return;
    for (uint32_t i = 0; i < count; i++) {
        int fd = static_cast<int>(syscall(__NR_memfd_create, "andropc-picture", 1u /* MFD_CLOEXEC */));
        if (fd < 0) return;
        void* pixels = MAP_FAILED;
        if (ftruncate(fd, static_cast<off_t>(bytes())) == 0) pixels = mmap(nullptr, bytes(), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (pixels != MAP_FAILED) pictures_[i].pixels = static_cast<uint32_t*>(pixels);
        bool sent = pixels != MAP_FAILED && screen::send(socket_, {Kind::Pixels, i, width * 4, static_cast<uint32_t>(bytes())}, fd);
        close(fd);
        if (!sent) return;
    }
    connected_ = true;
    listener_ = std::thread(&PixelPictures::listen, this);
}

PixelPictures::~PixelPictures() {
    if (socket_ >= 0) shutdown(socket_, SHUT_RDWR);
    if (listener_.joinable()) listener_.join();
    if (socket_ >= 0) close(socket_);
    for (Picture& picture : pictures_) if (picture.pixels) munmap(picture.pixels, bytes());
}

bool PixelPictures::works() {
    std::lock_guard<std::mutex> guard(lock_);
    return connected_;
}

int PixelPictures::take(std::chrono::milliseconds limit) {
    std::unique_lock<std::mutex> guard(lock_);
    int found = -1;
    wake_.wait_for(guard, limit, [&] {
        for (size_t i = 0; i < pictures_.size() && found < 0; i++) if (pictures_[i].free) found = static_cast<int>(i);
        return found >= 0 || !connected_;
    });
    if (!connected_) return -1;
    if (found >= 0) pictures_[found].free = false;
    return found;
}

void PixelPictures::show(int index, bool toFront) {
    if (!screen::send(socket_, {Kind::Present, static_cast<uint32_t>(index), toFront ? 1u : 0u})) drop(index);
}

void PixelPictures::drop(int index) {
    std::lock_guard<std::mutex> guard(lock_);
    pictures_[index].free = true;
    wake_.notify_all();
}

int PixelPictures::refused() {
    std::lock_guard<std::mutex> guard(lock_);
    return std::exchange(refused_, -1);
}

bool PixelPictures::again() {
    std::lock_guard<std::mutex> guard(lock_);
    return std::exchange(again_, false);
}

void PixelPictures::listen() {
    Message message;
    int fd;
    while (screen::receive(socket_, &message, &fd)) {
        if (fd >= 0) close(fd);
        if (message.kind == Kind::Input) {
            takeInput(message);
            continue;
        }
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (message.kind == Kind::Release && message.a < pictures_.size()) {
                if (message.b) {
                    // The caller may show it once more. The one before it is of no use then.
                    if (refused_ >= 0) pictures_[refused_].free = true;
                    refused_ = static_cast<int>(message.a);
                } else {
                    pictures_[message.a].free = true;
                }
            } else if (message.kind == Kind::Again) {
                again_ = true;
            }
            wake_.notify_all();
        }
        if (changed_) changed_();
    }
    {
        std::lock_guard<std::mutex> guard(lock_);
        connected_ = false;
        wake_.notify_all();
    }
    if (changed_) changed_();
}

}  // namespace side
