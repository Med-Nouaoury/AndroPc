/* Gives a program its memory piece by piece, each at the moment when it is first touched.
 *
 * On a computer a game may ask for much more memory than it uses: what it never touches costs next to nothing there. The
 * phone's graphics driver takes everything at once. One game asked for a piece of 800 MB to bring data to the graphics chip
 * and had used 76 of them when the phone ran out of memory. So here a large piece is only a place first, without any memory
 * and closed to everyone. When a program touches a closed part, the processor calls our handler, the handler puts memory
 * there, and the program goes on without knowing. The chip reads zeros where nothing is yet, as it should in new memory.
 *
 * Linux itself does not call the handler when it is asked to write to such a place, as when a file is read straight into it:
 * it reports an error, or reads less. So Wine's calls for that go through here and open the place first.
 *
 * Part of the graphics driver (turnip.py), which says how a piece is made. later_test.c tests it without a chip. */
#ifndef PLAYCREST_LATER_H
#define PLAYCREST_LATER_H

#include <elf.h>
#include <errno.h>
#include <link.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#define LATER_PIECE ((size_t)1 << 20)
#define LATER_PLACES 512
#define LATER_AGAIN 2000 /* how often one address may be asked for again before the fault is someone else's */
#define LATER_RUN 16 /* pieces that are made as one at most */
#define LATER_JOINED UINT32_MAX /* such a piece was made as one with the piece before it */

struct later_place
{
    char     *start;
    size_t    size;
    size_t    given;    /* bytes that have memory now */
    void     *owner;    /* for later_give() */
    uint32_t *pieces;   /* what later_give() called each piece, 0 as long as there is none, or LATER_JOINED */
};

/* Makes a piece, for the chip and at this address for the processor. Returns a number that is not 0, or 0 if there is no
 * memory left. It is called from a signal handler, so it may only ask Linux for things. */
static uint32_t later_give( struct later_place *place, size_t offset, size_t size );

static struct
{
    char                busy;
    struct later_place *places[LATER_PLACES];
    int                 count;
    uintptr_t           lowest, highest;    /* outside of these nothing is ours; read without the lock */
    size_t              asked, given;       /* of all places that are there now */
    size_t              told_asked, told_given;
    uintptr_t           last;               /* the last address that was asked for although it has memory */
    uint32_t            again;
    struct sigaction    before;             /* whose handler comes after ours */
} later;

/* The lock is taken in a signal handler as well. So nobody who holds it may be interrupted, and it sleeps without pthread. */
static void later_lock( sigset_t *mask )
{
    sigset_t all;
    int turns = 0;

    sigfillset( &all );
    pthread_sigmask( SIG_BLOCK, &all, mask );
    while (__atomic_test_and_set( &later.busy, __ATOMIC_ACQUIRE ))
    {
        const struct timespec moment = { 0, 50000 };

        if (++turns < 50) sched_yield();
        else nanosleep( &moment, NULL );
    }
}

static void later_unlock( const sigset_t *mask )
{
    __atomic_clear( &later.busy, __ATOMIC_RELEASE );
    pthread_sigmask( SIG_SETMASK, mask, NULL );
}

/* With the lock. */
static struct later_place *later_find( uintptr_t address )
{
    int i;

    for (i = 0; i < later.count; i++)
        if (address - (uintptr_t)later.places[i]->start < later.places[i]->size) return later.places[i];
    return NULL;
}

/* For the report of a session: whenever there was never so much of one of them, by 64 MB. With the lock. */
static void later_tell(void)
{
    char line[96];
    int length;

    if (later.given < later.told_given + 64 * LATER_PIECE && later.asked < later.told_asked + 64 * LATER_PIECE) return;
    if (later.given > later.told_given) later.told_given = later.given;
    if (later.asked > later.told_asked) later.told_asked = later.asked;
    length = snprintf( line, sizeof(line), "Playcrest later: given %u of %u MB\n", (unsigned)(later.given >> 20), (unsigned)(later.asked >> 20) );
    if (length > 0 && write( STDERR_FILENO, line, (size_t)length ) < 0) return;
}

