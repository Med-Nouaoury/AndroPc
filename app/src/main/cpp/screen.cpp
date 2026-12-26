// The app's side of the Windows screen: takes finished pictures and hands them to Android's
// compositor without copying them, and sends touches back.
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <android/surface_control.h>
#include <jni.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "screen_protocol.h"

using screen::InputKind;
using screen::Kind;
using screen::Message;

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "AndroPC", __VA_ARGS__)

namespace {

constexpr uint32_t kMostPictures = 16;

struct Picture {
    AHardwareBuffer* buffer = nullptr;
    // Only when Windows sends pixels instead of drawing into the buffer.
    const uint8_t* pixels = nullptr;
    size_t size = 0, row = 0;
};

struct Client {
    const int socket;
    std::mutex sending;
    uint32_t width = 0, height = 0;
    std::vector<Picture> pictures;
    int shown = -1;  // guarded by Display::lock

    explicit Client(int s) : socket(s) {}
    Client(const Client&) = delete;
    ~Client() {
        for (Picture& p : pictures) {
            if (p.buffer) AHardwareBuffer_release(p.buffer);
            if (p.pixels) munmap(const_cast<uint8_t*>(p.pixels), p.size);
        }
        close(socket);
    }
    bool send(const Message& message, int fd = -1) {
        std::lock_guard<std::mutex> guard(sending);
        return screen::send(socket, message, fd);
    }
    void release(int picture) {
        if (picture >= 0) send({Kind::Release, static_cast<uint32_t>(picture)});
    }
};

struct Display {
    std::mutex lock;
    ASurfaceControl* control = nullptr;
    int width = 0, height = 0;
    std::shared_ptr<Client> client;  // the one that showed a picture last
    int listener = -1;
    std::atomic<uint32_t> frames{0};
} display;

// What to do when a picture has replaced the one before it.
struct Replaced {
    std::shared_ptr<Client> client;
    ASurfaceControl* control;
    int picture;
};

void onReplaced(void* context, ASurfaceTransactionStats* stats) {
    std::unique_ptr<Replaced> done(static_cast<Replaced*>(context));
    int fence = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, done->control);
    if (fence >= 0) {
        pollfd wait{fence, POLLIN, 0};
        poll(&wait, 1, 1000);
        close(fence);
    }
    done->client->release(done->picture);
}

// The graphics memory behind a buffer. Android only offers to send it to another process, so
// send it to ourselves and keep the largest part; the others describe it.
int memoryOf(AHardwareBuffer* buffer, size_t* size) {
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) return -1;
    int best = -1;
    *size = 0;
    if (AHardwareBuffer_sendHandleToUnixSocket(buffer, pair[0]) == 0) {
        char bytes[4096];
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int) * 32)];
        iovec data{bytes, sizeof(bytes)};
        msghdr header{};
        header.msg_iov = &data;
        header.msg_iovlen = 1;
        header.msg_control = control;
        header.msg_controllen = sizeof(control);
        if (TEMP_FAILURE_RETRY(recvmsg(pair[1], &header, MSG_CMSG_CLOEXEC)) > 0) {
            for (cmsghdr* part = CMSG_FIRSTHDR(&header); part; part = CMSG_NXTHDR(&header, part)) {
                if (part->cmsg_level != SOL_SOCKET || part->cmsg_type != SCM_RIGHTS) continue;
                size_t count = (part->cmsg_len - CMSG_LEN(0)) / sizeof(int);
                for (size_t i = 0; i < count; i++) {
                    int fd;
                    std::memcpy(&fd, CMSG_DATA(part) + i * sizeof(int), sizeof(int));
                    off_t length = lseek(fd, 0, SEEK_END);
                    if (length > 0 && static_cast<size_t>(length) > *size) {
                        if (best >= 0) close(best);
                        best = fd;
                        *size = static_cast<size_t>(length);
                    } else {
                        close(fd);
                    }
                }
            }
        }
    }
    close(pair[0]);
    close(pair[1]);
    return best;
}

