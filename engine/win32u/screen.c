/*
 * Connects Wine's windows with the app's screen. Wine normally does this in a display driver for the desktop it runs on;
 * here win32u.so works without one, and win32u.py makes its empty functions call these.
 *
 * The other side is libwindowsvulkan.so, see windows_screen.h. Without it nothing here does anything.
 */

#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>

#include "ntstatus.h"
#include "ntgdi_private.h"
#include "ntuser_private.h"
#include "win32u_private.h"
#include "wine/opengl_driver.h"
#include "wine/server.h"
#include "screen.h"
#include "windows_screen.h"

/* InputKind in screen_protocol.h */
enum { INPUT_MOVE_BY, INPUT_MOVE_TO, INPUT_BUTTON, INPUT_KEY, INPUT_WHEEL, INPUT_LETTER };

#define FUNCTIONS(F) F(screenPlaceWindow) F(screenPaintWindow) F(screenRemoveWindow) F(screenGamePicture) F(screenShowOpengl) \
    F(screenInputs) F(screenNextInput) F(screenPointerPicture) F(screenPointerAt)

static struct
{
#define F(name) __typeof__(&name) p_##name;
    FUNCTIONS(F)
#undef F
} app;
static BOOL connected;

static void connect_app(void)
{
    void *library;

    if (!getenv( "ANDROPC_SCREEN" ) || !(library = dlopen( SONAME_LIBVULKAN, RTLD_NOW ))) return;
#define F(name) if (!(app.p_##name = dlsym( library, #name ))) return;
    FUNCTIONS(F)
#undef F
    connected = TRUE;
}

static BOOL has_app(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;

    pthread_once( &once, connect_app );
    return connected;
}

static struct screen_rect to_screen( const RECT *rect )
{
    struct screen_rect ret = { rect->left, rect->top, rect->right, rect->bottom };
    return ret;
}

/* ---- What the player does */

static void show_pointer_place(void)
{
    POINT pt;

    if (NtUserGetCursorPos( &pt )) app.p_screenPointerAt( pt.x, pt.y );
}

static void fill_input( const struct screen_input *in, INPUT *out )
{
    static const DWORD down[] = {MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_MIDDLEDOWN};
    static const DWORD up[] = {MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEUP};

    memset( out, 0, sizeof(*out) );
    out->type = INPUT_MOUSE;
    switch (in->kind)
    {
    case INPUT_MOVE_BY:
        out->mi.dx = in->b;
        out->mi.dy = in->c;
        out->mi.dwFlags = MOUSEEVENTF_MOVE;
        break;
    case INPUT_MOVE_TO:
    {
        int width = max( NtUserGetSystemMetrics( SM_CXSCREEN ), 1 ), height = max( NtUserGetSystemMetrics( SM_CYSCREEN ), 1 );
        struct screen_rect seen = in->picture;
        LONGLONG x, y;

        if (seen.right <= seen.left || seen.bottom <= seen.top)
        {
            seen.left = seen.top = 0;
            seen.right = width;
            seen.bottom = height;
        }
        x = seen.left + (LONGLONG)in->b * (seen.right - seen.left) / 65536;
        y = seen.top + (LONGLONG)in->c * (seen.bottom - seen.top) / 65536;
        /* rounded up, because Windows rounds down when it turns this back into pixels */
        out->mi.dx = (x * 65536 + width - 1) / width;
        out->mi.dy = (y * 65536 + height - 1) / height;
        out->mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
        break;
    }
    case INPUT_BUTTON:
        out->mi.dwFlags = in->c ? down[min( in->b, 2 )] : up[min( in->b, 2 )];
        break;
    case INPUT_WHEEL:
        out->mi.mouseData = in->b;
        out->mi.dwFlags = MOUSEEVENTF_WHEEL;
        break;
    case INPUT_KEY:
        out->type = INPUT_KEYBOARD;
        out->ki.wVk = in->b;
        out->ki.wScan = in->c & 0xff;
        out->ki.dwFlags = (in->c & 0x100 ? KEYEVENTF_EXTENDEDKEY : 0) | (in->d ? 0 : KEYEVENTF_KEYUP);
        break;
    case INPUT_LETTER:
        out->type = INPUT_KEYBOARD;
        out->ki.wScan = in->b;
        out->ki.dwFlags = KEYEVENTF_UNICODE | (in->d ? 0 : KEYEVENTF_KEYUP);
        break;
    }
}

