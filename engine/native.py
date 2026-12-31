"""Builds the 64-bit graphics layers, DXVK and VKD3D-Proton, for ARM processors:

  app/src/main/assets/layers/x64

The released files are for PC processors, so every call a game makes into them, and all their own
threads that prepare shaders, went through the translator. These are ARM64X files: a translated
program calls them as if they were made for a PC, but they run directly on the phone.
The 32-bit files stay as released, because Windows has no such mix for 32-bit programs.

python -I engine/native.py [dxvk] [vkd3d]     (after wine.py, which unpacks the released files)
python -I engine/native.py test               (tests our own changes to DXVK on this PC's graphics card)
python -I engine/native.py test missing       (only app/src/main/cpp/missing_parts.h)
python -I engine/native.py test budget        (only what games are told about memory, also DirectX 12)
Needs git, the Android NDK and its CMake package for ninja.
"""
import concurrent.futures, hashlib, os, pathlib, re, shutil, struct, subprocess, sys, urllib.request, zipfile

HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE / "build/native"
LAYER = HERE.parent / "app/src/main/assets/layers/x64"
SDK = pathlib.Path(os.environ.get("ANDROID_HOME") or pathlib.Path(os.environ["LOCALAPPDATA"]) / "Android/Sdk")

COMPILER = "llvm-mingw-20261215-ucrt-x86_64"
COMPILER_URL = f"https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/{COMPILER}.zip"
COMPILER_SHA256 = "3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797"
MESON = "meson-1.13.1-py3-none-any.whl"
MESON_SHA256 = "a00d772ab99f1388b360f9641563927261b27856f61d0f34e3efee791967acf7"

# name: address, tag, commit, submodules that the build needs inside other submodules, and the finished files
SOURCES = {
    "dxvk": ("https://github.com/doitsujin/dxvk.git", "v3.2.1", "83247ae03db742faee609d31619a86dcdbfe0a3e",
             {"subprojects/dxbc-spirv": ("submodules/spirv_headers",)},
             ("src/d3d8/d3d8.dll", "src/d3d9/d3d9.dll", "src/d3d10/d3d10core.dll", "src/d3d11/d3d11.dll", "src/dxgi/dxgi.dll")),
    "vkd3d": ("https://github.com/HansKristian-Work/vkd3d-proton.git", "v3.2", "16ff748bd71a8662ac993fdf66f79370357608c4",
              {"subprojects/dxil-spirv": ("subprojects/dxbc-spirv", "third_party/spirv-headers"),
               "subprojects/dxil-spirv/subprojects/dxbc-spirv": ("submodules/spirv_headers",)},
              ("libs/d3d12/d3d12.dll", "libs/d3d12core/d3d12core.dll")),
}

# Both projects call glslang for their own small shaders. The NDK has the same compiler under another name.
GLSLANG = '''import pathlib, struct, subprocess, sys
arguments = sys.argv[1:]
if "--version" in arguments:
    print("Glslang Version: 11:15.0.0")
    sys.exit()
def after(name):
    return arguments[arguments.index(name) + 1]
values = {after(name) for name in ("--target-env", "--vn", "--depfile", "-o") if name in arguments}
source = next(a for a in arguments if not a.startswith("-") and a not in values)
out = pathlib.Path(after("-o"))
binary = out.with_suffix(".spv")
command = [GLSLC, "--target-env=" + after("--target-env"), "-o", str(binary), source]
if "--depfile" in arguments:
    command[1:1] = ["-MD", "-MF", after("--depfile"), "-MT", str(out)]
done = subprocess.run(command)
if done.returncode:
    sys.exit(done.returncode)
data = binary.read_bytes()
words = struct.unpack(f"<{len(data) // 4}I", data)
lines = [",".join(f"0x{w:08x}" for w in words[i:i + 8]) for i in range(0, len(words), 8)]
out.write_text(f"#pragma once\\nconst uint32_t {after('--vn')}[] = {{\\n" + ",\\n".join(lines) + "};\\n")
binary.unlink()
'''


