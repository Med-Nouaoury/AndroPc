// The app's side of the Windows screen: takes finished pictures and hands them to Android's
// compositor without copying them, or draws them larger first (see sharp_scaler.h). It also draws
// the mouse pointer above them, and sends touches back.
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <android/surface_control.h>
#include <jni.h>
#include <linux/futex.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "pace.h"
#include "pads.h"
#include "screen_protocol.h"
#include "sharp_scaler.h"

using screen::InputKind;
using screen::Kind;
using screen::Message;

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "AndroPC", __VA_ARGS__)

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kMostPictures = 16;
constexpr uint32_t kLargestPointer = 256;
// Ordinary windows stay behind a game for this long after each of its pictures.
constexpr auto kGamePause = std::chrono::milliseconds(500);
// The pointer hides when it has not moved for this long.
constexpr auto kPointerTime = std::chrono::seconds(3);
// Drawing a picture larger is only worth it from here on.
constexpr float kScaledFrom = 1.1f;
// As far as pictures are drawn larger, in rows of pixels and as a factor, whichever is more.
constexpr float kSharpRows = 1080, kSharpScale = 1.5f;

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
    bool windows = false;  // sends ordinary windows, not a game's pictures
    std::vector<Picture> pictures;
    Clock::time_point last{};  // when it showed a picture; guarded by Display::lock
    // Only used by the thread that serves this client.
    std::unique_ptr<SharpScaler> scaler;
    bool scales = true, doubles = true;  // until it turns out that this phone cannot
    bool doubled = false;                // whether the last picture had one more before it
    Pace pace;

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
    void release(int picture, bool wasShown = true) {
        if (picture >= 0) send({Kind::Release, static_cast<uint32_t>(picture), wasShown ? 0u : 1u});
    }
};

struct Pointer {
    ASurfaceControl* control = nullptr;
    AHardwareBuffer* buffer = nullptr;  // null when the program hides it
    int width = 0, height = 0, hotX = 0, hotY = 0;
    float x = 0.5f, y = 0.5f;           // in the picture, from 0 to 1
    const Client* owner = nullptr;      // the program whose pointer this is
    Clock::time_point moved{};
    bool visible = false;
    std::condition_variable wake;
    bool watched = false;
};

struct Display {
    std::mutex lock;
    ASurfaceControl* control = nullptr;
    int width = 0, height = 0;
    std::function<void()> freeShown;  // what to do when the picture on the screen has been replaced
    std::shared_ptr<Client> client;  // the one that showed a picture last
    std::vector<std::weak_ptr<Client>> windows;  // those with ordinary windows
    ARect place{};  // of the picture on the phone's screen
    Pointer pointer;
    int listener = -1;
    std::atomic<uint32_t> frames{0}, between{0};  // the game's own pictures, and those made between them
    std::atomic<bool> sharp{false};  // draw small pictures larger with clear edges
    // How many quarters to the right Android turns pictures for the phone's panel. The display hardware puts pictures
    // together that are turned already. For others Android asks the graphics chip, which takes it from the game.
    std::atomic<int> turn{0};
    std::atomic<int> smoothHertz{0};  // the screen's rate when there should be one more picture between every two, or 0
} display;

// A finished picture for the screen.
struct Ready {
    std::shared_ptr<Client> client;
    AHardwareBuffer* buffer;
    int width, height;  // of what is in the buffer
    int fence;          // of the graphics chip, or -1
    std::function<void()> free;
    int turn = 0;       // how many quarters to the right it was turned already
};

// Pictures that wait for their time, in order.
struct Timetable {
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::pair<Clock::time_point, Ready>> waiting;
    bool running = false;
} timetable;

// What to do when a picture has replaced the one before it.
struct Replaced {
    std::function<void()> free;
    ASurfaceControl* control;
};

void waitFor(int fence) {
    if (fence < 0) return;
    pollfd wait{fence, POLLIN, 0};
    poll(&wait, 1, 1000);
    close(fence);
}