/* Gives Windows what the player did. Only Windows' own threads may do this. */
void screen_pass_inputs(void)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    struct screen_input next;
    BOOL any = FALSE;
    INPUT input;

    if (!has_app() || pthread_mutex_trylock( &lock )) return;
    while (app.p_screenNextInput( &next ))
    {
        fill_input( &next, &input );
        NtUserSendInput( 1, &input, sizeof(input) );
        any = TRUE;
    }
    pthread_mutex_unlock( &lock );
    if (any) show_pointer_place();
}

static pthread_key_t watching;

static void create_watching(void)
{
    pthread_key_create( &watching, NULL );
}

/* Makes Windows wake this thread when the player does something, as for any thread with windows. */
static void watch_inputs(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    HANDLE handle;
    int fd;

    pthread_once( &once, create_watching );
    if (pthread_getspecific( watching )) return;
    pthread_setspecific( watching, &watching );
    if ((fd = app.p_screenInputs()) < 0) return;
    if (wine_server_fd_to_handle( fd, GENERIC_READ | SYNCHRONIZE, 0, &handle )) return;
    SERVER_START_REQ( set_queue_fd )
    {
        req->handle = wine_server_obj_handle( handle );
        wine_server_call( req );
    }
    SERVER_END_REQ;
    NtClose( handle );
}

BOOL screen_process_events(void)
{
    if (!has_app()) return FALSE;
    screen_pass_inputs();
    return TRUE;  /* everything is read, so this thread can be woken again */
}

/* ---- Ordinary windows */

static BOOL is_toplevel( HWND hwnd )
{
    HWND parent = NtUserGetAncestor( hwnd, GA_PARENT );
    return parent && parent == NtUserGetDesktopWindow();
}

void screen_create_window(void)
{
    if (has_app()) watch_inputs();
}

void screen_place_window( HWND hwnd, const struct window_rects *rects )
{
    struct screen_rect place = to_screen( &rects->visible ), screen = {0};
    HWND *order;

    if (!has_app() || !is_toplevel( hwnd )) return;
    if (!(order = list_window_children( 0 ))) return;
    screen.right = NtUserGetSystemMetrics( SM_CXSCREEN );
    screen.bottom = NtUserGetSystemMetrics( SM_CYSCREEN );
    app.p_screenPlaceWindow( hwnd, !!(NtUserGetWindowLongW( hwnd, GWL_STYLE ) & WS_VISIBLE), &place, &screen, (const void **)order );
    free( order );
}

void screen_destroy_window( HWND hwnd )
{
    if (has_app()) app.p_screenRemoveWindow( hwnd );
}

/* Called with the surface locked and must not ask Windows for anything. */
void screen_paint_window( const struct window_surface *surface, const RECT *dirty, const BITMAPINFO *info, const void *bits )
{
    struct screen_paint paint =
    {
        .pixels = bits, .width = info->bmiHeader.biWidth, .height = abs( info->bmiHeader.biHeight ), .changed = to_screen( dirty ),
        .has_alpha = !!surface->alpha_mask, .hidden_color = surface->color_key,
    };

    if (has_app() && info->bmiHeader.biBitCount == 32) app.p_screenPaintWindow( surface->hwnd, &paint );
}

/* ---- Pictures that the graphics processor makes */