/* With the lock. */
static bool later_fill( struct later_place *place, size_t piece )
{
    const size_t offset = piece * LATER_PIECE;
    const size_t size = place->size - offset < LATER_PIECE ? place->size - offset : LATER_PIECE;

    if (place->pieces[piece]) return true;
    if (!(place->pieces[piece] = later_give( place, offset, size ))) return false;
    place->given += size;
    later.given += size;
    later_tell();
    return true;
}

/* A whole part at once, for memory that only the chip uses. Whoever asks for it knows what will be used of it, so nobody has to
 * touch it first, and what lies side by side is made as one. Returns false when there is no memory left. */
static bool later_fill_part( struct later_place *place, size_t offset, size_t size )
{
    const size_t last = (place->size - 1) / LATER_PIECE;
    size_t piece = offset / LATER_PIECE, end;
    sigset_t mask;
    bool fine = true;

    if (!size || offset >= place->size) return true;
    end = size > place->size - offset ? last + 1 : (offset + size - 1) / LATER_PIECE + 1;
    while (fine && piece < end)
    {
        size_t count = 0, bytes, i;

        later_lock( &mask );
        while (piece < end && place->pieces[piece]) piece++;
        while (piece + count < end && count < LATER_RUN && !place->pieces[piece + count]) count++;
        if (count)
        {
            bytes = place->size - piece * LATER_PIECE < count * LATER_PIECE ? place->size - piece * LATER_PIECE : count * LATER_PIECE;
            if ((fine = (place->pieces[piece] = later_give( place, piece * LATER_PIECE, bytes )) != 0))
            {
                for (i = 1; i < count; i++) place->pieces[piece + i] = LATER_JOINED;
                place->given += bytes;
                later.given += bytes;
                later_tell();
            }
        }
        later_unlock( &mask );
        piece += count;
    }
    return fine;
}

/* What was made for [offset]: its name, where in it that is, and how many bytes from there on belong to it. 0 if nothing is there. */
static uint32_t later_made( struct later_place *place, size_t offset, size_t *inside, size_t *size )
{
    const size_t pieces = (place->size + LATER_PIECE - 1) / LATER_PIECE;
    size_t first = offset / LATER_PIECE, after = first + 1;
    uint32_t name;
    sigset_t mask;

    later_lock( &mask );
    while (first && place->pieces[first] == LATER_JOINED) first--;
    name = place->pieces[first];
    while (after < pieces && place->pieces[after] == LATER_JOINED) after++;
    later_unlock( &mask );
    *inside = offset - first * LATER_PIECE;
    *size = (after * LATER_PIECE < place->size ? after * LATER_PIECE : place->size) - offset;
    return name;
}

static inline bool later_maybe( uintptr_t address, size_t size )
{
    const uintptr_t lowest = __atomic_load_n( &later.lowest, __ATOMIC_ACQUIRE );
    const uintptr_t highest = __atomic_load_n( &later.highest, __ATOMIC_ACQUIRE );

    return address < highest && (size > highest || address + size > lowest);
}

/* Whether the program may go on after a fault at this address. */
static bool later_touch( uintptr_t address )
{
    struct later_place *place;
    sigset_t mask;
    bool fine = false;

    if (!later_maybe( address, 1 )) return false;
    later_lock( &mask );
    if ((place = later_find( address )))
    {
        const size_t piece = (address - (uintptr_t)place->start) / LATER_PIECE;

        if (!place->pieces[piece]) fine = later_fill( place, piece );
        else
        {
            /* Another thread was faster. Or this is about something else, for example a program that is to run from there. */
            if (later.last != address) later.again = 0;
            later.last = address;
            fine = ++later.again < LATER_AGAIN;
        }
    }
    later_unlock( &mask );
    return fine;
}

/* Before Linux itself reads or writes there. */
static void later_open( const void *start, size_t size )
{
    uintptr_t at = (uintptr_t)start, end = at + size;
    struct later_place *place;
    sigset_t mask;

    if (!size || end < at || !later_maybe( at, size )) return;
    while (at < end)
    {
        /* One piece at a time, so that no other thread has to wait for all of a large file. */
        later_lock( &mask );
        if ((place = later_find( at )))
        {
            const size_t piece = (at - (uintptr_t)place->start) / LATER_PIECE;

            later_fill( place, piece );
            at = (uintptr_t)place->start + (piece + 1) * LATER_PIECE;
        }
        else
        {
            uintptr_t next = end;
            int i;

            for (i = 0; i < later.count; i++)
                if ((uintptr_t)later.places[i]->start > at && (uintptr_t)later.places[i]->start < next) next = (uintptr_t)later.places[i]->start;
            at = next;
        }
        later_unlock( &mask );
    }
}

