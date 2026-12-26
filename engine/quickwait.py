"""Builds the two parts of Wine that make threads wait for each other, changed for Android.

Wine's server and ntdll.so come from the source that the packaged Wine 11.16 was built from.
quickwait.h explains the change. Everything else in Wine stays as packaged.

Creates app/src/main/jniLibs/arm64-v8a/{libwineserver,libwinentdll}.so. The app puts the second one
in the place of the packaged ntdll.so. wine.py runs this too.
Run: python -I engine/quickwait.py
"""
import concurrent.futures as cf
import glob
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
WORK = HERE / "build/quickwait"
PROGRAMS = HERE.parent / "app/src/main/jniLibs/arm64-v8a"
SOURCE = WORK / "source"
VERSION = "11.16"
URL = f"https://github.com/AndreRH/wine/archive/refs/tags/hangover-{VERSION}.tar.gz"
DIGEST = "21e4dd77a9d1d4897194d5751e03a5fc6cdec4390889ad6a652b87d05aa0bb4d"
NEEDED = re.compile(r"server/|include/|dlls/ntdll/unix/|dlls/ntdll/\w+\.h$")
WINE = "/data/data/com.andropc.app/files/wine"
SOCKETS = "/data/data/com.andropc.app/cache/.wine-%u"


def tool(name):
    sdk = os.environ.get("ANDROID_HOME") or os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
    return sorted(glob.glob(sdk + "/ndk/*/toolchains/llvm/prebuilt/*/bin/" + name))[-1]


CLANG = tool("clang.exe") if os.name == "nt" else tool("clang")
TARGET = "--target=aarch64-linux-android30"


def unpack():
    archive = WORK / "wine.tar.gz"
    if not archive.exists():
        archive.write_bytes(urllib.request.urlopen(URL, timeout=100).read())
    if hashlib.sha256(archive.read_bytes()).hexdigest() != DIGEST:
        archive.unlink()
        sys.exit("wrong checksum: Wine's source")
    shutil.rmtree(SOURCE, ignore_errors=True)
    with tarfile.open(archive) as tar:
        for m in tar:
            name = m.name.partition("/")[2]
            if m.isfile() and NEEDED.match(name):
                target = SOURCE / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(tar.extractfile(m).read())


def change(name, *pairs):
    path = SOURCE / name
    text = path.read_text(encoding="utf-8")
    for old, new in pairs:
        assert text.count(old) == 1, (name, old, text.count(old))
        text = text.replace(old, new)
    path.write_text(text, encoding="utf-8", newline="\n")


def between(name, start, end, new):
    path = SOURCE / name
    text = path.read_text(encoding="utf-8")
    assert text.count(start) == 1 and text.count(end) == 1, name
    path.write_text(text[:text.index(start) + len(start)] + "\n" + new + "\n" + text[text.index(end):],
                    encoding="utf-8", newline="\n")


