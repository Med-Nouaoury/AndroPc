"""Builds wowbox64.dll, the translator that runs 32-bit Windows programs inside Wine.

The one packaged with Hangover 11.16 loops forever when a program touches bad memory, because it
cuts the address of its own code to 32 bits. Newer Box64 source handles these faults.

python -I engine/wowbox64.py WINE_HEADERS   (engine/wine.py calls this)
Needs only the Android NDK: its clang and lld can also make Windows programs.
"""
import hashlib, io, os, pathlib, re, subprocess, sys, tarfile, urllib.request
from concurrent.futures import ThreadPoolExecutor

COMMIT = "1ae1ea7e1b17f6a82cfafd98f76ec03537239476"
SHA256 = "dee9de55c359f5986d4b291f8a9f7beeaa3ce69a1c7db9ed850f6b00902d253c"
HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE / "build"
SOURCE = BUILD / f"wowbox64-{COMMIT[:12]}"
OBJECTS = BUILD / "wowbox64-objects"
NDK_VERSION = "27.1.12297006"
WANTED = re.compile(r"(src|wine|external/musl|tools)/|(CMakeLists\.txt|LICENSE)$")


def fetch():
    if (SOURCE / "LICENSE").exists():
        return
    archive = BUILD / f"{SOURCE.name}.tar.gz"
    if not archive.exists():
        with urllib.request.urlopen(f"https://codeload.github.com/ptitSeb/box64/tar.gz/{COMMIT}", timeout=60) as answer:
            archive.write_bytes(answer.read())
    data = archive.read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA256:
        sys.exit(f"{archive} is not the expected file")
    with tarfile.open(fileobj=io.BytesIO(data)) as files:
        members = []
        for member in files:
            member.name = member.name.split("/", 1)[-1]
            if member.isfile() and WANTED.match(member.name) and "wrapped" not in member.name:
                members.append(member)
        members.sort(key=lambda member: member.name == "LICENSE")
        files.extractall(SOURCE, members, filter="data")


def listed(name, text, having=""):
    """The files in the CMake list [name] whose first entry contains [having]."""
    for body in re.findall(rf"set\({name}\s(.*?)\n\s*\)", text, re.S):
        found = re.findall(r'"\$\{BOX64_ROOT\}/([^"]+)"', body)
        if found and having in found[0]:
            return found
    sys.exit(f"{name} is missing from the CMake files")


def adapt(headers):
    """Drops the types that Box64 repeats for MinGW and Wine's headers already have."""
    path = SOURCE / "wine/include/wine/compiler.h"
    for name in ("sched.h", "strings.h"):  # included, but nothing from them is used on Windows
        (path.parent.parent / name).write_text("")
    known = "".join((pathlib.Path(headers) / "windows" / name).read_text(encoding="utf-8") for name in ("winnt.h", "winternl.h"))

    def keep(found):
        return "" if re.search(rf"\b(struct|enum) {found[2]}\b|\b{found[3]}\s*[,;]", known) else found[0]

    text = path.read_text(encoding="utf-8")
    path.write_text(re.sub(r"typedef (struct|enum) (\w+) \{[^}]*\} (\w+)[^;]*;", keep, text), encoding="utf-8")

    # Division by zero must reach the program at the instruction that caused it, like other errors.
    path = SOURCE / "src/os/emit_signal_wine.c"
    text = path.read_text(encoding="utf-8")
    old = """    rec.ExceptionCode = EXCEPTION_INT_DIVIDE_BY_ZERO;
    rec.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    rec.ExceptionRecord = NULL;
    rec.ExceptionAddress = addr;
    rec.NumberParameters = 0;
    RtlRaiseException(&rec);
"""
    new = """    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode = EXCEPTION_INT_DIVIDE_BY_ZERO;
    rec.ExceptionAddress = addr;
    WowBox64_RaiseGuestException(emu, &rec);
"""
    if new not in text:
        assert text.count(old) == 1, "the division by zero code has changed"
        path.write_text(text.replace(old, new), encoding="utf-8")

    # One request may cover neighbouring blocks of memory, which Windows refuses. Box64 did not look at the
    # answer when it made translated pages writable again, so .NET crashed while writing its next function.
    path = SOURCE / "src/os/os_wine.c"
    text = path.read_text(encoding="utf-8")
    old = """    if (ntstatus != STATUS_SUCCESS) {
        return -1;
    }
    return 0;
}

void* mmap("""
    new = """    if (ntstatus != STATUS_SUCCESS) {
        return protect_blocks((ULONG_PTR)start, (ULONG_PTR)start + len, prot_unix_to_win32(prot));
    }
    return 0;
}

void* mmap("""
    if "protect_blocks" not in text:
        for a, b in ((old, new), ("int mprotect(void* addr, size_t len, int prot)\n{\n", PROTECT_BLOCKS)):
            assert text.count(a) == 1, "the memory protection code has changed"
            text = text.replace(a, b)
        path.write_text(text, encoding="utf-8")


