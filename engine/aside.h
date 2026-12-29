/* Puts memory that a game has not used for a while into a file.
 *
 * When a phone runs short of memory, Android packs what programs do not use. That works well for its own apps, but a large
 * game holds gigabytes that hardly get smaller, and Android can put them nowhere else: a phone has no swap file. In eight
 * minutes of God of War, 3.6 GB of the game were packed that way and still took about 1.5 GB, while the game asked for
 * less than 100 pages of it per second. Then Android closed the game for lack of memory.
 *
 * A file that is mapped as private memory can do what is missing. Android drops its pages when it needs room, and reads
 * them back when the program does; what the program writes becomes ordinary memory again, by itself. So a thread looks for
 * memory that was packed at two rounds in a row, copies it to a file that nobody else sees, and puts the file in its place.
 *
 * The program goes on meanwhile and may write at any time. So the copy is made first, without holding up anyone. Then the
 * pages are made read-only for a moment, compared with the copy byte by byte, and exchanged in one step, or left alone if
 * they differ. A thread that writes in this moment waits in Wine's handler for faults until it is over (aside_touched).
 *
 * Whoever includes this file provides, for a program's memory:
 *   aside_lock(), aside_unlock()    nobody else changes areas or protections in between
 *   aside_plain( address, size )    how many bytes from there on are ordinary memory, to read and write and nothing else,
 *                                   and not where Linux puts a signal: a thread could not wait there */
#ifndef PLAYCREST_ASIDE_H
#define PLAYCREST_ASIDE_H

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

#define ASIDE_WAIT       15           /* seconds between two rounds */
#define ASIDE_PAUSE      200000       /* microseconds after every batch */
#define ASIDE_WORTH      (64l << 10)  /* kB that a program must have packed */
#define ASIDE_PIECE      (256u << 10) /* moved at a time */
#define ASIDE_SHORTEST   (64u << 10)  /* less is not worth an area of its own */
#define ASIDE_BATCH      (8u << 20)   /* written out at a time */
#define ASIDE_AREAS      40000        /* pieces with a border; Linux allows 65530 areas for all purposes */
#define ASIDE_LARGEST    (6ull << 30) /* bytes in the file */
#define ASIDE_WRITTEN    (8ull << 30) /* bytes written until the program ends, which spares the storage */
#define ASIDE_LEFT       (3ull << 30) /* bytes that stay free for everything else */

#define ASIDE_BITS       26           /* a region has 64 MB */
#define ASIDE_REGION     ((size_t)1 << ASIDE_BITS)
#define ASIDE_REGIONS    2048
#define ASIDE_WORDS      (ASIDE_REGION / 4096 / 64)

struct aside_region
{
    uintptr_t number;                 /* address / ASIDE_REGION */
    off_t     offset;                 /* of the region in the file */
    unsigned int changes;             /* how often something in it was given back */
    uint64_t  packed[ASIDE_WORDS];    /* pages that were packed at the last round; only for the thread */
    uint64_t  moved[ASIDE_WORDS];     /* pages that the file is mapped to, unless they were given back since */
    uint64_t  touched[ASIDE_WORDS];   /* pages that were read-only for a moment at some time */
};

static struct aside_region *aside_table[ASIDE_REGIONS * 2]; /* by number, the next free place after a collision */
static unsigned int aside_count;
static size_t aside_page;       /* bytes in a page */
static size_t aside_entry;      /* bytes that one entry in "pagemap" is for; an emulator can have several in a page */
static int aside_file = -1, aside_map = -1;
static int aside_full, aside_over; /* no more in this round, or ever */
static int aside_all;              /* for tests: every page counts as unused, at once and always */
static char *aside_copy;
static uint64_t aside_written, aside_moved, aside_refused, aside_waits;
static unsigned int aside_borders;

static struct aside_region *aside_find( const void *address, int make )
{
    uintptr_t number = (uintptr_t)address >> ASIDE_BITS;
    unsigned int i = (number * 2654435761u) % (ASIDE_REGIONS * 2);
    struct aside_region *region;

