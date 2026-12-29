"""Builds Mesa's Turnip, the driver for Adreno chips, for the app:

    python engine/turnip.py            configures once, builds what changed, and puts it into the app

The source and flex/bison come from their official pages, by hand and once:
  engine/build/mesa/src/mesa-26.3.3        https://archive.mesa3d.org/mesa-26.3.3.tar.xz
  engine/build/mesa/tools/flexbison        https://github.com/lexxmark/winflexbison (2.5.26)

It talks to the phone's own kernel driver (KGSL) and has no windows of its own: our Vulkan
library (windows_vulkan.cpp) shows the pictures. So it needs none of X11, Wayland and DRM.
"""
import os, pathlib, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE / "build/mesa"
SOURCE = BUILD / "src/mesa-26.3.3"
SDK = pathlib.Path(os.environ.get("ANDROID_HOME") or pathlib.Path.home() / "AppData/Local/Android/Sdk")
NDK = sorted((SDK / "ndk").iterdir())[-1] / "toolchains/llvm/prebuilt/windows-x86_64"
MESON = HERE / "build/native/meson/meson.py"
OPTIONS = """
    platforms= vulkan-drivers=freedreno gallium-drivers= freedreno-kmds=kgsl
    egl=disabled gbm=disabled glx=disabled opengl=false gles1=disabled gles2=disabled glvnd=disabled
    llvm=disabled zstd=disabled expat=disabled xmlconfig=disabled libunwind=disabled valgrind=disabled
    display-info=disabled spirv-tools=disabled perfetto=false build-tests=false vulkan-layers= tools=
    b_ndebug=true cpp_rtti=false default_library=static
""".split()


TIGHT = """      /* Playcrest: small textures that are only read, see engine/turnip.py. The app says how short their rows may be. */
      static const char *rows = getenv("PLAYCREST_SMALL");
      static const unsigned tight_rows = !rows ? 0 : !strcmp(rows, "64") ? 1 : !strcmp(rows, "256") ? 2 : 0;
      if (tight_rows && image->vk.image_type == VK_IMAGE_TYPE_2D && !plane_layouts && modifier == DRM_FORMAT_MOD_INVALID && tile_mode == TILE6_3 &&
          tu6_plane_count(image->vk.format) == 1 && !params.is_3d && !params.sparse && params.nr_samples == 1 &&
          !util_format_is_depth_or_stencil(format) &&
          !((image->vk.usage | pCreateInfo->usage) & ~(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) &&
          !vk_find_struct_const(pCreateInfo->pNext, EXTERNAL_MEMORY_IMAGE_CREATE_INFO)) {
         struct fdl_layout tight;

         params.tile_mode = TILE6_LINEAR;
         params.ubwc = false;
         params.tight = tight_rows;
         fdl6_layout_image(&tight, &device->physical_device->dev_info, &params, NULL);
         if (tight.size <= 32768 && tight.size * 2 <= layout->size)
            *layout = tight;
      }

"""


EARLY = """/* Playcrest: a sampler that is found by a number from the draw is not fetched ahead, see engine/turnip.py. */
static void
leave_sampler(nir_def **descs)
{
   static int old_way = -1;
   if (old_way < 0) {
      const char *early = getenv("PLAYCREST_EARLY");
      old_way = early && !strcmp(early, "0");
   }
   if (!old_way && descs[0] && descs[1] && is_descriptor_prefetch_speculatable(descs[0]) && !is_descriptor_prefetch_speculatable(descs[1]))
      descs[1] = NULL;
}

"""


