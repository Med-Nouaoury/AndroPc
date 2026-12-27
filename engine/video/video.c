/*
 * The Android side of winegstreamer.dll: reads and decodes video and sound for games with FFmpeg.
 *
 * Wine's own Android side needs GStreamer. This one answers the same calls, which unixlib.h of the same
 * Wine version describes, but everything happens in the thread that asks: there are no threads of its own.
 */

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "initguid.h"
#include "mfapi.h"
#include "mferror.h"
#include "vfwmsgs.h"

#include "unixlib.h"

/* Times in Windows count 100 nanoseconds. */
static const AVRational TICKS = {1, 10000000};

#define WARN(...) (fprintf( stderr, "video: " __VA_ARGS__ ), fputc( '\n', stderr ))

static UINT align_up( UINT value, UINT step )
{
    return (value + step - 1) / step * step;
}

/* ---- Pictures ---- */

static enum AVPixelFormat pixel_format( wg_video_format format )
{
    switch (format)
    {
    case WG_VIDEO_FORMAT_BGRA: return AV_PIX_FMT_BGRA;
    case WG_VIDEO_FORMAT_BGRx: return AV_PIX_FMT_BGR0;
    case WG_VIDEO_FORMAT_BGR: return AV_PIX_FMT_BGR24;
    case WG_VIDEO_FORMAT_RGB15: return AV_PIX_FMT_RGB555LE;
    case WG_VIDEO_FORMAT_RGB16: return AV_PIX_FMT_RGB565LE;
    case WG_VIDEO_FORMAT_RGBA: return AV_PIX_FMT_RGBA;
    case WG_VIDEO_FORMAT_AYUV: return AV_PIX_FMT_VUYA;
    case WG_VIDEO_FORMAT_I420:
    case WG_VIDEO_FORMAT_YV12: return AV_PIX_FMT_YUV420P;
    case WG_VIDEO_FORMAT_NV12: return AV_PIX_FMT_NV12;
    case WG_VIDEO_FORMAT_P010_10LE: return AV_PIX_FMT_P010LE;
    case WG_VIDEO_FORMAT_UYVY: return AV_PIX_FMT_UYVY422;
    case WG_VIDEO_FORMAT_YUY2: return AV_PIX_FMT_YUYV422;
    case WG_VIDEO_FORMAT_YVYU: return AV_PIX_FMT_YVYU422;
    default: return AV_PIX_FMT_NONE;
    }
}

static bool is_rgb( wg_video_format format )
{
    return format >= WG_VIDEO_FORMAT_BGRA && format <= WG_VIDEO_FORMAT_RGBA;
}

/* A picture in a game's memory: what is seen of it, and what lies around that. */
struct picture
{
    wg_video_format format;
    UINT width, height;
    UINT left, top, right, bottom;
    INT stride; /* 0 for the usual one, negative when the lowest line comes first */
    bool bottom_up, narrow;
};

/* Where each plane starts and how far its lines are apart, as Windows expects. Returns the size of all. */
static UINT lay_out( const struct picture *p, uint8_t *base, uint8_t *planes[4], int strides[4] )
{
    const bool bottom_up = p->bottom_up || p->stride < 0;
    const UINT width = p->left + p->width + p->right, height = p->top + p->height + p->bottom;
    const UINT top = bottom_up ? p->bottom : p->top, even = align_up( height, 2 ), step = p->narrow ? 2 : 4;
    UINT stride = p->stride < 0 ? -p->stride : p->stride, pixel = 1, size, chroma;
    unsigned int i;

    memset( planes, 0, 4 * sizeof(*planes) );
    memset( strides, 0, 4 * sizeof(*strides) );

    switch (p->format)
    {
    case WG_VIDEO_FORMAT_NV12:
    case WG_VIDEO_FORMAT_P010_10LE:
        pixel = p->format == WG_VIDEO_FORMAT_NV12 ? 1 : 2;
        if (!stride) stride = align_up( width * pixel, step );
        strides[0] = strides[1] = stride;
        planes[0] = base + top * stride + p->left * pixel;
        planes[1] = base + even * stride + top / 2 * stride + (p->left & ~1u) * pixel;
        size = even * stride + even / 2 * stride;
        chroma = 1;
        break;

    case WG_VIDEO_FORMAT_I420:
    case WG_VIDEO_FORMAT_YV12:
        if (!stride)
        {
            stride = align_up( width, 4 );
            chroma = align_up( align_up( width, 2 ) / 2, 4 );
        }
        else chroma = stride / 2;
        strides[0] = stride;
        strides[1] = strides[2] = chroma;
        planes[0] = base + top * stride + p->left;
        planes[1] = base + even * stride + top / 2 * chroma + p->left / 2;
        planes[2] = planes[1] + even / 2 * chroma;
        size = even * stride + even * chroma;
        if (p->format == WG_VIDEO_FORMAT_YV12)
        {
            uint8_t *swap = planes[1];
            planes[1] = planes[2];
            planes[2] = swap;
        }
        chroma = 2;
        break;

    default:
        switch (p->format)
        {
        case WG_VIDEO_FORMAT_BGR: pixel = 3; break;
        case WG_VIDEO_FORMAT_RGB15:
        case WG_VIDEO_FORMAT_RGB16:
        case WG_VIDEO_FORMAT_UYVY:
        case WG_VIDEO_FORMAT_YUY2:
        case WG_VIDEO_FORMAT_YVYU: pixel = 2; break;
        default: pixel = 4; break;
        }
        if (!stride) stride = align_up( width * pixel, 4 );
        strides[0] = stride;
        planes[0] = base + top * stride + p->left * pixel;
        size = stride * height;
        chroma = 0;
        break;
    }

    if (bottom_up)
    {
        for (i = 0; i <= chroma; i++)
        {
            planes[i] += (INT)((i ? (p->height + 1) / 2 : p->height) - 1) * strides[i];
            strides[i] = -strides[i];
        }
    }
    return size;
}

static bool draw( struct SwsContext **scaler, const AVFrame *frame, const struct picture *p, uint8_t *base )
{
    enum AVPixelFormat from = frame->format;
    int strides[4], range = frame->color_range == AVCOL_RANGE_JPEG;
    uint8_t *planes[4];

    /* Old names for the full range of brightness. */
    if (from == AV_PIX_FMT_YUVJ420P) from = AV_PIX_FMT_YUV420P, range = 1;
    else if (from == AV_PIX_FMT_YUVJ422P) from = AV_PIX_FMT_YUV422P, range = 1;
    else if (from == AV_PIX_FMT_YUVJ444P) from = AV_PIX_FMT_YUV444P, range = 1;

    lay_out( p, base, planes, strides );
    *scaler = sws_getCachedContext( *scaler, frame->width, frame->height, from, p->width, p->height,
                                    pixel_format( p->format ), SWS_BILINEAR, NULL, NULL, NULL );
    if (!*scaler) return false;
    if (is_rgb( p->format ))
    {
        const bool hd = frame->colorspace == AVCOL_SPC_BT709 || (frame->colorspace == AVCOL_SPC_UNSPECIFIED && frame->height >= 720);
        const int *table = sws_getCoefficients( hd ? SWS_CS_ITU709 : SWS_CS_ITU601 );
        sws_setColorspaceDetails( *scaler, table, range, table, 1, 0, 1 << 16, 1 << 16 );
    }
    return sws_scale( *scaler, (const uint8_t *const *)frame->data, frame->linesize, 0, frame->height, planes, strides ) > 0;
}

