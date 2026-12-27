"""Builds win32u.so, the part of Wine that keeps windows and draws in them, changed for the app's screen.

Creates engine/build/added/lib/wine/aarch64-unix/win32u.so, which added.py packs. wine.py runs this too.
Run: python -I engine/win32u.py
"""
import pathlib
import shutil
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
import wine  # noqa: E402
from winesource import WineSource  # noqa: E402

WORK = HERE / "build/win32u"
TARGET = HERE / "build/added/lib/wine/aarch64-unix/win32u.so"
NEEDED = r"include/|dlls/win32u/(?!tests/)|dlls/ntdll/\w+\.h$"
HEADERS = {"freetype_": "include/freetype2/", "fontconfig_": "include/fontconfig/"}

# Some headers are made by Wine's build from interface descriptions. This is all win32u uses of them: how DirectX
# describes a picture or buffer that two programs share.
STAND_INS = {
    "shlobj.h": """\
#define DROPEFFECT_NONE 0
typedef struct _DROPFILES { DWORD pFiles; POINT pt; BOOL fNC; BOOL fWide; } DROPFILES;
""",
    "dxgi.h": "typedef UINT DXGI_FORMAT;\ntypedef struct { UINT Count; UINT Quality; } DXGI_SAMPLE_DESC;\n",
    **{f"d3d{v}.h": f"""\
typedef struct {{ UINT ByteWidth; UINT Usage; UINT BindFlags; UINT CPUAccessFlags; UINT MiscFlags; {more}}} D3D{v}_BUFFER_DESC;
typedef struct {{ UINT Width; UINT MipLevels; UINT ArraySize; DXGI_FORMAT Format; UINT Usage; UINT BindFlags;
                 UINT CPUAccessFlags; UINT MiscFlags; }} D3D{v}_TEXTURE1D_DESC;
typedef struct {{ UINT Width; UINT Height; UINT MipLevels; UINT ArraySize; DXGI_FORMAT Format; DXGI_SAMPLE_DESC SampleDesc;
                 UINT Usage; UINT BindFlags; UINT CPUAccessFlags; UINT MiscFlags; }} D3D{v}_TEXTURE2D_DESC;
typedef struct {{ UINT Width; UINT Height; UINT Depth; UINT MipLevels; DXGI_FORMAT Format; UINT Usage; UINT BindFlags;
                 UINT CPUAccessFlags; UINT MiscFlags; }} D3D{v}_TEXTURE3D_DESC;
typedef UINT D3D{v}_RESOURCE_DIMENSION;
""" for v, more in ((10, ""), (11, "UINT StructureByteStride; "))},
    "d3d12.h": """\
#define D3D12_RESOURCE_FIELDS UINT Dimension; UINT64 Alignment; UINT64 Width; UINT Height; UINT16 DepthOrArraySize; \\
    UINT16 MipLevels; DXGI_FORMAT Format; DXGI_SAMPLE_DESC SampleDesc; UINT Layout; UINT Flags;
typedef struct { D3D12_RESOURCE_FIELDS } D3D12_RESOURCE_DESC;
typedef struct { D3D12_RESOURCE_FIELDS struct { UINT Width; UINT Height; UINT Depth; } SamplerFeedbackMipRegion; } D3D12_RESOURCE_DESC1;
""",
}


def headers(source):
    for package, folder in HEADERS.items():
        for tar, member in wine.members(next((HERE / "build/debs").glob(package + "*"))):
            name = member.name.replace(wine.USR, "").lstrip("/")
            if member.isfile() and name.startswith(folder):
                target = source.path / "other" / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(tar.extractfile(member).read())


def null(name, arguments, result, call):
    """The empty function that Wine uses without a display driver, and the same one with something to do."""
    empty = f"nulldrv_{name}( {arguments} )\n{{\n"
    end = f"    return {result};\n}}\n" if result else "}\n"
    return empty + end, empty + (f"    {call};\n" + end if result != "" else "")