static void later_fault( int signal, siginfo_t *info, void *context )
{
    const int error = errno;
    const bool fine = info->si_code > 0 && later_touch( (uintptr_t)info->si_addr );

    errno = error;
    if (fine) return;
    if (later.before.sa_flags & SA_SIGINFO) later.before.sa_sigaction( signal, info, context );
    else if (later.before.sa_handler != SIG_DFL && later.before.sa_handler != SIG_IGN) later.before.sa_handler( signal );
    else sigaction( SIGSEGV, &later.before, NULL ); /* it happens again right away, and then as if we had not been here */
}

static ssize_t later_read( int file, void *to, size_t size )
{
    later_open( to, size );
    return read( file, to, size );
}

static ssize_t later_pread( int file, void *to, size_t size, off_t offset )
{
    later_open( to, size );
    return pread( file, to, size, offset );
}

static ssize_t later_write( int file, const void *from, size_t size )
{
    later_open( from, size );
    return write( file, from, size );
}

static ssize_t later_pwrite( int file, const void *from, size_t size, off_t offset )
{
    later_open( from, size );
    return pwrite( file, from, size, offset );
}

static ssize_t later_recvmsg( int socket, struct msghdr *message, int flags )
{
    size_t i;

    for (i = 0; i < (size_t)message->msg_iovlen; i++) later_open( message->msg_iov[i].iov_base, message->msg_iov[i].iov_len );
    return recvmsg( socket, message, flags );
}

static ssize_t later_sendmsg( int socket, const struct msghdr *message, int flags )
{
    size_t i;

    for (i = 0; i < (size_t)message->msg_iovlen; i++) later_open( message->msg_iov[i].iov_base, message->msg_iov[i].iov_len );
    return sendmsg( socket, message, flags );
}

static const struct { const char *name; void *ours; bool needed; } later_calls[] =
{
    { "read", (void *)later_read, true }, { "pread", (void *)later_pread, true }, { "write", (void *)later_write, true },
    { "pwrite", (void *)later_pwrite, true }, { "recvmsg", (void *)later_recvmsg, false }, { "sendmsg", (void *)later_sendmsg, false },
};

/* Puts our calls into Wine's library in place of Android's: a library finds every function of another one through a table of its
 * own, which Android fills when it loads it. Returns 1 when all that are needed are in place, to end the search. */
static int later_put_calls( struct dl_phdr_info *library, size_t size, void *unused )
{
    const ElfW(Dyn) *entry = NULL;
    const ElfW(Sym) *symbols = NULL;
    const ElfW(Rela) *slots = NULL;
    const char *names = NULL;
    const uintptr_t page = (uintptr_t)sysconf( _SC_PAGESIZE );
    size_t soname = 0, slots_size = 0, i, j;
    uintptr_t closed = 0, closed_end = 0;
    unsigned int done = 0, needed = 0;

    (void)size;
    (void)unused;
    for (i = 0; i < library->dlpi_phnum; i++)
    {
        const ElfW(Phdr) *part = &library->dlpi_phdr[i];

        if (part->p_type == PT_DYNAMIC) entry = (const ElfW(Dyn) *)(library->dlpi_addr + part->p_vaddr);
        if (part->p_type == PT_GNU_RELRO)
        {
            closed = library->dlpi_addr + part->p_vaddr;
            closed_end = closed + part->p_memsz;
        }
    }
    for (; entry && entry->d_tag != DT_NULL; entry++)
    {
        if (entry->d_tag == DT_SONAME) soname = entry->d_un.d_val;
        if (entry->d_tag == DT_STRTAB) names = (const char *)(library->dlpi_addr + entry->d_un.d_ptr);
        if (entry->d_tag == DT_SYMTAB) symbols = (const ElfW(Sym) *)(library->dlpi_addr + entry->d_un.d_ptr);
        if (entry->d_tag == DT_JMPREL) slots = (const ElfW(Rela) *)(library->dlpi_addr + entry->d_un.d_ptr);
        if (entry->d_tag == DT_PLTRELSZ) slots_size = entry->d_un.d_val;
    }
    if (!soname || !names || !symbols || !slots || strcmp( names + soname, "ntdll.so" )) return 0;

    for (j = 0; j < sizeof(later_calls) / sizeof(later_calls[0]); j++) needed |= (unsigned int)later_calls[j].needed << j;
    for (i = 0; i < slots_size / sizeof(*slots); i++)
    {
        const char *name = names + symbols[slots[i].r_info >> 32].st_name;
        void **slot = (void **)(library->dlpi_addr + slots[i].r_offset);
        char *first = (char *)((uintptr_t)slot & ~(page - 1));

        for (j = 0; j < sizeof(later_calls) / sizeof(later_calls[0]); j++)
        {
            if (strcmp( name, later_calls[j].name )) continue;
            if (mprotect( first, page, PROT_READ | PROT_WRITE )) continue;
            __atomic_store_n( slot, later_calls[j].ours, __ATOMIC_RELEASE );
            /* Only what Android closes for good after loading is closed again: other things may lie next to the table. */
            if ((uintptr_t)first >= closed && (uintptr_t)first + page <= closed_end) mprotect( first, page, PROT_READ );
            done |= 1u << j;
        }
    }
    return (done & needed) == needed;
}

