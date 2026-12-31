"""Builds the two parts of Wine that make threads wait for each other, changed for Android.

Wine's server and ntdll.so come from the source that the packaged Wine 11.16 was built from.
quickwait.h explains the change. quicknames.h is a second one, which finds files faster, and giveback.h a third,
which returns freed memory to the phone. aside.h puts memory that a game does not use into a file.
Everything else in Wine stays as packaged.

Creates app/src/main/jniLibs/arm64-v8a/{libwineserver,libwinentdll}.so. The app puts the second one
in the place of the packaged ntdll.so. wine.py runs this too.
Run: python -I engine/quickwait.py
"""
import hashlib
import pathlib
import shutil
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
from winesource import VERSION, WineSource  # noqa: E402

WORK = HERE / "build/quickwait"
PROGRAMS = HERE.parent / "app/src/main/jniLibs/arm64-v8a"
NEEDED = r"server/|include/|dlls/ntdll/unix/|dlls/ntdll/\w+\.h$"
WINE = "/data/data/com.andropc.app/files/wine"
CACHE = "/data/data/com.andropc.app/cache"
SOCKETS = CACHE + "/.wine-%u"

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

#include "giveback.h"

static int get_inproc_alert_fd(void);

/* called once in every program, when it has found the server */
void map_inproc_objects(void)
{
    giveback_start();
    start_aside();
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


NAMES = r"""
/* AndroPC: the names of a folder are kept after they were read, see quicknames.h */
#define quick_fold ntdll_towupper
#define quick_wide(text, size, wide, most) ntdll_umbstowcs( text, size, wide, most )
#include "quicknames.h"

static pthread_mutex_t names_mutex = PTHREAD_MUTEX_INITIALIZER;

"""

FIND = """
    /* AndroPC: names that could be short ones, like PROGRA~1, are left to the search below */
    if (length < 5 || name[4] != '~')
    {
        enum quick_answer answer;

        mutex_lock( &names_mutex );
        answer = quick_find( root_fd, unix_name, name, length, unix_name + pos );
        mutex_unlock( &names_mutex );
        if (answer == QUICK_ABSENT) goto not_found;
        if (answer == QUICK_PRESENT)
        {
            unix_name[pos - 1] = '/';
            return STATUS_SUCCESS;
        }
    }
"""


ASIDE = r"""
/* AndroPC: memory that the program does not use goes into a file, see aside.h */
static void aside_lock(void) { mutex_lock( &virtual_mutex ); }
static void aside_unlock(void) { mutex_unlock( &virtual_mutex ); }
static size_t aside_plain( char *addr, size_t size );
#include "aside.h"

"""

ASIDE_PLAIN = r"""
/* AndroPC: only what the program itself has asked for. Never the stacks of a thread: Linux puts signals there. */
static size_t aside_plain( char *addr, size_t size )
{
    struct file_view *view = find_view( addr, 0 );
    struct thread_data *data;
    size_t done;

    if (!view || !is_view_valloc( view ) || force_exec_prot) return 0;
    if (view->protect & (VPROT_SYSTEM | VPROT_WRITEWATCH | VPROT_PLACEHOLDER | VPROT_FREE_PLACEHOLDER)) return 0;
    LIST_FOR_EACH_ENTRY( data, &teb_list, struct thread_data, entry )
    {
        const char *places[4] = { (char *)data, (char *)data->teb };
        unsigned int i;

        if (data->teb)
        {
            WOW_TEB *wow_teb = get_wow_teb( data->teb );

            places[2] = data->teb->DeallocationStack;
            if (wow_teb) places[3] = ULongToPtr( wow_teb->DeallocationStack );
        }
        for (i = 0; i < ARRAY_SIZE(places); i++)
            if (places[i] && places[i] >= (char *)view->base && places[i] < (char *)view->base + view->size) return 0;
    }
    size = min( size, (size_t)((char *)view->base + view->size - addr) );
    for (done = 0; done < size; done += host_page_size)
    {
        BYTE vprot = get_host_page_vprot( addr + done );

        if (vprot & (VPROT_EXEC | VPROT_WRITECOPY | VPROT_GUARD | VPROT_WRITEWATCH)) break;
        if (get_unix_prot( vprot ) != (PROT_READ | PROT_WRITE)) break;
    }
    return min( done, size );
}

/* called once in every program */
void start_aside(void)
{
    aside_begin( "@CACHE@" );
}

"""


CORES = r"""
/* AndroPC: how many cores the player has chosen for programs, or 0. Also makes this program use only those. */
static unsigned int chosen_cores(void)
{
    static unsigned int count;
    static int known;

    if (!known)
    {
        const char *text = getenv( "PLAYCREST_CORES" );
        const unsigned long mask = text ? strtoul( text, NULL, 16 ) : 0;
        cpu_set_t set;
        unsigned int i;

        CPU_ZERO( &set );
        for (i = 0; i < 8 * sizeof(mask); i++) if (mask >> i & 1) CPU_SET( i, &set );
        /* threads that are made later have the same */
        if (mask && !sched_setaffinity( 0, sizeof(set), &set )) count = __builtin_popcountl( mask );
        if (mask) fprintf( stderr, "Playcrest cores: %lx, %u of them\n", mask, count );
        known = 1;
    }
    return count;
}

"""


def edit(wine):
    for name in ("quickwait.h", "quicknames.h", "giveback.h", "aside.h"):
        shutil.copyfile(HERE / name, wine.path / "include" / name)
    find = "/***********************************************************************\n *           find_file_in_dir\n"
    slash = "    else unix_name[1] = 0;  /* keep the initial slash */\n"
    wine.change("dlls/ntdll/unix/file.c", (find, NAMES + find), (slash, slash + FIND))
    header = "#else /* NTSYNC_IOC_EVENT_READ */"
    footer = "#endif /* NTSYNC_IOC_EVENT_READ */"
    wine.between("server/inproc_sync.c", header, footer, SERVER)
    path = wine.path / "server/inproc_sync.c"
    text = path.read_text(encoding="utf-8")
    path.write_text(text[:text.index(footer) + len(footer)] + "\n", encoding="utf-8", newline="\n")
    wine.change("server/thread.c", (
        "        reply->handle = get_thread_id( current ) | 1; /* arbitrary token */\n"
        "        send_client_fd( current->process, fd, reply->handle );\n",
        "        reply->handle = fd;\n"), (
        # Old games tie their busiest thread to core 0. On a PC all cores are equal, but on a phone
        # core 0 is one of the slowest, so Android chooses the core.
        "        ret = sched_setaffinity( thread->unix_tid, sizeof(set), &set );\n",
        "        ret = 0;\n"))
    wine.between("dlls/ntdll/unix/sync.c", header, footer, PROGRAM)
    wine.change("dlls/ntdll/unix/sync.c", (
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
    wine.change("dlls/ntdll/unix/unix_private.h", (
        "extern int inproc_device_fd;\n",
        "extern int inproc_device_fd;\nextern void map_inproc_objects(void);\nextern void start_aside(void);\nextern void drop_inproc_object( int obj );\n"
        "/* AndroPC: bytes of memory that programs are told of at most, or 0 */\nstatic inline ULONG64 told_memory(void)\n{\n"
        "    const char *text = getenv( \"PLAYCREST_PC_MEMORY\" );\n    return text ? strtoull( text, NULL, 10 ) << 20 : 0;\n}\n"))
    # The player's choice of cores, as a mask of the phone's. Programs are told of so many cores as there are in it, and always of
    # the first ones: many take it for granted that the numbers of a PC's cores have no gaps.
    wine.change("dlls/ntdll/unix/system.c", (
        "void init_cpu_info(void)\n{\n    long num;\n", "void init_cpu_info(void)\n{\n    long num, most = chosen_cores();\n"), (
        "    peb->NumberOfProcessors = num;\n    init_cpu_model();\n",
        "    if (most && num > most) num = most;\n    peb->NumberOfProcessors = num;\n    init_cpu_model();\n"), (
        "static BOOL sysfs_parse_bitmap(const char *filename, ULONG_PTR *mask)\n{\n    FILE *f;\n",
        CORES + "static BOOL sysfs_parse_bitmap(const char *filename, ULONG_PTR *mask)\n{\n    const unsigned int most = chosen_cores();\n    FILE *f;\n"), (
        "    fclose( f );\n    return TRUE;\n}\n\n/* Helper function for counting number of elements in interval lists",
        "    fclose( f );\n    if (most) *mask &= ((ULONG_PTR)1 << most) - 1;\n    return TRUE;\n}\n\n/* Helper function for counting number of elements in interval lists"), (
        "            if (i > 8 * sizeof(ULONG_PTR)) break;\n", "            if (i > 8 * sizeof(ULONG_PTR) || (chosen_cores() && i >= chosen_cores())) break;\n"))
    # The server reads from Linux which cores a program may use. Those numbers are the phone's.
    wine.change("server/thread.c", (
        "    if (!mask) mask = ~(affinity_t)0;\n    return mask;\n", "    if (!mask || getenv( \"PLAYCREST_CORES\" )) mask = ~(affinity_t)0;\n    return mask;\n"))
    exec_start = "static inline int mprotect_exec( void *base, size_t size, int unix_prot )\n{\n"
    fault_start = "/***********************************************************************\n *           virtual_handle_fault\n"
    decommit = "    if (host_start < host_end) anon_mmap_fixed( host_start, host_end - host_start, PROT_NONE, 0 );\n"
    wine.change("dlls/ntdll/unix/virtual.c", (
        "/* mmap() anonymous memory at a fixed address */\n", ASIDE + "/* mmap() anonymous memory at a fixed address */\n"),
        (exec_start, exec_start + "    if (unix_prot & PROT_EXEC) aside_before_exec( base, size );\n"),
        (decommit, "    if (host_start < host_end) aside_forget( host_start, host_end - host_start );\n" + decommit),
        ("    if (!(view->protect & VPROT_SYSTEM)) unmap_area( view->base, view->size );\n",
         "    if (!(view->protect & VPROT_SYSTEM))\n    {\n        aside_forget( view->base, ROUND_SIZE( 0, view->size, host_page_mask ));\n"
         "        unmap_area( view->base, view->size );\n    }\n"),
        ("        else madvise( base, size, MADV_DONTNEED );\n",
         "        else\n        {\n            madvise( base, size, MADV_DONTNEED );\n            aside_reset( base, size );\n"
         "            mprotect_range( base, size, 0, 0 );\n        }\n"),
        (fault_start, ASIDE_PLAIN.replace("@CACHE@", CACHE) + fault_start),
        ("            if ((vprot & VPROT_WRITEWATCH) || is_write_watch_range( page, 1 ))\n",
         "            if ((vprot & VPROT_WRITEWATCH) || is_write_watch_range( page, 1 ) || aside_touched( page ))\n"))
    # A phone shares its memory with Android and the graphics chip, and has no 11 GB for a game. Large games take their buffers after what
    # Windows tells them. Where one was closed for that, the app has Windows tell of a PC with less.
    wine.change("dlls/ntdll/unix/virtual.c", (
        "        ULONG64 total = (ULONG64)sinfo.totalram * sinfo.mem_unit;\n",
        "        ULONG64 total = (ULONG64)sinfo.totalram * sinfo.mem_unit, most = told_memory();\n\n        if (most && total > most) total = most;\n"))
    wine.change("dlls/ntdll/unix/system.c", (
        "            if (mem_available) freeram = mem_available;\n",
        "            if (mem_available) freeram = mem_available;\n"
        "            if (told_memory() && totalram > told_memory())\n            {\n                totalram = told_memory();\n"
        "                freeram = min( freeram, totalram );\n            }\n"))
    # Linux refuses to write where a program could, for a moment. Wine tries again with the lock, but not everywhere.
    refused = "    if (ret != -1 || use_kernel_writewatch || errno != EFAULT) return ret;\n"
    wine.change("dlls/ntdll/unix/virtual.c", *(
        (f"    ssize_t ret = {call};\n" + refused, f"    ssize_t ret = {call};\n" + refused.replace(" || use_kernel_writewatch", ""))
        for call in ("read( fd, addr, size )", "pread( fd, addr, size, offset )", "recvmsg( fd, hdr, flags )")))
    wine.change("dlls/ntdll/unix/server.c", (
        "        if ((ret = read( reply_fd, buffer, size )) > 0)\n", "        if ((ret = virtual_locked_read( reply_fd, buffer, size )) > 0)\n"))
    wine.change("dlls/ntdll/unix/file.c", (
        "            result = pread( unix_handle, (char *)segments->Buffer + pos,\n",
        "            result = virtual_locked_pread( unix_handle, (char *)segments->Buffer + pos,\n"), (
        "            result = read( unix_handle, (char *)segments->Buffer + pos, min( length - pos, page_size - pos ) );\n",
        "            result = virtual_locked_read( unix_handle, (char *)segments->Buffer + pos, min( length - pos, page_size - pos ) );\n"))
    wine.change("dlls/ntdll/unix/thread.c", ("    close( data->alert_fd );\n", "    drop_inproc_object( data->alert_fd );\n"))
    tmp = "#ifdef __ANDROID__  /* there's no /tmp dir on Android */"
    wine.change("dlls/ntdll/unix/server.c", (
        "                assert( handle == reply->inproc_device );\n",
        "                assert( handle == reply->inproc_device );\n                map_inproc_objects();\n"),
        (tmp, "#if 0"), ('"/tmp/.wine-%u/server-', f'"{SOCKETS}/server-'))
    wine.change("server/request.c", (tmp, "#if 0"), ('"/tmp/.wine-%u"', f'"{SOCKETS}"'))
    for name in ("dlls/ntdll/unix/socket.c", "server/sock.c"):
        path = wine.path / name
        path.write_text(path.read_text(encoding="utf-8").replace("# ifdef SOL_IPX", "# if 0"), encoding="utf-8", newline="\n")
    (wine.path / "dlls/ntdll/unix/version.c").write_text(f'const char wine_build[] = "wine-{VERSION} (Hangover)";\n')


def main():
    wine = WineSource(WORK, NEEDED)
    edit(wine)
    wine.configure()
    folders = [f'-DBINDIR="{WINE}/bin"', f'-DLIBDIR="{WINE}/lib"', f'-DDATADIR="{WINE}/share"', '-DSYSTEMDLLPATH=""']
    wine.compile("server", ["-fPIE", *folders], ["-pie", "-fPIE"], "wineserver")
    wine.compile("dlls/ntdll/unix", ["-fPIC", "-DWINE_UNIX_LIB", "-D_NTSYSTEM_", "-D_ACRTIMP=", "-DWINBASEAPI=", *folders],
                ["-shared", "-Wl,-Bsymbolic", "-Wl,-soname,ntdll.so"], "ntdll.so")
    PROGRAMS.mkdir(parents=True, exist_ok=True)
    for name, packed in (("wineserver", "libwineserver.so"), ("ntdll.so", "libwinentdll.so")):
        shutil.copyfile(WORK / name, PROGRAMS / packed)
        print(name, (WORK / name).stat().st_size, hashlib.sha256((WORK / name).read_bytes()).hexdigest()[:16])


if __name__ == "__main__":
    main()