bool create(Client& client, const Message& request) {
    if (!client.pictures.empty() || !request.a || !request.b || !request.c || request.c > kMostPictures) return false;
    bool sendsPixels = request.d;
    client.width = request.a;
    client.height = request.b;
    client.pictures.resize(request.c);
    for (uint32_t i = 0; i < request.c; i++) {
        AHardwareBuffer_Desc wanted{};
        wanted.width = request.a;
        wanted.height = request.b;
        wanted.layers = 1;
        wanted.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        // Asking for processor access gives plain rows of pixels, which every graphics driver understands.
        wanted.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT |
                       AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                       AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
        AHardwareBuffer*& buffer = client.pictures[i].buffer;
        if (AHardwareBuffer_allocate(&wanted, &buffer)) {
            wanted.usage &= ~AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
            if (AHardwareBuffer_allocate(&wanted, &buffer)) {
                LOG("screen: no memory for a %ux%u picture", request.a, request.b);
                return false;
            }
        }
        if (sendsPixels) continue;
        AHardwareBuffer_Desc got{};
        AHardwareBuffer_describe(buffer, &got);
        size_t size = 0;
        int fd = memoryOf(buffer, &size);
        // Without a descriptor Windows sees that it has to send pixels.
        bool sent = client.send({Kind::Memory, i, got.stride * 4, static_cast<uint32_t>(size)}, fd);
        if (fd >= 0) close(fd);
        if (!sent) return false;
    }
    LOG("screen: %u pictures of %ux%u, %s", request.c, request.a, request.b, sendsPixels ? "copied" : "shared");
    return true;
}

bool copyPixels(const Client& client, const Picture& picture) {
    AHardwareBuffer_Desc got{};
    AHardwareBuffer_describe(picture.buffer, &got);
    void* target = nullptr;
    if (AHardwareBuffer_lock(picture.buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, nullptr, &target)) return false;
    for (uint32_t y = 0; y < client.height; y++) {
        std::memcpy(static_cast<uint8_t*>(target) + size_t{y} * got.stride * 4, picture.pixels + y * picture.row, size_t{client.width} * 4);
    }
    return AHardwareBuffer_unlock(picture.buffer, nullptr) == 0;
}