def run(*command, **more):
    subprocess.run([str(part) for part in command], check=True, **more)


def download(address, name, sha256):
    path = BUILD / name
    if not path.exists():
        with urllib.request.urlopen(address, timeout=60) as answer, open(path, "wb") as out:
            shutil.copyfileobj(answer, out)
    if hashlib.sha256(path.read_bytes()).hexdigest() != sha256:
        sys.exit(f"{path} is not the expected file")
    return path


def tools():
    if not (BUILD / COMPILER / "bin").exists():
        archive = zipfile.ZipFile(download(COMPILER_URL, "llvm-mingw.zip", COMPILER_SHA256))
        archive.extractall(BUILD, [n for n in archive.namelist() if "/python/" not in n and "/armv7-w64-mingw32/" not in n])
    if not (BUILD / "meson/mesonbuild").exists():
        with urllib.request.urlopen("https://pypi.org/pypi/meson/1.13.1/json", timeout=30) as answer:
            address = re.search(rb'https://[^"]+' + re.escape(MESON).encode(), answer.read())[0].decode()
        zipfile.ZipFile(download(address, MESON, MESON_SHA256)).extractall(BUILD / "meson")
    (BUILD / "meson/meson.py").write_text("import sys, pathlib\nsys.path.insert(0, str(pathlib.Path(__file__).parent))\n"
                                          "from mesonbuild.mesonmain import main\nsys.exit(main())\n")
    glslc = next((SDK / "ndk/27.1.12297006/shader-tools").glob("*/glslc*"))
    (BUILD / "glslang.py").write_text(f"GLSLC = {str(glslc)!r}\n" + GLSLANG)


def source(name):
    address, tag, commit, nested, _ = SOURCES[name]
    folder = BUILD / name
    if not folder.exists():
        run("git", "clone", "-q", "--depth", "1", "--branch", tag, address, folder)
        run("git", "submodule", "update", "-q", "--init", "--depth", "1", cwd=folder)
        for inside, wanted in nested.items():
            run("git", "submodule", "update", "-q", "--init", "--depth", "1", *wanted, cwd=folder / inside)
    found = subprocess.run(["git", "rev-parse", "HEAD"], cwd=folder, capture_output=True, text=True, check=True).stdout.strip()
    if found != commit:
        sys.exit(f"{name} is at {found}, not at {commit}")
    patch = HERE / "native" / f"{name}.patch"
    if patch.exists():
        # The files keep their times when nothing changed, so that only what changed is built again.
        applied = subprocess.run(["git", "diff"], cwd=folder, capture_output=True, check=True).stdout.replace(b"\r\n", b"\n")
        if applied and applied != patch.read_bytes():
            sys.exit(f"{folder} has changes that {patch.name} does not have. Save them with: python engine/native.py save {name}")
        if not applied:
            run("git", "apply", "--ignore-whitespace", patch, cwd=folder)
    return folder


def save(name):
    """Writes the changes in a source folder to its patch, which is what the repository keeps."""
    found = subprocess.run(["git", "diff"], cwd=BUILD / name, capture_output=True, check=True).stdout.replace(b"\r\n", b"\n")
    (HERE / "native" / f"{name}.patch").write_bytes(found)
    print(f"{name}.patch: {len(found)} bytes")


