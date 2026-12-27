/* See pictures/pictures.h. */

#define COBJMACROS
#include "pictures.h"

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "winternl.h"
#include "wine/unixlib.h"
#include "unixlib.h"

static const struct kind
{
    const char *name;
    int unit, unit_size;        /* so many pixels take so many bytes in the first plane */
    int color_unit, color_size; /* the same for the planes after it, or 0 */
    int color_planes, color_rows;
} kinds[] =
{
    {"yuv420p", 1, 1, 2, 1, 2, 2}, {"yvu420p", 1, 1, 2, 1, 2, 2}, {"nv12", 1, 1, 2, 2, 1, 2}, {"yuv411p", 1, 1, 4, 1, 2, 1},
    {"ayuv", 1, 4}, {"uyvy422", 2, 4}, {"yuyv422", 2, 4}, {"yvyu422", 2, 4}, {"y216", 2, 8}, {"rgba", 1, 4}, {"bgra", 1, 4},
    {"bgr0", 1, 4}, {"bgr24", 1, 3}, {"rgb555", 1, 2}, {"rgb565", 1, 2}, {"rgb8", 1, 1},
};

struct shared_buffer
{
    LONG refs;
    void (*release)( void *opaque, uint8_t *data );
    void *opaque;
    uint8_t *data;
};

static void *zeroed( size_t size )
{
    return HeapAlloc( GetProcessHeap(), HEAP_ZERO_MEMORY, size );
}

static void release_memory( void *opaque, uint8_t *data )
{
    HeapFree( GetProcessHeap(), 0, opaque );
}

int64_t av_rescale_q_rnd( int64_t value, AVRational from, AVRational to, int rounding )
{
    return value;  /* both files only ever count in the same unit */
}

const char *av_get_pix_fmt_name( int format )
{
    return format >= 0 && format < ARRAY_SIZE(kinds) ? kinds[format].name : "none";
}

AVBufferRef *av_buffer_create( uint8_t *data, size_t size, void (*release)(void *, uint8_t *), void *opaque, int flags )
{
    struct shared_buffer *shared = zeroed( sizeof(*shared) );
    AVBufferRef *ref = zeroed( sizeof(*ref) );

    if (!shared || !ref)
    {
        HeapFree( GetProcessHeap(), 0, shared );
        HeapFree( GetProcessHeap(), 0, ref );
        return NULL;
    }
    *shared = (struct shared_buffer){1, release, opaque, data};
    *ref = (AVBufferRef){data, size, shared};
    return ref;
}

AVBufferRef *av_buffer_ref( AVBufferRef *buffer )
{
    AVBufferRef *ref = zeroed( sizeof(*ref) );

    if (!ref) return NULL;
    *ref = *buffer;
    InterlockedIncrement( &ref->shared->refs );
    return ref;
}

void av_buffer_unref( AVBufferRef **buffer )
{
    AVBufferRef *ref = *buffer;

    if (!ref) return;
    *buffer = NULL;
    if (!InterlockedDecrement( &ref->shared->refs ))
    {
        ref->shared->release( ref->shared->opaque, ref->shared->data );
        HeapFree( GetProcessHeap(), 0, ref->shared );
    }
    HeapFree( GetProcessHeap(), 0, ref );
}

/* Returns how many bytes the picture takes. Rows of colors begin at a multiple of four bytes, as everywhere in Windows. */
int av_image_fill_arrays( uint8_t *planes[4], int strides[4], uint8_t *data, int format, int width, int height, int align )
{
    const struct kind *kind;
    int size, i;

    memset( planes, 0, 4 * sizeof(*planes) );
    memset( strides, 0, 4 * sizeof(*strides) );
    if (format < 0 || format >= ARRAY_SIZE(kinds) || width <= 0 || height <= 0) return -1;
    kind = &kinds[format];
    planes[0] = data;
    strides[0] = (width + kind->unit - 1) / kind->unit * kind->unit_size;
    if (!kind->color_planes) strides[0] = (strides[0] + 3) & ~3;
    size = strides[0] * height;
    for (i = 1; i <= kind->color_planes; i++)
    {
        planes[i] = data + size;
        strides[i] = (width + kind->color_unit - 1) / kind->color_unit * kind->color_size;
        size += strides[i] * ((height + kind->color_rows - 1) / kind->color_rows);
    }
    return size;
}