void onReplaced(void* context, ASurfaceTransactionStats* stats) {
    std::unique_ptr<Replaced> done(static_cast<Replaced*>(context));
    waitFor(ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, done->control));
    if (done->free) done->free();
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
    bool sendsPixels = request.d & screen::kPixels;
    client.windows = request.d & screen::kWindows;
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
    LOG("screen: %u pictures of %ux%u, %s", request.c, request.a, request.b, client.windows ? "ordinary windows" : sendsPixels ? "copied" : "shared");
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

// Puts the pointer where it belongs. Display::lock must be held.
void placePointer() {
    Pointer& p = display.pointer;
    if (!p.control) return;
    bool visible = p.buffer && display.client && Clock::now() - p.moved < kPointerTime;
    if (!visible && !p.visible) return;
    ASurfaceTransaction* change = ASurfaceTransaction_create();
    if (visible) {
        // As large as Windows would show it, but never smaller than its own pixels.
        float scale = std::max(1.0f, static_cast<float>(display.place.right - display.place.left) / static_cast<float>(display.client->width));
        int x = static_cast<int>(std::lround(display.place.left + p.x * (display.place.right - display.place.left) - p.hotX * scale));
        int y = static_cast<int>(std::lround(display.place.top + p.y * (display.place.bottom - display.place.top) - p.hotY * scale));
        ARect from{0, 0, p.width, p.height};
        ARect to{x, y, x + static_cast<int>(p.width * scale), y + static_cast<int>(p.height * scale)};
        ASurfaceTransaction_setBuffer(change, p.control, p.buffer, -1);
        ASurfaceTransaction_setZOrder(change, p.control, 1);  // the picture is at 0
        ASurfaceTransaction_setGeometry(change, p.control, from, to, 0);
    }
    ASurfaceTransaction_setVisibility(change, p.control, visible ? ASURFACE_TRANSACTION_VISIBILITY_SHOW : ASURFACE_TRANSACTION_VISIBILITY_HIDE);
    ASurfaceTransaction_apply(change);
    ASurfaceTransaction_delete(change);
    p.visible = visible;
    if (visible) p.wake.notify_all();
}

// Hides the pointer when it rests.
void watchPointer() {
    std::unique_lock<std::mutex> guard(display.lock);
    Pointer& p = display.pointer;
    while (true) {
        p.wake.wait(guard, [&] { return p.visible; });
        p.wake.wait_until(guard, p.moved + kPointerTime);
        if (Clock::now() - p.moved >= kPointerTime) placePointer();
    }
}

void setPointer(const Client& client, const Message& message, int fd) {
    AHardwareBuffer* buffer = nullptr;
    if (fd >= 0 && message.a && message.b && message.a <= kLargestPointer && message.b <= kLargestPointer) {
        AHardwareBuffer_Desc wanted{};
        wanted.width = message.a;
        wanted.height = message.b;
        wanted.layers = 1;
        wanted.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        wanted.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
        void* target = nullptr;
        if (AHardwareBuffer_allocate(&wanted, &buffer) == 0 &&
            AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, -1, nullptr, &target) == 0) {
            AHardwareBuffer_Desc got{};
            AHardwareBuffer_describe(buffer, &got);
            std::vector<uint8_t> row(size_t{message.a} * 4);
            for (uint32_t y = 0; y < message.b; y++) {
                if (pread(fd, row.data(), row.size(), static_cast<off_t>(row.size() * y)) != static_cast<ssize_t>(row.size())) break;
                uint8_t* out = static_cast<uint8_t*>(target) + size_t{y} * got.stride * 4;
                for (size_t i = 0; i < row.size(); i += 4) {
                    // Android expects the colors multiplied with how much is seen of them.
                    for (int c = 0; c < 3; c++) out[i + c] = static_cast<uint8_t>(row[i + c] * row[i + 3] / 255);
                    out[i + 3] = row[i + 3];
                }
            }
            AHardwareBuffer_unlock(buffer, nullptr);
        } else if (buffer) {
            AHardwareBuffer_release(buffer);
            buffer = nullptr;
        }
    }
    std::lock_guard<std::mutex> guard(display.lock);
    Pointer& p = display.pointer;
    if (p.buffer) AHardwareBuffer_release(p.buffer);
    p.buffer = buffer;
    p.owner = &client;
    p.width = static_cast<int>(message.a);
    p.height = static_cast<int>(message.b);
    p.hotX = static_cast<int>(message.c);
    p.hotY = static_cast<int>(message.d);
    placePointer();
}