    while ((region = __atomic_load_n( &aside_table[i], __ATOMIC_ACQUIRE )))
    {
        if (region->number == number) return region;
        i = (i + 1) % (ASIDE_REGIONS * 2);
    }
    if (!make || aside_count >= ASIDE_REGIONS || !(region = calloc( 1, sizeof(*region) ))) return NULL;
    region->number = number;
    region->offset = (off_t)aside_count++ << ASIDE_BITS;
    __atomic_store_n( &aside_table[i], region, __ATOMIC_RELEASE );
    return region;
}

static inline size_t aside_index( const void *address )
{
    return ((uintptr_t)address & (ASIDE_REGION - 1)) / aside_page;
}

static inline int aside_get( const uint64_t *bits, size_t i )
{
    return bits[i / 64] >> (i % 64) & 1;
}

static void aside_set( uint64_t *bits, size_t first, size_t count, int on )
{
    for (; count; count--, first++)
    {
        if (on) bits[first / 64] |= (uint64_t)1 << (first % 64);
        else bits[first / 64] &= ~((uint64_t)1 << (first % 64));
    }
}

/* Whether a fault in a page that can be written now may be from the moment in which it could not. Call with the lock. */
static int aside_touched( const void *address )
{
    static const void *last;
    static unsigned int again;
    const struct aside_region *region = aside_count ? aside_find( address, 0 ) : NULL;

    if (!region || !aside_get( region->touched, aside_index( address ))) return 0;
    /* a fault with another reason would come back forever */
    if (last == address) again++;
    else again = 0;
    last = address;
    aside_waits++;
    return again < 100000;
}

/* Calls [act] for every stretch of moved pages in an area. Call with the lock. */
static void aside_each( char *base, size_t size, void (*act)( char *, size_t ) )
{
    char *end = base + size;

    if (!aside_count) return;
    while (base < end)
    {
        struct aside_region *region = aside_find( base, 0 );
        char *next = (char *)(((uintptr_t)base | (ASIDE_REGION - 1)) + 1), *from = NULL;

        if (next > end || next < base) next = end;
        if (region) for (; base < next; base += aside_page)
        {
            if (aside_get( region->moved, aside_index( base )))
            {
                if (!from) from = base;
                aside_set( region->moved, aside_index( base ), 1, 0 );
            }
            else if (from)
            {
                if (act) act( from, base - from );
                from = NULL;
            }
        }
        if (from && act) act( from, next - from );
        base = next;
    }
}

static void aside_take_back( char *base, size_t size )
{
    char *new = mmap( NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );

    if (new == MAP_FAILED) return;
    mprotect( base, size, PROT_READ );
    memcpy( new, base, size );
    /* in one step, so that nobody sees anything else in between */
    if (mremap( new, size, size, MREMAP_MAYMOVE | MREMAP_FIXED, base ) != base) munmap( new, size );
}

static void aside_empty( char *base, size_t size )
{
    mmap( base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0 );
}

/* Android does not let a program run what is in a changed file, so ordinary memory comes back first. The protection of the
 * area is read and write afterwards. */
static void aside_before_exec( void *base, size_t size ) { aside_each( base, size, aside_take_back ); }

/* The program does not care about the contents any more. They would come back from the file. The protection of the area is
 * read and write afterwards. Returns whether it changed anything. */
static void aside_reset( void *base, size_t size ) { aside_each( base, size, aside_empty ); }

/* The area is not there any more. Something else can come to its place, even memory of the graphics chip. */
static void aside_forget( void *base, size_t size )
{
    uintptr_t number = (uintptr_t)base >> ASIDE_BITS, last = ((uintptr_t)base + size - 1) >> ASIDE_BITS;
    struct aside_region *region;

    aside_each( base, size, NULL );
    /* large areas are only reserved, so this is short */
    if (aside_count && size) for (; number <= last && last - number < 65536; number++)
        if ((region = aside_find( (void *)(number << ASIDE_BITS), 0 ))) __atomic_add_fetch( &region->changes, 1, __ATOMIC_RELEASE );
}