def cross_file(pc=False):
    """The projects' own build-arm64x.txt, with full paths. With [pc] for an ordinary PC."""
    bin_folder = (BUILD / COMPILER / "bin").as_posix()
    prefix, cpu = ("x86_64", "x86_64") if pc else ("arm64ec", "aarch64")
    program = lambda name: f"'{bin_folder}/{prefix}-w64-mingw32-{name}{'.exe' if os.name == 'nt' else ''}'"
    flags = "['-msse3']" if pc else "['-march=armv8.2-a', '-mtune=cortex-x3', '-marm64x']"
    link = "[]" if pc else "['-marm64x']"
    path = BUILD / ("pc.txt" if pc else "arm64x.txt")
    path.write_text(f"""[binaries]
c = {program('gcc')}
cpp = {program('g++')}
ar = {program('ar')}
strip = {program('strip')}
windres = {program('windres')}
widl = {program('widl')}
glslang = ['{pathlib.Path(sys.executable).as_posix()}', '-I', '{(BUILD / 'glslang.py').as_posix()}']
python3 = '{pathlib.Path(sys.executable).as_posix()}'

[properties]
needs_exe_wrapper = true

[built-in options]
c_args = {flags}
cpp_args = {flags}
c_link_args = {link}
cpp_link_args = {link}

[host_machine]
system = 'windows'
cpu_family = '{cpu}'
cpu = '{cpu}'
endian = 'little'
""")
    return path


def build(name, pc=False):
    folder, objects = source(name), BUILD / f"{name}-{'pc' if pc else 'objects'}"
    ninja = next((SDK / "cmake").glob("*/bin/ninja*"))
    environment = {**os.environ, "NINJA": str(ninja), "PATH": f"{BUILD / COMPILER / 'bin'}{os.pathsep}{os.environ['PATH']}"}
    with open(BUILD / f"{objects.name}.log", "w") as log:
        if not (objects / "build.ninja").exists():
            shutil.rmtree(objects, ignore_errors=True)
            extra = ["-Denable_tests=false", "-Denable_extras=false"] if name == "vkd3d" else []
            run(sys.executable, "-I", BUILD / "meson/meson.py", "setup", "--cross-file", cross_file(pc), "--buildtype", "release",
                "-Db_ndebug=if-release", "--wrap-mode", "nodownload", *extra, objects, folder, env=environment, stdout=log, stderr=log)
        run(ninja, "-C", objects, "-j", max(2, (os.cpu_count() or 4) - 2), env=environment, stdout=log, stderr=log)
    if pc:
        return objects
    for file in SOURCES[name][4]:
        target = LAYER / pathlib.Path(file).name
        run(BUILD / COMPILER / "bin/llvm-strip", objects / file, "-o", target)
        print(f"{target.name}: {target.stat().st_size / 2**20:.1f} MB")


def shaders(folder):
    """In which order shaders are prepared, with the options that a phone gets."""
    where = folder / "shaders"
    shutil.rmtree(where, ignore_errors=True)
    shutil.copytree(folder / "layer", where, ignore=shutil.ignore_patterns("*.exe", "*.log"))
    run(BUILD / COMPILER / "bin/x86_64-w64-mingw32-g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-static", "-municode",
        HERE / "native/shaders_test.cpp", "-o", where / "shaders_test.exe", "-ld3d11", "-ldxgi", "-ld3dcompiler", "-luuid")
    environment = {**os.environ, "DXVK_CONFIG": "dxvk.trackPipelineLifetime = True; dxvk.numCompilerThreads = 5; dxvk.enableGraphicsPipelineLibrary = True",
                   "DXVK_SHADER_CACHE_PATH": str(where), "DXVK_LOG_PATH": str(where), "DXVK_LOG_LEVEL": "info", "__GL_SHADER_DISK_CACHE": "0"}

    def go(what):
        done = subprocess.run([str(where / "shaders_test.exe"), what], cwd=where, env=environment, capture_output=True, text=True)
        print(f"== order of shaders, {what}: {done.stdout.strip()}", flush=True)
        return [float(x) for x in re.findall(r"[0-9.]+", done.stdout)]

    # Shaders that the layer sees for the first time are also converted and written to a file, and that must not hold others up.
    new, *_ = go("play")
    # With the file, what counts is how much the layer holds back while somebody plays.
    next(where.glob("*.ready")).unlink()
    playing, *_ = go("play")
    used = {entry[0] for entry in struct.iter_unpack("<QQ", next(where.glob("*.used")).read_bytes())}
    # The driver has changed. Once the layer knows what was used, and once it does not.
    late, loading = [], []
    for known in True, False:
        for file in [*where.glob("*.ready"), *([] if known else where.glob("*.used"))]:
            file.unlink()
        loading.append(go("again")[0])
        first = {entry[0] for entry in struct.iter_unpack("<QQ40x", next(where.glob("*.ready")).read_bytes()[36:])}
        late.append(len(used - first))
    print(f"of {len(used)} used shaders, {late[0]} were not among the first third, and {late[1]} without the list")
    good = new > 20 and 20 < playing < min(loading) / 2 and len(used) > 100 and late[0] == 0 and late[1] > len(used) / 3
    print("PASSED" if good else "FAILED", flush=True)
    return good