void movePointer(const Client& client, const Message& message) {
    std::lock_guard<std::mutex> guard(display.lock);
    Pointer& p = display.pointer;
    if (p.owner && p.owner != &client) return;
    p.x = static_cast<float>(message.a) / 65535;
    p.y = static_cast<float>(message.b) / 65535;
    p.moved = Clock::now();
    placePointer();
}

// Whether ordinary windows of [client] have to wait. Display::lock must be held.
bool isBehind(const Client& client, bool toFront) {
    const Client* front = display.client.get();
    if (!front || front == &client) return false;
    return front->windows ? !toFront : Clock::now() - front->last < kGamePause;
}

// Asks the program whose ordinary windows were seen last to show them. Display::lock must be held.
void askWindows() {
    std::shared_ptr<Client> latest;
    for (auto& known : display.windows) {
        auto client = known.lock();
        if (client && (!latest || client->last > latest->last)) latest = client;
    }
    if (latest) latest->send({Kind::Again});
}

// How large the client's picture is on the phone's screen compared to itself. Display::lock must be held.
float scaleOf(const Client& client) {
    return std::min(static_cast<float>(display.width) / static_cast<float>(client.width), static_cast<float>(display.height) / static_cast<float>(client.height));
}

// Hands a picture to Android. False, and the picture is still the caller's, while the app is not visible.
bool present(Ready& ready) {
    Client& client = *ready.client;
    std::lock_guard<std::mutex> guard(display.lock);
    display.client = ready.client;
    client.last = Clock::now();
    if (!display.control) return false;
    const float scale = scaleOf(client);
    const int width = static_cast<int>(static_cast<float>(client.width) * scale), height = static_cast<int>(static_cast<float>(client.height) * scale);
    ARect from{0, 0, ready.width, ready.height};
    int x = (display.width - width) / 2, y = (display.height - height) / 2;
    ARect to{x, y, x + width, y + height};
    bool moved = display.place.left != to.left || display.place.top != to.top || display.place.right != to.right;
    display.place = to;
    ASurfaceTransaction* change = ASurfaceTransaction_create();
    ASurfaceTransaction_setBuffer(change, display.control, ready.buffer, ready.fence);  // takes the fence
    ready.fence = -1;
    ASurfaceTransaction_setBufferTransparency(change, display.control, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
    // Android turns it back and then as the panel needs it, which together is nothing.
    const int32_t back = ready.turn == 1 ? ANATIVEWINDOW_TRANSFORM_ROTATE_270 : ready.turn == 3 ? ANATIVEWINDOW_TRANSFORM_ROTATE_90 : 0;
    ASurfaceTransaction_setGeometry(change, display.control, from, to, back);
    ASurfaceTransaction_setOnComplete(change, new Replaced{std::move(display.freeShown), display.control}, onReplaced);
    display.freeShown = std::move(ready.free);
    ASurfaceTransaction_apply(change);
    ASurfaceTransaction_delete(change);
    if (moved) placePointer();
    return true;
}

void drop(Ready& ready) {
    if (ready.fence >= 0) close(ready.fence);
    if (ready.free) ready.free();
}

// Shows the pictures of the timetable when their time has come.
void keepTime() {
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), -10);
    std::unique_lock<std::mutex> guard(timetable.lock);
    while (true) {
        timetable.wake.wait(guard, [] { return !timetable.waiting.empty(); });
        auto when = timetable.waiting.front().first;
        if (Clock::now() < when) {
            timetable.wake.wait_until(guard, when);
            continue;
        }
        Ready ready = std::move(timetable.waiting.front().second);
        timetable.waiting.pop_front();
        guard.unlock();
        if (!present(ready)) drop(ready);
        guard.lock();
    }
}