# Small changes to the source, each made once: file, what is there, what comes in its place.
CHANGES = [
    # A check of the style of its own source, which does not know Windows' paths.
    ("src/freedreno/meson.build", "elif check_xml_includes.returncode() != 0", "elif false"),
    # flex runs on Windows here, but its output is for Android.
    ("meson.build", "prog_flex = [prog_flex, '--wincompat']", "prog_flex = [prog_flex]"),
    # Memory that comes from an Android window. No Windows program has any, and apps do not get this function.
    ("src/freedreno/vulkan/tu_device.cc", "#if DETECT_OS_ANDROID\n      const native_handle_t *handle",
     "#if 0\n      const native_handle_t *handle"),
    # Android keeps sync_wait from apps. Mesa has its own, for kernels since 4.7, and Android 11 needs a newer one.
    ("src/util/libsync.h", "#if DETECT_OS_ANDROID\n/* On Android, rely", "#if 0\n/* On Android, rely"),
    # Without a window system the driver says that it cannot show pictures, and leaves out ten more abilities. Ours are shown by
    # windows_vulkan.cpp, but DirectX asks the driver first and refused it (0.8.5). So it says the same as the ready-made one.
    ("src/freedreno/vulkan/tu_wsi.h", "#endif\n\nVkResult\ntu_wsi_init", "#endif\n#undef TU_USE_WSI_PLATFORM\n#define TU_USE_WSI_PLATFORM\n\nVkResult\ntu_wsi_init"),
    ("src/freedreno/vulkan/meson.build", "tu_wsi = false\n\nif with_platform_x11", "tu_wsi = true  # see tu_wsi.h\n\nif with_platform_x11"),
    # Small textures. Tiles need rows of 1024 bytes for most compressed formats, but a row of a texture with 64 x 64 texels has
    # 256 or less, and its smaller levels even less. So it took 36 KB instead of 6, and large games hold more than ten thousand
    # of them. Without tiles the chip reads rows of 64 bytes, according to the names of its registers. Mesa itself goes down to
    # 256 for the largest texels only, in pictures from other programs. So the app tries both ways with a test on every phone
    # (engine/gfxtest64/textures.cpp), and sets PLAYCREST_SMALL to the one that works. Without it nothing changes.
    ("src/freedreno/fdl/freedreno_layout.h", "   bool sparse;\n\n   bool force_disable_linear_fallback;",
     "   bool sparse;\n\n   /* Playcrest: short rows, only for textures that nothing is drawn to. 1: of 64 bytes, 2: of at least 4 texels or blocks. */\n   unsigned tight;\n\n"
     "   bool force_disable_linear_fallback;"),
    ("src/freedreno/fdl/fd6_layout.c", "         if (!explicit_layout)\n            layout->pitchalign = fdl_cpp_shift(layout);",
     "         if (params->tight == 1)\n            layout->pitchalign = 0;\n         else if (!explicit_layout && !params->tight)\n            layout->pitchalign = fdl_cpp_shift(layout);"),
    ("src/freedreno/fdl/fd6_layout.c", "      if (level == params->mip_levels - 1)\n         nblocksy",
     "      if (level == params->mip_levels - 1 && !params->tight)\n         nblocksy"),
    ("src/freedreno/fdl/fd6_layout.c", "      layout->size = layout->layer_size * params->array_size;",
     "      layout->size = params->tight && params->array_size == 1 ? align64(layout->size, 64) : layout->layer_size * params->array_size;"),
    ("src/freedreno/vulkan/tu_image.cc", "      if (TU_DEBUG(LAYOUT))\n         fdl_dump_layout(layout);", TIGHT + "      if (TU_DEBUG(LAYOUT))\n         fdl_dump_layout(layout);"),
    # What a shader needs only once, such as numbers from the game's constants, it works out in a preamble. The chip can run that
    # ahead, while it still finishes earlier work, or late, while all of the shader's waves wait. Ahead allows no ordinary
    # registers. The driver also has the preamble fetch the descriptors, and DXVK finds each sampler by a number that comes with
    # the draw, for which the fetch takes such a register. So one sampler made the whole preamble a late one: in 203 of 295
    # compute shaders of a large game some reason did, in 53 only this. Now the texture is fetched ahead without its sampler.
    # PLAYCREST_EARLY=0 is the old way. On a Galaxy S24 Ultra the new one was no faster (engine/gfxtest64/early.cpp), so leave it out
    # when the driver changes for another reason. Any change makes every phone prepare all shaders of all games again.
    ("src/freedreno/ir3/ir3_nir_opt_preamble.c", "static unsigned\nget_preamble_offset(nir_def *def)", EARLY + "static unsigned\nget_preamble_offset(nir_def *def)"),
    ("src/freedreno/ir3/ir3_nir_opt_preamble.c", "         get_descriptors(instr, descs);\n\n         /* Bail unless we found",
     "         get_descriptors(instr, descs);\n         leave_sampler(descs);\n\n         /* Bail unless we found"),
    ("src/freedreno/ir3/ir3_nir_opt_preamble.c", "      if (sampler_index >= 0) {\n         bool sampler_already", "      if (sampler_index >= 0 && descs[1]) {\n         bool sampler_already"),
    ("src/freedreno/vulkan/tu_device.cc", "   _mesa_blake3_update(&ctx, &chip_id, sizeof(chip_id));\n",
     "   _mesa_blake3_update(&ctx, &chip_id, sizeof(chip_id));\n   const char *early = getenv(\"PLAYCREST_EARLY\");\n   if (early)\n      _mesa_blake3_update(&ctx, early, strlen(early));\n"),
]


