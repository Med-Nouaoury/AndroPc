// What Wine's window library (engine/win32u/screen.c) tells the app's library inside Windows, libwindowsvulkan.so.
// Both sides include this, one as C and one as C++. A window is only a number here: its HWND.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct screen_rect {
    int left, top, right, bottom;
};

// ---- Ordinary windows: launchers, messages and games that draw without the graphics processor

struct screen_paint {
    const unsigned* pixels;  // blue, green, red, alpha; the row at the top first
    int width, height;
    struct screen_rect changed;
    int has_alpha;           // the colors are already multiplied with it
    unsigned hidden_color;   // pixels of this color are not shown; 0xffffffff for none
};

// Its place on the Windows screen, and how large that is. [order] is every window from the top down and ends with a null.
void screenPlaceWindow(const void* window, int visible, const struct screen_rect* place, const struct screen_rect* screen,
                       const void* const* order);
void screenPaintWindow(const void* window, const struct screen_paint* paint);
void screenRemoveWindow(const void* window);

// ---- Pictures that the graphics processor makes

// The program showed one with Vulkan or OpenGL in this part of [window], counted from the window's corner.
void screenGamePicture(const void* window, const struct screen_rect* part);
// Shows the picture in [buffer] of an OpenGL framebuffer. The thread's context must be the one that drew it.
void screenShowOpengl(const void* window, unsigned framebuffer, unsigned buffer, int width, int height);

// ---- What the player does

struct screen_input {
    unsigned kind, b, c, d;     // see InputKind in screen_protocol.h
    struct screen_rect picture; // the part of the Windows screen that the player sees; empty for all of it
};

// A file that can be read while something waits, or -1.
int screenInputs(void);
// Takes the next one. Returns 0 when nothing waits.
int screenNextInput(struct screen_input* input);

// ---- The mouse pointer

// Red, green, blue and alpha of each pixel. Null when the pointer is hidden.
void screenPointerPicture(const unsigned* pixels, int width, int height, int hot_x, int hot_y);
void screenPointerAt(int x, int y);

#ifdef __cplusplus
}
#endif