static pthread_once_t later_once = PTHREAD_ONCE_INIT;
static bool later_works;

static void later_begin(void)
{
    struct sigaction ours;

    if (!dl_iterate_phdr( later_put_calls, NULL )) return;
    if (sigaction( SIGSEGV, NULL, &later.before )) return;
    memset( &ours, 0, sizeof(ours) );
    ours.sa_sigaction = later_fault;
    /* What the other one relies on. It is called from ours. */
    ours.sa_mask = later.before.sa_mask;
    ours.sa_flags = SA_SIGINFO | SA_ONSTACK | (later.before.sa_flags & (SA_RESTART | SA_NODEFER));
    later_works = !sigaction( SIGSEGV, &ours, NULL );
}

/* With the lock. */
static void later_measure(void)
{
    uintptr_t lowest = UINTPTR_MAX, highest = 0;
    int i;

    for (i = 0; i < later.count; i++)
    {
        const uintptr_t start = (uintptr_t)later.places[i]->start, end = start + later.places[i]->size;

        if (start < lowest) lowest = start;
        if (end > highest) highest = end;
    }
    __atomic_store_n( &later.lowest, lowest, __ATOMIC_RELEASE );
    __atomic_store_n( &later.highest, highest, __ATOMIC_RELEASE );
}

/* A new place, or NULL if it has to be done the usual way. [size] is in whole pages. */
static struct later_place *later_add( size_t size, void *owner )
{
    struct later_place *place;
    sigset_t mask;
    void *start;
    bool added;

    pthread_once( &later_once, later_begin );
    if (!later_works || !size) return NULL;
    if (!(place = (struct later_place *)calloc( 1, sizeof(*place) ))) return NULL;
    place->pieces = (uint32_t *)calloc( (size + LATER_PIECE - 1) / LATER_PIECE, sizeof(*place->pieces) );
    start = mmap( NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0 );
    place->start = (char *)start;
    place->size = size;
    place->owner = owner;
    if (place->pieces && start != MAP_FAILED)
    {
        later_lock( &mask );
        if ((added = later.count < LATER_PLACES))
        {
            later.places[later.count++] = place;
            later.asked += size;
            later_measure();
            later_tell();
        }
        later_unlock( &mask );
        if (added) return place;
    }
    if (start != MAP_FAILED) munmap( start, size );
    free( place->pieces );
    free( place );
    return NULL;
}

/* Nobody uses it any more. What later_give() made is still in place->pieces, for the caller, who frees both. */
static void later_remove( struct later_place *place )
{
    sigset_t mask;
    int i;

    later_lock( &mask );
    for (i = 0; i < later.count; i++)
        if (later.places[i] == place) later.places[i] = later.places[--later.count];
    later.asked -= place->size;
    later.given -= place->given;
    later_measure();
    later_unlock( &mask );
    munmap( place->start, place->size );
}

#endif