def stand_in(where):
    """A winevulkan.dll for the layers in this folder, see native/missing_test.cpp."""
    run(BUILD / COMPILER / "bin/x86_64-w64-mingw32-g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-missing-field-initializers",
        "-static", "-shared", f"-I{HERE.parent / 'app/src/main/cpp'}", f"-I{BUILD / 'dxvk/include/vulkan/include'}",
        HERE / "native/missing_test.cpp", "-o", where / "winevulkan.dll")


def missing(folder):
    """Draws with a driver that lacks what a phone's own one lacks, see app/src/main/cpp/missing_parts.h."""
    where = folder / "missing"
    where.mkdir(exist_ok=True)
    stand_in(where)
    for dll in ("src/d3d11/d3d11.dll", "src/dxgi/dxgi.dll"):
        shutil.copy(BUILD / "dxvk-pc" / dll, where)
    shutil.copy(HERE.parent / "app/src/main/assets/engine/gfxtest64.exe", where)
    # What the driver 512.762 of an Adreno 750 does not have, and then a driver that also lacks the older name of LOAD_OP_NONE.
    phone = ("VK_EXT_descriptor_buffer,VK_EXT_graphics_pipeline_library,VK_KHR_pipeline_library,VK_EXT_extended_dynamic_state3,"
             "VK_KHR_dynamic_rendering_local_read,VK_KHR_map_memory2,VK_EXT_map_memory_placed,VK_EXT_mutable_descriptor_type,"
             "VK_KHR_vertex_attribute_divisor,VK_KHR_shader_untyped_pointers")
    def draw(hidden, words, refused=None):
        done = subprocess.run([str(where / "gfxtest64.exe"), *words], cwd=where, capture_output=True, text=True, timeout=90,
                              env={**os.environ, "PLAYCREST_HIDE": hidden, "PLAYCREST_REFUSE": refused or "", "DXVK_LOG_PATH": "none", "__GL_SHADER_DISK_CACHE": "0"})
        works = done.returncode == 0 and "result=ok" in done.stdout and "maintenance5 1, maintenance6 1" in done.stderr
        if words[0] == "11":
            works &= " sizes up to " in done.stdout and "not told:" not in done.stdout
        if refused:
            told = re.search(r"the driver refused:(.*), after", done.stderr)
            # The collection of Vulkan 1.3 is replaced by its single parts, so nothing of it is left out.
            expected = {re.sub(r"^53\..*", "53", one) for one in refused.split()}
            works &= bool(told) and set(told[1].replace(" in parts", "").split()) == expected
        return works, f"== {len(hidden.split(',')) if hidden else 0} more parts hidden, {' '.join(words)}{', refusing ' + refused if refused else ''}: {'ok' if works else 'FAILED'}" + ("" if works else "\n" + (done.stdout + done.stderr)[-1500:])

    # Three at once, because only what they draw counts here and not how fast.
    runs = [(hidden, words) for hidden in (phone, phone + ",VK_EXT_load_store_op_none", "", "VK_EXT_load_store_op_none")
            for words in (["11", "1"], ["textures"], ["pace", "wh"], ["pace", "alone", "scattered"])]
    # A driver that refuses a device without a reason: a switch of Vulkan 1.0, one of 1.2 and one of an extension, whole
    # structures, and extensions.
    runs += [(phone, ["11", "1"], refused) for refused in
             ("1000059000.4 51.0 1000286000.1", "1000287002 1000028000", "53.9", "53.14 1000259000.0", "VK_EXT_custom_border_color VK_EXT_depth_clip_enable", "VK_EXT_custom_border_color 51.0")]
    good = True
    with concurrent.futures.ThreadPoolExecutor(3) as pool:
        for works, text in pool.map(lambda run: draw(*run), runs):
            good &= works
            print(text, flush=True)
    print("PASSED" if good else "FAILED", flush=True)
    return good