def edit(source):
    folder = "dlls/win32u/"
    for name in ("screen.c", "screen.h"):
        shutil.copyfile(HERE / "win32u" / name, source.path / folder / name)
    shutil.copyfile(HERE.parent / "app/src/main/cpp/windows_screen.h", source.path / folder / "windows_screen.h")
    source.change(folder + "driver.c", (
        '#include "wine/debug.h"\n', '#include "wine/debug.h"\n#include "screen.h"\n'),
        null("ProcessEvents", "DWORD mask", "FALSE", "return screen_process_events()"),
        null("CreateWindow", "HWND hwnd", "TRUE", "screen_create_window()"),
        null("DestroyWindow", "HWND hwnd", None, "screen_destroy_window( hwnd )"),
        null("SetCursor", "HWND hwnd, HCURSOR cursor", None, "screen_set_pointer( cursor )"),
        null("SetCursorPos", "INT x, INT y", "TRUE", "screen_move_pointer( x, y )"),
        null("surface_present", "struct client_surface *client, HDC hdc", None, "screen_game_picture( client )"),
        ("const struct window_rects *new_rects, struct window_surface *surface )\n{\n}\n",
         "const struct window_rects *new_rects, struct window_surface *surface )\n{\n    screen_place_window( hwnd, new_rects );\n}\n"))
    source.change(folder + "dce.c", (
        '#include "wine/debug.h"\n', '#include "wine/debug.h"\n#include "screen.h"\n'), (
        "                                            const BITMAPINFO *shape_info, const void *shape_bits )\n{\n    return TRUE;\n",
        "                                            const BITMAPINFO *shape_info, const void *shape_bits )\n{\n"
        "    screen_paint_window( surface, dirty, color_info, color_bits );\n    return TRUE;\n"))
    source.change(folder + "opengl.c", (
        '#include "dibdrv/dibdrv.h"\n', '#include "dibdrv/dibdrv.h"\n#include "screen.h"\n'), (
        '    TRACE( "%s\\n", debugstr_opengl_drawable( drawable ) );\n    return TRUE;\n}\n\n'
        "static const struct opengl_drawable_funcs framebuffer_surface_funcs =\n",
        '    TRACE( "%s\\n", debugstr_opengl_drawable( drawable ) );\n'
        "    screen_show_opengl( drawable, drawable->doublebuffer ? GL_COLOR_ATTACHMENT1 : GL_COLOR_ATTACHMENT0 );\n    return TRUE;\n}\n\n"
        "static const struct opengl_drawable_funcs framebuffer_surface_funcs =\n"), (
        # Programs that draw straight to the screen say that a picture is complete this way.
        "            resize_framebuffer( drawable, &draw_desc, drawable->draw_fbo, size );\n        }\n    }\n\n    make_client_context_current();\n",
        "            resize_framebuffer( drawable, &draw_desc, drawable->draw_fbo, size );\n        }\n    }\n\n    make_client_context_current();\n"
        "    if (flags & GL_FLUSH_PRESENT) screen_show_opengl( drawable, GL_COLOR_ATTACHMENT0 );\n"), (
        # Mesa takes a driver that it did not find through the kernel for one without a graphics processor.
        '    egl->accelerated = !has_extension( extensions, "EGL_MESA_device_software" );\n', "    egl->accelerated = TRUE;\n"))
    source.change(folder + "vulkan.c", (
        '#include "ntuser_private.h"\n', '#include "ntuser_private.h"\n#include "screen.h"\n'), (
        "    res = device->p_vkQueuePresentKHR( queue->host.queue, present_info );\n",
        "    screen_pass_inputs();\n    res = device->p_vkQueuePresentKHR( queue->host.queue, present_info );\n"))
    # The sizes of the Windows screen come from the app instead of a list that ends at 1024x768.
    text = source.read(folder + "sysparams.c")
    start = text.index("    static const DEVMODEW modes[] =\n", text.index("static NTSTATUS default_update_display_devices("))
    end = text.index("    };\n", start) + len("    };\n")
    text = text[:start] + "    UINT count, chosen;\n    const DEVMODEW *modes = screen_modes( &count, &chosen );\n" + text[end:]
    source.write(folder + "sysparams.c", text)
    source.change(folder + "sysparams.c", (
        '#include "wine/server.h"\n', '#include "wine/server.h"\n#include "screen.h"\n'), (
        "        mode = modes[2];\n", "        mode = modes[chosen];\n"), (
        "    add_modes( &mode, ARRAY_SIZE(modes), modes, ctx );\n", "    add_modes( &mode, count, modes, ctx );\n"), (
        # Sizes that are not listed can still be set.
        "        if ((mode->dmFields & DM_DISPLAYFLAGS) && (mode->dmDisplayFlags & WINE_DM_UNSUPPORTED))\n            continue;\n", ""), (
        "        *full_mode = *source_mode;\n", "        *full_mode = *source_mode;\n        full_mode->dmDisplayFlags &= ~WINE_DM_UNSUPPORTED;\n"))


def main():
    source = WineSource(WORK, NEEDED)
    headers(source)
    for name, text in STAND_INS.items():
        source.write("include/" + name, text)
    (source.path / "dlls/win32u/main.c").unlink()  # belongs to the Windows half of the library
    source.configure(
        "#define HAVE_FT2BUILD_H 1", "#define HAVE_FONTCONFIG_FONTCONFIG_H 1",
        '#define SONAME_LIBFREETYPE "libfreetype.so"', '#define SONAME_LIBFONTCONFIG "libfontconfig.so"',
        '#define SONAME_LIBVULKAN "libvulkan.so.1"', '#define SONAME_LIBEGL "libEGL.so.1"')
    edit(source)
    other = source.path / "other/include"
    source.compile(
        "dlls/win32u", ["-fPIC", "-DWINE_UNIX_LIB", "-D_WIN32U_", f"-I{other}", f"-I{other / 'freetype2'}"],
        ["-shared", "-Wl,-Bsymbolic", "-Wl,-soname,win32u.so", "-Wl,--enable-new-dtags", "-Wl,-rpath,$ORIGIN:$ORIGIN/../..",
         str(HERE / "build/quickwait/ntdll.so")], "win32u.so")
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(WORK / "win32u.so", TARGET)
    print("win32u.so", TARGET.stat().st_size)


if __name__ == "__main__":
    main()