SERVER = r"""
/* AndroPC: the objects live in memory shared with every program, see quickwait.h */
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include "quickwait.h"

struct inproc_sync
{
    struct object          obj;  /* object header */
    enum inproc_sync_type  type;
    unsigned int           index;
    struct list            entry;
};

static struct list inproc_mutexes = LIST_INIT( inproc_mutexes );

/* objects that the server is done with; a program may still be waiting for one */
static unsigned int *retired;
static unsigned int retired_first, retired_count, retired_size, next_index = 1;

static void inproc_sync_dump( struct object *obj, int verbose );
static int inproc_sync_signal( struct object *obj, unsigned int access, int signal );
static void inproc_sync_destroy( struct object *obj );

static const struct object_ops inproc_sync_ops =
{
    .size    = sizeof(struct inproc_sync),
    .type    = &no_type,
    .dump    = inproc_sync_dump,
    .signal  = inproc_sync_signal,
    .destroy = inproc_sync_destroy,
};

int get_inproc_device_fd(void)
{
    static int fd = -2;

    if (fd == -2)
    {
        const char *slow = getenv( "ANDROPC_SLOW_WAIT" );

        fd = -1;
        if (slow && *slow == '1') return fd;
        if ((fd = memfd_create( "quickwait", MFD_CLOEXEC )) == -1) return fd;
        if (ftruncate( fd, QUICK_SIZE ) || quick_map( fd ))
        {
            close( fd );
            fd = -1;
        }
    }
    return fd;
}

static void retire( unsigned int index )
{
    if (retired_count == retired_size)
    {
        unsigned int i, size = retired_size ? retired_size * 2 : 1024, *bigger;

        if (!(bigger = malloc( size * sizeof(*bigger) ))) return;
        for (i = 0; i < retired_count; i++) bigger[i] = retired[(retired_first + i) % retired_size];
        free( retired );
        retired = bigger;
        retired_size = size;
        retired_first = 0;
    }
    retired[(retired_first + retired_count++) % retired_size] = index;
}

static unsigned int find_free_index(void)
{
    unsigned int i;

    for (i = 0; i < 8 && retired_count > 64; i++)
    {
        unsigned int index = retired[retired_first];

        retired_first = (retired_first + 1) % retired_size;
        retired_count--;
        if (!atomic_load( &quick_objects[index].users )) return index;
        retire( index );
    }
    return next_index < QUICK_COUNT ? next_index++ : 0;
}

static struct inproc_sync *create_inproc_sync( enum inproc_sync_type type, enum quick_kind kind,
                                               unsigned int state, unsigned int limit )
{
    struct inproc_sync *sync;
    struct quick_object *object;

    if (!(sync = alloc_object( &inproc_sync_ops ))) return NULL;
    sync->type = type;
    list_init( &sync->entry );
    if (!(sync->index = find_free_index()))
    {
        set_error( STATUS_TOO_MANY_OPENED_FILES );
        release_object( sync );
        return NULL;
    }
    object = &quick_objects[sync->index];
    memset( object, 0, sizeof(*object) );
    atomic_store( &object->state, state );
    atomic_store( &object->limit, limit );
    atomic_store( &object->users, 1 );
    atomic_store( &object->kind, kind );
    return sync;
}

struct inproc_sync *create_inproc_internal_sync( int manual, int signaled )
{
    return create_inproc_sync( INPROC_SYNC_INTERNAL, manual ? QUICK_MANUAL_EVENT : QUICK_AUTO_EVENT, !!signaled, 0 );
}

struct inproc_sync *create_inproc_event_sync( int manual, int signaled )
{
    return create_inproc_sync( INPROC_SYNC_EVENT, manual ? QUICK_MANUAL_EVENT : QUICK_AUTO_EVENT, !!signaled, 0 );
}

struct inproc_sync *create_inproc_mutex_sync( thread_id_t owner, unsigned int count )
{
    struct inproc_sync *mutex = create_inproc_sync( INPROC_SYNC_MUTEX, QUICK_MUTEX, count ? owner : 0, count );

    if (mutex) list_add_tail( &inproc_mutexes, &mutex->entry );
    return mutex;
}

struct inproc_sync *create_inproc_semaphore_sync( unsigned int initial, unsigned int max )
{
    return create_inproc_sync( INPROC_SYNC_SEMAPHORE, QUICK_SEMAPHORE, initial, max );
}

static void inproc_sync_dump( struct object *obj, int verbose )
{
    struct inproc_sync *sync = (struct inproc_sync *)obj;
    assert( obj->ops == &inproc_sync_ops );
    fprintf( stderr, "Inproc sync type=%d, index=%u\n", sync->type, sync->index );
}

void signal_inproc_sync( struct inproc_sync *sync )
{
    if (debug_level) fprintf( stderr, "set_inproc_event %u\n", sync->index );
    quick_set( &quick_objects[sync->index] );
}

void reset_inproc_sync( struct inproc_sync *sync )
{
    if (debug_level) fprintf( stderr, "reset_inproc_event %u\n", sync->index );
    quick_reset( &quick_objects[sync->index] );
}

static int inproc_sync_signal( struct object *obj, unsigned int access, int signal )
{
    struct inproc_sync *sync = (struct inproc_sync *)obj;
    assert( obj->ops == &inproc_sync_ops );

    assert( sync->type == INPROC_SYNC_INTERNAL || sync->type == INPROC_SYNC_EVENT ); /* never called for mutex / semaphore */
    assert( signal == 0 || signal == 1 ); /* never called from signal_object */

    if (signal) signal_inproc_sync( sync );
    else reset_inproc_sync( sync );
    return 1;
}

static void inproc_sync_destroy( struct object *obj )
{
    struct inproc_sync *sync = (struct inproc_sync *)obj;
    assert( obj->ops == &inproc_sync_ops );
    list_remove( &sync->entry );
    if (!sync->index) return;
    atomic_fetch_sub( &quick_objects[sync->index].users, 1 );
    retire( sync->index );
}

void abandon_inproc_mutexes( thread_id_t tid )
{
    struct inproc_sync *mutex;

    LIST_FOR_EACH_ENTRY( mutex, &inproc_mutexes, struct inproc_sync, entry )
    {
        struct quick_object *object = &quick_objects[mutex->index];

        if (atomic_load( &object->state ) != tid) continue;
        atomic_store( &object->abandoned, 1 );
        atomic_store( &object->limit, 0 );
        atomic_store( &object->state, 0 );
        quick_wake( object, 1 );
    }
}

/* The program that gets the number also counts as a user, until it subtracts itself. */
static unsigned int share( struct inproc_sync *sync )
{
    atomic_fetch_add( &quick_objects[sync->index].users, 1 );
    return sync->index;
}

int get_inproc_sync_fd( struct inproc_sync *sync )
{
    return sync ? (int)share( sync ) : -1;
}

DECL_HANDLER(get_inproc_sync_fd)
{
    struct object *obj, *sync;

    if (!(obj = get_handle_obj( current->process, req->handle, 0, NULL ))) return;

    reply->access = get_handle_access( current->process, req->handle );

    if ((sync = get_obj_sync( obj )))
    {
        if (sync->ops == &inproc_sync_ops)
            reply->type = ((struct inproc_sync *)sync)->type | share( (struct inproc_sync *)sync ) << 8;
        else
            set_error( STATUS_NOT_IMPLEMENTED );
        release_object( sync );
    }
    else set_error( STATUS_NOT_IMPLEMENTED );

    release_object( obj );
}
"""

