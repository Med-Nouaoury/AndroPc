// Draws a game's picture larger and with clear edges, so that games may draw fewer pixels themselves.
// Everything here belongs to the thread that made it, except giving targets back.
#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <android/hardware_buffer.h>

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>

class SharpScaler {
public:
    // A finished picture for Android's compositor.
    struct Target {
        AHardwareBuffer* buffer = nullptr;
        EGLImageKHR image = EGL_NO_IMAGE_KHR;
        GLuint texture = 0, frame = 0;
        bool free = true;
    };
    // Targets outlive the scaler while Android still shows one.
    struct Targets {
        std::mutex lock;
        std::condition_variable freed;
        Target all[3];
        ~Targets();
        void give(Target* target);
    };

    // Null when this phone cannot do it.
    static std::unique_ptr<SharpScaler> create();
    ~SharpScaler();

    // Returns null when it does not work out. *fence tells when the graphics chip is done, and belongs to the caller.
    Target* draw(AHardwareBuffer* picture, int width, int height, int toWidth, int toHeight, int* fence);
    std::shared_ptr<Targets> targets() const { return targets_; }

private:
    SharpScaler() = default;
    bool start();
    bool prepare(int width, int height);
    bool import(AHardwareBuffer* buffer, EGLImageKHR* image, GLuint* texture);
    void dropTargets();

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface nothing_ = EGL_NO_SURFACE;
    GLuint program_ = 0;
    GLint size_ = -1;
    int width_ = 0, height_ = 0;
    std::shared_ptr<Targets> targets_;
    struct Source { EGLImageKHR image; GLuint texture; };
    std::map<AHardwareBuffer*, Source> sources_;
};
