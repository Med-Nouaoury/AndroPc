/*
 * The few functions of FFmpeg that Wine's msvproc and colorcnv call to change the size and the kind of pictures.
 *
 * The packaged Wine has both with a copy of FFmpeg for Windows inside. In 64-bit programs that copy loses the blue of half
 * the pixels, and in 32-bit ones the translator has to run all of it. Here the work goes to the phone's own processor, see
 * wg_convert in video.c. The rest is only as complete as those two files need it.
 */

#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "windef.h"
#include "winbase.h"

#define AV_NOPTS_VALUE INT64_MIN
#define AV_ROUND_PASS_MINMAX 0
#define AV_BUFFER_FLAG_READONLY 1
#define AV_FRAME_FLAG_KEY 2
#define AV_VERSION_MAJOR(v) (v)
#define AV_VERSION_MINOR(v) 0
#define AV_VERSION_MICRO(v) 0
#define av_err2str(error) "cannot convert"

/* In the order of the list in video.c. YVU420P is only here: planar, with the two color planes the other way around. */
enum AVPixelFormat
{
    AV_PIX_FMT_NONE = -1, AV_PIX_FMT_YUV420P, AV_PIX_FMT_YVU420P, AV_PIX_FMT_NV12, AV_PIX_FMT_YUV411P, AV_PIX_FMT_AYUV,
    AV_PIX_FMT_UYVY422, AV_PIX_FMT_YUYV422, AV_PIX_FMT_YVYU422, AV_PIX_FMT_Y216, AV_PIX_FMT_RGBA, AV_PIX_FMT_BGRA,
    AV_PIX_FMT_BGR0, AV_PIX_FMT_BGR24, AV_PIX_FMT_RGB555, AV_PIX_FMT_RGB565, AV_PIX_FMT_RGB8,
};

/* The converter finds out the rest by itself. */
enum { AVCOL_RANGE_UNSPECIFIED, AVCOL_PRI_UNSPECIFIED = 0, AVCOL_TRC_UNSPECIFIED = 0, AVCOL_SPC_UNSPECIFIED = 0, AVCHROMA_LOC_UNSPECIFIED = 0 };

typedef struct { int num, den; } AVRational;

typedef struct AVBufferRef
{
    uint8_t *data;
    size_t size;
    struct shared_buffer *shared;
} AVBufferRef;

typedef struct AVFrame
{
    uint8_t *data[8];
    int linesize[8];
    uint8_t **extended_data;
    int width, height, format;
    int color_range, color_primaries, color_trc, colorspace, chroma_location;
    int flags;
    void *opaque;
    AVBufferRef *buf[8];
    int64_t pts, duration;
} AVFrame;

typedef struct SwsContext
{
    UINT64 scaler;
    int width[2], height[2], format[2];  /* what comes in and what goes out */
} SwsContext;

int64_t av_rescale_q_rnd(int64_t value, AVRational from, AVRational to, int rounding);
const char *av_get_pix_fmt_name(int format);
AVBufferRef *av_buffer_create(uint8_t *data, size_t size, void (*release)(void *opaque, uint8_t *data), void *opaque, int flags);
AVBufferRef *av_buffer_ref(AVBufferRef *buffer);
void av_buffer_unref(AVBufferRef **buffer);
int av_image_fill_arrays(uint8_t *planes[4], int strides[4], uint8_t *data, int format, int width, int height, int align);
void av_image_copy(uint8_t *to[4], int to_strides[4], const uint8_t **from, const int from_strides[4], int format, int width, int height);
int av_frame_get_buffer(AVFrame *frame, int align);
void av_frame_unref(AVFrame *frame);
void av_frame_move_ref(AVFrame *to, AVFrame *from);
int av_opt_set(void *context, const char *name, const char *value, int flags);
int av_opt_set_int(void *context, const char *name, int64_t value, int flags);
int av_opt_set_pixel_fmt(void *context, const char *name, int format, int flags);
unsigned avutil_version(void), swscale_version(void);
SwsContext *sws_alloc_context(void);
int sws_init_context(SwsContext *context, void *from_filter, void *to_filter);
int sws_scale_frame(SwsContext *context, AVFrame *to, const AVFrame *from);
void sws_free_context(SwsContext **context);