/* Bytes of the file that the storage holds. */
static uint64_t aside_held(void)
{
    struct stat st;

    return aside_file != -1 && !fstat( aside_file, &st ) ? (uint64_t)st.st_blocks * 512 : 0;
}

static int aside_room(void)
{
    struct statfs fs;

    if (aside_over || aside_written >= ASIDE_WRITTEN || aside_borders >= ASIDE_AREAS || aside_held() >= ASIDE_LARGEST) return 0;
    return !fstatfs( aside_file, &fs ) && (uint64_t)fs.f_bavail * fs.f_bsize >= (aside_all ? ASIDE_LEFT / 6 : ASIDE_LEFT);
}

/* Moves at most ASIDE_PIECE bytes in one region, if nothing in it was given back since [changes] was read. Returns how many
 * it moved: all or none. */
static size_t aside_move( struct aside_region *region, unsigned int changes, char *base, size_t size )
{
    off_t offset = region->offset + ((uintptr_t)base & (ASIDE_REGION - 1));
    ssize_t written = pwrite( aside_file, base, size, offset );
    int moved = 0;

    /* the program may have given it back, which is no fault for write() */
    if (written < 0 && errno != EFAULT) aside_over = 1;
    if (written > 0) aside_written += written;
    if (written != (ssize_t)size || pread( aside_file, aside_copy, size, offset ) != (ssize_t)size) return 0;

    aside_lock();
    if (region->changes == changes && aside_plain( base, size ) == size)
    {
        size_t first = aside_index( base ), count = size / aside_page;

        aside_set( region->touched, first, count, 1 );
        if (!mprotect( base, size, PROT_READ ) && !memcmp( base, aside_copy, size ))
        {
            if (mmap( base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, aside_file, offset ) == (void *)base) moved = 1;
            else
            {
                /* there may be nothing now where the memory was */
                aside_over = 1;
                if (mmap( base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0 ) != (void *)base) abort();
                memcpy( base, aside_copy, size );
            }
        }
        else mprotect( base, size, PROT_READ | PROT_WRITE );
        if (moved) aside_set( region->moved, first, count, 1 );
    }
    aside_unlock();
    if (moved) aside_moved += size;
    else aside_refused += size;
    return moved ? size : 0;
}

struct aside_batch
{
    unsigned int changes; /* of the region that is looked at */
    struct { off_t offset; size_t size; } parts[ASIDE_BATCH / ASIDE_SHORTEST + 1];
    unsigned int count;
    size_t size;
};

/* What was written stays in memory until it has reached the storage. */
static void aside_finish( struct aside_batch *batch )
{
    unsigned int i;

    for (i = 0; i < batch->count; i++) sync_file_range( aside_file, batch->parts[i].offset, batch->parts[i].size, SYNC_FILE_RANGE_WRITE );
    for (i = 0; i < batch->count; i++)
    {
        sync_file_range( aside_file, batch->parts[i].offset, batch->parts[i].size,
                         SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER );
        posix_fadvise( aside_file, batch->parts[i].offset, batch->parts[i].size, POSIX_FADV_DONTNEED );
    }
    batch->count = 0;
    batch->size = 0;
}

static void aside_stretch( struct aside_region *region, char *base, size_t size, struct aside_batch *batch )
{
    if (size < ASIDE_SHORTEST) return;
    aside_borders++;
    while (size && !aside_over && !aside_full)
    {
        size_t piece = size < ASIDE_PIECE ? size : ASIDE_PIECE;

        if (aside_move( region, batch->changes, base, piece ))
        {
            batch->parts[batch->count].offset = region->offset + ((uintptr_t)base & (ASIDE_REGION - 1));
            batch->parts[batch->count++].size = piece;
            batch->size += piece;
        }
        if (batch->size >= ASIDE_BATCH || batch->count == sizeof(batch->parts) / sizeof(batch->parts[0]))
        {
            aside_finish( batch );
            usleep( aside_all ? 2000 : ASIDE_PAUSE );
            aside_full = !aside_room();
        }
        base += piece;
        size -= piece;
    }
}

