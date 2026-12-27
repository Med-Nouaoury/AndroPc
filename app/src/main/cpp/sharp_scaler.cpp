#include "sharp_scaler.h"

#include <GLES2/gl2ext.h>
#include <android/log.h>
#include <unistd.h>

#include <chrono>
#include <string>

#include "sgsr1.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "AndroPC", __VA_ARGS__)

namespace {

// One triangle that covers the whole picture.
constexpr const char* kCorners = R"glsl(#version 310 es
layout(location=0) out highp vec4 place;
void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0;
    place = vec4(corner, 0.0, 0.0);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

template <typename Function>
Function find(const char* name) {
    return reinterpret_cast<Function>(eglGetProcAddress(name));
}

const auto imageOf = find<PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC>("eglGetNativeClientBufferANDROID");
const auto createImage = find<PFNEGLCREATEIMAGEKHRPROC>("eglCreateImageKHR");
const auto destroyImage = find<PFNEGLDESTROYIMAGEKHRPROC>("eglDestroyImageKHR");
const auto useImage = find<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>("glEGLImageTargetTexture2DOES");
const auto createSync = find<PFNEGLCREATESYNCKHRPROC>("eglCreateSyncKHR");
const auto destroySync = find<PFNEGLDESTROYSYNCKHRPROC>("eglDestroySyncKHR");
const auto fenceOf = find<PFNEGLDUPNATIVEFENCEFDANDROIDPROC>("eglDupNativeFenceFDANDROID");

GLuint compile(GLenum kind, const char* text) {
    GLuint shader = glCreateShader(kind);
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);
    GLint good = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &good);
    if (!good) {
        char why[500] = "";
        glGetShaderInfoLog(shader, sizeof(why), nullptr, why);
        LOG("scaler: %s", why);
    }
    return shader;
}

}  // namespace

SharpScaler::Targets::~Targets() {
    for (Target& target : all) {
        if (target.buffer) AHardwareBuffer_release(target.buffer);
    }
}

void SharpScaler::Targets::give(Target* target) {
    std::lock_guard<std::mutex> guard(lock);
    target->free = true;
    freed.notify_all();
}

std::unique_ptr<SharpScaler> SharpScaler::create() {
    std::unique_ptr<SharpScaler> scaler(new SharpScaler);
    if (scaler->start()) return scaler;
    LOG("scaler: not possible here, error %x and %x", eglGetError(), scaler->context_ ? glGetError() : 0);
    return nullptr;
}

bool SharpScaler::start() {
    if (!imageOf || !createImage || !destroyImage || !useImage || !createSync || !destroySync || !fenceOf) return false;
    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(display_, nullptr, nullptr)) return false;
    std::string can = eglQueryString(display_, EGL_EXTENSIONS);
    if (can.find("EGL_ANDROID_native_fence_sync") == std::string::npos) return false;
    const EGLint wanted[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    EGLConfig config;
    EGLint found = 0;
    if (!eglChooseConfig(display_, wanted, &config, 1, &found) || !found) return false;
    // The game keeps the chip busy for long stretches. Without a higher rank every picture would wait for the next one's drawing.
    bool ranks = can.find("EGL_IMG_context_priority") != std::string::npos;
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1,
                              ranks ? EGL_CONTEXT_PRIORITY_LEVEL_IMG : EGL_NONE, EGL_CONTEXT_PRIORITY_HIGH_IMG, EGL_NONE};
    context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, version);
    const EGLint small[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    nothing_ = eglCreatePbufferSurface(display_, config, small);
    if (!context_ || !nothing_ || !eglMakeCurrent(display_, nothing_, nothing_, context_)) return false;

    program_ = glCreateProgram();
    GLuint corners = compile(GL_VERTEX_SHADER, kCorners), scaler = compile(GL_FRAGMENT_SHADER, kSharpScaler);
    glAttachShader(program_, corners);
    glAttachShader(program_, scaler);
    glLinkProgram(program_);
    glDeleteShader(corners);
    glDeleteShader(scaler);
    GLint good = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &good);
    if (!good) return false;
    glUseProgram(program_);
    glUniform1i(glGetUniformLocation(program_, "ps0"), 0);
    size_ = glGetUniformLocation(program_, "ViewportInfo");
    GLuint corner = 0;
    glGenVertexArrays(1, &corner);
    glBindVertexArray(corner);
    return size_ >= 0 && glGetError() == GL_NO_ERROR;
}