PROTECT_BLOCKS = """// Changes every block between two addresses by itself. Fails when a part of them has no memory.
static int protect_blocks(ULONG_PTR at, ULONG_PTR end, ULONG win32_prot)
{
    int result = 0;
    while (at < end) {
        MEMORY_BASIC_INFORMATION info;
        if (NtQueryVirtualMemory(NtCurrentProcess(), (void*)at, MemoryBasicInformation, &info, sizeof(info), NULL) != STATUS_SUCCESS)
            return -1;
        ULONG_PTR next = (ULONG_PTR)info.BaseAddress + info.RegionSize;
        if (next <= at)
            return -1;
        if (next > end)
            next = end;
        void* start = (void*)at;
        SIZE_T size = next - at;
        ULONG old_prot;
        if (info.State != MEM_COMMIT
            || NtProtectVirtualMemory(NtCurrentProcess(), &start, &size, win32_prot, &old_prot) != STATUS_SUCCESS)
            result = -1;
        at = next;
    }
    return result;
}

int mprotect(void* addr, size_t len, int prot)
{
    void* start = addr;
"""


def main(headers):
    fetch()
    adapt(headers)
    sdk = os.environ.get("ANDROID_HOME") or os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
    tools = next(pathlib.Path(sdk, "ndk", NDK_VERSION, "toolchains/llvm/prebuilt").iterdir()) / "bin"
    root = (SOURCE / "CMakeLists.txt").read_text(encoding="utf-8")
    wow64 = (SOURCE / "wine/wow64/CMakeLists.txt").read_text(encoding="utf-8")

    (SOURCE / "src/git_head.h").write_text(f'#define GITREV "{COMMIT[:9]}"\n')
    subprocess.run([sys.executable, SOURCE / "tools/gen_dynacache_hashes.py", "--root", SOURCE,
                    "--output", SOURCE / "src/dynacache_hashes.h"], check=True)

    target = "--target=aarch64-w64-mingw32"
    flags = [target, "-O3", "-DNDEBUG", "-DDYNAREC", "-DARM64", "-DWOW64", "-D_ACRTIMP=", "-D_MSVCR_VER=0", "-w",
             "-Werror=implicit-function-declaration", "-Werror=incompatible-pointer-types", "-Werror=int-conversion",
             "-nostdlibinc", "-include", HERE / "wowbox64.h", "-isystem", f"{headers}/msvcrt", "-isystem", f"{headers}/windows"]
    flags += [f"-I{SOURCE / folder}" for folder in
              ("src/include", "src", "wine/include", "external/musl", "external/musl/internal")]

    interpreter = listed("INTERPRETER", root)
    jobs = [(file, []) for name in ("WOW64_MAIN_SRC", "MUSL_SRC", "WOW64_BOX64CPU_SRC") for file in listed(name, wow64)]
    jobs += [(file, []) for file in interpreter]
    jobs += [(file, ["-DTEST_INTERPRETER"]) for file in interpreter]
    jobs += [(file, ["-mcpu=cortex-a76"]) for file in listed("DYNAREC_ASM", root, "arm64")]
    jobs += [(file, [f"-DSTEP={step}"]) for step in range(4)
             for file in listed("DYNAREC_PASS", root, "arm64") + ["src/dynarec/dynarec_native_pass.c"]]
    jobs.append(("../../wowbox64.c", []))

    OBJECTS.mkdir(parents=True, exist_ok=True)
    stamp = " ".join(map(str, flags)) + COMMIT + "".join((HERE / f"wowbox64.{end}").read_text() for end in "hc")

    def build(job):
        file, extra = job
        out = OBJECTS / ("_".join([*file.split("/"), *extra]).replace("=", "") + ".o")
        note = out.with_suffix(".flags")
        now = stamp + hashlib.sha256((SOURCE / file).read_bytes()).hexdigest()
        if out.exists() and note.exists() and note.read_text() == now:
            return out, ""
        done = subprocess.run([tools / "clang", *flags, *extra, "-c", SOURCE / file, "-o", out], capture_output=True, text=True)
        if done.returncode == 0:
            note.write_text(now)
        return out, done.stderr if done.returncode else ""

    with ThreadPoolExecutor(int(os.environ.get("JOBS", 10))) as pool:
        results = list(pool.map(build, jobs))
    errors = [text for _, text in results if text]
    if errors:
        sys.exit("\n".join(errors[:6]) + f"\n{len(errors)} of {len(jobs)} files failed")

    libraries = []
    for name in ("ntdll", "wow64"):
        libraries.append(OBJECTS / f"lib{name}.a")
        subprocess.run([tools / "llvm-dlltool", "-m", "arm64", "-k", "-D", f"{name}.dll",
                        "-d", SOURCE / f"wine/{name}.def", "-l", libraries[-1]], check=True)
    dll = BUILD / "wowbox64.dll"
    names = OBJECTS / "objects.txt"
    names.write_text("\n".join(f'"{path.as_posix()}"' for path, _ in results))
    # Below 4 GB, because 32-bit programs jump into two of its pages.
    subprocess.run([tools / "ld.lld", "-m", "arm64pe", "--shared", "-Xlink=/ignore:4217", "--entry", "DllMainCRTStartup",
                    "--image-base", "0x4c0000", "-s", "-o", dll,
                    f"@{names}", SOURCE / "wine/wow64/wowbox64.def", *libraries], check=True)
    with open(dll, "r+b") as file:  # Wine only trusts its own libraries, which carry this mark.
        file.seek(64)
        file.write(b"Wine builtin DLL".ljust(32, b"\0"))
    return dll


if __name__ == "__main__":
    print(main(sys.argv[1]))