void show(const std::shared_ptr<Client>& client, int index) {
    Picture& picture = client->pictures[index];
    if (picture.pixels) copyPixels(*client, picture);
    display.frames++;
    {
        std::lock_guard<std::mutex> guard(display.lock);
        display.client = client;
        if (display.control) {
            float scale = std::min(static_cast<float>(display.width) / client->width,
                                   static_cast<float>(display.height) / client->height);
            int w = static_cast<int>(client->width * scale), h = static_cast<int>(client->height * scale);
            int x = (display.width - w) / 2, y = (display.height - h) / 2;
            ARect from{0, 0, static_cast<int>(client->width), static_cast<int>(client->height)};
            ARect to{x, y, x + w, y + h};
            ASurfaceTransaction* change = ASurfaceTransaction_create();
            ASurfaceTransaction_setBuffer(change, display.control, picture.buffer, -1);
            ASurfaceTransaction_setBufferTransparency(change, display.control, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
            ASurfaceTransaction_setGeometry(change, display.control, from, to, 0);
            ASurfaceTransaction_setOnComplete(change, new Replaced{client, display.control, client->shown}, onReplaced);
            client->shown = index;
            ASurfaceTransaction_apply(change);
            ASurfaceTransaction_delete(change);
            return;
        }
    }
    // The app is not visible: keep the game going, but not faster than a screen would.
    usleep(16'000);
    client->release(index);
}

void serve(std::shared_ptr<Client> client) {
    Message message;
    int fd;
    while (screen::receive(client->socket, &message, &fd)) {
        bool known = message.a < client->pictures.size();
        if (message.kind == Kind::Create) {
            if (!create(*client, message)) break;
        } else if (message.kind == Kind::Pixels && known && fd >= 0 && !client->pictures[message.a].pixels &&
                   message.b >= client->width * 4 && message.c >= size_t{message.b} * client->height) {
            void* pixels = mmap(nullptr, message.c, PROT_READ, MAP_SHARED, fd, 0);
            if (pixels == MAP_FAILED) break;
            Picture& picture = client->pictures[message.a];
            picture.pixels = static_cast<uint8_t*>(pixels);
            picture.size = message.c;
            picture.row = message.b;
        } else if (message.kind == Kind::Present && known) {
            show(client, static_cast<int>(message.a));
        } else {
            break;
        }
        if (fd >= 0) close(fd);
        fd = -1;
    }
    if (fd >= 0) close(fd);
    shutdown(client->socket, SHUT_RDWR);
    std::lock_guard<std::mutex> guard(display.lock);
    if (display.client == client) display.client = nullptr;
}

void sendInput(InputKind kind, uint32_t b, uint32_t c, uint32_t d) {
    std::shared_ptr<Client> client;
    {
        std::lock_guard<std::mutex> guard(display.lock);
        client = display.client;
    }
    if (client) client->send({Kind::Input, static_cast<uint32_t>(kind), b, c, d});
}

}  // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_com_andropc_app_play_Screen_listen(JNIEnv* env, jobject, jstring path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const char* text = env->GetStringUTFChars(path, nullptr);
    std::string name = text;
    env->ReleaseStringUTFChars(path, text);
    if (name.size() >= sizeof(address.sun_path)) return JNI_FALSE;
    std::memcpy(address.sun_path, name.c_str(), name.size() + 1);
    std::lock_guard<std::mutex> guard(display.lock);
    if (display.listener >= 0) return JNI_TRUE;
    unlink(name.c_str());
    int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (listener < 0) return JNI_FALSE;
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || listen(listener, 4)) {
        close(listener);
        return JNI_FALSE;
    }
    display.listener = listener;
    std::thread([listener] {
        while (true) {
            int socket = TEMP_FAILURE_RETRY(accept4(listener, nullptr, nullptr, SOCK_CLOEXEC));
            if (socket < 0) {
                LOG("screen: cannot accept, error %d", errno);
                usleep(100'000);
                continue;
            }
            std::thread(serve, std::make_shared<Client>(socket)).detach();
        }
    }).detach();
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_andropc_app_play_Screen_setSurface(JNIEnv* env, jobject, jobject surface, jint width, jint height) {
    std::shared_ptr<Client> client;
    int shown = -1;
    {
        std::lock_guard<std::mutex> guard(display.lock);
        if (display.control) {
            ASurfaceTransaction* change = ASurfaceTransaction_create();
            ASurfaceTransaction_reparent(change, display.control, nullptr);
            ASurfaceTransaction_apply(change);
            ASurfaceTransaction_delete(change);
            ASurfaceControl_release(display.control);
            display.control = nullptr;
            client = display.client;
            if (client) std::swap(shown, client->shown);
        }
        if (surface) {
            ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
            if (window) {
                display.control = ASurfaceControl_createFromWindow(window, "AndroPC screen");
                ANativeWindow_release(window);
            }
            display.width = width;
            display.height = height;
            if (!display.control) LOG("screen: Android gave no layer to draw on");
        }
    }
    if (client) client->release(shown);
}

extern "C" JNIEXPORT jint JNICALL Java_com_andropc_app_play_Screen_frames(JNIEnv*, jobject) {
    return static_cast<jint>(display.frames.load());
}

extern "C" JNIEXPORT void JNICALL
Java_com_andropc_app_play_Screen_input(JNIEnv*, jobject, jint kind, jint b, jint c, jint d) {
    sendInput(static_cast<InputKind>(kind), static_cast<uint32_t>(b), static_cast<uint32_t>(c), static_cast<uint32_t>(d));
}
