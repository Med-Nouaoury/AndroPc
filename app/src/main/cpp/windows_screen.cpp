// Shows a program's ordinary windows, for launchers, messages and games that draw without the graphics processor. Wine
// hands over what is in each window (windows_screen.h) and this puts them together to one picture for the app.
//
// Every program does this for its own windows. The app decides between programs, and between windows and games.
#include "windows_screen.h"

#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <deque>
#include <memory>
#include <unordered_map>

#include "windows_side.h"

using namespace std::chrono_literals;
using screen::InputKind;
using screen::Kind;
using screen::Message;
using side::Clock;

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace {

// ---- Rectangles

int widthOf(const screen_rect& r) { return r.right - r.left; }
int heightOf(const screen_rect& r) { return r.bottom - r.top; }
bool isEmpty(const screen_rect& r) { return r.right <= r.left || r.bottom <= r.top; }
bool same(const screen_rect& a, const screen_rect& b) { return !memcmp(&a, &b, sizeof(a)); }

screen_rect common(const screen_rect& a, const screen_rect& b) {
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}

screen_rect around(const screen_rect& a, const screen_rect& b) {
    if (isEmpty(a)) return b;
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

// Makes one side at least [least] long, but keeps it inside the screen.
void widen(int& from, int& to, int least, int start, int end) {
    int length = std::min(std::max(to - from, least), end - start);
    from = std::clamp((from + to - length) / 2, start, end - length);
    to = from + length;
}

// ---- Windows

// Smaller pictures than this would make a small message fill the phone.
constexpr int kLeastWidth = 800, kLeastHeight = 450;
// How long nothing else may be shown after a picture of a game, and how long its window counts as the game's.
constexpr auto kGamePause = 400ms, kGameWindow = 2000ms;
constexpr auto kRetry = 500ms, kBetweenPictures = 16ms;

struct Window {
    bool visible = false;
    screen_rect place{};
    int width = 0, height = 0;     // of the pixels, which can be more than the window shows
    std::vector<uint32_t> pixels;  // empty until the program has drawn something
    bool hasAlpha = false;
    bool drawn = false;            // whether there is more than a single color in it
    uint32_t hiddenColor = 0xffffffff;
    Clock::time_point game{};      // when the graphics processor last made a picture for it
    screen_rect part{};            // where that picture was
};

class Desktop {
public:
    void place(const void* id, bool visible, const screen_rect& place, const screen_rect& screen, const void* const* order) {
        std::lock_guard<std::mutex> guard(lock_);
        std::vector<const void*> mine;
        // This one may be new, so it counts even when it is not known yet.
        for (; *order; order++) if (*order == id || windows_.count(*order)) mine.push_back(*order);
        Window& window = windows_[id];
        bool opened = visible && !window.visible;
        bool rose = visible && !mine.empty() && mine.front() == id && (order_.empty() || order_.front() != id);
        if (!opened && !rose && visible == window.visible && same(place, window.place) && same(screen, screen_) && mine == order_) return;
        window.visible = visible;
        window.place = place;
        screen_ = screen;
        order_ = std::move(mine);
        toFront_ |= opened || rose;
        change();
    }

    void remove(const void* id) {
        std::lock_guard<std::mutex> guard(lock_);
        if (!windows_.erase(id)) return;
        order_.erase(std::remove(order_.begin(), order_.end(), id), order_.end());
        change();
    }

    void paint(const void* id, const screen_paint& paint) {
        if (paint.width <= 0 || paint.height <= 0) return;
        std::lock_guard<std::mutex> guard(lock_);
        Window& window = windows_[id];
        screen_rect all{0, 0, paint.width, paint.height}, changed = common(paint.changed, all);
        if (window.width != paint.width || window.height != paint.height || window.pixels.empty()) {
            window.width = paint.width;
            window.height = paint.height;
            window.pixels.resize(size_t(paint.width) * paint.height);
            changed = all;
        }
        window.hasAlpha = paint.has_alpha;
        window.hiddenColor = paint.hidden_color;
        if (isEmpty(changed)) return;
        for (int y = changed.top; y < changed.bottom; y++) {
            const uint32_t* from = paint.pixels + size_t(y) * paint.width + changed.left;
            uint32_t* to = window.pixels.data() + size_t(y) * paint.width + changed.left;
            std::copy_n(from, widthOf(changed), to);
            for (int x = 0; x < widthOf(changed) && !window.drawn; x++) window.drawn = (to[x] ^ window.pixels[0]) & 0xffffff;
        }
        if (window.visible) change();
    }

    void game(const void* id, const screen_rect& part) {
        std::lock_guard<std::mutex> guard(lock_);
        Window& window = windows_[id];
        window.game = lastGame_ = Clock::now();
        window.part = part;
        gameWindow_ = id;
    }

    // The part of the Windows screen that the player sees. Empty when it is all of it.
    screen_rect seen() {
        std::lock_guard<std::mutex> guard(lock_);
        if (showing_ && Clock::now() - lastGame_ > kGamePause) return seen_;
        auto window = windows_.find(gameWindow_);
        if (window == windows_.end() || isEmpty(window->second.part)) return {};
        const screen_rect &place = window->second.place, &part = window->second.part;
        return {place.left + part.left, place.top + part.top, place.left + part.right, place.top + part.bottom};
    }

    screen_rect screen() {
        std::lock_guard<std::mutex> guard(lock_);
        return screen_;
    }

private:
    void change() {
        dirty_ = true;
        if (!started_) std::thread(&Desktop::run, this).detach();
        started_ = true;
        wake_.notify_all();
    }

    // What to draw now, from the bottom up. Also chooses the part of the screen to show.
    std::vector<const Window*> plan(Clock::time_point now) {
        std::vector<const Window*> all;
        screen_rect needed{};
        for (auto id = order_.rbegin(); id != order_.rend(); ++id) {
            auto found = windows_.find(*id);
            if (found == windows_.end()) continue;
            const Window& window = found->second;
            if (!window.visible || !window.drawn || now - window.game < kGameWindow) continue;
            screen_rect part = common(window.place, screen_);
            if (isEmpty(part)) continue;
            needed = around(needed, part);
            all.push_back(&window);
        }
        if (all.empty()) return all;
        // Menus come and go, so the picture grows for them but does not shrink again right after.
        screen_rect both = around(needed, seen_);
        bool stays = !isEmpty(seen_) && same(common(seen_, screen_), seen_) &&
                     int64_t{widthOf(needed)} * heightOf(needed) * 5 > int64_t{widthOf(both)} * heightOf(both) * 3;
        seen_ = stays ? both : needed;
        widen(seen_.left, seen_.right, kLeastWidth, screen_.left, screen_.right);
        widen(seen_.top, seen_.bottom, kLeastHeight, screen_.top, screen_.bottom);
        return all;
    }

    void draw(const std::vector<const Window*>& all, uint32_t* out) const {
        int row = widthOf(seen_);
        std::fill_n(out, size_t(row) * heightOf(seen_), 0xff000000);
        for (const Window* window : all) {
            screen_rect pixels{window->place.left, window->place.top, window->place.left + window->width, window->place.top + window->height};
            screen_rect part = common(common(window->place, pixels), seen_);
            if (isEmpty(part)) continue;
            for (int y = part.top; y < part.bottom; y++) {
                const uint32_t* from = window->pixels.data() + size_t(y - pixels.top) * window->width + (part.left - pixels.left);
                uint32_t* to = out + size_t(y - seen_.top) * row + (part.left - seen_.left);
                if (window->hasAlpha) {
                    for (int x = 0; x < widthOf(part); x++) to[x] = blend(turn(from[x]), to[x]);
                } else if (window->hiddenColor != 0xffffffff) {
                    for (int x = 0; x < widthOf(part); x++) {
                        if ((from[x] ^ window->hiddenColor) & 0xffffff) to[x] = turn(from[x]) | 0xff000000;
                    }
                } else {
                    for (int x = 0; x < widthOf(part); x++) to[x] = turn(from[x]) | 0xff000000;
                }
            }
        }
    }

    // Windows keeps blue first, the app red.
    static uint32_t turn(uint32_t c) { return (c & 0xff00ff00) | (c & 0xff) << 16 | (c >> 16 & 0xff); }

    static uint32_t blend(uint32_t over, uint32_t under) {
        uint32_t rest = 255 - (over >> 24);
        uint32_t even = (under & 0xff00ff) * rest + 0x800080, odd = (under >> 8 & 0xff00ff) * rest + 0x800080;
        even = (even + (even >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
        odd = (odd + (odd >> 8 & 0xff00ff)) & 0xff00ff00;
        return over + (even | odd);
    }

    void run() {
        std::unique_ptr<side::PixelPictures> pictures;
        std::unique_lock<std::mutex> guard(lock_);
        int refused = -1;                 // a picture that the app did not take, to be offered again at [retry]
        bool unreachable = false;         // the app's screen, to be tried again at [retry]: a window that waits for an answer never changes
        Clock::time_point retry{}, next{};
        // The app's answers wake this thread through a call that needs the lock.
        auto close = [&] {
            showing_ = false;
            refused = -1;
            guard.unlock();
            pictures.reset();
            guard.lock();
        };
        while (true) {
            if (std::exchange(unreachable, false)) {
                wake_.wait_until(guard, retry, [] { return false; });
            } else if (refused >= 0) {
                wake_.wait_until(guard, retry, [&] { return toFront_ || answered_; });
            } else {
                wake_.wait(guard, [&] { return dirty_ || answered_; });
            }
            if (std::exchange(answered_, false) && pictures) {
                if (!pictures->works()) {
                    close();
                    unreachable = dirty_ = true;
                    retry = Clock::now() + kRetry;
                    continue;
                }
                if (int index = pictures->refused(); index >= 0) {
                    if (refused >= 0) pictures->drop(refused);
                    refused = index;
                    retry = Clock::now() + kRetry;
                }
                if (pictures->again()) {
                    dirty_ = true;
                    retry = {};
                }
            }
            auto now = Clock::now();
            if (refused >= 0 ? now < retry && !toFront_ : !dirty_) continue;
            if (now - lastGame_ < kGamePause) {
                wake_.wait_until(guard, lastGame_ + kGamePause);
                continue;
            }
            if (now < next) {
                wake_.wait_until(guard, next);
                continue;
            }
            if (plan(now).empty()) {
                if (pictures) close();
                seen_ = {};
                dirty_ = toFront_ = false;
                continue;
            }
            if (!pictures || pictures->width != uint32_t(widthOf(seen_)) || pictures->height != uint32_t(heightOf(seen_))) {
                close();
                uint32_t width = widthOf(seen_), height = heightOf(seen_);
                guard.unlock();
                pictures = std::make_unique<side::PixelPictures>(width, height, 3, screen::kWindows, [this] {
                    std::lock_guard<std::mutex> own(lock_);
                    answered_ = true;
                    wake_.notify_all();
                });
                guard.lock();
                if (!pictures->works()) {
                    close();
                    unreachable = dirty_ = true;
                    retry = Clock::now() + kRetry;
                }
                continue;
            }
            if (!dirty_ && refused >= 0 && !toFront_) {
                pictures->show(std::exchange(refused, -1));
                continue;
            }
            if (refused >= 0) pictures->drop(std::exchange(refused, -1));
            guard.unlock();
            int index = pictures->take(1000ms);
            guard.lock();
            if (index < 0) {
                answered_ = true;
                continue;
            }
            // Much can have changed while there was no free picture.
            auto all = plan(now);
            if (all.empty() || pictures->width != uint32_t(widthOf(seen_)) || pictures->height != uint32_t(heightOf(seen_))) {
                pictures->drop(index);
                dirty_ = true;
                continue;
            }
            draw(all, pictures->pixels(index));
            showing_ = true;
            dirty_ = false;
            next = now + kBetweenPictures;
            pictures->show(index, std::exchange(toFront_, false));
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    std::unordered_map<const void*, Window> windows_;
    std::vector<const void*> order_;  // of this program's windows, from the top down
    screen_rect screen_{}, seen_{};
    bool started_ = false, dirty_ = false, toFront_ = false, answered_ = false, showing_ = false;
    Clock::time_point lastGame_{};
    const void* gameWindow_ = nullptr;
};

// Never destroyed: threads may still use it while the program ends.
Desktop& desktop() {
    static Desktop& all = *new Desktop;
    return all;
}

// ---- What the player does

std::mutex inputLock;
std::deque<Message> inputs;

int inputFile() {
    static const int file = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    return file;
}

// ---- The mouse pointer

std::mutex pointerLock;
int pointerSocket = -1;
Clock::time_point pointerRetry{};

void tellPointer(const Message& message, int fd = -1) {
    std::lock_guard<std::mutex> guard(pointerLock);
    if (pointerSocket < 0) {
        if (Clock::now() < pointerRetry) return;
        pointerSocket = side::connectScreen();
    }
    if (pointerSocket >= 0 && screen::send(pointerSocket, message, fd)) return;
    if (pointerSocket >= 0) close(pointerSocket);
    pointerSocket = -1;
    pointerRetry = Clock::now() + kRetry;
}

}  // namespace

namespace side {

void takeInput(const Message& message) {
    std::lock_guard<std::mutex> guard(inputLock);
    if (inputs.size() >= 1000) return;
    // Only where the pointer is in the end matters, and that much sooner when a program is slow.
    if (InputKind(message.a) == InputKind::MoveTo && !inputs.empty() && InputKind(inputs.back().a) == InputKind::MoveTo) inputs.pop_back();
    inputs.push_back(message);
    eventfd_write(inputFile(), 1);
}

}  // namespace side

EXPORT void screenPlaceWindow(const void* window, int visible, const screen_rect* place, const screen_rect* screen, const void* const* order) {
    desktop().place(window, visible, *place, *screen, order);
}

EXPORT void screenPaintWindow(const void* window, const screen_paint* paint) { desktop().paint(window, *paint); }

EXPORT void screenRemoveWindow(const void* window) { desktop().remove(window); }

EXPORT void screenGamePicture(const void* window, const screen_rect* part) { desktop().game(window, *part); }

EXPORT int screenInputs() { return inputFile(); }

EXPORT int screenNextInput(screen_input* input) {
    Message message;
    {
        std::lock_guard<std::mutex> guard(inputLock);
        if (inputs.empty()) {
            eventfd_t count;
            eventfd_read(inputFile(), &count);
            return 0;
        }
        message = inputs.front();
        inputs.pop_front();
    }
    *input = {message.a, message.b, message.c, message.d, {}};
    if (InputKind(message.a) == InputKind::MoveTo) input->picture = desktop().seen();
    return 1;
}

EXPORT void screenPointerPicture(const unsigned* pixels, int width, int height, int hot_x, int hot_y) {
    if (!pixels || width <= 0 || height <= 0 || width > 256 || height > 256) {
        tellPointer({Kind::Pointer});
        return;
    }
    size_t size = size_t(width) * height * 4;
    int fd = static_cast<int>(syscall(__NR_memfd_create, "andropc-pointer", 1u /* MFD_CLOEXEC */));
    if (fd < 0) return;
    if (write(fd, pixels, size) == static_cast<ssize_t>(size)) {
        tellPointer({Kind::Pointer, uint32_t(width), uint32_t(height), uint32_t(std::clamp(hot_x, 0, width)), uint32_t(std::clamp(hot_y, 0, height))}, fd);
    }
    close(fd);
}

EXPORT void screenPointerAt(int x, int y) {
    screen_rect seen = desktop().seen();
    if (isEmpty(seen)) seen = desktop().screen();
    if (isEmpty(seen)) return;
    auto part = [](int64_t at, int64_t size) { return static_cast<uint32_t>(std::clamp<int64_t>(at * 65536 / size, 0, 65535)); };
    tellPointer({Kind::PointerAt, part(x - seen.left, widthOf(seen)), part(y - seen.top, heightOf(seen))});
}