void screen_game_picture( const struct client_surface *client )
{
    struct screen_rect part = to_screen( &client->virtual_rect );

    if (has_app()) app.p_screenGamePicture( client->toplevel, &part );
}

void screen_show_opengl( struct opengl_drawable *drawable, unsigned int buffer )
{
    if (!has_app() || !drawable->client || !drawable->read_fbo) return;
    client_surface_present( drawable->client );
    app.p_screenShowOpengl( drawable->client->toplevel, drawable->read_fbo, buffer, drawable->virtual_size.cx, drawable->virtual_size.cy );
    screen_pass_inputs();
}

/* ---- The mouse pointer */

/* Returns the pixels of a pointer with colors, or null. */
static UINT *read_pointer( HDC hdc, const ICONINFO *icon, int width, int height )
{
    char buffer[FIELD_OFFSET( BITMAPINFO, bmiColors[256] )];
    BITMAPINFO *info = (BITMAPINFO *)buffer;
    UINT count = width * height, *pixels, *mask = NULL, i;
    BOOL has_alpha = FALSE;

    memset( info, 0, sizeof(*info) );
    info->bmiHeader.biSize = sizeof(info->bmiHeader);
    info->bmiHeader.biWidth = width;
    info->bmiHeader.biHeight = -height;
    info->bmiHeader.biPlanes = 1;
    info->bmiHeader.biBitCount = 32;
    info->bmiHeader.biCompression = BI_RGB;
    info->bmiHeader.biSizeImage = count * 4;
    if (!(pixels = malloc( count * 4 ))) return NULL;
    if (!NtGdiGetDIBitsInternal( hdc, icon->hbmColor, 0, height, pixels, info, DIB_RGB_COLORS, 0, 0 )) goto failed;
    for (i = 0; i < count && !has_alpha; i++) has_alpha = !!(pixels[i] >> 24);
    if (!has_alpha)
    {
        /* the other picture is white where the pointer lets the screen through */
        if (!(mask = malloc( count * 4 ))) goto failed;
        if (!NtGdiGetDIBitsInternal( hdc, icon->hbmMask, 0, height, mask, info, DIB_RGB_COLORS, 0, 0 )) goto failed;
        for (i = 0; i < count; i++) pixels[i] = (pixels[i] & 0xffffff) | (mask[i] & 0xffffff ? 0 : 0xff000000);
    }
    for (i = 0; i < count; i++) pixels[i] = (pixels[i] & 0xff00ff00) | (pixels[i] & 0xff) << 16 | (pixels[i] >> 16 & 0xff);
    free( mask );
    return pixels;

failed:
    free( mask );
    free( pixels );
    return NULL;
}

/* The same for one without colors: two pictures of bits, one below the other. */
static UINT *read_plain_pointer( HBITMAP bitmap, int width, int height )
{
    UINT stride = ((width + 15) >> 3) & ~1, size = stride * height * 2, *pixels = malloc( width * height * 4 ), x, y;
    BYTE *bits = malloc( size );

    if (!pixels || !bits || !NtGdiGetBitmapBits( bitmap, size, bits ))
    {
        free( pixels );
        free( bits );
        return NULL;
    }
    for (y = 0; y < height; y++) for (x = 0; x < width; x++)
    {
        BOOL keep = !!(bits[y * stride + x / 8] << (x % 8) & 0x80), light = !!(bits[(y + height) * stride + x / 8] << (x % 8) & 0x80);

        /* where both are set, Windows would turn the colors below around; black is close enough */
        pixels[y * width + x] = !keep ? (light ? 0xffffffff : 0xff000000) : light ? 0xff000000 : 0;
    }
    free( bits );
    return pixels;
}