def budget(folder):
    """How much memory a DirectX 12 game takes in the end that believes what it is told, see native/budget_test.cpp."""
    where, core = folder / "budget", build("vkd3d", pc=True)
    where.mkdir(exist_ok=True)
    compiler = BUILD / COMPILER / "bin/x86_64-w64-mingw32-g++"
    run(compiler, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-static", HERE / "native/budget_test.cpp", "-o", where / "budget_test.exe",
        "-ld3d12", "-ldxgi", "-luuid")
    run(compiler, "-std=c++17", "-O1", "-Wno-missing-field-initializers", "-static", "-shared", f"-I{HERE.parent / 'app/src/main/cpp'}",
        f"-I{BUILD / 'dxvk/include/vulkan/include'}", HERE / "native/missing_test.cpp", "-o", where / "winevulkan.dll")
    for dll in (BUILD / "dxvk-pc/src/dxgi/dxgi.dll", core / "libs/d3d12/d3d12.dll", core / "libs/d3d12core/d3d12core.dll"):
        shutil.copy(dll, where)

    def play(words):
        logs = where / f"log{words[1]}"
        shutil.rmtree(logs, ignore_errors=True)
        logs.mkdir()
        environment = {**os.environ, "PLAYCREST_ONE_KIND": "1", "DXVK_CONFIG": f"dxgi.maxDeviceMemory = {words[0]}", "DXVK_LOG_PATH": str(logs), "DXVK_LOG_LEVEL": "info"}
        done = subprocess.run([str(where / "budget_test.exe"), *map(str, words)], cwd=where, env=environment, capture_output=True, text=True, timeout=90)
        notes = [line for line in done.stderr.splitlines() if "Playcrest memory: DirectX 12, taken" in line][-1:]
        told = [line for log in logs.glob("*.log") for line in open(log, errors="replace").read().splitlines() if "Playcrest budget" in line]
        works = "result=ok" in done.stdout and bool(notes) and len(told) > 1
        notes += told
        return works, f"== limit, on top, textures, seconds: {words}\n{done.stdout}" + "\n".join(notes) + ("" if works else "\nFAILED\n" + done.stderr[-1500:])

    good = True
    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        for works, text in pool.map(play, [(1024, 416, 4096, 20), (1024, 0, 384, 20)]):
            good &= works
            print(text, flush=True)
    print("PASSED" if good else "FAILED", flush=True)
    return good