void showAt(Clock::time_point when, Ready ready) {
    std::lock_guard<std::mutex> guard(timetable.lock);
    if (!timetable.running) std::thread(keepTime).detach();
    timetable.running = true;
    timetable.waiting.emplace_back(when, std::move(ready));
    timetable.wake.notify_one();
}

// Gives up all pictures that still wait, before one is shown without a time.
void clearTimetable() {
    std::deque<std::pair<Clock::time_point, Ready>> late;
    {
        std::lock_guard<std::mutex> guard(timetable.lock);
        std::swap(late, timetable.waiting);
    }
    for (auto& [when, ready] : late) drop(ready);
}

// Shows the game's picture a little later, and one between it and the last before that. False when that does not work.
bool showDoubled(const std::shared_ptr<Client>& client, int index, int toWidth, int toHeight, int turn, Clock::time_point now) {
    if (!client->scaler) client->scaler = SharpScaler::create();
    SharpScaler* scaler = client->scaler.get();
    if (!scaler) return false;
    if (!client->doubled) scaler->forget();
    int kept = -1;
    if (!scaler->keep(client->pictures[index].buffer, static_cast<int>(client->width), static_cast<int>(client->height), &kept)) return false;
    Pace::Times times = client->pace.next(now);
    bool good = true;
    for (bool halfway : {true, false}) {
        if (halfway && (!times.halfway || !client->doubled)) continue;
        int fence = -1;
        SharpScaler::Target* target = scaler->drawKept(halfway, toWidth, toHeight, turn, &fence);
        if (!target) {
            good = halfway;  // The game's own picture has to be shown.
            continue;
        }
        if (halfway) display.between++;
        showAt(halfway ? times.halfwayAt : times.pictureAt,
               {client, target->buffer, turn ? toHeight : toWidth, turn ? toWidth : toHeight, fence,
                [targets = scaler->targets(), target] { targets->give(target); }, turn});
    }
    client->doubled = good;
    waitFor(kept);
    if (good) client->release(index);
    return good;
}