/* Looks through an area for pages that are packed now and were at the last round. */
static void aside_look( char *base, char *end, struct aside_batch *batch, uint64_t *entries )
{
    const size_t most = 4096, parts = aside_page / aside_entry;

    while (base < end && !aside_over && !aside_full)
    {
        struct aside_region *region = aside_find( base, 0 );
        size_t left = ASIDE_REGION - ((uintptr_t)base & (ASIDE_REGION - 1)), pages, i, k;
        char *from = NULL;
        ssize_t got;

        if (left > (size_t)(end - base)) left = end - base;
        pages = left / aside_page < most / parts ? left / aside_page : most / parts;
        /* what the entries say is only true as long as this stays the same */
        if (region) batch->changes = __atomic_load_n( &region->changes, __ATOMIC_ACQUIRE );
        got = pread( aside_map, entries, pages * parts * 8, (off_t)((uintptr_t)base / aside_entry * 8) );
        if (got != (ssize_t)(pages * parts * 8)) return;
        for (i = 0; i <= pages; i++)
        {
            int packed = i < pages;

            /* bit 62: not in memory but kept elsewhere, bit 63: in memory */
            for (k = 0; k < parts && packed; k++) packed = aside_all ? entries[i * parts + k] >> 62 != 0 : entries[i * parts + k] >> 62 == 1;
            if (packed && !region)
            {
                aside_lock();
                region = aside_find( base, 1 );
                aside_unlock();
                if (!region) return;
            }
            if (packed && aside_get( region->packed, aside_index( base ) + i ))
            {
                if (!from) from = base + i * aside_page;
            }
            else if (from)
            {
                aside_stretch( region, from, base + i * aside_page - from, batch );
                from = NULL;
            }
            if (region && i < pages) aside_set( region->packed, aside_index( base ) + i, 1, packed );
        }
        base += pages * aside_page;
    }
}

/* One round through all ordinary memory of the program. */
static void aside_round(void)
{
    struct aside_batch *batch = calloc( 1, sizeof(*batch) );
    uint64_t *entries = malloc( 4096 * 8 );
    struct { char *base, *end; } *areas = NULL;
    unsigned int count = 0, size = 0, i;
    char line[512];
    FILE *file = fopen( "/proc/self/maps", "re" );

    /* the list first, because moving changes it */
    while (file && fgets( line, sizeof(line), file ))
    {
        unsigned long long base, end, offset, node;
        char rights[8], device[16];
        int name = 0;

        if (sscanf( line, "%llx-%llx %7s %llx %15s %llu %n", &base, &end, rights, &offset, device, &node, &name ) < 6) continue;
        if (strcmp( rights, "rw-p" ) || (node ? !strstr( line, "playcrest-aside" ) : name && line[name] && line[name] != '\n')) continue;
        if (count == size)
        {
            void *more = realloc( areas, (size = size ? size * 2 : 1024) * sizeof(*areas) );

            if (!more) break;
            areas = more;
        }
        areas[count].base = (char *)(uintptr_t)base;
        areas[count++].end = (char *)(uintptr_t)end;
    }
    if (file) fclose( file );
    aside_full = !aside_room();
    if (batch && entries && !aside_full)
    {
        for (i = 0; i < count; i++) aside_look( areas[i].base, areas[i].end, batch, entries );
        aside_finish( batch );
    }
    free( areas );
    free( entries );
    free( batch );
}

