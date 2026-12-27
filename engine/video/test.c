/*
 * Checks video.c without Windows: plays the part of winegstreamer.dll for the small films that the app's own
 * check uses. Each is red for one second and blue for another, with a tone.
 *
 * test LIBRARY FILM...      Runs on a phone or an emulator, linked with the libraries of video.py.
 */

#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "initguid.h"
#include "mfapi.h"
#include "mferror.h"
#include "unixlib.h"

static const unixlib_entry_t *calls;
static int failures;

#define CALL(name, params) calls[unix_wg_ ## name]( params )

static void check( bool ok, const char *what )
{
    if (!ok) failures++;
    printf( "  %s: %s\n", what, ok ? "ok" : "FAILED" );
}

static double now(void)
{
    struct timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

/* ---- Whole files ---- */

struct reader
{
    wg_parser_t parser;
    FILE *file;
    volatile bool done;
};

static void *read_thread( void *arg )
{
    struct reader *reader = arg;
    uint8_t *data = NULL;

    while (!reader->done)
    {
        struct wg_parser_get_next_read_offset_params next = {.parser = reader->parser};
        struct wg_parser_push_data_params push = {.parser = reader->parser};

        if (CALL( parser_get_next_read_offset, &next )) continue;
        data = realloc( data, next.size );
        fseek( reader->file, next.offset, SEEK_SET );
        push.data = data;
        push.size = fread( data, 1, next.size, reader->file );
        CALL( parser_push_data, &push );
    }
    free( data );
    return NULL;
}

static bool near_color( const uint8_t *p, int b, int g, int r )
{
    return abs( p[0] - b ) < 40 && abs( p[1] - g ) < 40 && abs( p[2] - r ) < 40;
}

static uint8_t *take( wg_parser_stream_t stream, const struct wg_parser_buffer *buffer )
{
    uint8_t *data = malloc( buffer->size );
    struct wg_parser_stream_copy_buffer_params copy = {.stream = stream, .data = data, .size = buffer->size};

    if (CALL( parser_stream_copy_buffer, &copy )) memset( data, 0x55, buffer->size );
    CALL( parser_stream_release_buffer, &stream );
    return data;
}

static void whole_file( const char *path, bool bottom_up )
{
    struct wg_parser_create_params create = {0};
    struct wg_parser_connect_params connect = {0};
    struct wg_parser_get_stream_count_params count = {0};
    struct wg_format formats[8];
    wg_parser_stream_t streams[8], video = 0, sound = 0;
    struct reader reader = {0};
    struct wg_parser_buffer buffer;
    struct wg_parser_stream_get_buffer_params get = {.buffer = &buffer};
    UINT64 last_picture = 0, last_sound = 0, sound_bytes = 0;
    UINT pictures = 0, red = 0, blue = 0, width = 0, height = 0, i, loud = 0, second = 1;
    bool order = true;
    double start = now();
    pthread_t thread;

    printf( "%s, %s\n", path, bottom_up ? "BGR from the bottom up" : "NV12" );
    CALL( parser_create, &create );
    reader.parser = get.parser = count.parser = connect.parser = create.parser;
    if (!(reader.file = fopen( path, "rb" ))) return check( false, "open" );
    fseek( reader.file, 0, SEEK_END );
    connect.file_size = ftell( reader.file );
    pthread_create( &thread, NULL, read_thread, &reader );
    check( !CALL( parser_connect, &connect ), "connect" );
    CALL( parser_get_stream_count, &count );
    check( count.count == 2, "two streams" );
    for (i = 0; i < count.count; i++)
    {
        struct wg_parser_get_stream_params stream = {.parser = create.parser, .index = i};
        struct wg_parser_stream_get_current_format_params format = {.format = &formats[i]};
        struct wg_parser_stream_get_duration_params duration = {0};

        CALL( parser_get_stream, &stream );
        streams[i] = format.stream = duration.stream = stream.stream;
        CALL( parser_stream_get_current_format, &format );
        CALL( parser_stream_get_duration, &duration );
        if (formats[i].major_type == WG_MAJOR_TYPE_VIDEO)
        {
            video = streams[i];
            width = formats[i].u.video.width;
            height = formats[i].u.video.height;
            printf( "  picture %ux%d, %u/%u per second, %.2f s\n", width, height, formats[i].u.video.fps_n, formats[i].u.video.fps_d, duration.duration / 1e7 );
            formats[i].u.video.format = bottom_up ? WG_VIDEO_FORMAT_BGR : WG_VIDEO_FORMAT_NV12;
            if (bottom_up) formats[i].u.video.height = -height;
        }
        else
        {
            sound = streams[i];
            second = formats[i].u.audio.rate * formats[i].u.audio.channels * 2;
            printf( "  sound %u Hz, %u channels, mask %x, format %u, %.2f s\n", formats[i].u.audio.rate, formats[i].u.audio.channels,
                    formats[i].u.audio.channel_mask, formats[i].u.audio.format, duration.duration / 1e7 );
        }
        CALL( parser_stream_enable, &format );
    }
    check( video && sound, "picture and sound" );

    while (!CALL( parser_stream_get_buffer, &get ))
    {
        const wg_parser_stream_t stream = streams[buffer.stream];
        uint8_t *data;

        if (stream == video)
        {
            const UINT line = (width * 3 + 3) & ~3;
            data = take( stream, &buffer );
            if (bottom_up)
            {
                const uint8_t *middle = data + height / 2 * line + width / 2 * 3;
                if (near_color( middle, 0, 0, 255 )) red++;
                if (near_color( middle, 255, 0, 0 )) blue++;
                if (!pictures) check( buffer.size == line * height, "size of a picture" );
            }
            else
            {
                const UINT stride = (width + 3) & ~3;
                const uint8_t y = data[height / 2 * stride + width / 2], *uv = data + stride * ((height + 1) & ~1) + height / 4 * stride + (width / 2 & ~1);
                if (abs( y - 81 ) < 25 && uv[1] > 200) red++;
                if (abs( y - 41 ) < 25 && uv[0] > 200) blue++;
                if (!pictures) check( buffer.size == stride * height * 3 / 2, "size of a picture" );
            }
            if (pictures && buffer.pts <= last_picture) order = false;
            last_picture = buffer.pts;
            pictures++;
        }
        else
        {
            data = take( stream, &buffer );
            for (i = 0; i + 1 < buffer.size; i += 2) if (abs( *(int16_t *)(data + i) ) > 500) loud++;
            if (sound_bytes && buffer.pts < last_sound) order = false;
            last_sound = buffer.pts;
            sound_bytes += buffer.size;
        }
        free( data );
    }
    printf( "  %u pictures, %u red, %u blue, last at %.2f s; %.2f s of sound; %.0f ms\n", pictures, red, blue, last_picture / 1e7,
            (double)sound_bytes / second, now() - start );
    /* Some kinds leave out pictures in which nothing changes. */
    check( red > 2 && blue > 2 && red + blue + 3 >= pictures, "colors" );
    check( order, "times in order" );
    check( loud > 1000, "sound is heard" );

    if (video)
    {
        struct wg_parser_stream_seek_params seek = {.stream = video, .rate = 1.0, .start_pos = 15000000,
                                                    .start_flags = AM_SEEKING_AbsolutePositioning, .stop_flags = AM_SEEKING_NoPositioning};
        CALL( parser_stream_seek, &seek );
        get.stream = video;
        buffer.pts = 0;
        check( !CALL( parser_stream_get_buffer, &get ) && buffer.pts >= 14000000 && buffer.pts <= 15400000, "move to 1.5 s" );
        printf( "  moved to %.2f s\n", buffer.pts / 1e7 );
        CALL( parser_stream_release_buffer, &video );
        seek.start_pos = 0;
        CALL( parser_stream_seek, &seek );
        check( !CALL( parser_stream_get_buffer, &get ) && buffer.pts < 1000000, "back to the start" );
    }

    CALL( parser_disconnect, &create.parser );
    reader.done = true;
    pthread_join( thread, NULL );
    CALL( parser_destroy, &create.parser );
    fclose( reader.file );
}

/* Something that is not a film must be refused, and quickly. */
static void refused( const char *path )
{
    struct wg_parser_create_params create = {0};
    struct wg_parser_connect_params connect = {0};
    struct reader reader = {0};
    pthread_t thread;

    printf( "%s\n", path );
    CALL( parser_create, &create );
    connect.parser = reader.parser = create.parser;
    reader.file = fopen( path, "rb" );
    fseek( reader.file, 0, SEEK_END );
    connect.file_size = ftell( reader.file );
    pthread_create( &thread, NULL, read_thread, &reader );
    check( CALL( parser_connect, &connect ) != 0, "refused" );
    reader.done = true;
    pthread_join( thread, NULL );
    CALL( parser_destroy, &create.parser );
    fclose( reader.file );
}

/* ---- Decoders ---- */

struct feed
{
    AVFormatContext *file;
    AVBSFContext *filter;
    int stream;
};

static bool next_packet( struct feed *feed, AVPacket *packet )
{
    for (;;)
    {
        if (feed->filter && av_bsf_receive_packet( feed->filter, packet ) >= 0) return true;
        if (av_read_frame( feed->file, packet ) < 0) return false;
        if (packet->stream_index != feed->stream)
        {
            av_packet_unref( packet );
            continue;
        }
        if (!feed->filter) return true;
        av_bsf_send_packet( feed->filter, packet );
    }
}

static void decoder( const char *path, enum AVMediaType kind )
{
    struct { MFVIDEOFORMAT format; uint8_t extra[4096]; } video_in = {{0}};
    struct { WAVEFORMATEX format; uint8_t extra[4096]; } audio_in = {{0}};
    MFVIDEOFORMAT video_out = {.dwSize = sizeof(video_out)};
    WAVEFORMATEX audio_out = {0};
    struct wg_transform_create_params create = {0};
    struct wg_transform_push_data_params push = {0};
    struct wg_transform_read_data_params read = {0};
    struct wg_sample in = {0}, out = {0};
    struct feed feed = {0};
    const UINT capacity = 4 << 20;
    uint8_t *data = malloc( capacity );
    AVPacket *packet = av_packet_alloc();
    UINT width = 0, height = 0, pictures = 0, red = 0, blue = 0, changes = 0, loud = 0, i;
    UINT64 bytes = 0;
    INT64 last = INT64_MIN;
    bool order = true, more = true, waiting = false;
    AVCodecParameters *p;
    double start;

    avformat_open_input( &feed.file, path, NULL, NULL );
    avformat_find_stream_info( feed.file, NULL );
    feed.stream = av_find_best_stream( feed.file, kind, -1, -1, NULL, 0 );
    p = feed.file->streams[feed.stream]->codecpar;
    printf( "%s, %s\n", path, avcodec_get_name( p->codec_id ) );

    if (kind == AVMEDIA_TYPE_VIDEO)
    {
        video_in.format.dwSize = sizeof(video_in.format);
        video_in.format.guidFormat = MFVideoFormat_Base;
        video_in.format.videoInfo.dwWidth = p->width;
        video_in.format.videoInfo.dwHeight = p->height;
        create.input_type.major = MFMediaType_Video;
        create.input_type.u.video = &video_in.format;
        create.input_type.format_size = sizeof(video_in.format);
        if (p->codec_id == AV_CODEC_ID_H264 || p->codec_id == AV_CODEC_ID_HEVC)
        {
            const bool newer = p->codec_id == AV_CODEC_ID_HEVC;

            /* Games give the start of the stream between the pictures. */
            video_in.format.guidFormat.Data1 = newer ? MAKEFOURCC('H','E','V','C') : MAKEFOURCC('H','2','6','4');
            av_bsf_alloc( av_bsf_get_by_name( newer ? "hevc_mp4toannexb" : "h264_mp4toannexb" ), &feed.filter );
            avcodec_parameters_copy( feed.filter->par_in, p );
            feed.filter->time_base_in = feed.file->streams[feed.stream]->time_base;
            av_bsf_init( feed.filter );
        }
        else
        {
            video_in.format.guidFormat.Data1 = p->codec_tag;
            memcpy( video_in.extra, p->extradata, p->extradata_size );
            create.input_type.format_size += p->extradata_size;
        }
        video_out.guidFormat = MFVideoFormat_NV12;
        create.output_type.major = MFMediaType_Video;
        create.output_type.u.video = &video_out;
        create.output_type.format_size = sizeof(video_out);
        create.attrs.output_plane_align = 15;
        create.attrs.allow_format_change = TRUE;
        create.attrs.input_queue_length = 15;
    }
    else
    {
        create.input_type.major = MFMediaType_Audio;
        create.input_type.u.audio = &audio_in.format;
        audio_in.format.nChannels = p->ch_layout.nb_channels;
        audio_in.format.nSamplesPerSec = p->sample_rate;
        audio_in.format.nBlockAlign = p->block_align;
        audio_in.format.nAvgBytesPerSec = p->bit_rate / 8;
        audio_in.format.wBitsPerSample = 16;
        if (p->codec_id == AV_CODEC_ID_AAC)
        {
            audio_in.format.wFormatTag = WAVE_FORMAT_MPEG_HEAAC;
            memcpy( audio_in.extra + 12, p->extradata, p->extradata_size );
            audio_in.format.cbSize = 12 + p->extradata_size;
        }
        else
        {
            audio_in.format.wFormatTag = p->codec_tag;
            memcpy( audio_in.extra, p->extradata, p->extradata_size );
            audio_in.format.cbSize = p->extradata_size;
        }
        create.input_type.format_size = sizeof(WAVEFORMATEX) + audio_in.format.cbSize;
        audio_out = (WAVEFORMATEX){WAVE_FORMAT_IEEE_FLOAT, 2, p->sample_rate, p->sample_rate * 8, 8, 32};
        create.output_type.major = MFMediaType_Audio;
        create.output_type.u.audio = &audio_out;
        create.output_type.format_size = sizeof(audio_out);
    }

    if (CALL( transform_create, &create )) return check( false, "create" );
    check( true, "create" );
    push.transform = read.transform = create.transform;
    push.sample = &in;
    read.sample = &out;
    start = now();
    for (;;)
    {
        while (more && !waiting)
        {
            if (!next_packet( &feed, packet ))
            {
                CALL( transform_drain, &create.transform );
                more = false;
                break;
            }
            in = (struct wg_sample){.data = (ULONG_PTR)packet->data, .size = packet->size, .max_size = packet->size, .flags = WG_SAMPLE_FLAG_HAS_PTS};
            in.pts = av_rescale_q( packet->pts, feed.file->streams[feed.stream]->time_base, (AVRational){1, 10000000} );
            CALL( transform_push_data, &push );
            if (push.result == MF_E_NOTACCEPTING) waiting = true; /* the same packet goes in again below */
            else av_packet_unref( packet );
        }

        out = (struct wg_sample){.data = (ULONG_PTR)data, .max_size = capacity};
        if (CALL( transform_read_data, &read ))
        {
            check( false, "read" );
            break;
        }
        if (waiting && CALL( transform_push_data, &push ) == 0 && push.result == S_OK)
        {
            av_packet_unref( packet );
            waiting = false;
        }
        if (read.result == MF_E_TRANSFORM_NEED_MORE_INPUT)
        {
            if (!more) break;
            continue;
        }
        if (read.result == MF_E_TRANSFORM_STREAM_CHANGE)
        {
            struct wg_transform_get_output_type_params type = {.transform = create.transform};
            changes++;
            check( CALL( transform_get_output_type, &type ) == STATUS_BUFFER_TOO_SMALL && type.media_type.format_size == sizeof(video_out), "asks for room" );
            type.media_type.u.video = &video_out;
            check( !CALL( transform_get_output_type, &type ), "new format" );
            width = video_out.videoInfo.dwWidth;
            height = video_out.videoInfo.dwHeight;
            printf( "  now %ux%u, shown %ux%u\n", width, height, (UINT)video_out.videoInfo.MinimumDisplayAperture.Area.cx, (UINT)video_out.videoInfo.MinimumDisplayAperture.Area.cy );
            continue;
        }
        if (out.pts < last) order = false;
        last = out.pts;
        pictures++;
        bytes += out.size;
        if (kind == AVMEDIA_TYPE_VIDEO)
        {
            const uint8_t y = data[height / 2 * width + width / 2], *uv = data + width * height + height / 4 * width + (width / 2 & ~1);
            if (abs( y - 81 ) < 25 && uv[1] > 200) red++;
            if (abs( y - 41 ) < 25 && uv[0] > 200) blue++;
            if (out.size != width * height * 3 / 2) order = false;
        }
        else for (i = 0; i + 3 < out.size; i += 4) if (*(float *)(data + i) > 0.02f) loud++;
    }
    if (kind == AVMEDIA_TYPE_VIDEO)
    {
        printf( "  %u pictures, %u red, %u blue, last at %.2f s, %.0f ms\n", pictures, red, blue, last / 1e7, now() - start );
        check( changes == 1, "size found once" );
        check( red > 15 && blue > 15 && red + blue + 3 >= pictures, "colors" );
    }
    else
    {
        printf( "  %u pieces, %.2f s, last at %.2f s, %.0f ms\n", pictures, bytes / 8.0 / p->sample_rate, last / 1e7, now() - start );
        check( bytes / 8.0 / p->sample_rate > 1.8 && bytes / 8.0 / p->sample_rate < 2.3, "length" );
        check( loud > 1000, "sound is heard" );
    }
    check( order, "times and sizes" );
    CALL( transform_destroy, &create.transform );
    av_bsf_free( &feed.filter );
    avformat_close_input( &feed.file );
    av_packet_free( &packet );
    free( data );
}

int main( int count, char **names )
{
    struct wg_init_gstreamer_params init = {0};
    void *library = dlopen( names[1], RTLD_NOW );
    int i;

    setvbuf( stdout, NULL, _IOLBF, 0 );
    if (!library || !(calls = dlsym( library, "__wine_unix_call_funcs" )))
    {
        printf( "%s\nresult=failed\n", dlerror() );
        return 1;
    }
    CALL( init_gstreamer, &init );
    refused( names[0] );
    for (i = 2; i < count; i++)
    {
        whole_file( names[i], false );
        whole_file( names[i], true );
        /* The kinds that games also decode piece by piece. */
        if (!strstr( names[i], ".mp4" ) && !strstr( names[i], ".wmv" )) continue;
        decoder( names[i], AVMEDIA_TYPE_VIDEO );
        decoder( names[i], AVMEDIA_TYPE_AUDIO );
    }
    printf( "result=%s\n", failures ? "failed" : "ok" );
    return failures != 0;
}