def later(folder):
    """What a DirectX 12 game writes into large buffers and long lists arrives, see gfxtest64/later.cpp. The PC's driver gives all
    memory at once, so this shows that nothing is lost, and that a list for the processor takes only what is used of it. And what
    the chip writes to is there before it does, for which missing_test.cpp shows memory that is not."""
    core, good = build("vkd3d", pc=True), True
    # With lists as this PC has them, and then as on a phone, whose driver lacks what missing_test.cpp hides.
    for phone in False, True:
        where = folder / ("later_phone" if phone else "later")
        where.mkdir(exist_ok=True)
        for file in (BUILD / "dxvk-pc/src/dxgi/dxgi.dll", core / "libs/d3d12/d3d12.dll", core / "libs/d3d12core/d3d12core.dll", BUILD.parent / "gfxtest64/gfxtest64.exe"):
            shutil.copy(file, where)
        if phone:
            stand_in(where)
        # A phone has one memory for all, which DXGI names twice.
        kind = {"PLAYCREST_ONE_KIND": "1"} if phone else {}
        done = subprocess.run([str(where / "gfxtest64.exe"), "later"], cwd=where, capture_output=True, text=True, timeout=90,
                              env={**{k: v for k, v in os.environ.items() if k != "PLAYCREST_LATER"}, **kind, "DXVK_LOG_PATH": "none"})
        takes = re.search(r"a list for the processor: takes (-?\d+) MB", done.stdout)
        # The empty entry of this PC's driver is not all zeros in the second kind of list, so 32 MB are filled there.
        most = 40 if phone else 16
        # Without our layer beside it the test would pass as well, with the DirectX of this PC.
        works = done.returncode == 0 and "result=ok" in done.stdout and bool(takes) and int(takes[1]) < most
        works &= "Playcrest asked" in done.stderr and ("VK_EXT_descriptor_heap enabled" in done.stderr) != phone
        # For the report of a session: how a game uses its large buffers for uploads.
        uploads = re.findall(r"Playcrest upload:(.*)", done.stderr)
        works &= any(re.search(r" 256MB.* copied [1-9]\d* from [1-9]", line) for line in uploads)
        print("\n".join(uploads[-2:]))
        good &= works
        print(f"== lists as on {'a phone' if phone else 'this PC'}\n{done.stdout}" + ("" if works else done.stderr[-2500:]), flush=True)
    done = subprocess.run([str(where / "gfxtest64.exe"), "later", "touched"], cwd=where, capture_output=True, text=True, timeout=90,
                          env={**os.environ, "PLAYCREST_LATER": "1", "PLAYCREST_SHADOW": "1", "PLAYCREST_ONE_KIND": "1", "DXVK_LOG_PATH": "none"})
    works = done.returncode == 0 and "result=ok" in done.stdout and "pieces there before" in done.stdout
    # Of the heap of 256 MB for the chip only what was placed in it is announced, and all of that before it is used.
    # A large buffer gets 3 MB when they are copied into it.
    heap = [int(n) for n in re.findall(r"shadow: a heap of 25[67] pieces, announced (\d+):", done.stderr)]
    parts = re.findall(r"shadow: (.*) at \d+ KB, .* (\d+) pieces not announced", done.stderr)
    # Then what a view of 3 MB shows, what comes after an address near the end, and everything when the chip finds addresses itself.
    works &= len(heap) == 5 and 8 <= heap[0] <= 20 and 4 <= heap[1] <= 5 and 4 <= heap[2] <= 5 and heap[3] == 6 and heap[4] >= 256
    works &= {kind for kind, _ in parts} >= {"a picture", "tiles", "a copy"} and all(n == "0" for _, n in parts)
    print("\n".join(line for line in done.stderr.splitlines() if "shadow: a heap" in line)[:1500])
    good &= works
    print(f"== what the chip writes to\n{done.stdout}" + ("" if works else done.stderr[-2500:]), flush=True)
    print("PASSED" if good else "FAILED", flush=True)
    return good


def fewer(folder):
    """Textures without their largest levels, see gfxtest64/fewer.cpp. The PC's driver gives them all their memory, so this shows
    that the game sees the right things, with a limit for the size and with a ceiling for all memory."""
    core, good, where = build("vkd3d", pc=True), True, folder / "fewer"
    where.mkdir(exist_ok=True)
    for file in (BUILD / "dxvk-pc/src/dxgi/dxgi.dll", core / "libs/d3d12/d3d12.dll", core / "libs/d3d12core/d3d12core.dll", BUILD.parent / "gfxtest64/gfxtest64.exe"):
        shutil.copy(file, where)
    clean = {k: v for k, v in os.environ.items() if not k.startswith("PLAYCREST_")}

    def go(run):
        words, options = run
        done = subprocess.run([str(where / "gfxtest64.exe"), "fewer", *words], cwd=where, capture_output=True, text=True, timeout=100,
                              env={**clean, "DXVK_LOG_PATH": "none", **options})
        # Without our layer beside it the test would run as well, with the DirectX of this PC.
        works = done.returncode == 0 and "result=ok" in done.stdout and "fewer=ok" in done.stdout and "vkd3d-proton" in done.stderr
        return works, f"== {' '.join(words) or 'shapes'}, {options or 'as it comes'}\n{done.stdout}" + ("" if works else "FAILED\n" + done.stderr[-2500:])

    runs = [([], {}), ([], {"PLAYCREST_TEXTURES": "1024"}), ([], {"PLAYCREST_TEXTURES": "512"}), ([], {"PLAYCREST_TEXTURES": "256"}),
            (["grow"], {}), (["grow"], {"PLAYCREST_TEXTURES": "512"}), (["grow"], {"PLAYCREST_CEILING": "200"}),
            (["many"], {}), (["many"], {"PLAYCREST_CEILING": "200"})]
    with concurrent.futures.ThreadPoolExecutor(3) as pool:
        for works, text in pool.map(go, runs):
            good &= works
            print(text, flush=True)
    print("PASSED" if good else "FAILED", flush=True)
    return good