PROGRAM = r"""
/* AndroPC: the objects live in memory shared with the server, see quickwait.h.
 * What the rest of this file calls the "fd" of an object is its number there. */
#include "quickwait.h"

static int get_inproc_alert_fd(void);

void map_inproc_objects(void)
{
    if (quick_map( inproc_device_fd ))
    {
        ERR( "cannot share waiting objects with the server: %s\n", strerror( errno ));
        abort();
    }
}

void drop_inproc_object( int obj )
{
    if (obj > 0) atomic_fetch_sub( &quick_objects[obj].users, 1 );
}

static NTSTATUS linux_release_semaphore_obj( int obj, ULONG count, ULONG *prev_count )
{
    unsigned int before;

    if (quick_release_semaphore( &quick_objects[obj], count, &before )) return STATUS_SEMAPHORE_LIMIT_EXCEEDED;
    if (prev_count) *prev_count = before;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_query_semaphore_obj( int obj, SEMAPHORE_BASIC_INFORMATION *info )
{
    info->CurrentCount = atomic_load( &quick_objects[obj].state );
    info->MaximumCount = atomic_load( &quick_objects[obj].limit );
    return STATUS_SUCCESS;
}

static NTSTATUS linux_set_event_obj( int obj, LONG *prev_state )
{
    unsigned int prev = quick_set( &quick_objects[obj] );
    if (prev_state) *prev_state = prev;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_reset_event_obj( int obj, LONG *prev_state )
{
    unsigned int prev = quick_reset( &quick_objects[obj] );
    if (prev_state) *prev_state = prev;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_pulse_event_obj( int obj, LONG *prev_state )
{
    unsigned int prev = quick_pulse( &quick_objects[obj] );
    if (prev_state) *prev_state = prev;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_query_event_obj( int obj, EVENT_BASIC_INFORMATION *info )
{
    struct quick_object *object = &quick_objects[obj];

    info->EventType = object->kind == QUICK_MANUAL_EVENT ? NotificationEvent : SynchronizationEvent;
    info->EventState = atomic_load( &object->state ) & 1;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_release_mutex_obj( int obj, LONG *prev_count )
{
    unsigned int before;

    if (quick_release_mutex( &quick_objects[obj], GetCurrentThreadId(), &before )) return STATUS_MUTANT_NOT_OWNED;
    if (prev_count) *prev_count = 1 - (LONG)before;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_query_mutex_obj( int obj, MUTANT_BASIC_INFORMATION *info )
{
    struct quick_object *object = &quick_objects[obj];
    unsigned int owner = atomic_load( &object->state );

    info->AbandonedState = !owner && atomic_load( &object->abandoned );
    info->OwnedByCaller = owner == GetCurrentThreadId();
    info->CurrentCount = owner ? 1 - (LONG)atomic_load( &object->limit ) : 1;
    return STATUS_SUCCESS;
}

static NTSTATUS linux_wait_objs( int device, DWORD count, const int *objs, WAIT_TYPE type,
                                 int alert_fd, const LARGE_INTEGER *timeout )
{
    struct quick_wait wait = { .objects = objs, .count = count, .all = type == WaitAll && count > 1,
                               .own = alert_fd > 0 ? alert_fd : 0, .thread = GetCurrentThreadId() };
    int ret;

    if (!timeout || timeout->QuadPart == TIMEOUT_INFINITE) wait.deadline = UINT64_MAX;
    else if (timeout->QuadPart)
    {
        /* negative: from now on; positive: a date */
        LONGLONG left = -timeout->QuadPart;

        if (left < 0) left = timeout->QuadPart - SECS_1601_TO_1970 * TICKSPERSEC - (LONGLONG)(quick_now( CLOCK_REALTIME ) / 100);
        if (left > INT64_MAX / 200) wait.deadline = UINT64_MAX;
        else if (left > 0) wait.deadline = quick_now( CLOCK_MONOTONIC ) + (uint64_t)left * 100;
    }

    ret = quick_wait( &wait, get_inproc_alert_fd );

    if (ret == ETIMEDOUT) return STATUS_TIMEOUT;
    if (!ret && wait.index == count)
    {
        static const LARGE_INTEGER timeout;

        ret = server_wait( NULL, 0, SELECT_INTERRUPTIBLE | SELECT_ALERTABLE, &timeout );
        assert( ret == STATUS_USER_APC );
        return ret;
    }
    return (ret == EOWNERDEAD ? STATUS_ABANDONED : 0) + (type != WaitAll ? wait.index : 0);
}
"""