void screen_set_pointer( HCURSOR cursor )
{
    static HCURSOR last;
    UINT *pixels = NULL;
    ICONINFO icon;
    BITMAP bitmap;
    HDC hdc;

    if (!has_app() || InterlockedExchangePointer( (void **)&last, cursor ) == cursor) return;
    if (cursor && NtUserGetIconInfo( cursor, &icon, NULL, NULL, NULL, 0 ))
    {
        if (NtGdiExtGetObjectW( icon.hbmMask, sizeof(bitmap), &bitmap ) == sizeof(bitmap))
        {
            if (!icon.hbmColor) pixels = read_plain_pointer( icon.hbmMask, bitmap.bmWidth, bitmap.bmHeight /= 2 );
            else if ((hdc = NtGdiCreateCompatibleDC( 0 )))
            {
                pixels = read_pointer( hdc, &icon, bitmap.bmWidth, bitmap.bmHeight );
                NtGdiDeleteObjectApp( hdc );
            }
        }
        if (icon.hbmColor) NtGdiDeleteObjectApp( icon.hbmColor );
        NtGdiDeleteObjectApp( icon.hbmMask );
    }
    if (pixels) app.p_screenPointerPicture( pixels, bitmap.bmWidth, bitmap.bmHeight, icon.xHotspot, icon.yHotspot );
    else app.p_screenPointerPicture( NULL, 0, 0, 0, 0 );
    free( pixels );
    if (cursor) show_pointer_place();
}

void screen_move_pointer( int x, int y )
{
    if (has_app()) app.p_screenPointerAt( x, y );
}

/* ---- The sizes of the Windows screen */

/* The app says how large the picture should be and how often it can change, like 1950x900x60.
 *
 * Every size here can be set, because many games ask for a fixed one. Which of them a game finds in the list is another
 * question: some remember a size by its place in it. With ANDROPC_SCREEN_SIZES=few the list has two small sizes and the
 * app's own, which then is always the third. */
const DEVMODEW *screen_modes( UINT *count, UINT *chosen )
{
    static const struct { UINT width, height; BOOL listed; } usual[] =
    {
        {640, 480, TRUE}, {800, 600, TRUE}, {1024, 768, TRUE}, {1280, 720, TRUE},
        {1152, 864}, {1280, 800}, {1280, 960}, {1280, 1024}, {1360, 768}, {1366, 768}, {1440, 900}, {1600, 900}, {1600, 1200},
        {1680, 1050}, {1920, 1080}, {1920, 1200},
    };
    static const UINT depths[] = { 32, 16, 8 };
    static DEVMODEW modes[ARRAY_SIZE(depths) * (ARRAY_SIZE(usual) + 1)];
    UINT width = 1024, height = 768, rate = 60, i, d, n = 0;
    const char *wanted = getenv( "ANDROPC_SCREEN_SIZE" ), *sizes = getenv( "ANDROPC_SCREEN_SIZES" );
    BOOL few = sizes && !strcmp( sizes, "few" );

    if (wanted) sscanf( wanted, "%ux%ux%u", &width, &height, &rate );
    for (d = 0; d < ARRAY_SIZE(depths); d++)
    {
        for (i = 0; i <= ARRAY_SIZE(usual); i++)
        {
            BOOL last = i == ARRAY_SIZE(usual);
            DEVMODEW *mode = modes + n;

            if (!last && usual[i].width == width && usual[i].height == height) continue;
            memset( mode, 0, sizeof(*mode) );
            mode->dmSize = sizeof(*mode);
            mode->dmFields = DM_DISPLAYORIENTATION | DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFLAGS | DM_DISPLAYFREQUENCY;
            mode->dmBitsPerPel = depths[d];
            mode->dmPelsWidth = last ? width : usual[i].width;
            mode->dmPelsHeight = last ? height : usual[i].height;
            mode->dmDisplayFrequency = rate;
            /* Wine leaves such sizes out of the list, unless a program asks for all */
            if (!last && (!usual[i].listed || (few && usual[i].height > 600))) mode->dmDisplayFlags = WINE_DM_UNSUPPORTED;
            if (last && !d) *chosen = n;
            n++;
        }
    }
    *count = n;
    return modes;
}