def test():
    """Draws the same with and without our options, and with the DirectX of this PC."""
    objects, folder = build("dxvk", pc=True), BUILD / "test"
    folder.mkdir(exist_ok=True)
    run(BUILD / COMPILER / "bin/x86_64-w64-mingw32-g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-static", "-municode",
        HERE / "native/textures_test.cpp", "-o", folder / "textures_test.exe", "-ld3d11", "-ldxgi", "-ld3dcompiler", "-luuid")
    for dll in ("src/d3d11/d3d11.dll", "src/dxgi/dxgi.dll"):
        (folder / "layer").mkdir(exist_ok=True)
        shutil.copy(objects / dll, folder / "layer")
        shutil.copy(folder / "textures_test.exe", folder / "layer")
    if sys.argv[2:] == ["missing"]:
        sys.exit(0 if missing(folder) else 1)
    if sys.argv[2:] == ["budget"]:
        sys.exit(0 if budget(folder) else 1)
    if sys.argv[2:] == ["later"]:
        sys.exit(0 if later(folder) else 1)
    if sys.argv[2:] == ["fewer"]:
        sys.exit(0 if fewer(folder) else 1)
    if sys.argv[2:] == ["shaders"]:
        sys.exit(0 if shaders(folder) else 1)
    # How much memory the layer takes that no texture is in, with the pieces of 0.8.3 and earlier and those of a phone now.
    for where, chunk in ((folder, ""), (folder / "layer", "64"), (folder / "layer", "16"), (folder / "layer", "8")):
        for what in ("walk", "write"):
            print(f"{'DXVK, pieces of ' + chunk + ' MB' if chunk else 'the DirectX of this PC'}, ", end="", flush=True)
            run(where / "textures_test.exe", "0", what, cwd=where, env={**os.environ, "PLAYCREST_CHUNK": chunk, "DXVK_LOG_PATH": "none"})
    failed = not shaders(folder)
    for where, limit in ((folder, 0), (folder / "layer", 0), (folder / "layer", 1024), (folder / "layer", 512)):
        environment = {**os.environ, "DXVK_CONFIG": f"d3d11.maxTextureSize = {limit}", "DXVK_LOG_PATH": str(where), "DXVK_LOG_LEVEL": "info"}
        print(f"== {'DXVK' if where != folder else 'the DirectX of this PC'}, limit {limit}", flush=True)
        failed |= subprocess.run([str(where / "textures_test.exe"), str(limit)], cwd=where, env=environment).returncode != 0
        for log in where.glob("*_d3d11.log"):
            print("".join(line for line in open(log, errors="replace") if "Playcrest" in line), end="", flush=True)
            log.unlink()
    sys.exit(1 if failed else 0)


def main():
    if sys.argv[1:2] == ["test"]:
        return test()
    if sys.argv[1:2] == ["save"]:
        for name in sys.argv[2:]:
            save(name)
        return
    BUILD.mkdir(parents=True, exist_ok=True)
    tools()
    for name in sys.argv[1:] or SOURCES:
        build(name)


if __name__ == "__main__":
    main()