def edit():
    shutil.copyfile(HERE / "quickwait.h", SOURCE / "include/quickwait.h")
    header = "#else /* NTSYNC_IOC_EVENT_READ */"
    footer = "#endif /* NTSYNC_IOC_EVENT_READ */"
    between("server/inproc_sync.c", header, footer, SERVER)
    path = SOURCE / "server/inproc_sync.c"
    text = path.read_text(encoding="utf-8")
    path.write_text(text[:text.index(footer) + len(footer)] + "\n", encoding="utf-8", newline="\n")
    change("server/thread.c", (
        "        reply->handle = get_thread_id( current ) | 1; /* arbitrary token */\n"
        "        send_client_fd( current->process, fd, reply->handle );\n",
        "        reply->handle = fd;\n"), (
        # Old games tie their busiest thread to core 0. On a PC all cores are equal, but on a phone
        # core 0 is one of the slowest, so Android chooses the core.
        "        ret = sched_setaffinity( thread->unix_tid, sizeof(set), &set );\n",
        "        ret = 0;\n"))
    between("dlls/ntdll/unix/sync.c", header, footer, PROGRAM)
    change("dlls/ntdll/unix/sync.c", (
        "    if (!ref) close( fd );\n", "    if (!ref) drop_inproc_object( fd );\n"), (
        "            obj_handle_t fd_handle;\n", ""), (
        "            sync->fd = wine_server_receive_fd( &fd_handle );\n"
        "            assert( wine_server_ptr_handle(fd_handle) == handle );\n",
        "            sync->fd = (unsigned int)reply->type >> 8;\n"), (
        "            sync->type = reply->type;\n", "            sync->type = reply->type & 0xff;\n"), (
        "    obj_handle_t token;\n    sigset_t sigset;\n    int fd;\n", "    sigset_t sigset;\n    int fd;\n"), (
        "            {\n                data->alert_fd = fd = wine_server_receive_fd( &token );\n"
        "                assert( token == reply->handle );\n            }\n",
        "                data->alert_fd = fd = reply->handle;\n"))
    change("dlls/ntdll/unix/unix_private.h", (
        "extern int inproc_device_fd;\n",
        "extern int inproc_device_fd;\nextern void map_inproc_objects(void);\nextern void drop_inproc_object( int obj );\n"))
    change("dlls/ntdll/unix/thread.c", ("    close( data->alert_fd );\n", "    drop_inproc_object( data->alert_fd );\n"))
    tmp = "#ifdef __ANDROID__  /* there's no /tmp dir on Android */"
    change("dlls/ntdll/unix/server.c", (
        "                assert( handle == reply->inproc_device );\n",
        "                assert( handle == reply->inproc_device );\n                map_inproc_objects();\n"),
        (tmp, "#if 0"), ('"/tmp/.wine-%u/server-', f'"{SOCKETS}/server-'))
    change("server/request.c", (tmp, "#if 0"), ('"/tmp/.wine-%u"', f'"{SOCKETS}"'))
    for name in ("dlls/ntdll/unix/socket.c", "server/sock.c"):
        path = SOURCE / name
        path.write_text(path.read_text(encoding="utf-8").replace("# ifdef SOL_IPX", "# if 0"), encoding="utf-8", newline="\n")
    (SOURCE / "dlls/ntdll/unix/version.c").write_text(f'const char wine_build[] = "wine-{VERSION} (Hangover)";\n')