/* For Windows' own converters, see pictures/pictures.h. The numbers of [formats] are those of its AVPixelFormat. */
static NTSTATUS wg_convert( void *args )
{
    static const enum AVPixelFormat formats[] =
    {
        AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV420P, AV_PIX_FMT_NV12, AV_PIX_FMT_YUV411P, AV_PIX_FMT_VUYA, AV_PIX_FMT_UYVY422,
        AV_PIX_FMT_YUYV422, AV_PIX_FMT_YVYU422, AV_PIX_FMT_Y216LE, AV_PIX_FMT_RGBA, AV_PIX_FMT_BGRA, AV_PIX_FMT_BGR0, AV_PIX_FMT_BGR24,
        AV_PIX_FMT_RGB555LE, AV_PIX_FMT_RGB565LE, AV_PIX_FMT_RGB8,
    };
    static const int first_color = 9;
    struct wg_convert_params *params = args;
    struct SwsContext *scaler = (struct SwsContext *)(ULONG_PTR)params->scaler;
    const struct wg_picture *from = &params->side[0], *to = &params->side[1];
    uint8_t *planes[2][4];
    int strides[2][4], side, i;

    if (!params->rows)
    {
        sws_freeContext( scaler );
        return STATUS_SUCCESS;
    }
    if (from->format >= ARRAYSIZE(formats) || to->format >= ARRAYSIZE(formats)) return STATUS_NOT_SUPPORTED;
    for (side = 0; side < 2; side++)
    {
        const struct wg_picture *picture = &params->side[side];

        for (i = 0; i < 4; i++)
        {
            int k = picture->format == 1 && i && i < 3 ? 3 - i : i;

            planes[side][i] = (uint8_t *)(ULONG_PTR)picture->planes[k];
            strides[side][i] = picture->strides[k];
        }
    }
    scaler = sws_getCachedContext( scaler, from->width, from->height, formats[from->format], to->width, to->height,
                                   formats[to->format], SWS_BILINEAR, NULL, NULL, NULL );
    params->scaler = (ULONG_PTR)scaler;
    if (!scaler) return STATUS_NOT_SUPPORTED;
    if ((from->format < first_color) != (to->format < first_color))
    {
        const struct wg_picture *film = from->format < first_color ? from : to;
        const int *table = sws_getCoefficients( film->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601 );
        sws_setColorspaceDetails( scaler, table, from->format >= first_color, table, to->format >= first_color, 0, 1 << 16, 1 << 16 );
    }
    return sws_scale( scaler, (const uint8_t *const *)planes[0], strides[0], 0, from->height, planes[1], strides[1] ) > 0
           ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

/* ---- Sound ---- */

struct sound
{
    wg_audio_format format;
    UINT rate, channels, mask;
};

struct converter
{
    struct SwrContext *swr;
    enum AVSampleFormat from;
    int rate, channels;
};

static UINT sample_size( wg_audio_format format )
{
    switch (format)
    {
    case WG_AUDIO_FORMAT_U8: return 1;
    case WG_AUDIO_FORMAT_S16LE: return 2;
    case WG_AUDIO_FORMAT_S24LE: return 3;
    case WG_AUDIO_FORMAT_F64LE: return 8;
    default: return 4;
    }
}

static enum AVSampleFormat sample_format( wg_audio_format format )
{
    switch (format)
    {
    case WG_AUDIO_FORMAT_U8: return AV_SAMPLE_FMT_U8;
    case WG_AUDIO_FORMAT_S16LE: return AV_SAMPLE_FMT_S16;
    case WG_AUDIO_FORMAT_F32LE: return AV_SAMPLE_FMT_FLT;
    case WG_AUDIO_FORMAT_F64LE: return AV_SAMPLE_FMT_DBL;
    default: return AV_SAMPLE_FMT_S32; /* also for 24 bits, which are cut from it */
    }
}

static void channel_layout( AVChannelLayout *layout, UINT channels, UINT mask )
{
    /* Windows and FFmpeg give the speakers the same bits. */
    if (!mask || av_channel_layout_from_mask( layout, mask ) < 0 || layout->nb_channels != (int)channels)
        av_channel_layout_default( layout, channels );
}

/* Returns the sound in new memory. */
static uint8_t *convert_sound( struct converter *c, const AVFrame *frame, const struct sound *out, UINT *size )
{
    const UINT frame_size = sample_size( out->format ) * out->channels, wide = out->format == WG_AUDIO_FORMAT_S24LE ? 4 : sample_size( out->format );
    int count, i;
    uint8_t *data;

    if (!c->swr || c->from != frame->format || c->rate != frame->sample_rate || c->channels != frame->ch_layout.nb_channels)
    {
        AVChannelLayout layout = {0}, in = {0};

        swr_free( &c->swr );
        channel_layout( &layout, out->channels, out->mask );
        if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default( &in, frame->ch_layout.nb_channels );
        else av_channel_layout_copy( &in, &frame->ch_layout );
        i = swr_alloc_set_opts2( &c->swr, &layout, sample_format( out->format ), out->rate, &in, frame->format, frame->sample_rate, 0, NULL );
        av_channel_layout_uninit( &layout );
        av_channel_layout_uninit( &in );
        if (i < 0 || swr_init( c->swr ) < 0)
        {
            swr_free( &c->swr );
            return NULL;
        }
        c->from = frame->format;
        c->rate = frame->sample_rate;
        c->channels = frame->ch_layout.nb_channels;
    }

    count = swr_get_out_samples( c->swr, frame->nb_samples );
    if (count < 0 || !(data = malloc( max( count, 1 ) * wide * out->channels ))) return NULL;
    count = swr_convert( c->swr, &data, count, (const uint8_t *const *)frame->extended_data, frame->nb_samples );
    if (count < 0)
    {
        free( data );
        return NULL;
    }
    if (out->format == WG_AUDIO_FORMAT_S24LE)
        for (i = 0; i < count * (int)out->channels; i++) memmove( data + 3 * i, data + 4 * i + 1, 3 );
    *size = count * frame_size;
    return data;
}

/* ---- Decoders ---- */

static AVCodecContext *open_decoder( const AVCodecParameters *parameters, AVRational times, bool low_latency )
{
    const AVCodec *codec = NULL, *other;
    AVCodecContext *decoder;
    void *next = NULL;

    /* FFmpeg's own decoders only. Those from other projects are left out of the app. */
    while ((other = av_codec_iterate( &next )) && !codec)
        if (other->id == parameters->codec_id && av_codec_is_decoder( other ) && !other->wrapper_name && !(other->capabilities & AV_CODEC_CAP_EXPERIMENTAL))
            codec = other;
    if (!codec || !(decoder = avcodec_alloc_context3( codec ))) return NULL;

    if (avcodec_parameters_to_context( decoder, parameters ) >= 0)
    {
        decoder->pkt_timebase = times;
        /* Several pictures at once are faster but come later, so only where one processor may be too slow. */
        if (!low_latency && parameters->width * parameters->height > 1920 * 1088)
        {
            decoder->thread_type = FF_THREAD_FRAME;
            decoder->thread_count = 4;
        }
        else
        {
            decoder->thread_type = FF_THREAD_SLICE;
            decoder->thread_count = parameters->codec_type == AVMEDIA_TYPE_VIDEO ? 2 : 1;
        }
        if (low_latency) decoder->flags |= AV_CODEC_FLAG_LOW_DELAY;
        if (avcodec_open2( decoder, codec, NULL ) >= 0) return decoder;
    }
    avcodec_free_context( &decoder );
    return NULL;
}

static bool set_extra( AVCodecParameters *parameters, const void *data, UINT size )
{
    if (!size) return true;
    if (!(parameters->extradata = av_mallocz( size + AV_INPUT_BUFFER_PADDING_SIZE ))) return false;
    memcpy( parameters->extradata, data, size );
    parameters->extradata_size = size;
    return true;
}

/* ---- Transforms: a decoder that games feed themselves ---- */

struct item
{
    struct item *next;
    AVPacket *packet;
    AVFrame *frame;
    uint8_t *data; /* finished sound */
    UINT size, done;
    INT64 time, duration;
    bool key;
};

struct queue
{
    struct item *first, **end;
    UINT count;
};

static void queue_add( struct queue *queue, struct item *item )
{
    if (!queue->first) queue->end = &queue->first;
    *queue->end = item;
    queue->end = &item->next;
    queue->count++;
}

static struct item *queue_take( struct queue *queue )
{
    struct item *item = queue->first;

    if (item)
    {
        queue->first = item->next;
        queue->count--;
        item->next = NULL;
    }
    return item;
}

static void item_free( struct item *item )
{
    if (!item) return;
    av_packet_free( &item->packet );
    av_frame_free( &item->frame );
    free( item->data );
    free( item );
}

static void queue_clear( struct queue *queue )
{
    struct item *item;
    while ((item = queue_take( queue ))) item_free( item );
}

struct format
{
    bool video;
    wg_video_format picture; /* unknown when compressed */
    struct sound sound; /* likewise */
    MFVideoInfo info;
    GUID subtype;
    AVCodecParameters *parameters;
    bool pieces; /* the data comes cut anywhere */
};

struct transform
{
    struct wg_transform_attrs attrs;
    struct format in, out;
    AVCodecContext *decoder;
    AVCodecParserContext *cutter;
    struct SwsContext *scaler;
    struct converter converter;
    struct queue input, output;
    UINT width, height; /* of the pictures that the game knows about */
    AVRational aspect;
    INT64 next; /* when the next frame starts if it does not say so itself */
    bool draining;
};

static struct transform *get_transform( wg_transform_t transform )
{
    return (struct transform *)(ULONG_PTR)transform;
}

static wg_video_format video_format( const GUID *subtype )
{
    GUID base = *subtype;

    base.Data1 = 0;
    if (!IsEqualGUID( &base, &MFVideoFormat_Base )) return WG_VIDEO_FORMAT_UNKNOWN;
    switch (subtype->Data1)
    {
    case 20: return WG_VIDEO_FORMAT_BGR;
    case 21: return WG_VIDEO_FORMAT_BGRA;
    case 22: return WG_VIDEO_FORMAT_BGRx;
    case 23: return WG_VIDEO_FORMAT_RGB16;
    case 24: return WG_VIDEO_FORMAT_RGB15;
    case 32: return WG_VIDEO_FORMAT_RGBA;
    case MAKEFOURCC('A','Y','U','V'): return WG_VIDEO_FORMAT_AYUV;
    case MAKEFOURCC('I','Y','U','V'):
    case MAKEFOURCC('I','4','2','0'): return WG_VIDEO_FORMAT_I420;
    case MAKEFOURCC('N','V','1','2'): return WG_VIDEO_FORMAT_NV12;
    case MAKEFOURCC('P','0','1','0'): return WG_VIDEO_FORMAT_P010_10LE;
    case MAKEFOURCC('U','Y','V','Y'): return WG_VIDEO_FORMAT_UYVY;
    case MAKEFOURCC('Y','U','Y','2'): return WG_VIDEO_FORMAT_YUY2;
    case MAKEFOURCC('Y','V','1','2'): return WG_VIDEO_FORMAT_YV12;
    case MAKEFOURCC('Y','V','Y','U'): return WG_VIDEO_FORMAT_YVYU;
    default: return WG_VIDEO_FORMAT_UNKNOWN;
    }
}

static enum AVCodecID video_codec( const GUID *subtype, bool *pieces )
{
    *pieces = false;
    switch (subtype->Data1)
    {
    case MAKEFOURCC('H','2','6','4'):
    case MAKEFOURCC('h','2','6','4'):
    case MAKEFOURCC('A','V','C','1'):
    case MAKEFOURCC('a','v','c','1'): return AV_CODEC_ID_H264;
    case 0x3f40f4f0: *pieces = true; return AV_CODEC_ID_H264; /* MFVideoFormat_H264_ES */
    case MAKEFOURCC('H','E','V','C'): return AV_CODEC_ID_HEVC;
    case MAKEFOURCC('V','P','8','0'): return AV_CODEC_ID_VP8;
    case MAKEFOURCC('V','P','9','0'): return AV_CODEC_ID_VP9;
    case MAKEFOURCC('W','M','V','1'): return AV_CODEC_ID_WMV1;
    case MAKEFOURCC('W','M','V','2'): return AV_CODEC_ID_WMV2;
    case MAKEFOURCC('W','M','V','3'): return AV_CODEC_ID_WMV3;
    case MAKEFOURCC('W','M','V','A'):
    case MAKEFOURCC('W','V','C','1'): return AV_CODEC_ID_VC1;
    case MAKEFOURCC('c','v','i','d'): return AV_CODEC_ID_CINEPAK;
    case MAKEFOURCC('I','V','5','0'): return AV_CODEC_ID_INDEO5;
    case 0xe436eb81: *pieces = true; return AV_CODEC_ID_MPEG1VIDEO; /* MEDIASUBTYPE_MPEG1Payload */
    default: return AV_CODEC_ID_NONE;
    }
}

static void format_free( struct format *format )
{
    avcodec_parameters_free( &format->parameters );
}

static bool read_video_format( struct format *out, const MFVIDEOFORMAT *format, UINT size )
{
    const MFVideoArea *seen = &format->videoInfo.MinimumDisplayAperture;
    AVCodecParameters *parameters = out->parameters;

    if (size < sizeof(*format)) return false;
    out->video = true;
    out->info = format->videoInfo;
    out->subtype = format->guidFormat;
    parameters->codec_type = AVMEDIA_TYPE_VIDEO;
    parameters->width = seen->Area.cx ? seen->Area.cx : (LONG)format->videoInfo.dwWidth;
    parameters->height = seen->Area.cy ? seen->Area.cy : (LONG)format->videoInfo.dwHeight;
    if ((out->picture = video_format( &format->guidFormat ))) return true;

    if (!(parameters->codec_id = video_codec( &format->guidFormat, &out->pieces ))) return false;
    if (parameters->codec_id == AV_CODEC_ID_MPEG1VIDEO)
    {
        const struct mpeg_video_format *mpeg = (const struct mpeg_video_format *)format;
        if (size <= sizeof(*mpeg)) return true;
        return set_extra( parameters, mpeg->sequence_header, min( mpeg->sequence_header_count, size - sizeof(*mpeg) ) );
    }
    return set_extra( parameters, format + 1, size - sizeof(*format) );
}

static bool read_audio_format( struct format *out, const WAVEFORMATEX *format, UINT size )
{
    AVCodecParameters *parameters = out->parameters;
    const BYTE *extra = (const BYTE *)(format + 1);
    UINT tag, extra_size;

    if (size < sizeof(*format)) return false;
    tag = format->wFormatTag;
    extra_size = size - sizeof(*format);
    if (tag == WAVE_FORMAT_EXTENSIBLE && size >= sizeof(WAVEFORMATEXTENSIBLE))
    {
        const WAVEFORMATEXTENSIBLE *more = (const WAVEFORMATEXTENSIBLE *)format;
        tag = more->SubFormat.Data1;
        out->sound.mask = more->dwChannelMask;
        extra = (const BYTE *)(more + 1);
        extra_size = size - sizeof(*more);
    }

    out->sound.rate = format->nSamplesPerSec;
    out->sound.channels = format->nChannels;
    parameters->codec_type = AVMEDIA_TYPE_AUDIO;
    parameters->sample_rate = format->nSamplesPerSec;
    parameters->block_align = format->nBlockAlign;
    parameters->bit_rate = format->nAvgBytesPerSec * 8ll;
    parameters->bits_per_coded_sample = format->wBitsPerSample;
    parameters->codec_tag = tag;
    channel_layout( &parameters->ch_layout, format->nChannels, out->sound.mask );

    switch (tag)
    {
    case WAVE_FORMAT_PCM:
        out->sound.format = format->wBitsPerSample == 8 ? WG_AUDIO_FORMAT_U8 : format->wBitsPerSample == 24 ? WG_AUDIO_FORMAT_S24LE
                          : format->wBitsPerSample == 32 ? WG_AUDIO_FORMAT_S32LE : WG_AUDIO_FORMAT_S16LE;
        return format->nChannels && format->nSamplesPerSec;
    case WAVE_FORMAT_IEEE_FLOAT:
        out->sound.format = format->wBitsPerSample == 64 ? WG_AUDIO_FORMAT_F64LE : WG_AUDIO_FORMAT_F32LE;
        return format->nChannels && format->nSamplesPerSec;
    case WAVE_FORMAT_MPEG:
        parameters->codec_id = extra_size >= 2 && *(const WORD *)extra == ACM_MPEG_LAYER1 ? AV_CODEC_ID_MP1
                             : extra_size >= 2 && *(const WORD *)extra == ACM_MPEG_LAYER3 ? AV_CODEC_ID_MP3 : AV_CODEC_ID_MP2;
        out->pieces = true;
        return true;
    case WAVE_FORMAT_MPEGLAYER3:
        parameters->codec_id = AV_CODEC_ID_MP3;
        out->pieces = true;
        return true;
    case WAVE_FORMAT_MPEG_HEAAC:
        parameters->codec_id = AV_CODEC_ID_AAC;
        /* The kind of data comes first, then 10 bytes that do not matter here, then the decoder's settings. */
        if (extra_size < 12) return true;
        if (*(const WORD *)extra == 3) parameters->codec_id = AV_CODEC_ID_AAC_LATM;
        if (*(const WORD *)extra)
        {
            out->pieces = true;
            return true;
        }
        return set_extra( parameters, extra + 12, extra_size - 12 );
    case WAVE_FORMAT_RAW_AAC1: parameters->codec_id = AV_CODEC_ID_AAC; break;
    case WAVE_FORMAT_MPEG_ADTS_AAC:
        parameters->codec_id = AV_CODEC_ID_AAC;
        out->pieces = true;
        return true;
    case WAVE_FORMAT_MSAUDIO1: parameters->codec_id = AV_CODEC_ID_WMAV1; break;
    case WAVE_FORMAT_WMAUDIO2: parameters->codec_id = AV_CODEC_ID_WMAV2; break;
    case WAVE_FORMAT_WMAUDIO3: parameters->codec_id = AV_CODEC_ID_WMAPRO; break;
    case WAVE_FORMAT_WMAUDIO_LOSSLESS: parameters->codec_id = AV_CODEC_ID_WMALOSSLESS; break;
    default: return false;
    }
    return set_extra( parameters, extra, extra_size );
}

static bool read_format( struct format *out, const struct wg_media_type *type )
{
    memset( out, 0, sizeof(*out) );
    if (!type->u.format || !(out->parameters = avcodec_parameters_alloc())) return false;
    if (IsEqualGUID( &type->major, &MFMediaType_Video ) ? read_video_format( out, type->u.video, type->format_size )
        : IsEqualGUID( &type->major, &MFMediaType_Audio ) && read_audio_format( out, type->u.audio, type->format_size )) return true;
    format_free( out );
    return false;
}

static NTSTATUS wg_transform_destroy( void *args )
{
    struct transform *transform = get_transform( *(wg_transform_t *)args );

    queue_clear( &transform->input );
    queue_clear( &transform->output );
    avcodec_free_context( &transform->decoder );
    if (transform->cutter) av_parser_close( transform->cutter );
    sws_freeContext( transform->scaler );
    swr_free( &transform->converter.swr );
    format_free( &transform->in );
    format_free( &transform->out );
    free( transform );
    return STATUS_SUCCESS;
}

static NTSTATUS wg_transform_create( void *args )
{
    struct wg_transform_create_params *params = args;
    struct transform *transform;
    wg_transform_t handle;

    if (!(transform = calloc( 1, sizeof(*transform) ))) return STATUS_NO_MEMORY;
    transform->attrs = params->attrs;
    transform->next = AV_NOPTS_VALUE;
    if (!read_format( &transform->in, &params->input_type ) || !read_format( &transform->out, &params->output_type )) goto failed;
    if (transform->in.video != transform->out.video) goto failed;
    /* Only out of a compressed format, not into one. */
    if (transform->out.parameters->codec_id) goto failed;
    if (transform->in.parameters->codec_id)
    {
        if (!(transform->decoder = open_decoder( transform->in.parameters, TICKS, params->attrs.low_latency ))) goto failed;
        if (transform->in.pieces) transform->cutter = av_parser_init( transform->in.parameters->codec_id );
    }
    transform->width = transform->out.parameters->width;
    transform->height = transform->out.parameters->height;
    if (transform->out.video && !transform->attrs.allow_format_change && !transform->width)
    {
        transform->width = transform->in.parameters->width;
        transform->height = transform->in.parameters->height;
    }
    params->transform = (ULONG_PTR)transform;
    return STATUS_SUCCESS;

failed:
    handle = (ULONG_PTR)transform;
    wg_transform_destroy( &handle );
    return STATUS_UNSUCCESSFUL;
}

/* The picture as the game wants it now. */
static struct picture transform_picture( const struct transform *transform, INT stride )
{
    const MFVideoInfo *info = &transform->out.info;
    const MFVideoArea *seen = &info->MinimumDisplayAperture;
    const UINT step = transform->attrs.output_plane_align + 1;
    struct picture p = {.format = transform->out.picture, .width = transform->width, .height = transform->height, .stride = stride};

    p.right = align_up( p.width, step ) - p.width;
    p.bottom = align_up( p.height, step ) - p.height;
    if (seen->Area.cx && seen->Area.cy)
    {
        p.right = max( (INT)p.right, (INT)info->dwWidth - seen->OffsetX.value - seen->Area.cx );
        p.bottom = max( (INT)p.bottom, (INT)info->dwHeight - seen->OffsetY.value - seen->Area.cy );
        p.left = seen->OffsetX.value;
        p.top = seen->OffsetY.value;
    }
    p.bottom_up = !!(info->VideoFlags & MFVideoFlag_BottomUpLinearRep);
    p.narrow = step == 1 && !stride && !p.left && !p.top && !p.right && !p.bottom;
    return p;
}

static NTSTATUS wg_transform_get_output_type( void *args )
{
    struct wg_transform_get_output_type_params *params = args;
    struct transform *transform = get_transform( params->transform );
    const UINT capacity = params->media_type.format_size, step = transform->attrs.output_plane_align + 1;

    if (transform->out.video)
    {
        MFVIDEOFORMAT *format = params->media_type.u.video;
        MFVideoInfo *info;

        params->media_type.major = MFMediaType_Video;
        params->media_type.format_size = sizeof(*format);
        if (capacity < sizeof(*format)) return STATUS_BUFFER_TOO_SMALL;
        memset( format, 0, sizeof(*format) );
        format->dwSize = sizeof(*format);
        format->guidFormat = transform->out.subtype;
        info = &format->videoInfo;
        info->dwWidth = align_up( transform->width, step );
        info->dwHeight = align_up( transform->height, step );
        if (info->dwWidth != transform->width || info->dwHeight != transform->height)
        {
            info->MinimumDisplayAperture.Area.cx = transform->width;
            info->MinimumDisplayAperture.Area.cy = transform->height;
        }
        info->GeometricAperture = info->PanScanAperture = info->MinimumDisplayAperture;
        info->PixelAspectRatio.Numerator = transform->aspect.num > 0 ? transform->aspect.num : 1;
        info->PixelAspectRatio.Denominator = transform->aspect.num > 0 ? transform->aspect.den : 1;
        info->FramesPerSecond = transform->in.info.FramesPerSecond;
    }
    else
    {
        const struct sound *sound = &transform->out.sound;
        WAVEFORMATEX *format = params->media_type.u.audio;

        params->media_type.major = MFMediaType_Audio;
        params->media_type.format_size = sizeof(*format);
        if (capacity < sizeof(*format)) return STATUS_BUFFER_TOO_SMALL;
        memset( format, 0, sizeof(*format) );
        format->wFormatTag = sound->format == WG_AUDIO_FORMAT_F32LE || sound->format == WG_AUDIO_FORMAT_F64LE ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
        format->nChannels = sound->channels;
        format->nSamplesPerSec = sound->rate;
        format->wBitsPerSample = 8 * sample_size( sound->format );
        format->nBlockAlign = format->nChannels * format->wBitsPerSample / 8;
        format->nAvgBytesPerSec = format->nSamplesPerSec * format->nBlockAlign;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS wg_transform_set_output_type( void *args )
{
    struct wg_transform_set_output_type_params *params = args;
    struct transform *transform = get_transform( params->transform );
    struct format format;

    if (!read_format( &format, &params->media_type )) return STATUS_UNSUCCESSFUL;
    if (format.parameters->codec_id || format.video != transform->out.video)
    {
        format_free( &format );
        return STATUS_UNSUCCESSFUL;
    }
    /* Decoded pictures wait in their own format, so they follow the new one. Sound is already converted. */
    if (!format.video && memcmp( &format.sound, &transform->out.sound, sizeof(format.sound) ))
    {
        queue_clear( &transform->output );
        swr_free( &transform->converter.swr );
    }
    format_free( &transform->out );
    transform->out = format;
    if (format.video && !transform->attrs.allow_format_change && format.parameters->width)
    {
        transform->width = format.parameters->width;
        transform->height = format.parameters->height;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS wg_transform_push_data( void *args )
{
    struct wg_transform_push_data_params *params = args;
    struct transform *transform = get_transform( params->transform );
    const struct wg_sample *sample = params->sample;
    struct item *item;

    if (transform->draining || transform->input.count >= transform->attrs.input_queue_length + 1)
    {
        params->result = MF_E_NOTACCEPTING;
        return STATUS_SUCCESS;
    }
    if (!(item = calloc( 1, sizeof(*item) ))) return STATUS_NO_MEMORY;
    if (!(item->packet = av_packet_alloc()) || av_new_packet( item->packet, sample->size ) < 0)
    {
        item_free( item );
        return STATUS_NO_MEMORY;
    }
    memcpy( item->packet->data, (const void *)(ULONG_PTR)sample->data, sample->size );
    if (sample->flags & WG_SAMPLE_FLAG_HAS_PTS) item->packet->pts = sample->pts;
    if (sample->flags & WG_SAMPLE_FLAG_HAS_DURATION) item->packet->duration = sample->duration;
    if (sample->flags & WG_SAMPLE_FLAG_SYNC_POINT) item->packet->flags |= AV_PKT_FLAG_KEY;
    item->size = sample->stride ? sample->stride : 0;
    queue_add( &transform->input, item );
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static INT64 frame_duration( const AVFrame *frame )
{
    if (frame->nb_samples && frame->sample_rate) return av_rescale( frame->nb_samples, TICKS.den, frame->sample_rate );
    return frame->duration;
}

/* Takes the frame over. */
static void transform_frame( struct transform *transform, AVFrame *frame )
{
    struct item *item;

    if (!(item = calloc( 1, sizeof(*item) )))
    {
        av_frame_free( &frame );
        return;
    }
    item->frame = frame;
    item->time = frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp : frame->pts;
    item->duration = frame_duration( frame );
    if (item->time == AV_NOPTS_VALUE) item->time = transform->next;
    if (item->time != AV_NOPTS_VALUE) transform->next = item->time + item->duration;
    if (!transform->out.video)
    {
        item->data = convert_sound( &transform->converter, frame, &transform->out.sound, &item->size );
        av_frame_free( &item->frame );
        if (!item->data || !item->size)
        {
            item_free( item );
            return;
        }
        item->key = true;
    }
    else item->key = !!(frame->flags & AV_FRAME_FLAG_KEY);
    queue_add( &transform->output, item );
}

static void transform_receive( struct transform *transform )
{
    AVFrame *frame;

    while ((frame = av_frame_alloc()))
    {
        if (avcodec_receive_frame( transform->decoder, frame ) < 0)
        {
            av_frame_free( &frame );
            return;
        }
        transform_frame( transform, frame );
    }
}

static void transform_decode( struct transform *transform, const AVPacket *packet )
{
    /* A damaged packet costs one picture, not the film. */
    if (avcodec_send_packet( transform->decoder, packet ) == AVERROR(EAGAIN))
    {
        transform_receive( transform );
        avcodec_send_packet( transform->decoder, packet );
    }
    transform_receive( transform );
}

/* Feeds data that comes cut anywhere. No packet at all means that no more will come. */
static void transform_cut( struct transform *transform, AVPacket *packet )
{
    const uint8_t *data = packet ? packet->data : NULL;
    int left = packet ? packet->size : 0, used;
    int64_t time = packet ? packet->pts : AV_NOPTS_VALUE;
    AVPacket *whole;

    if (!(whole = av_packet_alloc())) return;
    do
    {
        uint8_t *found = NULL;
        int size = 0;

        used = av_parser_parse2( transform->cutter, transform->decoder, &found, &size, data, left, time, AV_NOPTS_VALUE, 0 );
        if (used < 0) break;
        data += used;
        left -= used;
        time = AV_NOPTS_VALUE;
        if (size && av_new_packet( whole, size ) >= 0)
        {
            memcpy( whole->data, found, size );
            whole->pts = transform->cutter->pts;
            transform_decode( transform, whole );
            av_packet_unref( whole );
        }
    } while (left > 0);
    av_packet_free( &whole );
}

static void transform_raw( struct transform *transform, const struct item *item )
{
    const AVCodecParameters *in = transform->in.parameters;
    const AVPacket *packet = item->packet;
    AVFrame *frame = av_frame_alloc();
    bool ok = false;

    if (!frame) return;
    frame->pts = frame->best_effort_timestamp = packet->pts;
    frame->duration = packet->duration;
    if (transform->in.video)
    {
        const MFVideoInfo *info = &transform->in.info;
        struct picture p = {.format = transform->in.picture, .width = in->width, .height = in->height, .stride = (INT)item->size};
        const uint8_t *planes[4];
        int strides[4];

        p.right = max( 0, (INT)info->dwWidth - in->width );
        p.bottom = max( 0, (INT)info->dwHeight - in->height );
        p.bottom_up = !!(info->VideoFlags & MFVideoFlag_BottomUpLinearRep);
        if (lay_out( &p, packet->data, (uint8_t **)planes, strides ) <= (UINT)packet->size)
        {
            frame->format = pixel_format( p.format );
            frame->width = p.width;
            frame->height = p.height;
            frame->flags |= AV_FRAME_FLAG_KEY;
            if ((ok = av_frame_get_buffer( frame, 0 ) >= 0))
                av_image_copy( frame->data, frame->linesize, planes, strides, frame->format, p.width, p.height );
        }
    }
    else
    {
        const struct sound *sound = &transform->in.sound;
        const UINT size = sample_size( sound->format ) * sound->channels;
        UINT i;

        frame->format = sample_format( sound->format );
        frame->sample_rate = sound->rate;
        frame->nb_samples = packet->size / size;
        channel_layout( &frame->ch_layout, sound->channels, sound->mask );
        if (frame->nb_samples && (ok = av_frame_get_buffer( frame, 0 ) >= 0))
        {
            if (sound->format != WG_AUDIO_FORMAT_S24LE) memcpy( frame->data[0], packet->data, frame->nb_samples * size );
            else for (i = 0; i < frame->nb_samples * sound->channels; i++)
            {
                frame->data[0][4 * i] = 0;
                memcpy( frame->data[0] + 4 * i + 1, packet->data + 3 * i, 3 );
            }
        }
    }
    if (ok) transform_frame( transform, frame );
    else av_frame_free( &frame );
}

static void transform_finish_drain( struct transform *transform )
{
    if (!transform->draining || transform->input.count) return;
    transform->draining = false;
    if (!transform->decoder) return;
    if (transform->cutter)
    {
        transform_cut( transform, NULL );
        av_parser_close( transform->cutter );
        transform->cutter = av_parser_init( transform->in.parameters->codec_id );
    }
    transform_decode( transform, NULL );
    /* Ready for more data. */
    avcodec_flush_buffers( transform->decoder );
}

static bool transform_work( struct transform *transform )
{
    struct item *item;

    while (!transform->output.first && (item = queue_take( &transform->input )))
    {
        if (!transform->decoder) transform_raw( transform, item );
        else if (transform->cutter) transform_cut( transform, item->packet );
        else transform_decode( transform, item->packet );
        item_free( item );
        transform_finish_drain( transform );
    }
    return transform->output.first != NULL;
}

static NTSTATUS wg_transform_read_data( void *args )
{
    struct wg_transform_read_data_params *params = args;
    struct transform *transform = get_transform( params->transform );
    struct wg_sample *sample = params->sample;
    void *data = (void *)(ULONG_PTR)sample->data;
    struct item *item;

    if (!transform_work( transform ))
    {
        sample->size = 0;
        params->result = MF_E_TRANSFORM_NEED_MORE_INPUT;
        return STATUS_SUCCESS;
    }
    item = transform->output.first;

    if (transform->out.video)
    {
        uint8_t *planes[4];
        struct picture p;
        int strides[4];
        UINT size;

        if (transform->attrs.allow_format_change && ((UINT)item->frame->width != transform->width || (UINT)item->frame->height != transform->height))
        {
            transform->width = item->frame->width;
            transform->height = item->frame->height;
            transform->aspect = item->frame->sample_aspect_ratio;
            memset( &transform->out.info.MinimumDisplayAperture, 0, sizeof(transform->out.info.MinimumDisplayAperture) );
            params->result = MF_E_TRANSFORM_STREAM_CHANGE;
            return STATUS_SUCCESS;
        }
        p = transform_picture( transform, sample->stride );
        size = lay_out( &p, data, planes, strides );
        if (size > sample->max_size)
        {
            WARN( "a picture of %u bytes does not fit into %u", size, sample->max_size );
            sample->size = 0;
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (!draw( &transform->scaler, item->frame, &p, data ))
        {
            WARN( "cannot convert a picture of format %d into %u", item->frame->format, p.format );
            sample->size = 0;
            return STATUS_UNSUCCESSFUL;
        }
        sample->size = size;
        sample->duration = item->duration;
    }
    else
    {
        const UINT left = item->size - item->done;

        sample->size = min( sample->max_size, left );
        memcpy( data, item->data + item->done, sample->size );
        if (sample->size < left) sample->flags |= WG_SAMPLE_FLAG_INCOMPLETE;
        sample->duration = left ? item->duration * sample->size / left : 0;
    }

    if (item->time != AV_NOPTS_VALUE)
    {
        sample->pts = item->time;
        sample->flags |= WG_SAMPLE_FLAG_HAS_PTS;
        if (transform->attrs.preserve_timestamps) sample->flags |= WG_SAMPLE_FLAG_PRESERVE_TIMESTAMPS;
    }
    if (sample->duration) sample->flags |= WG_SAMPLE_FLAG_HAS_DURATION;
    if (item->key) sample->flags |= WG_SAMPLE_FLAG_SYNC_POINT;

    if (sample->flags & WG_SAMPLE_FLAG_INCOMPLETE)
    {
        item->done += sample->size;
        item->duration -= sample->duration;
        if (item->time != AV_NOPTS_VALUE) item->time += sample->duration;
    }
    else item_free( queue_take( &transform->output ) );
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static NTSTATUS wg_transform_get_status( void *args )
{
    struct wg_transform_get_status_params *params = args;
    const struct transform *transform = get_transform( params->transform );

    params->accepts_input = transform->input.count < transform->attrs.input_queue_length + 1;
    return STATUS_SUCCESS;
}

static NTSTATUS wg_transform_drain( void *args )
{
    struct transform *transform = get_transform( *(wg_transform_t *)args );

    transform->draining = true;
    transform_finish_drain( transform );
    return STATUS_SUCCESS;
}

static NTSTATUS wg_transform_flush( void *args )
{
    struct transform *transform = get_transform( *(wg_transform_t *)args );

    queue_clear( &transform->input );
    queue_clear( &transform->output );
    transform->draining = false;
    transform->next = AV_NOPTS_VALUE;
    if (transform->cutter)
    {
        av_parser_close( transform->cutter );
        transform->cutter = av_parser_init( transform->in.parameters->codec_id );
    }
    if (transform->decoder) avcodec_flush_buffers( transform->decoder );
    return STATUS_SUCCESS;
}

/* ---- Parsers: whole files ---- */

struct parser;

struct stream
{
    struct parser *parser;
    UINT number;
    AVStream *source;
    AVCodecContext *decoder;
    struct SwsContext *scaler;
    struct converter converter;
    struct queue packets;
    struct wg_format current, wanted;
    uint8_t *data;
    struct wg_parser_buffer buffer;
    INT64 next; /* when the next frame starts if it does not say so itself */
    UINT64 duration;
    bool enabled, ready, finished, fresh;
};

struct parser
{
    /* Held while the file is read and decoded. The other lock is only for the exchange with the reading thread. */
    pthread_mutex_t work, exchange;
    pthread_cond_t asked, answered;
    bool connected;
    struct { UINT64 offset; UINT32 size; uint8_t *data; int result; bool done; } request;
    UINT64 file_size, position;

    AVFormatContext *file;
    struct stream *streams;
    UINT stream_count;
    bool at_end;

    bool seek;
    bool seek_loosely;
    INT64 start, stop; /* what is wanted of the file; a negative stop means its end */
};

static struct parser *get_parser( wg_parser_t parser )
{
    return (struct parser *)(ULONG_PTR)parser;
}

static struct stream *get_stream( wg_parser_stream_t stream )
{
    return (struct stream *)(ULONG_PTR)stream;
}

/* Only the Windows side can read the file. One of its threads waits for requests. */
static int read_file( void *opaque, uint8_t *data, int size )
{
    struct parser *parser = opaque;
    int result = AVERROR_EXIT;

    if (parser->file_size && parser->position >= parser->file_size) return AVERROR_EOF;
    pthread_mutex_lock( &parser->exchange );
    if (parser->connected)
    {
        parser->request.offset = parser->position;
        parser->request.data = data;
        parser->request.result = 0;
        parser->request.done = false;
        parser->request.size = size;
        pthread_cond_signal( &parser->asked );
        while (parser->connected && !parser->request.done) pthread_cond_wait( &parser->answered, &parser->exchange );
        if (parser->request.done) result = parser->request.result;
        parser->request.size = 0;
        parser->request.data = NULL;
    }
    pthread_mutex_unlock( &parser->exchange );
    if (result > 0) parser->position += result;
    return result;
}

static int64_t seek_file( void *opaque, int64_t offset, int whence )
{
    struct parser *parser = opaque;

    switch (whence & ~AVSEEK_FORCE)
    {
    case AVSEEK_SIZE: return parser->file_size ? (int64_t)parser->file_size : AVERROR(ENOSYS);
    case SEEK_SET: break;
    case SEEK_CUR: offset += parser->position; break;
    case SEEK_END: offset += parser->file_size; break;
    default: return AVERROR(EINVAL);
    }
    if (offset < 0) return AVERROR(EINVAL);
    return parser->position = offset;
}

static NTSTATUS wg_parser_create( void *args )
{
    struct wg_parser_create_params *params = args;
    struct parser *parser;

    if (!(parser = calloc( 1, sizeof(*parser) ))) return E_OUTOFMEMORY;
    pthread_mutex_init( &parser->work, NULL );
    pthread_mutex_init( &parser->exchange, NULL );
    pthread_cond_init( &parser->asked, NULL );
    pthread_cond_init( &parser->answered, NULL );
    parser->stop = -1;
    params->parser = (ULONG_PTR)parser;
    return S_OK;
}

static NTSTATUS wg_parser_destroy( void *args )
{
    struct parser *parser = get_parser( *(wg_parser_t *)args );

    pthread_mutex_destroy( &parser->work );
    pthread_mutex_destroy( &parser->exchange );
    pthread_cond_destroy( &parser->asked );
    pthread_cond_destroy( &parser->answered );
    free( parser );
    return S_OK;
}

static NTSTATUS wg_parser_get_next_read_offset( void *args )
{
    struct wg_parser_get_next_read_offset_params *params = args;
    struct parser *parser = get_parser( params->parser );
    NTSTATUS result = VFW_E_WRONG_STATE;

    pthread_mutex_lock( &parser->exchange );
    while (parser->connected && !parser->request.size) pthread_cond_wait( &parser->asked, &parser->exchange );
    if (parser->connected)
    {
        params->offset = parser->request.offset;
        params->size = parser->request.size;
        result = S_OK;
    }
    pthread_mutex_unlock( &parser->exchange );
    return result;
}

static NTSTATUS wg_parser_push_data( void *args )
{
    const struct wg_parser_push_data_params *params = args;
    struct parser *parser = get_parser( params->parser );

    pthread_mutex_lock( &parser->exchange );
    if (parser->request.size && parser->request.data)
    {
        const UINT32 size = min( params->size, parser->request.size );

        if (!params->data) parser->request.result = AVERROR(EIO);
        else if (!size) parser->request.result = AVERROR_EOF;
        else
        {
            memcpy( parser->request.data, params->data, size );
            parser->request.result = size;
        }
        parser->request.size = 0;
        parser->request.done = true;
        pthread_cond_signal( &parser->answered );
    }
    pthread_mutex_unlock( &parser->exchange );
    return S_OK;
}

static void stream_forget( struct stream *stream )
{
    queue_clear( &stream->packets );
    free( stream->data );
    stream->data = NULL;
    stream->ready = stream->finished = false;
    stream->fresh = true;
    stream->next = AV_NOPTS_VALUE;
}

static void parser_close( struct parser *parser )
{
    UINT i;

    pthread_mutex_lock( &parser->exchange );
    parser->connected = false;
    pthread_cond_broadcast( &parser->asked );
    pthread_cond_broadcast( &parser->answered );
    pthread_mutex_unlock( &parser->exchange );

    pthread_mutex_lock( &parser->work );
    for (i = 0; i < parser->stream_count; i++)
    {
        struct stream *stream = &parser->streams[i];

        stream_forget( stream );
        avcodec_free_context( &stream->decoder );
        sws_freeContext( stream->scaler );
        swr_free( &stream->converter.swr );
    }
    free( parser->streams );
    parser->streams = NULL;
    parser->stream_count = 0;
    if (parser->file)
    {
        AVIOContext *io = parser->file->pb;

        avformat_close_input( &parser->file );
        if (io) av_freep( &io->buffer );
        avio_context_free( &io );
    }
    pthread_mutex_unlock( &parser->work );
}

static void describe( struct stream *stream )
{
    const AVCodecParameters *in = stream->source->codecpar;
    struct wg_format *format = &stream->current;

    if (in->codec_type == AVMEDIA_TYPE_VIDEO)
    {
        AVRational rate = stream->source->avg_frame_rate;

        if (rate.num <= 0 || rate.den <= 0) rate = stream->source->r_frame_rate;
        if (rate.num <= 0 || rate.den <= 0) rate = (AVRational){25, 1};
        format->major_type = WG_MAJOR_TYPE_VIDEO;
        format->u.video.format = WG_VIDEO_FORMAT_I420;
        format->u.video.width = in->width;
        format->u.video.height = in->height;
        format->u.video.fps_n = rate.num;
        format->u.video.fps_d = rate.den;
    }
    else
    {
        AVChannelLayout layout = {0};
        const UINT channels = min( in->ch_layout.nb_channels, 8 );

        /* Speakers without a name in Windows would confuse games. */
        if (in->ch_layout.order == AV_CHANNEL_ORDER_NATIVE && in->ch_layout.u.mask < 0x40000) av_channel_layout_copy( &layout, &in->ch_layout );
        else av_channel_layout_default( &layout, channels );
        format->major_type = WG_MAJOR_TYPE_AUDIO;
        format->u.audio.format = WG_AUDIO_FORMAT_S16LE;
        format->u.audio.channels = layout.nb_channels;
        format->u.audio.channel_mask = layout.order == AV_CHANNEL_ORDER_NATIVE ? layout.u.mask : 0;
        format->u.audio.rate = in->sample_rate;
        av_channel_layout_uninit( &layout );
    }
    stream->wanted = *format;
}

static bool parser_open( struct parser *parser )
{
    enum { BUFFER = 256 * 1024 };
    AVIOContext *io = NULL;
    uint8_t *buffer;
    unsigned int i;

    if (!(buffer = av_malloc( BUFFER ))) return false;
    if (!(io = avio_alloc_context( buffer, BUFFER, 0, parser, read_file, NULL, seek_file )))
    {
        av_free( buffer );
        return false;
    }
    if ((parser->file = avformat_alloc_context()))
    {
        parser->file->pb = io;
        /* It frees the context, but not the reader, when it fails. */
        if (avformat_open_input( &parser->file, NULL, NULL, NULL ) >= 0) goto opened;
    }
    av_freep( &io->buffer );
    avio_context_free( &io );
    return false;

opened:
    if (avformat_find_stream_info( parser->file, NULL ) < 0) return false;
    if (!(parser->streams = calloc( parser->file->nb_streams, sizeof(*parser->streams) ))) return false;
    for (i = 0; i < parser->file->nb_streams; i++)
    {
        struct stream *stream = &parser->streams[parser->stream_count];
        AVStream *source = parser->file->streams[i];
        const AVCodecParameters *in = source->codecpar;

        source->discard = AVDISCARD_ALL;
        if (source->disposition & AV_DISPOSITION_ATTACHED_PIC) continue;
        if (in->codec_type != AVMEDIA_TYPE_VIDEO && in->codec_type != AVMEDIA_TYPE_AUDIO) continue;
        if (in->codec_type == AVMEDIA_TYPE_VIDEO ? in->width <= 0 || in->height <= 0 : in->sample_rate <= 0 || in->ch_layout.nb_channels <= 0) continue;
        if (!(stream->decoder = open_decoder( in, source->time_base, false )))
        {
            WARN( "no decoder for %s", avcodec_get_name( in->codec_id ) );
            continue;
        }
        source->discard = AVDISCARD_DEFAULT;
        stream->parser = parser;
        stream->number = parser->stream_count++;
        stream->source = source;
        stream->enabled = stream->fresh = true;
        stream->next = AV_NOPTS_VALUE;
        describe( stream );
        if (source->duration > 0) stream->duration = av_rescale_q( source->duration, source->time_base, TICKS );
        else if (parser->file->duration > 0) stream->duration = parser->file->duration * 10;
    }
    return parser->stream_count > 0;
}

static NTSTATUS wg_parser_connect( void *args )
{
    const struct wg_parser_connect_params *params = args;
    struct parser *parser = get_parser( params->parser );
    bool ok;

    parser->file_size = params->file_size;
    parser->position = 0;
    parser->connected = true;
    pthread_mutex_lock( &parser->work );
    parser->at_end = parser->seek = false;
    parser->start = 0;
    parser->stop = -1;
    ok = parser_open( parser );
    pthread_mutex_unlock( &parser->work );
    if (ok) return S_OK;
    WARN( "cannot read a file of %llu bytes", (unsigned long long)params->file_size );
    parser_close( parser );
    return E_FAIL;
}

static NTSTATUS wg_parser_disconnect( void *args )
{
    parser_close( get_parser( *(wg_parser_t *)args ) );
    return S_OK;
}

static NTSTATUS wg_parser_get_stream_count( void *args )
{
    struct wg_parser_get_stream_count_params *params = args;

    params->count = get_parser( params->parser )->stream_count;
    return S_OK;
}

static NTSTATUS wg_parser_get_stream( void *args )
{
    struct wg_parser_get_stream_params *params = args;

    params->stream = (ULONG_PTR)&get_parser( params->parser )->streams[params->index];
    return S_OK;
}

static NTSTATUS wg_parser_stream_get_current_format( void *args )
{
    const struct wg_parser_stream_get_current_format_params *params = args;

    *params->format = get_stream( params->stream )->current;
    return S_OK;
}

static NTSTATUS wg_parser_stream_enable( void *args )
{
    const struct wg_parser_stream_enable_params *params = args;
    struct stream *stream = get_stream( params->stream );
    struct wg_format *wanted = &stream->wanted;

    pthread_mutex_lock( &stream->parser->work );
    *wanted = *params->format;
    if (wanted->major_type != stream->current.major_type) *wanted = stream->current;
    if (wanted->major_type == WG_MAJOR_TYPE_VIDEO)
    {
        if (pixel_format( wanted->u.video.format ) == AV_PIX_FMT_NONE) wanted->u.video.format = stream->current.u.video.format;
        if (!wanted->u.video.width) wanted->u.video.width = stream->current.u.video.width;
        if (!wanted->u.video.height) wanted->u.video.height = stream->current.u.video.height;
    }
    else
    {
        if (!wanted->u.audio.format) wanted->u.audio.format = stream->current.u.audio.format;
        if (!wanted->u.audio.rate) wanted->u.audio.rate = stream->current.u.audio.rate;
        if (!wanted->u.audio.channels)
        {
            wanted->u.audio.channels = stream->current.u.audio.channels;
            wanted->u.audio.channel_mask = stream->current.u.audio.channel_mask;
        }
        swr_free( &stream->converter.swr );
    }
    stream->enabled = true;
    stream->source->discard = AVDISCARD_DEFAULT;
    pthread_mutex_unlock( &stream->parser->work );
    return S_OK;
}

static NTSTATUS wg_parser_stream_disable( void *args )
{
    struct stream *stream = get_stream( *(wg_parser_stream_t *)args );

    pthread_mutex_lock( &stream->parser->work );
    stream->enabled = false;
    stream->source->discard = AVDISCARD_ALL;
    queue_clear( &stream->packets );
    pthread_mutex_unlock( &stream->parser->work );
    return S_OK;
}

static void parser_seek( struct parser *parser )
{
    INT64 to = parser->start / 10;
    UINT i;

    parser->seek = false;
    parser->at_end = false;
    /* Such files do not say where whole pictures are, so start before that. What comes too early is left out. */
    if (parser->file->iformat->flags & AVFMT_TS_DISCONT) to = max( to - AV_TIME_BASE, 0 );
    if (parser->file->start_time != AV_NOPTS_VALUE) to += parser->file->start_time;
    if (avformat_seek_file( parser->file, -1, INT64_MIN, to, to, 0 ) < 0 && av_seek_frame( parser->file, 0, 0, AVSEEK_FLAG_BYTE ) < 0)
        WARN( "cannot move to %lld", (long long)parser->start );
    for (i = 0; i < parser->stream_count; i++)
    {
        stream_forget( &parser->streams[i] );
        avcodec_flush_buffers( parser->streams[i].decoder );
        swr_free( &parser->streams[i].converter.swr );
    }
}

/* Puts the frame where the game picks it up. Returns false for one that is not wanted. */
static bool stream_frame( struct stream *stream, AVFrame *frame )
{
    struct parser *parser = stream->parser;
    const INT64 stamp = frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp : frame->pts;
    struct wg_parser_buffer *buffer = &stream->buffer;
    INT64 time = stream->next, duration, skip = 0;
    UINT size;

    memset( buffer, 0, sizeof(*buffer) );
    if (frame->nb_samples) duration = frame_duration( frame );
    else if (frame->duration > 0) duration = av_rescale_q( frame->duration, stream->source->time_base, TICKS );
    else duration = av_rescale( TICKS.den, stream->current.u.video.fps_d, stream->current.u.video.fps_n );
    if (stamp != AV_NOPTS_VALUE)
    {
        time = av_rescale_q( stamp, stream->source->time_base, TICKS );
        if (parser->file->start_time != AV_NOPTS_VALUE) time -= parser->file->start_time * 10;
    }
    if (time != AV_NOPTS_VALUE)
    {
        stream->next = time + duration;
        buffer->has_pts = true;
        if (parser->stop >= 0 && time >= parser->stop)
        {
            stream->finished = true;
            return false;
        }
        if (!parser->seek_loosely && time + duration <= parser->start) return false;
        if (time < 0) time = 0;
    }
    else time = 0;

    if (stream->wanted.major_type == WG_MAJOR_TYPE_VIDEO)
    {
        struct picture p = {.format = stream->wanted.u.video.format, .width = abs( stream->wanted.u.video.width ), .height = abs( stream->wanted.u.video.height )};
        uint8_t *planes[4];
        int strides[4];

        p.bottom_up = stream->wanted.u.video.height < 0;
        size = lay_out( &p, NULL, planes, strides );
        if (!(stream->data = malloc( size )) || !draw( &stream->scaler, frame, &p, stream->data ))
        {
            free( stream->data );
            stream->data = NULL;
            return false;
        }
        buffer->delta = !(frame->flags & AV_FRAME_FLAG_KEY);
    }
    else
    {
        const struct sound out = {stream->wanted.u.audio.format, stream->wanted.u.audio.rate, stream->wanted.u.audio.channels, stream->wanted.u.audio.channel_mask};
        const UINT unit = sample_size( out.format ) * out.channels;

        if (!(stream->data = convert_sound( &stream->converter, frame, &out, &size ))) return false;
        /* Sound starts exactly where the game wants it. */
        if (buffer->has_pts && !parser->seek_loosely && time < parser->start)
            skip = min( av_rescale( parser->start - time, out.rate, TICKS.den ) * unit, (INT64)size );
        if (skip)
        {
            memmove( stream->data, stream->data + skip, size - skip );
            size -= skip;
            time = parser->start;
        }
        if (!size)
        {
            free( stream->data );
            stream->data = NULL;
            return false;
        }
        duration = av_rescale( size / unit, TICKS.den, out.rate );
    }

    buffer->pts = time;
    buffer->duration = duration;
    buffer->has_duration = duration > 0;
    buffer->size = size;
    buffer->stream = stream->number;
    buffer->discontinuity = stream->fresh;
    stream->fresh = false;
    stream->ready = true;
    return true;
}

/* Reads and decodes until this stream has something for the game, or ends. */
static void stream_fill( struct stream *stream )
{
    struct parser *parser = stream->parser;
    AVFrame *frame = av_frame_alloc();
    AVPacket *packet;
    struct item *item;
    UINT i;
    int result;

    if (!frame) return;
    if (parser->seek) parser_seek( parser );
    while (stream->enabled && !stream->ready && !stream->finished)
    {
        if ((result = avcodec_receive_frame( stream->decoder, frame )) >= 0)
        {
            stream_frame( stream, frame );
            av_frame_unref( frame );
            continue;
        }
        if (result == AVERROR_EOF)
        {
            stream->finished = true;
            break;
        }
        if ((item = queue_take( &stream->packets )))
        {
            avcodec_send_packet( stream->decoder, item->packet );
            item_free( item );
            continue;
        }
        if (parser->at_end)
        {
            if (avcodec_send_packet( stream->decoder, NULL ) < 0) stream->finished = true;
            continue;
        }

        if (!(packet = av_packet_alloc())) break;
        if (av_read_frame( parser->file, packet ) < 0)
        {
            parser->at_end = true;
            av_packet_free( &packet );
            continue;
        }
        for (i = 0; i < parser->stream_count; i++) if (parser->streams[i].source->index == packet->stream_index) break;
        if (i < parser->stream_count && parser->streams[i].enabled && !parser->streams[i].finished && (item = calloc( 1, sizeof(*item) )))
        {
            item->packet = packet;
            queue_add( &parser->streams[i].packets, item );
        }
        else av_packet_free( &packet );
    }
    av_frame_free( &frame );
}

static NTSTATUS wg_parser_stream_get_buffer( void *args )
{
    const struct wg_parser_stream_get_buffer_params *params = args;
    struct parser *parser = get_parser( params->parser );
    struct stream *stream = get_stream( params->stream ), *first = NULL;
    NTSTATUS result = S_FALSE;
    UINT i;

    pthread_mutex_lock( &parser->work );
    if (stream)
    {
        stream_fill( stream );
        if (stream->ready) first = stream;
    }
    else
    {
        /* The earliest of all, so that picture and sound stay together. */
        for (i = 0; i < parser->stream_count; i++)
        {
            stream = &parser->streams[i];
            stream_fill( stream );
            if (stream->ready && (!first || stream->buffer.pts < first->buffer.pts)) first = stream;
        }
    }
    if (first)
    {
        *params->buffer = first->buffer;
        result = S_OK;
    }
    pthread_mutex_unlock( &parser->work );
    return result;
}

static NTSTATUS wg_parser_stream_copy_buffer( void *args )
{
    const struct wg_parser_stream_copy_buffer_params *params = args;
    struct stream *stream = get_stream( params->stream );
    NTSTATUS result = VFW_E_WRONG_STATE;

    pthread_mutex_lock( &stream->parser->work );
    if (stream->ready && params->offset <= stream->buffer.size && params->size <= stream->buffer.size - params->offset)
    {
        memcpy( params->data, stream->data + params->offset, params->size );
        result = S_OK;
    }
    pthread_mutex_unlock( &stream->parser->work );
    return result;
}

static NTSTATUS wg_parser_stream_release_buffer( void *args )
{
    struct stream *stream = get_stream( *(wg_parser_stream_t *)args );

    pthread_mutex_lock( &stream->parser->work );
    free( stream->data );
    stream->data = NULL;
    stream->ready = false;
    pthread_mutex_unlock( &stream->parser->work );
    return S_OK;
}

static NTSTATUS wg_parser_stream_get_duration( void *args )
{
    struct wg_parser_stream_get_duration_params *params = args;

    params->duration = get_stream( params->stream )->duration;
    return S_OK;
}

static NTSTATUS wg_parser_stream_get_tag( void *args )
{
    struct wg_parser_stream_get_tag_params *params = args;
    const struct stream *stream = get_stream( params->stream );
    const AVDictionaryEntry *entry;
    UINT32 size;

    if (params->tag >= WG_PARSER_TAG_COUNT) return STATUS_INVALID_PARAMETER;
    entry = av_dict_get( stream->source->metadata, params->tag == WG_PARSER_TAG_LANGUAGE ? "language" : "title", NULL, 0 );
    if (!entry) return STATUS_NOT_FOUND;
    size = strlen( entry->value ) + 1;
    if (size > *params->size)
    {
        *params->size = size;
        return STATUS_BUFFER_TOO_SMALL;
    }
    memcpy( params->buffer, entry->value, size );
    return STATUS_SUCCESS;
}

/* Only noted here: the thread that reads the file for us may be asleep until the game wants data. */
static NTSTATUS wg_parser_stream_seek( void *args )
{
    const struct wg_parser_stream_seek_params *params = args;
    struct parser *parser = get_stream( params->stream )->parser;

    pthread_mutex_lock( &parser->work );
    if ((params->start_flags & AM_SEEKING_PositioningBitsMask) != AM_SEEKING_NoPositioning)
    {
        parser->start = params->start_pos;
        parser->seek = true;
        parser->seek_loosely = !!(params->start_flags & AM_SEEKING_SeekToKeyFrame);
    }
    if ((params->stop_flags & AM_SEEKING_PositioningBitsMask) != AM_SEEKING_NoPositioning)
        parser->stop = params->stop_pos == get_stream( params->stream )->duration ? -1 : (INT64)params->stop_pos;
    pthread_mutex_unlock( &parser->work );
    return S_OK;
}

/* ---- The table of calls ---- */

static NTSTATUS wg_init_gstreamer( void *args )
{
    av_log_set_level( AV_LOG_FATAL );
    return STATUS_SUCCESS;
}

/* Hints for a player that drops pictures. */
static NTSTATUS nothing_to_do( void *args )
{
    return STATUS_SUCCESS;
}

/* Games record videos too rarely to carry encoders along. */
static NTSTATUS not_here( void *args )
{
    return STATUS_NOT_IMPLEMENTED;
}

#define CALLS(X, same) \
    [unix_wg_init_gstreamer] = same(wg_init_gstreamer), \
    [unix_wg_parser_create] = same(wg_parser_create), \
    [unix_wg_parser_destroy] = same(wg_parser_destroy), \
    [unix_wg_parser_connect] = X(wg_parser_connect), \
    [unix_wg_parser_disconnect] = same(wg_parser_disconnect), \
    [unix_wg_parser_get_next_read_offset] = same(wg_parser_get_next_read_offset), \
    [unix_wg_parser_push_data] = X(wg_parser_push_data), \
    [unix_wg_parser_get_stream_count] = same(wg_parser_get_stream_count), \
    [unix_wg_parser_get_stream] = same(wg_parser_get_stream), \
    [unix_wg_parser_stream_get_current_format] = X(wg_parser_stream_get_current_format), \
    [unix_wg_parser_stream_get_codec_format] = X(wg_parser_stream_get_current_format), \
    [unix_wg_parser_stream_enable] = X(wg_parser_stream_enable), \
    [unix_wg_parser_stream_disable] = same(wg_parser_stream_disable), \
    [unix_wg_parser_stream_get_buffer] = X(wg_parser_stream_get_buffer), \
    [unix_wg_parser_stream_copy_buffer] = X(wg_parser_stream_copy_buffer), \
    [unix_wg_parser_stream_release_buffer] = same(wg_parser_stream_release_buffer), \
    [unix_wg_parser_stream_notify_qos] = nothing_to_do, \
    [unix_wg_parser_stream_get_duration] = same(wg_parser_stream_get_duration), \
    [unix_wg_parser_stream_get_tag] = X(wg_parser_stream_get_tag), \
    [unix_wg_parser_stream_seek] = same(wg_parser_stream_seek), \
    [unix_wg_transform_create] = X(wg_transform_create), \
    [unix_wg_transform_destroy] = same(wg_transform_destroy), \
    [unix_wg_transform_get_output_type] = X(wg_transform_get_output_type), \
    [unix_wg_transform_set_output_type] = X(wg_transform_set_output_type), \
    [unix_wg_transform_push_data] = X(wg_transform_push_data), \
    [unix_wg_transform_read_data] = X(wg_transform_read_data), \
    [unix_wg_transform_get_status] = same(wg_transform_get_status), \
    [unix_wg_transform_drain] = same(wg_transform_drain), \
    [unix_wg_transform_flush] = same(wg_transform_flush), \
    [unix_wg_transform_notify_qos] = nothing_to_do, \
    [unix_wg_muxer_create] = not_here, \
    [unix_wg_muxer_destroy] = not_here, \
    [unix_wg_muxer_add_stream] = not_here, \
    [unix_wg_muxer_start] = not_here, \
    [unix_wg_muxer_push_sample] = not_here, \
    [unix_wg_muxer_read_data] = not_here, \
    [unix_wg_muxer_finalize] = not_here, \
    [unix_wg_convert] = same(wg_convert)

#define DIRECT(name) name

const unixlib_entry_t __wine_unix_call_funcs[] = { CALLS(DIRECT, DIRECT) };

/* The same for 32-bit games, whose pointers are shorter. */

typedef ULONG PTR32;

struct wg_media_type32
{
    GUID major;
    UINT32 format_size;
    PTR32 format;
};

static struct wg_media_type wide_type( const struct wg_media_type32 *type )
{
    return (struct wg_media_type){.major = type->major, .format_size = type->format_size, .u.format = ULongToPtr( type->format )};
}

static NTSTATUS wow64_wg_parser_connect( void *args )
{
    struct { wg_parser_t parser; PTR32 uri; UINT64 file_size; } *params32 = args;
    struct wg_parser_connect_params params = {params32->parser, ULongToPtr( params32->uri ), params32->file_size};
    return wg_parser_connect( &params );
}

static NTSTATUS wow64_wg_parser_push_data( void *args )
{
    struct { wg_parser_t parser; PTR32 data; UINT32 size; } *params32 = args;
    struct wg_parser_push_data_params params = {params32->parser, ULongToPtr( params32->data ), params32->size};
    return wg_parser_push_data( &params );
}

static NTSTATUS wow64_wg_parser_stream_get_current_format( void *args )
{
    struct { wg_parser_stream_t stream; PTR32 format; } *params32 = args;
    struct wg_parser_stream_get_current_format_params params = {params32->stream, ULongToPtr( params32->format )};
    return wg_parser_stream_get_current_format( &params );
}

static NTSTATUS wow64_wg_parser_stream_enable( void *args )
{
    struct { wg_parser_stream_t stream; PTR32 format; } *params32 = args;
    struct wg_parser_stream_enable_params params = {params32->stream, ULongToPtr( params32->format )};
    return wg_parser_stream_enable( &params );
}

static NTSTATUS wow64_wg_parser_stream_get_buffer( void *args )
{
    struct { wg_parser_t parser; wg_parser_stream_t stream; PTR32 buffer; } *params32 = args;
    struct wg_parser_stream_get_buffer_params params = {params32->parser, params32->stream, ULongToPtr( params32->buffer )};
    return wg_parser_stream_get_buffer( &params );
}

static NTSTATUS wow64_wg_parser_stream_copy_buffer( void *args )
{
    struct { wg_parser_stream_t stream; PTR32 data; UINT32 offset; UINT32 size; } *params32 = args;
    struct wg_parser_stream_copy_buffer_params params = {params32->stream, ULongToPtr( params32->data ), params32->offset, params32->size};
    return wg_parser_stream_copy_buffer( &params );
}

static NTSTATUS wow64_wg_parser_stream_get_tag( void *args )
{
    struct { wg_parser_stream_t stream; wg_parser_tag tag; PTR32 buffer; PTR32 size; } *params32 = args;
    struct wg_parser_stream_get_tag_params params = {params32->stream, params32->tag, ULongToPtr( params32->buffer ), ULongToPtr( params32->size )};
    return wg_parser_stream_get_tag( &params );
}

static NTSTATUS wow64_wg_transform_create( void *args )
{
    struct { wg_transform_t transform; struct wg_media_type32 input_type, output_type; struct wg_transform_attrs attrs; } *params32 = args;
    struct wg_transform_create_params params = {0, wide_type( &params32->input_type ), wide_type( &params32->output_type ), params32->attrs};
    const NTSTATUS status = wg_transform_create( &params );

    params32->transform = params.transform;
    return status;
}

static NTSTATUS wow64_wg_transform_get_output_type( void *args )
{
    struct { wg_transform_t transform; struct wg_media_type32 media_type; } *params32 = args;
    struct wg_transform_get_output_type_params params = {params32->transform, wide_type( &params32->media_type )};
    const NTSTATUS status = wg_transform_get_output_type( &params );

    params32->media_type.major = params.media_type.major;
    params32->media_type.format_size = params.media_type.format_size;
    return status;
}

static NTSTATUS wow64_wg_transform_set_output_type( void *args )
{
    struct { wg_transform_t transform; struct wg_media_type32 media_type; } *params32 = args;
    struct wg_transform_set_output_type_params params = {params32->transform, wide_type( &params32->media_type )};
    return wg_transform_set_output_type( &params );
}

static NTSTATUS wow64_wg_transform_push_data( void *args )
{
    struct { wg_transform_t transform; PTR32 sample; HRESULT result; } *params32 = args;
    struct wg_transform_push_data_params params = {params32->transform, ULongToPtr( params32->sample ), S_OK};
    const NTSTATUS status = wg_transform_push_data( &params );

    params32->result = params.result;
    return status;
}

static NTSTATUS wow64_wg_transform_read_data( void *args )
{
    struct { wg_transform_t transform; PTR32 sample; HRESULT result; } *params32 = args;
    struct wg_transform_read_data_params params = {params32->transform, ULongToPtr( params32->sample ), S_OK};
    const NTSTATUS status = wg_transform_read_data( &params );

    params32->result = params.result;
    return status;
}

#define NARROW(name) wow64_ ## name

const unixlib_entry_t __wine_unix_call_wow64_funcs[] = { CALLS(NARROW, DIRECT) };

C_ASSERT( ARRAYSIZE(__wine_unix_call_funcs) == unix_wg_funcs_count );
C_ASSERT( ARRAYSIZE(__wine_unix_call_wow64_funcs) == unix_wg_funcs_count );