SharpScaler::~SharpScaler() {
    if (context_) {
        dropTargets();
        for (auto& [buffer, source] : sources_) {
            glDeleteTextures(1, &source.texture);
            destroyImage(display_, source.image);
        }
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display_, context_);
    }
    if (nothing_) eglDestroySurface(display_, nothing_);
    eglReleaseThread();
}

// What belongs to this thread's OpenGL. The pictures themselves go when nobody shows them any more.
void SharpScaler::dropTargets() {
    if (!targets_) return;
    std::lock_guard<std::mutex> guard(targets_->lock);
    for (Target& target : targets_->all) {
        glDeleteFramebuffers(1, &target.frame);
        glDeleteTextures(1, &target.texture);
        if (target.image) destroyImage(display_, target.image);
        target.frame = target.texture = 0;
        target.image = EGL_NO_IMAGE_KHR;
    }
}

bool SharpScaler::import(AHardwareBuffer* buffer, EGLImageKHR* image, GLuint* texture) {
    const EGLint keep[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    *image = createImage(display_, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, imageOf(buffer), keep);
    if (!*image) return false;
    glGenTextures(1, texture);
    glBindTexture(GL_TEXTURE_2D, *texture);
    useImage(GL_TEXTURE_2D, *image);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return glGetError() == GL_NO_ERROR;
}

bool SharpScaler::prepare(int width, int height) {
    if (targets_ && width == width_ && height == height_) return true;
    dropTargets();
    targets_ = std::make_shared<Targets>();
    width_ = width;
    height_ = height;
    for (Target& target : targets_->all) {
        AHardwareBuffer_Desc wanted{};
        wanted.width = static_cast<uint32_t>(width);
        wanted.height = static_cast<uint32_t>(height);
        wanted.layers = 1;
        wanted.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        wanted.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
        if (AHardwareBuffer_allocate(&wanted, &target.buffer) || !import(target.buffer, &target.image, &target.texture)) return false;
        glGenFramebuffers(1, &target.frame);
        glBindFramebuffer(GL_FRAMEBUFFER, target.frame);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    }
    LOG("scaler: draws %dx%d", width, height);
    return true;
}

SharpScaler::Target* SharpScaler::draw(AHardwareBuffer* picture, int width, int height, int toWidth, int toHeight, int* fence) {
    if (!prepare(toWidth, toHeight)) return nullptr;
    auto known = sources_.find(picture);
    if (known == sources_.end()) {
        Source source{};
        if (!import(picture, &source.image, &source.texture)) return nullptr;
        known = sources_.emplace(picture, source).first;
    }
    Target* target = nullptr;
    {
        std::unique_lock<std::mutex> guard(targets_->lock);
        auto ready = [&] {
            for (Target& one : targets_->all) {
                if (one.free) target = &one;
            }
            return target != nullptr;
        };
        if (!targets_->freed.wait_for(guard, std::chrono::milliseconds(200), ready)) return nullptr;
        target->free = false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, target->frame);
    // Everything is drawn anew, so the chip does not have to load what was there.
    const GLenum all = GL_COLOR_ATTACHMENT0;
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &all);
    glViewport(0, 0, toWidth, toHeight);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, known->second.texture);
    glUniform4f(size_, 1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), static_cast<float>(width), static_cast<float>(height));
    glDrawArrays(GL_TRIANGLES, 0, 3);
    EGLSyncKHR done = createSync(display_, EGL_SYNC_NATIVE_FENCE_ANDROID, nullptr);
    glFlush();
    *fence = done ? fenceOf(display_, done) : -1;
    if (done) destroySync(display_, done);
    if (*fence < 0) glFinish();
    if (glGetError() != GL_NO_ERROR) {
        if (*fence >= 0) close(*fence);
        *fence = -1;
        targets_->give(target);
        return nullptr;
    }
    return target;
}