def compiles(text):
    return not subprocess.run([CLANG, TARGET, "-D_GNU_SOURCE", "-Werror", "-fsyntax-only", "-xc", "-"], input=text,
                              text=True, capture_output=True).returncode


MEMBERS = {  # setting: (header, struct, member)
    "HAVE_SIGINFO_T_SI_FD": ("signal.h", "siginfo_t", "si_fd"),
    "HAVE_SG_IO_HDR_T_INTERFACE_ID": ("scsi/sg.h", "sg_io_hdr_t", "interface_id"),
    "HAVE_STRUCT_MTGET_MT_BLKSIZ": ("sys/mtio.h", "struct mtget", "mt_blksiz"),
    "HAVE_STRUCT_MTGET_MT_GSTAT": ("sys/mtio.h", "struct mtget", "mt_gstat"),
    "HAVE_STRUCT_MTGET_MT_BLKNO": ("sys/mtio.h", "struct mtget", "mt_blkno"),
    "HAVE_STRUCT_IN6_PKTINFO_IPI6_ADDR": ("netinet/in.h", "struct in6_pktinfo", "ipi6_addr"),
    "HAVE_STRUCT_SOCKADDR_IN6_SIN6_SCOPE_ID": ("netinet/in.h", "struct sockaddr_in6", "sin6_scope_id"),
    "HAVE_STRUCT_SOCKADDR_UN_SUN_LEN": ("sys/un.h", "struct sockaddr_un", "sun_len"),
    "HAVE_STRUCT_SYSINFO_MEM_UNIT": ("sys/sysinfo.h", "struct sysinfo", "mem_unit"),
    "HAVE_STRUCT_SYSINFO_TOTALRAM": ("sys/sysinfo.h", "struct sysinfo", "totalram"),
    **{f"HAVE_STRUCT_STAT_{m.upper()}": ("sys/stat.h", "struct stat", m) for m in (
        "st_atim", "st_mtim", "st_ctim", "st_birthtim", "st_birthtime", "st_atimespec", "st_mtimespec",
        "st_ctimespec", "st_birthtimespec", "__st_birthtim", "__st_birthtime")},
}
# Compiler builtins; and headers that Wine's configure would find but the packaged build leaves out.
YES = {"HAVE___CLEAR_CACHE", "HAVE_CLOCK_GETTIME", "HAVE_SCHED_SETAFFINITY"}
NO = {"HAVE_LINUX_NTSYNC_H", "HAVE_LINUX_USERFAULTFD_H", "HAVE_SYS_INOTIFY_H", "HAVE_WINE_PRELOADER"}


