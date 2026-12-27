// Shows OpenGL pictures. Wine lets a program draw into a buffer (windows_screen.h). This copies the finished picture out of
// it: the graphics processor puts it into memory that this can read, and another thread gives it to the app when it is done.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <dlfcn.h>

#include <algorithm>
#include <deque>
#include <memory>

#include "windows_screen.h"
#include "windows_side.h"

using namespace std::chrono_literals;
using side::Clock;
using side::say;

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace {

// Of desktop OpenGL.
constexpr GLbitfield kKeepMapped = 0x0040 /* GL_MAP_PERSISTENT_BIT */ | 0x0080 /* GL_MAP_COHERENT_BIT */;
constexpr GLbitfield kNearProcessor = 0x0200 /* GL_CLIENT_STORAGE_BIT */;

#define GL_FUNCTIONS(F)                                                                                                    \
    F(void, glGetIntegerv, (GLenum, GLint*))                                                                                \
    F(void, glBindFramebuffer, (GLenum, GLuint))                                                                           \
    F(void, glReadBuffer, (GLenum))                                                                                        \
    F(void, glBindBuffer, (GLenum, GLuint))                                                                                \
    F(void, glPixelStorei, (GLenum, GLint))                                                                                \
    F(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*))                                         \
    F(void, glCreateBuffers, (GLsizei, GLuint*))                                                                           \
    F(void, glDeleteBuffers, (GLsizei, const GLuint*))                                                                     \
    F(void, glNamedBufferStorage, (GLuint, GLsizeiptr, const void*, GLbitfield))                                           \
    F(void*, glMapNamedBufferRange, (GLuint, GLintptr, GLsizeiptr, GLbitfield))                                            \
    F(void, glFlush, ())                                                                                                   \
    F(EGLDisplay, eglGetCurrentDisplay, ())                                                                                \
    F(EGLContext, eglGetCurrentContext, ())                                                                                \
    F(EGLSync, eglCreateSync, (EGLDisplay, EGLenum, const EGLAttrib*))                                                     \
    F(EGLint, eglClientWaitSync, (EGLDisplay, EGLSync, EGLint, EGLTime))                                                   \
    F(EGLBoolean, eglDestroySync, (EGLDisplay, EGLSync))

struct {
#define F(result, name, arguments) result (*name) arguments;
    GL_FUNCTIONS(F)
#undef F
} gl;