void show(const std::shared_ptr<Client>& client, int index, bool toFront) {
    if (client->windows) {
        std::lock_guard<std::mutex> guard(display.lock);
        if (isBehind(*client, toFront)) {
            client->release(index, false);
            return;
        }
    }
    Picture& picture = client->pictures[index];
    if (picture.pixels) copyPixels(*client, picture);
    display.frames++;
    const auto now = Clock::now();
    client->pace.picture(now);
    float scale;
    {
        std::lock_guard<std::mutex> guard(display.lock);
        scale = display.control ? scaleOf(*client) : 0;
    }
    int w = static_cast<int>(client->width), h = static_cast<int>(client->height);
    const bool larger = client->scales && display.sharp && !client->windows && scale >= kScaledFrom;
    int toWidth = w, toHeight = h;
    if (larger) {
        // The display stretches what is left for nothing. Drawing every pixel of a large screen would take the game's own time.
        float sharp = std::min(scale, std::max(kSharpRows / h, kSharpScale));
        toWidth = static_cast<int>(w * sharp);
        toHeight = static_cast<int>(h * sharp);
    }
    const int turn = client->scales && !client->windows && scale > 0 ? display.turn.load() : 0;

    const int hertz = display.smoothHertz;
    if (hertz > 0 && client->doubles && client->scales && !client->windows && scale > 0 && client->pace.doubles(hertz)) {
        if (showDoubled(client, index, toWidth, toHeight, turn, now)) return;
        LOG("screen: no pictures between the game's own");
        client->doubles = false;
        clearTimetable();
    }
    if (client->doubled) clearTimetable();
    client->doubled = false;

    Ready ready{client, picture.buffer, w, h, -1, [client, index] { client->release(index); }};
    bool scaled = false;
    if (larger || turn) {
        if (!client->scaler) client->scaler = SharpScaler::create();
        SharpScaler::Target* target = nullptr;
        if (client->scaler) target = client->scaler->draw(picture.buffer, w, h, toWidth, toHeight, turn, &ready.fence);
        if (target) {
            scaled = true;
            ready.buffer = target->buffer;
            ready.width = turn ? toHeight : toWidth;
            ready.height = turn ? toWidth : toHeight;
            ready.turn = turn;
            ready.free = [targets = client->scaler->targets(), target] { targets->give(target); };
        } else {
            LOG("screen: pictures are shown as they come");
            client->scaler.reset();
            client->scales = false;
        }
    }
    int drawn = scaled && ready.fence >= 0 ? dup(ready.fence) : -1;
    bool shown = present(ready);
    if (scaled) {
        // The game may draw into its own picture again as soon as the larger one is done.
        waitFor(drawn);
        client->release(index);
        if (!shown) drop(ready);
    } else if (!shown) {
        // The app is not visible: keep the game going, but not faster than a screen would.
        usleep(16'000);
        client->release(index);
    }
}

void serve(std::shared_ptr<Client> client) {
    Message message;
    int fd;
    while (screen::receive(client->socket, &message, &fd)) {
        bool known = message.a < client->pictures.size();
        if (message.kind == Kind::Create) {
            if (!create(*client, message)) break;
            if (client->windows) {
                std::lock_guard<std::mutex> guard(display.lock);
                auto& all = display.windows;
                all.erase(std::remove_if(all.begin(), all.end(), [](auto& known) { return known.expired(); }), all.end());
                all.push_back(client);
            }
        } else if (message.kind == Kind::Pixels && known && fd >= 0 && !client->pictures[message.a].pixels &&
                   message.b >= client->width * 4 && message.c >= size_t{message.b} * client->height) {
            void* pixels = mmap(nullptr, message.c, PROT_READ, MAP_SHARED, fd, 0);
            if (pixels == MAP_FAILED) break;
            Picture& picture = client->pictures[message.a];
            picture.pixels = static_cast<uint8_t*>(pixels);
            picture.size = message.c;
            picture.row = message.b;
        } else if (message.kind == Kind::Present && known) {
            show(client, static_cast<int>(message.a), message.b);
        } else if (message.kind == Kind::Pointer) {
            setPointer(*client, message, fd);
        } else if (message.kind == Kind::PointerAt) {
            movePointer(*client, message);
        } else {
            break;
        }
        if (fd >= 0) close(fd);
        fd = -1;
    }
    if (fd >= 0) close(fd);
    if (client->doubled) clearTimetable();
    client->scaler.reset();
    shutdown(client->socket, SHUT_RDWR);
    std::lock_guard<std::mutex> guard(display.lock);
    auto& all = display.windows;
    all.erase(std::remove_if(all.begin(), all.end(), [&](auto& known) { return known.lock() == client; }), all.end());
    if (display.pointer.owner == client.get()) {
        if (display.pointer.buffer) AHardwareBuffer_release(display.pointer.buffer);
        display.pointer.buffer = nullptr;
        display.pointer.owner = nullptr;
        placePointer();
    }
    if (display.client == client) {
        display.client = nullptr;
        askWindows();
    }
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
    std::function<void()> free;
    {
        std::lock_guard<std::mutex> guard(display.lock);
        if (display.control) {
            ASurfaceTransaction* change = ASurfaceTransaction_create();
            for (ASurfaceControl** control : {&display.control, &display.pointer.control}) {
                if (*control) ASurfaceTransaction_reparent(change, *control, nullptr);
            }
            ASurfaceTransaction_apply(change);
            ASurfaceTransaction_delete(change);
            for (ASurfaceControl** control : {&display.control, &display.pointer.control}) {
                if (*control) ASurfaceControl_release(*control);
                *control = nullptr;
            }
            display.pointer.visible = false;
            std::swap(free, display.freeShown);
        }
        if (surface) {
            ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
            if (window) {
                display.control = ASurfaceControl_createFromWindow(window, "AndroPC screen");
                if (display.control) display.pointer.control = ASurfaceControl_createFromWindow(window, "AndroPC pointer");
                ANativeWindow_release(window);
            }
            display.width = width;
            display.height = height;
            display.place = {};
            if (!display.control) LOG("screen: Android gave no layer to draw on");
            if (!display.pointer.watched) std::thread(watchPointer).detach();
            display.pointer.watched = true;
            // Ordinary windows are only drawn when something changes in them.
            if (display.client && display.client->windows) display.client->send({Kind::Again});
        }
    }
    if (free) free();
}

// Which way the phone is held, as Display.getRotation() says it. Upside down needs no other drawing.
extern "C" JNIEXPORT void JNICALL Java_com_andropc_app_play_Screen_turn(JNIEnv*, jobject, jint rotation) {
    display.turn = rotation == 1 || rotation == 3 ? rotation : 0;
}

// Whether games that draw fewer pixels than the phone has are drawn larger with clear edges.
extern "C" JNIEXPORT void JNICALL Java_com_andropc_app_play_Screen_scaleSharply(JNIEnv*, jobject, jboolean on) { display.sharp = on; }

// Whether to show one more picture between every two of a game, on a screen that changes this often each second. 0 is no.
extern "C" JNIEXPORT void JNICALL Java_com_andropc_app_play_Screen_smoothen(JNIEnv*, jobject, jint hertz) { display.smoothHertz = hertz; }

extern "C" JNIEXPORT jint JNICALL Java_com_andropc_app_play_Screen_between(JNIEnv*, jobject) { return static_cast<jint>(display.between.load()); }

extern "C" JNIEXPORT void JNICALL Java_com_andropc_app_play_Screen_announcePad(JNIEnv* env, jobject, jobject memory, jint number) {
    auto* pads = static_cast<struct pads*>(env->GetDirectBufferAddress(memory));
    if (!pads) return;
    __atomic_add_fetch(&pads->pad[number].packet, 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&pads->changes, 1, __ATOMIC_SEQ_CST);
    syscall(__NR_futex, &pads->changes, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
}

extern "C" JNIEXPORT jint JNICALL Java_com_andropc_app_play_Screen_frames(JNIEnv*, jobject) {
    return static_cast<jint>(display.frames.load());
}

extern "C" JNIEXPORT void JNICALL
Java_com_andropc_app_play_Screen_input(JNIEnv*, jobject, jint kind, jint b, jint c, jint d) {
    sendInput(static_cast<InputKind>(kind), static_cast<uint32_t>(b), static_cast<uint32_t>(c), static_cast<uint32_t>(d));
}

// Whether the player sees ordinary windows now, which want to be touched like a page and not played.
extern "C" JNIEXPORT jboolean JNICALL Java_com_andropc_app_play_Screen_showsWindows(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> guard(display.lock);
    return display.client && display.client->windows;
}

// Moves the mouse to a place on the phone's screen, in pixels of the layer from setSurface.
extern "C" JNIEXPORT void JNICALL Java_com_andropc_app_play_Screen_moveTo(JNIEnv*, jobject, jfloat x, jfloat y) {
    ARect place;
    {
        std::lock_guard<std::mutex> guard(display.lock);
        place = display.place;
    }
    if (place.right <= place.left || place.bottom <= place.top) return;
    auto part = [](float at, int from, int to) { return static_cast<uint32_t>(std::clamp((at - from) / (to - from), 0.0f, 1.0f) * 65535); };
    sendInput(InputKind::MoveTo, part(x, place.left, place.right), part(y, place.top, place.bottom), 0);
}