void av_image_copy( uint8_t *to[4], int to_strides[4], const uint8_t **from, const int from_strides[4], int format, int width, int height )
{
    const struct kind *kind;
    int i, y;

    if (format < 0 || format >= ARRAY_SIZE(kinds)) return;
    kind = &kinds[format];
    for (i = 0; i <= kind->color_planes; i++)
    {
        int rows = i ? (height + kind->color_rows - 1) / kind->color_rows : height;
        int bytes = min( abs( to_strides[i] ), abs( from_strides[i] ) );

        for (y = 0; y < rows; y++) memcpy( to[i] + (LONG_PTR)y * to_strides[i], from[i] + (LONG_PTR)y * from_strides[i], bytes );
    }
}

int av_frame_get_buffer( AVFrame *frame, int align )
{
    uint8_t *planes[4], *memory;
    int strides[4], size = av_image_fill_arrays( planes, strides, NULL, frame->format, frame->width, frame->height, 1 );

    if (size < 0 || !(memory = zeroed( size + 64 ))) return -1;
    if (!(frame->buf[0] = av_buffer_create( (uint8_t *)(((ULONG_PTR)memory + 63) & ~63), size, release_memory, memory, 0 )))
    {
        release_memory( memory, NULL );
        return -1;
    }
    av_image_fill_arrays( frame->data, frame->linesize, frame->buf[0]->data, frame->format, frame->width, frame->height, 1 );
    frame->extended_data = frame->data;
    return 0;
}

void av_frame_unref( AVFrame *frame )
{
    av_buffer_unref( &frame->buf[0] );
    memset( frame, 0, sizeof(*frame) );
    frame->format = AV_PIX_FMT_NONE;
    frame->pts = AV_NOPTS_VALUE;
}

void av_frame_move_ref( AVFrame *to, AVFrame *from )
{
    *to = *from;
    if (from->extended_data == from->data) to->extended_data = to->data;
    from->buf[0] = NULL;
    av_frame_unref( from );
}

int av_opt_set( void *context, const char *name, const char *value, int flags )
{
    return 0;
}

int av_opt_set_int( void *opaque, const char *name, int64_t value, int flags )
{
    SwsContext *context = opaque;

    if (!strcmp( name, "srcw" )) context->width[0] = value;
    else if (!strcmp( name, "srch" )) context->height[0] = value;
    else if (!strcmp( name, "dstw" )) context->width[1] = value;
    else if (!strcmp( name, "dsth" )) context->height[1] = value;
    return 0;
}

int av_opt_set_pixel_fmt( void *opaque, const char *name, int format, int flags )
{
    SwsContext *context = opaque;

    context->format[!strcmp( name, "dst_format" )] = format;
    return 0;
}

unsigned avutil_version(void)
{
    return 0;
}

unsigned swscale_version(void)
{
    return 0;
}

SwsContext *sws_alloc_context(void)
{
    return zeroed( sizeof(SwsContext) );
}

int sws_init_context( SwsContext *context, void *from_filter, void *to_filter )
{
    int i;

    if (__wine_init_unix_call()) return -1;
    for (i = 0; i < 2; i++)
        if (context->format[i] < 0 || context->width[i] <= 0 || context->height[i] <= 0) return -1;
    return 0;
}

int sws_scale_frame( SwsContext *context, AVFrame *to, const AVFrame *from )
{
    struct wg_convert_params params = {.scaler = context->scaler, .rows = context->height[1]};
    int side, i;

    if (!to->data[0] && av_frame_get_buffer( to, 0 ) < 0) return -1;
    for (side = 0; side < 2; side++)
    {
        const AVFrame *frame = side ? to : from;

        params.side[side].format = context->format[side];
        params.side[side].width = context->width[side];
        params.side[side].height = context->height[side];
        for (i = 0; i < 4; i++)
        {
            params.side[side].planes[i] = (ULONG_PTR)frame->data[i];
            params.side[side].strides[i] = frame->linesize[i];
        }
    }
    if (WINE_UNIX_CALL( unix_wg_convert, &params )) return -1;
    context->scaler = params.scaler;
    return context->height[1];
}

void sws_free_context( SwsContext **context )
{
    struct wg_convert_params params = {0};

    if (!*context) return;
    /* without rows, this frees the memory on the other side */
    if ((params.scaler = (*context)->scaler)) WINE_UNIX_CALL( unix_wg_convert, &params );
    HeapFree( GetProcessHeap(), 0, *context );
    *context = NULL;
}
