/* The parts of screen.c that the rest of win32u.so calls. */

#ifndef __WIN32U_SCREEN_H
#define __WIN32U_SCREEN_H

struct client_surface;
struct opengl_drawable;
struct window_rects;
struct window_surface;

extern void screen_pass_inputs(void);
extern BOOL screen_process_events(void);
extern void screen_create_window(void);
extern void screen_place_window( HWND hwnd, const struct window_rects *rects );
extern void screen_destroy_window( HWND hwnd );
extern void screen_paint_window( const struct window_surface *surface, const RECT *dirty, const BITMAPINFO *info, const void *bits );
extern void screen_game_picture( const struct client_surface *client );
extern void screen_show_opengl( struct opengl_drawable *drawable, unsigned int buffer );
extern void screen_set_pointer( HCURSOR cursor );
extern void screen_move_pointer( int x, int y );
extern const DEVMODEW *screen_modes( UINT *count, UINT *chosen );

#endif