def change():
    for name, old, new in CHANGES:
        file = SOURCE / name
        text = file.read_text(encoding="utf-8")
        if new in text:
            continue
        if text.count(old) != 1:
            sys.exit(f"{name} is not the file these changes are for")
        file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def tool(pattern, folder=SDK):
    found = sorted(folder.glob(pattern))
    if not found:
        sys.exit(f"{pattern} is missing in {folder}")
    return found[-1].as_posix()


def cross_file():
    bin_ = (NDK / "bin").as_posix()
    # Mesa has stand-ins for those of Android's own headers that apps do not get.
    stub = (SOURCE / "include/android_stub").as_posix()
    flags = f"['--target=aarch64-linux-android30', '-fPIC', '-O2', '-Wno-error', '-isystem', '{stub}']"
    link = "['--target=aarch64-linux-android30', '-static-libstdc++', '-Wl,-z,max-page-size=16384', '-Wl,--gc-sections', '-llog']"
    file = BUILD / "android.ini"
    file.write_text(f"""[binaries]
c = '{bin_}/clang.exe'
cpp = '{bin_}/clang++.exe'
ar = '{bin_}/llvm-ar.exe'
strip = '{bin_}/llvm-strip.exe'
nm = '{bin_}/llvm-nm.exe'
flex = '{tool("win_flex.exe", BUILD / "tools/flexbison")}'
bison = '{tool("win_bison.exe", BUILD / "tools/flexbison")}'
glslangValidator = '{tool("emulator/**/glslangValidator.exe")}'
pkg-config = 'none'
[built-in options]
c_args = {flags}
cpp_args = {flags}
c_link_args = {link}
cpp_link_args = {link}
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8-a'
endian = 'little'
""")
    return file


def main():
    change()
    out = BUILD / "out"
    ninja = tool("cmake/*/bin/ninja.exe")
    extra = [pathlib.Path(tool("emulator/**/glslangValidator.exe")).parent, BUILD / "tools/flexbison", NDK / "bin"]
    environment = {**os.environ, "NINJA": ninja, "PATH": os.pathsep.join(map(str, extra)) + os.pathsep + os.environ["PATH"]}
    with open(BUILD / "build.log", "w") as log:
        if not (out / "build.ninja").exists():
            done = subprocess.run([sys.executable, "-I", str(MESON), "setup", "--cross-file", str(cross_file()), "--buildtype", "release",
                                   "--wrap-mode", "nodownload",  # meson would fetch other projects by itself
                                   *(f"-D{x}" for x in OPTIONS), str(out), str(SOURCE)], env=environment, stdout=log, stderr=log)
            if done.returncode:
                sys.exit("not configured, see engine/build/mesa/build.log")
        jobs = str(max(2, (os.cpu_count() or 4) - 4))
        done = subprocess.run([ninja, "-C", str(out), "-j", jobs, "-k", "0", *sys.argv[1:]], env=environment, stdout=log, stderr=log)
    if done.returncode:
        sys.exit("not built, see engine/build/mesa/build.log")
    app = HERE.parent / "app/src/main/jniLibs/arm64-v8a/libturnip.so"
    subprocess.run([NDK / "bin/llvm-strip.exe", "--strip-unneeded", "-o", app, out / "src/freedreno/vulkan/libvulkan_freedreno.so"], check=True)
    print(f"{app}: {app.stat().st_size} bytes")


if __name__ == "__main__":
    main()
