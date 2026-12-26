// How the Vulkan library inside Windows (windows_vulkan.cpp) talks to the app (screen.cpp).
// One connection carries one swapchain: a set of pictures that take turns on the screen.
#pragma once

#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>

namespace screen {

enum class Kind : uint32_t {
    // Windows to app.
    Create,   // a = width, b = height, c = number of pictures, d = 1 to send pixels, 0 to share memory
    Pixels,   // a = picture, b = bytes per row, c = size in bytes; with a file descriptor
    Present,  // a = picture, finished drawing
    // App to Windows.
    Memory,   // a = picture, b = bytes per row, c = size in bytes; with a file descriptor
    Release,  // a = picture, may be drawn into again
    Input,    // a = InputKind, then what that kind says
};

enum class InputKind : uint32_t {
    MoveBy,   // b, c = pixels
    MoveTo,   // b, c = 0..65535 across the screen
    Button,   // b = 0 left, 1 right, 2 middle; c = 1 pressed, 0 released
    Key,      // b = Windows key code; c = scan code, with 0x100 for extended keys; d = 1 pressed, 0 released
    Wheel,    // b = how far, 120 for each step, below 0 towards the player
};

struct Message {
    Kind kind;
    uint32_t a = 0, b = 0, c = 0, d = 0;
};

inline bool send(int socket, const Message& message, int fd = -1) {
    iovec data{const_cast<Message*>(&message), sizeof(message)};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    msghdr header{};
    header.msg_iov = &data;
    header.msg_iovlen = 1;
    if (fd >= 0) {
        header.msg_control = control;
        header.msg_controllen = sizeof(control);
        cmsghdr* part = CMSG_FIRSTHDR(&header);
        part->cmsg_level = SOL_SOCKET;
        part->cmsg_type = SCM_RIGHTS;
        part->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(part), &fd, sizeof(int));
    }
    return TEMP_FAILURE_RETRY(sendmsg(socket, &header, MSG_NOSIGNAL)) == sizeof(message);
}

// Waits for a message. The caller owns *fd, which is -1 when none came along.
inline bool receive(int socket, Message* message, int* fd) {
    iovec data{message, sizeof(*message)};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    msghdr header{};
    header.msg_iov = &data;
    header.msg_iovlen = 1;
    header.msg_control = control;
    header.msg_controllen = sizeof(control);
    *fd = -1;
    ssize_t size = TEMP_FAILURE_RETRY(recvmsg(socket, &header, MSG_CMSG_CLOEXEC));
    for (cmsghdr* part = CMSG_FIRSTHDR(&header); part; part = CMSG_NXTHDR(&header, part)) {
        if (part->cmsg_level == SOL_SOCKET && part->cmsg_type == SCM_RIGHTS) std::memcpy(fd, CMSG_DATA(part), sizeof(int));
    }
    if (size == sizeof(*message)) return true;
    if (*fd >= 0) close(*fd);
    *fd = -1;
    return false;
}

}  // namespace screen