bool loadOpengl() {
    static const bool loaded = [] {
        void* library = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
        auto find = library ? reinterpret_cast<void* (*)(const char*)>(dlsym(library, "eglGetProcAddress")) : nullptr;
        if (!find) {
            say("no OpenGL: %s", dlerror());
            return false;
        }
#define F(result, name, arguments)                                               \
    if (!(gl.name = reinterpret_cast<result(*) arguments>(find(#name)))) {       \
        say("OpenGL has no %s", #name);                                          \
        return false;                                                            \
    }
        GL_FUNCTIONS(F)
#undef F
        return true;
    }();
    return loaded;
}

// One picture on its way out of the graphics processor.
struct Copy {
    GLuint buffer = 0;
    const uint32_t* pixels = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSync done = EGL_NO_SYNC;
};

class Output {
public:
    Output(const void* window, int width, int height) : window(window), width(width), height(height), pictures_(width, height, 3, 0) {
        GLsizeiptr size = GLsizeiptr{width} * height * 4;
        for (Copy& copy : copies_) {
            gl.glCreateBuffers(1, &copy.buffer);
            gl.glNamedBufferStorage(copy.buffer, size, nullptr, GL_MAP_READ_BIT | kKeepMapped | kNearProcessor);
            copy.pixels = static_cast<const uint32_t*>(gl.glMapNamedBufferRange(copy.buffer, 0, size, GL_MAP_READ_BIT | kKeepMapped));
            if (copy.pixels) free_.push_back(&copy);
        }
        say("OpenGL pictures of %dx%d%s", width, height, free_.size() == std::size(copies_) ? "" : ", but no memory to read them from");
        sender_ = std::thread(&Output::send, this);
    }

    // The buffers belong to the program's contexts, and one of them has to be in use.
    ~Output() {
        {
            std::lock_guard<std::mutex> guard(lock_);
            closing_ = true;
            wake_.notify_all();
        }
        sender_.join();
        for (Copy& copy : copies_) gl.glDeleteBuffers(1, &copy.buffer);
    }

    bool works() { return pictures_.works(); }

    void show(GLuint framebuffer, GLenum buffer) {
        Copy* copy = nullptr;
        {
            std::unique_lock<std::mutex> guard(lock_);
            if (!wake_.wait_for(guard, 1000ms, [&] { return !free_.empty(); })) return;
            copy = free_.front();
            free_.pop_front();
        }
        static const GLenum packing[] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS};
        GLint packed[std::size(packing)] = {}, oldFramebuffer = 0, oldBuffer = 0, oldSource = 0;
        for (size_t i = 0; i < std::size(packing); i++) {
            gl.glGetIntegerv(packing[i], &packed[i]);
            gl.glPixelStorei(packing[i], i ? 0 : 4);
        }
        gl.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldFramebuffer);
        gl.glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &oldBuffer);
        gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
        gl.glGetIntegerv(GL_READ_BUFFER, &oldSource);
        gl.glReadBuffer(buffer);
        gl.glBindBuffer(GL_PIXEL_PACK_BUFFER, copy->buffer);
        gl.glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl.glBindBuffer(GL_PIXEL_PACK_BUFFER, oldBuffer);
        gl.glReadBuffer(oldSource);
        gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, oldFramebuffer);
        for (size_t i = 0; i < std::size(packing); i++) gl.glPixelStorei(packing[i], packed[i]);
        copy->display = gl.eglGetCurrentDisplay();
        copy->done = gl.eglCreateSync(copy->display, EGL_SYNC_FENCE, nullptr);
        gl.glFlush();
        std::lock_guard<std::mutex> guard(lock_);
        waiting_.push_back(copy);
        wake_.notify_all();
    }

    const void* const window;
    const int width, height;

private:
    void send() {
        std::unique_lock<std::mutex> guard(lock_);
        while (true) {
            wake_.wait(guard, [&] { return closing_ || !waiting_.empty(); });
            if (waiting_.empty()) return;
            Copy* copy = waiting_.front();
            waiting_.pop_front();
            guard.unlock();
            if (copy->done != EGL_NO_SYNC) {
                gl.eglClientWaitSync(copy->display, copy->done, 0, 2'000'000'000);
                gl.eglDestroySync(copy->display, copy->done);
                copy->done = EGL_NO_SYNC;
            }
            int index = pictures_.take(1000ms);
            if (index >= 0) {
                // OpenGL counts rows from the bottom.
                uint32_t* to = pictures_.pixels(index);
                for (int y = 0; y < height; y++) std::copy_n(copy->pixels + size_t(height - 1 - y) * width, width, to + size_t(y) * width);
                pictures_.show(index);
            }
            guard.lock();
            free_.push_back(copy);
            wake_.notify_all();
        }
    }

    side::PixelPictures pictures_;
    Copy copies_[3];
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<Copy*> free_, waiting_;
    bool closing_ = false;
    std::thread sender_;
};

// Nothing else slows an OpenGL game down to the wanted speed, as DXVK does for DirectX.
void keepSpeedLimit() {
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

}  // namespace

EXPORT void screenShowOpengl(const void* window, unsigned framebuffer, unsigned buffer, int width, int height) {
    if (width <= 0 || height <= 0 || !loadOpengl() || gl.eglGetCurrentContext() == EGL_NO_CONTEXT) return;
    static std::mutex lock;
    static std::unique_ptr<Output>& output = *new std::unique_ptr<Output>;
    std::lock_guard<std::mutex> guard(lock);
    side::busyThreads().picture();
    keepSpeedLimit();
    if (output && (output->window != window || output->width != width || output->height != height || !output->works())) output.reset();
    if (!output) output = std::make_unique<Output>(window, width, height);
    output->show(framebuffer, buffer);
}
