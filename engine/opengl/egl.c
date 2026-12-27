/*
 * libEGL.so.1, through which Wine reaches OpenGL. The packaged Mesa is made to be one of several drivers behind such a
 * library, so it brings none itself. This one has a single driver and only hands over its functions.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))

/* The interface between the two, version 0.2, from libglvnd's libeglabi.h. */
enum { VERSION = 0 << 16 | 2, PLATFORM_EXTENSIONS = 0 };
struct driver {
    EGLDisplay (*get_platform_display)(EGLenum platform, void *native, const EGLAttrib *attributes);
    EGLBoolean (*supports)(EGLenum api);
    const char *(*get_string)(int name);
    void *(*get_function)(const char *name);
    void *others[28]; /* for sharing the work between drivers */
};
typedef EGLBoolean (*start_driver)(uint32_t version, void *const *library, void *self, struct driver *driver);

static struct driver driver;
static const char *(*query_string)(EGLDisplay display, EGLint name);
static char extensions[2048];

/* What a driver may ask, which only matters when there are several. */
static uintptr_t nothing(void) { return 0; }

static void start(void) {
    static void *library[32];
    void *mesa = dlopen("libEGL_mesa.so", RTLD_NOW | RTLD_GLOBAL);
    start_driver start = mesa ? (start_driver)dlsym(mesa, "__egl_Main") : NULL;
    for (size_t i = 0; i < sizeof(library) / sizeof(*library); i++) library[i] = (void *)nothing;
    if (!start || !start(VERSION, library, &driver, &driver)) {
        fprintf(stderr, "OpenGL did not start: %s\n", mesa ? "the driver refused" : dlerror());
        driver.get_function = NULL;
        return;
    }
    query_string = (const char *(*)(EGLDisplay, EGLint))driver.get_function("eglQueryString");
}

static int ready(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, start);
    return driver.get_function && query_string;
}

EXPORT const char *eglQueryString(EGLDisplay display, EGLint name) {
    if (!ready()) return NULL;
    const char *text = query_string(display, name);
    if (display != EGL_NO_DISPLAY || name != EGL_EXTENSIONS) return text;
    /* The driver leaves these out, because the library in front of it would add them. */
    const char *platforms = driver.get_string ? driver.get_string(PLATFORM_EXTENSIONS) : NULL;
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    if (!*extensions) snprintf(extensions, sizeof(extensions), "%s %s", text ? text : "", platforms ? platforms : "");
    pthread_mutex_unlock(&lock);
    return extensions;
}

/* Wine waits for the graphics chip with a limit of 292 years. Added to the time of day, that is too large a number, and
 * Mesa's zink then does not wait at all. It understands "without limit", though. */
typedef unsigned int (*wait_sync)(void *sync, unsigned int flags, uint64_t nanoseconds);
static wait_sync mesa_wait_sync;

static unsigned int wait_long(void *sync, unsigned int flags, uint64_t nanoseconds) {
    return mesa_wait_sync(sync, flags, nanoseconds >> 62 ? UINT64_MAX : nanoseconds);
}

EXPORT __eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name) {
    if (!ready()) return NULL;
    if (!strcmp(name, "glClientWaitSync")) {
        mesa_wait_sync = (wait_sync)driver.get_function(name);
        return mesa_wait_sync ? (__eglMustCastToProperFunctionPointerType)wait_long : NULL;
    }
    if (!strcmp(name, "eglQueryString")) return (__eglMustCastToProperFunctionPointerType)eglQueryString;
    return (__eglMustCastToProperFunctionPointerType)driver.get_function(name);
}