/* Asks Linux about two pages of which only one is used, to know for sure how to read its answers. */
static int aside_prepare( const char *folder )
{
    char path[256];
    uint64_t entry[2];
    volatile char *probe;

    aside_page = sysconf( _SC_PAGESIZE );
    if ((aside_map = open( "/proc/self/pagemap", O_RDONLY | O_CLOEXEC )) == -1) return 0;
    if ((probe = mmap( NULL, 2 * aside_page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 )) == MAP_FAILED) return 0;
    probe[0] = 1;
    for (aside_entry = aside_page; aside_entry; aside_entry = aside_entry > 4096 ? 4096 : 0)
    {
        if (pread( aside_map, &entry[0], 8, (off_t)((uintptr_t)probe / aside_entry * 8) ) == 8 &&
            pread( aside_map, &entry[1], 8, (off_t)(((uintptr_t)probe + aside_page) / aside_entry * 8) ) == 8 &&
            entry[0] >> 62 == 2 && !(entry[1] >> 62)) break;
    }
    munmap( (void *)probe, 2 * aside_page );
    if (!aside_entry || !(aside_copy = malloc( ASIDE_PIECE ))) return 0;

    snprintf( path, sizeof(path), "%s/playcrest-aside-%d", folder, (int)getpid() );
    unlink( path );
    if ((aside_file = open( path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600 )) == -1) return 0;
    /* it lasts as long as the program, however that ends */
    unlink( path );
    return 1;
}

/* kB that this program has packed. */
static long aside_packed(void)
{
    char line[128];
    long value = 0;
    FILE *file = fopen( "/proc/self/status", "re" );

    while (file && fgets( line, sizeof(line), file )) if (sscanf( line, "VmSwap: %ld", &value ) == 1) break;
    if (file) fclose( file );
    return value;
}

/* Whether less than a quarter of the phone's memory is left. */
static int aside_short(void)
{
    char line[128];
    long value, total = 0, left = 0;
    FILE *file = fopen( "/proc/meminfo", "re" );

    while (file && (!total || !left) && fgets( line, sizeof(line), file ))
    {
        if (sscanf( line, "MemTotal: %ld", &value ) == 1) total = value;
        else if (sscanf( line, "MemAvailable: %ld", &value ) == 1) left = value;
    }
    if (file) fclose( file );
    return total && left && left < total / 4;
}

static void *aside_thread( void *folder )
{
    uint64_t said = 0;
    int ready = 0;

    pthread_setname_np( pthread_self(), "aside" );
    for (;;)
    {
        if (aside_all) usleep( 100000 );
        else
        {
            sleep( ASIDE_WAIT );
            if (!aside_short() || aside_packed() < ASIDE_WORTH) continue;
        }
        if (!ready && !(ready = aside_prepare( folder ))) return NULL;
        aside_round();
        if (aside_moved >= said + (32u << 20) || (aside_over && said != ~0ull))
        {
            said = aside_over ? ~0ull : aside_moved;
            fprintf( stderr, "Playcrest aside: moved %llu refused %llu file %llu packed %ld borders %u waits %llu%s\n", (unsigned long long)aside_moved >> 20,
                     (unsigned long long)aside_refused >> 20, (unsigned long long)aside_held() >> 20, aside_packed() >> 10, aside_borders,
                     (unsigned long long)aside_waits, aside_over ? " stopped" : "" );
        }
        if (aside_over) return NULL;
    }
}

static void aside_begin( const char *folder )
{
    const char *way = getenv( "PLAYCREST_ASIDE" ); /* "off", or "all" for tests */
    pthread_attr_t attr;
    pthread_t thread;
    sigset_t all, old;

    if (way && !strcmp( way, "off" )) return;
    aside_all = way && !strcmp( way, "all" );
    /* Wine talks to its threads by signals, and this is not one of them */
    sigfillset( &all );
    pthread_sigmask( SIG_SETMASK, &all, &old );
    pthread_attr_init( &attr );
    pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
    pthread_attr_setstacksize( &attr, 128 * 1024 );
    pthread_create( &thread, &attr, aside_thread, (void *)folder );
    pthread_attr_destroy( &attr );
    pthread_sigmask( SIG_SETMASK, &old, NULL );
}

#endif
