/* Writes this library into the registry. Wine's own build keeps the same entries in resources, which need Wine's tools. */

#include <stdarg.h>

#include "windef.h"
#include "winbase.h"
#include "winreg.h"

static const struct { const WCHAR *id, *name; } classes[] =
{
    {L"{272bfbfb-50d0-4078-b600-1e959c301337}", L"wg_avi_splitter"},
    {L"{c9f285f8-4380-4121-971f-49a95316c27b}", L"wg_mpeg_audio_decoder"},
    {L"{5ed2e5f6-bf3e-4180-83a4-4847cc5b4ea3}", L"wg_mpeg_video_decoder"},
    {L"{84cd8e3e-b221-434a-8882-9d6c8df490e1}", L"wg_mp3_decoder"},
    {L"{a8edbf98-2442-42c5-85a1-ab05a580df53}", L"wg_mpeg1_splitter"},
    {L"{3f839ec7-5ea6-49e1-80c2-1ea300f8b0e0}", L"wg_wave_parser"},
    {L"{f9d8d64e-a144-47dc-8ee0-f53498372c29}", L"decodebin_parser"},
    {L"{317df618-5e5a-468a-9f15-d827a9a08162}", L"GStreamerByteStreamHandler"},
    {L"{5b4d4e54-0620-4cf9-94ae-7823965c28b6}", L"wg_wma_decoder"},
    {L"{62ee5ddb-4f52-48e2-8928-787b0253a0bc}", L"wg_wmv_decoder"},
    {L"{e7889a8a-2083-4844-8370-5ee349b14503}", L"wg_aac_decoder"},
    {L"{1f1e273d-12c0-4b3a-8e9b-1933c2498aea}", L"wg_h264_decoder"},
    {L"{6c34de69-4670-46cd-8cb4-1f2fa1dffb65}", L"wg_h264_encoder"},
    {L"{1f302877-aaab-40a3-b9e0-9f48daf35bc8}", L"wg_mp3_sink_factory"},
    {L"{5d5407d9-c6ca-4770-a7cc-27c0cb8a7627}", L"wg_mpeg4_sink_factory"},
    /* These take the place of Wine's msvproc and colorcnv, see pictures/pictures.h. */
    {L"{88753b26-5b24-49bd-b2e7-0c445c78c982}", L"Video Processor"},
    {L"{98230571-0087-4204-b020-3282538e57d3}", L"Color Converter"},
};

/* DirectShow opens files of an unknown kind with the filter of this type, which stands for "whatever FFmpeg can read". */
static const WCHAR any_file[] = L"Software\\Classes\\Media Type\\{e436eb83-524f-11ce-9f53-0020af0ba770}\\{ffffffff-128f-4dd1-ad22-becfa66ce7aa}";

static LONG write( const WCHAR *path, const WCHAR *name, const WCHAR *value )
{
    HKEY key;
    LONG error = RegCreateKeyExW( HKEY_LOCAL_MACHINE, path, 0, NULL, 0, KEY_WRITE, NULL, &key, NULL );

    if (error) return error;
    error = RegSetValueExW( key, name, 0, REG_SZ, (const BYTE *)value, (lstrlenW( value ) + 1) * sizeof(WCHAR) );
    RegCloseKey( key );
    return error;
}

HRESULT __cdecl __wine_register_resources(void)
{
    WCHAR path[128];
    LONG error = write( any_file, L"0", L"0,1,00,0" );
    unsigned int i;

    if (!error) error = write( any_file, L"Source Filter", L"{e436ebb5-524f-11ce-9f53-0020af0ba770}" );
    for (i = 0; i < ARRAYSIZE(classes) && !error; i++)
    {
        lstrcpyW( path, L"Software\\Classes\\CLSID\\" );
        lstrcatW( path, classes[i].id );
        if ((error = write( path, NULL, classes[i].name ))) break;
        lstrcatW( path, L"\\InprocServer32" );
        if ((error = write( path, NULL, L"winegstreamer.dll" ))) break;
        error = write( path, L"ThreadingModel", L"Both" );
    }
    return HRESULT_FROM_WIN32( error );
}

HRESULT __cdecl __wine_unregister_resources(void)
{
    WCHAR path[128];
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(classes); i++)
    {
        lstrcpyW( path, L"Software\\Classes\\CLSID\\" );
        lstrcatW( path, classes[i].id );
        RegDeleteTreeW( HKEY_LOCAL_MACHINE, path );
    }
    RegDeleteTreeW( HKEY_LOCAL_MACHINE, any_file );
    return S_OK;
}

/* FFmpeg's decoders start threads of their own, so the library stays loaded. */
HRESULT WINAPI DllCanUnloadNow(void)
{
    return S_FALSE;
}