def configure():
    """Finds out what Android offers, as Wine's own configure script does on Linux."""
    text = (SOURCE / "include/config.h.in").read_text(encoding="utf-8")
    names = re.findall(r"^#undef (\w+)$", text, re.M)
    headers = dict((m[1], m[0]) for m in re.findall(r"Define to 1 if you have the <([^>]+)> header file[^*]*\*/\n#undef (\w+)", text))
    functions = dict((m[1], m[0]) for m in re.findall(r"Define to 1 if you have the `?'?(\w+)' function[^*]*\*/\n#undef (\w+)", text))
    root = pathlib.Path(CLANG).parents[1] / "sysroot/usr/lib/aarch64-linux-android/30"
    known = set()
    for library in ("libc.so", "libm.so", "libdl.so"):
        out = subprocess.run([tool("llvm-nm*"), "-D", "--defined-only", str(root / library)], capture_output=True, text=True, check=True).stdout
        known |= {line.split()[-1].split("@")[0] for line in out.splitlines()}
    probe = "".join(f"#if __has_include(<{h}>)\nfound {n}\n#endif\n" for n, h in headers.items())
    out = subprocess.run([CLANG, TARGET, "-E", "-P", "-xc", "-"], input=probe, text=True, capture_output=True, check=True).stdout
    have = set(re.findall(r"^found (\w+)$", out, re.M)) | YES | {n for n, f in functions.items() if f in known}
    with cf.ThreadPoolExecutor(6) as pool:
        tests = {n: pool.submit(compiles, f"#include <stddef.h>\n#include <sys/types.h>\n#include <{h}>\nstatic {s} x; void *f(void) {{ return (void *)&x.{m}; }}\n")
                 for n, (h, s, m) in MEMBERS.items()}
        have |= {n for n, t in tests.items() if t.result()}
    have -= NO
    lines = [f"#define {n} 1" for n in names if n in have]
    lines += ['#define EXEEXT ""', '#define PACKAGE_NAME "Wine"', f'#define PACKAGE_VERSION "{VERSION}"',
              f'#define PACKAGE_STRING "Wine {VERSION}"', "#define _GNU_SOURCE 1", "#define MAJOR_IN_SYSMACROS 1"]
    (SOURCE / "include/config.h").write_text("#define __WINE_CONFIG_H\n" + "\n".join(lines) + "\n")
    print(len(lines), "settings")


def compile_all(folder, flags, link, target):
    objects = WORK / "objects" / target
    shutil.rmtree(objects, ignore_errors=True)
    objects.mkdir(parents=True)
    common = [CLANG, TARGET, "-O2", "-g0", "-pipe", "-fvisibility=hidden", "-fno-stack-protector", "-fno-strict-aliasing",
              "-include", "stdarg.h", "-w", "-Werror=implicit-function-declaration", "-Werror=int-conversion", "-Werror=incompatible-pointer-types",
              f"-I{SOURCE / folder}", f"-I{SOURCE / 'dlls/ntdll'}", f"-I{SOURCE / 'include'}", "-D__WINESRC__", *flags]

    def one(source):
        result = subprocess.run([*common, "-c", str(source), "-o", str(objects / (source.stem + ".o"))], capture_output=True, text=True)
        return result.stderr if result.returncode else ""

    with cf.ThreadPoolExecutor(6) as pool:
        errors = [e for e in pool.map(one, sorted((SOURCE / folder).glob("*.c"))) if e]
    if errors:
        sys.exit("\n".join(e[:1500] for e in errors[:8]) + f"\n{len(errors)} files failed")
    subprocess.run([CLANG, TARGET, *link, "-s", "-Wl,-z,defs", "-Wl,-z,max-page-size=16384", "-Wl,--rosegment",
                    *map(str, sorted(objects.glob("*.o"))), "-ldl", "-lm", "-o", str(WORK / target)], check=True)


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    unpack()
    edit()
    configure()
    folders = [f'-DBINDIR="{WINE}/bin"', f'-DLIBDIR="{WINE}/lib"', f'-DDATADIR="{WINE}/share"', '-DSYSTEMDLLPATH=""']
    compile_all("server", ["-fPIE", *folders], ["-pie", "-fPIE"], "wineserver")
    compile_all("dlls/ntdll/unix", ["-fPIC", "-DWINE_UNIX_LIB", "-D_NTSYSTEM_", "-D_ACRTIMP=", "-DWINBASEAPI=", *folders],
                ["-shared", "-Wl,-Bsymbolic", "-Wl,-soname,ntdll.so"], "ntdll.so")
    PROGRAMS.mkdir(parents=True, exist_ok=True)
    for name, packed in (("wineserver", "libwineserver.so"), ("ntdll.so", "libwinentdll.so")):
        shutil.copyfile(WORK / name, PROGRAMS / packed)
        print(name, (WORK / name).stat().st_size, hashlib.sha256((WORK / name).read_bytes()).hexdigest()[:16])


if __name__ == "__main__":
    main()
