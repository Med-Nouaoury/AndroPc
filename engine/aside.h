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
 * Packed does not always mean unused. When a game needs more than there is, Android packs what the game needs again a moment later.
 * From the packed part that takes about ten microseconds a page, from the file ten times as long, with a thread standing still each
 * time. One game with too little memory waited for thousands of pages per second, with its processor and graphics chip idle. So
 * the thread also looks at what comes back. Memory that was needed twice becomes ordinary memory again at once, and has to
 * stay packed for three minutes without a break before it is moved another time. And when much of what was moved comes back,
 * everything else has to stay packed longer as well, up to four minutes, until little comes back. A round moves little at
 * first, and more only when that did no harm: in one game a single round of a minute had moved 2 GB before anyone looked.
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

#define ASIDE_LOOK       3            /* seconds between two looks at what came back */
#define ASIDE_WAIT       15           /* seconds between two rounds */
#define ASIDE_HURRY      (ASIDE_WAIT * 2 / 5) /* the same while the phone has almost nothing left */
#define ASIDE_PAUSE      200000       /* microseconds after every batch */
#define ASIDE_WORTH      (64l << 10)  /* kB that a program must have packed */
#define ASIDE_PIECE      (256u << 10) /* moved at a time */
#define ASIDE_SHORTEST   (64u << 10)  /* less is not worth an area of its own */
#define ASIDE_NEEDED     2            /* times that memory comes back before it stays */
#define ASIDE_STAYS      3            /* so many looks in a row that find something of a part in memory bring it back as well */
#define ASIDE_REST       12           /* rounds that it has to stay packed then before it is moved again */
#define ASIDE_MOST       16           /* rounds that all memory has to stay packed at most before it is moved */
#define ASIDE_FEW        (8u << 20)   /* bytes that may come back without a consequence */
#define ASIDE_FIRST      (256u << 20) /* bytes that the first round moves at most */
#define ASIDE_LEAST      (64u << 20)  /* the same for a round after much came back */
#define ASIDE_FASTEST    (512u << 20) /* bytes that a round moves at most */
#define ASIDE_BATCH      (8u << 20)   /* written out at a time */
#define ASIDE_AREAS      40000        /* pieces with a border; Linux allows 65530 areas for all purposes */
#define ASIDE_LARGEST    (6ull << 30) /* bytes in the file */
#define ASIDE_WRITTEN    (8ull << 30) /* bytes written until the program ends, which spares the storage */
#define ASIDE_LEFT       (3ull << 30) /* bytes that stay free for everything else */

#define ASIDE_BITS       26           /* a region has 64 MB */
#define ASIDE_REGION     ((size_t)1 << ASIDE_BITS)
#define ASIDE_REGIONS    2048
#define ASIDE_WORDS      (ASIDE_REGION / 4096 / 64)
#define ASIDE_PART       (64u << 10)  /* what comes back is counted for so much together */
#define ASIDE_PARTS      (ASIDE_REGION / ASIDE_PART)

struct aside_region
{
    uintptr_t number;                 /* address / ASIDE_REGION */
    off_t     offset;                 /* of the region in the file */
    unsigned int changes;             /* how often something in it was given back */
    uint64_t  packed[ASIDE_WORDS];    /* pages that were packed at the last round; only for the thread */
    uint64_t  moved[ASIDE_WORDS];     /* pages that the file is mapped to, unless they were given back since */
    uint64_t  touched[ASIDE_WORDS];   /* pages that were read-only for a moment at some time */
    uint64_t  seen[ASIDE_WORDS];      /* moved pages that were in memory again at the last look; only for the thread */
    uint8_t   returns[ASIDE_PARTS];   /* how often something in a part came back */
    uint8_t   stays[ASIDE_PARTS];     /* looks in a row that found something of a part in memory again */
    uint8_t   rest[ASIDE_PARTS];      /* rounds that a part has to stay packed before it is moved */
    uint8_t   still[ASIDE_PARTS];     /* rounds that a part has been packed as a whole */
};

static struct aside_region *aside_table[ASIDE_REGIONS * 2]; /* by number, the next free place after a collision */
static unsigned int aside_count;
static size_t aside_page;       /* bytes in a page */
static size_t aside_entry;      /* bytes that one entry in "pagemap" is for; an emulator can have several in a page */
static int aside_file = -1, aside_map = -1;
static int aside_full, aside_over; /* no more in this round, or ever */
static size_t aside_most = ASIDE_FIRST, aside_left; /* bytes that a round may move now, and what is left of them in this one */
static int aside_all;              /* for tests: every page counts as unused, at once and always */
static int aside_strong;           /* the player wants more room for a game, whatever the phone has left */
static int aside_state;            /* what aside_short() said last */
static char *aside_copy;
static uint64_t aside_written, aside_moved, aside_refused, aside_waits, aside_returned, aside_kept;
static unsigned int aside_borders;
static unsigned int aside_need = 1; /* rounds that memory has to stay packed now before it is moved */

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

static int aside_bring( char *base, size_t size )
{
    char *new = mmap( NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );

    if (new == MAP_FAILED) return 0;
    mprotect( base, size, PROT_READ );
    memcpy( new, base, size );
    /* in one step, so that nobody sees anything else in between */
    if (mremap( new, size, size, MREMAP_MAYMOVE | MREMAP_FIXED, base ) == base) return 1;
    munmap( new, size );
    mprotect( base, size, PROT_READ | PROT_WRITE );
    return 0;
}

static void aside_take_back( char *base, size_t size ) { aside_bring( base, size ); }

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
    uintptr_t number = (uintptr_t)base >> ASIDE_BITS, last = ((uintptr_t)base + size - 1) >> ASIDE_BITS, start = (uintptr_t)base;
    struct aside_region *region;

    aside_each( base, size, NULL );
    /* large areas are only reserved, so this is short */
    if (aside_count && size) for (; number <= last && last - number < 65536; number++)
    {
        uintptr_t end = number == last ? (uintptr_t)base + size : (number + 1) << ASIDE_BITS;

        if ((region = aside_find( (void *)(number << ASIDE_BITS), 0 )))
        {
            size_t part = (start & (ASIDE_REGION - 1)) / ASIDE_PART, count = (((end - 1) & (ASIDE_REGION - 1)) / ASIDE_PART) + 1 - part;

            __atomic_add_fetch( &region->changes, 1, __ATOMIC_RELEASE );
            memset( region->returns + part, 0, count );
            memset( region->rest + part, 0, count );
        }
        start = end;
    }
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
        if (moved)
        {
            aside_set( region->moved, first, count, 1 );
            aside_set( region->seen, first, count, 0 );
        }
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
    while (size && !aside_over && !aside_full && aside_left)
    {
        size_t piece = size < ASIDE_PIECE ? size : ASIDE_PIECE;

        if (aside_move( region, batch->changes, base, piece ))
        {
            batch->parts[batch->count].offset = region->offset + ((uintptr_t)base & (ASIDE_REGION - 1));
            batch->parts[batch->count++].size = piece;
            batch->size += piece;
            if (!aside_all) aside_left -= piece < aside_left ? piece : aside_left;
        }
        if (batch->size >= ASIDE_BATCH || batch->count == sizeof(batch->parts) / sizeof(batch->parts[0]))
        {
            aside_finish( batch );
            usleep( aside_all ? 2000 : aside_state > 1 ? ASIDE_PAUSE / 4 : ASIDE_PAUSE );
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
        const size_t part_pages = ASIDE_PART / aside_page;
        char *from = NULL;
        int quiet = 1;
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
            /* a round that may not move any more still looks at everything */
            if (packed && aside_left && aside_get( region->packed, aside_index( base ) + i ) && !region->rest[(aside_index( base ) + i) / part_pages] &&
                (aside_need == 1 || region->still[(aside_index( base ) + i) / part_pages] >= aside_need))
            {
                if (!from) from = base + i * aside_page;
            }
            else if (from)
            {
                aside_stretch( region, from, base + i * aside_page - from, batch );
                from = NULL;
            }
            if (region && i < pages)
            {
                size_t page = aside_index( base ) + i;

                aside_set( region->packed, page, 1, packed );
                quiet &= packed;
                if (page % part_pages == part_pages - 1 || i + 1 == pages)
                {
                    uint8_t *rest = &region->rest[page / part_pages], *still = &region->still[page / part_pages];

                    if (!quiet) *still = 0;
                    else if (*still < 255) ++*still;
                    if (*rest && !quiet) *rest = ASIDE_REST;
                    else if (*rest && !--*rest) region->returns[page / part_pages] = 0;
                    quiet = 1;
                }
            }
        }
        base += pages * aside_page;
    }
}

/* Makes ordinary memory again of what is needed, at most ASIDE_PIECE bytes in one region that were moved. */
static void aside_return( struct aside_region *region, unsigned int changes, char *base, size_t size )
{
    size_t first = aside_index( base ), count = size / aside_page, i;

    /* first into memory, because nobody else can go on with the lock */
    if (pread( aside_file, aside_copy, size, region->offset + ((uintptr_t)base & (ASIDE_REGION - 1)) ) != (ssize_t)size) return;
    aside_lock();
    for (i = 0; i < count && aside_get( region->moved, first + i ); i++) /* nothing */;
    if (i == count && region->changes == changes && aside_plain( base, size ) == size && aside_bring( base, size ))
    {
        aside_set( region->moved, first, count, 0 );
        aside_set( region->seen, first, count, 0 );
        aside_set( region->packed, first, count, 0 );
        aside_kept += size;
        aside_borders++;
    }
    aside_unlock();
}

/* Looks at what was moved, and brings back what is needed again and again. */
static void aside_watch( uint64_t *entries )
{
    const size_t parts = aside_page / aside_entry, part_pages = ASIDE_PART / aside_page, step = 4096 / parts;
    unsigned int i;

    for (i = 0; i < ASIDE_REGIONS * 2 && !aside_over; i++)
    {
        struct aside_region *region = __atomic_load_n( &aside_table[i], __ATOMIC_ACQUIRE );
        const size_t pages = ASIDE_REGION / aside_page;
        unsigned int changes;
        size_t first, page, k, fresh = 0;
        char *base;

        if (!region) continue;
        base = (char *)(region->number << ASIDE_BITS);
        changes = __atomic_load_n( &region->changes, __ATOMIC_ACQUIRE );
        for (first = 0; first < pages; first += step)
        {
            uint8_t needed[4096 * 4096 / ASIDE_PART];
            char *from = NULL;
            uint64_t any = 0;
            int present = 0;

            for (page = first; page < first + step; page += 64) any |= region->moved[page / 64];
            if (!any || pread( aside_map, entries, step * parts * 8, (off_t)((uintptr_t)(base + first * aside_page) / aside_entry * 8) ) != (ssize_t)(step * parts * 8))
                continue;
            memset( needed, 0, sizeof(needed) );
            for (page = first; page < first + step; page++)
            {
                const size_t part = page / part_pages;
                int back = 0;

                if (page % part_pages == 0) fresh = present = 0;
                if (aside_get( region->moved, page ))
                {
                    /* from the file into memory, or written since and ordinary again; a page that nobody has touched has no entry */
                    for (k = 0; k < parts; k++) back |= entries[(page - first) * parts + k] >> 62 != 0;
                    if (back && !aside_get( region->seen, page )) fresh++;
                    present |= back;
                    aside_set( region->seen, page, 1, back );
                }
                if (page % part_pages != part_pages - 1) continue;
                if (fresh)
                {
                    aside_returned += fresh * aside_page;
                    if (region->returns[part] < 255) region->returns[part]++;
                }
                /* What is thrown out and fetched back between two looks is there at both. */
                region->stays[part] = !present ? 0 : region->stays[part] < 255 ? region->stays[part] + 1 : 255;
                if ((region->returns[part] < ASIDE_NEEDED && region->stays[part] < ASIDE_STAYS) || (!aside_all && aside_borders >= ASIDE_AREAS)) continue;
                region->stays[part] = 0;
                needed[(page - first) / part_pages] = 1;
                if (aside_all) region->returns[part] = 0;
                else region->rest[part] = ASIDE_REST;
            }
            /* what lies beside each other goes in one step, which leaves fewer areas */
            for (page = first; page <= first + step; page++)
            {
                char *at = base + page * aside_page;
                const int moved = page < first + step && needed[(page - first) / part_pages] && aside_get( region->moved, page );

                if (from && (!moved || at - from == ASIDE_PIECE))
                {
                    aside_return( region, changes, from, at - from );
                    from = NULL;
                }
                if (moved && !from) from = at;
            }
        }
    }
}

/* Moving memory that the program needs again does harm. So the more of it comes back, the longer the rest has to wait. */
static void aside_judge(void)
{
    static uint64_t moved, returned, out, back;

    /* the last rounds count most */
    out = out * 3 / 4 + aside_moved - moved;
    back = back * 3 / 4 + aside_returned - returned;
    moved = aside_moved;
    returned = aside_returned;
    if (back > ASIDE_FEW && back > out / 4)
    {
        aside_need = aside_need * 2 < ASIDE_MOST ? aside_need * 2 : ASIDE_MOST;
        aside_most = ASIDE_LEAST;
    }
    else
    {
        if (aside_need > 1) aside_need--;
        if (!aside_left && aside_most < ASIDE_FASTEST) aside_most *= 2;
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
    aside_left = aside_most;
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

/* 1 when less than a quarter of the phone's memory is left, 2 when it is less than an eighth. Android then begins to end programs,
 * and to start them again, which takes the processor from the game. */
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
    if (!total || !left) return 0;
    if (aside_strong) left /= 2;
    return left < total / 8 ? 2 : left < total / 4;
}

static void *aside_thread( void *folder )
{
    uint64_t said = 0, *entries = malloc( 4096 * 8 );
    unsigned int waited = 0;
    int ready = 0;

    pthread_setname_np( pthread_self(), "aside" );
    if (!entries) return NULL;
    for (;;)
    {
        if (aside_all) usleep( 100000 );
        else sleep( ASIDE_LOOK );
        if (aside_moved) aside_watch( entries );
        waited += ASIDE_LOOK;
        if (!aside_all && (!(aside_state = aside_short()) || waited < (aside_state > 1 ? ASIDE_HURRY : ASIDE_WAIT) || aside_packed() < ASIDE_WORTH)) continue;
        waited = 0;
        if (!ready && !(ready = aside_prepare( folder ))) return NULL;
        if (!aside_all) aside_judge();
        aside_round();
        if (aside_moved + aside_kept >= said + (32u << 20) || (aside_over && said != ~0ull))
        {
            said = aside_over ? ~0ull : aside_moved + aside_kept;
            fprintf( stderr, "Playcrest aside: moved %llu refused %llu file %llu packed %ld borders %u waits %llu returned %llu kept %llu wait %u%s\n",
                     (unsigned long long)aside_moved >> 20, (unsigned long long)aside_refused >> 20, (unsigned long long)aside_held() >> 20,
                     aside_packed() >> 10, aside_borders, (unsigned long long)aside_waits, (unsigned long long)aside_returned >> 20,
                     (unsigned long long)aside_kept >> 20, aside_need, aside_over ? " stopped" : "" );
        }
        if (aside_over) return NULL;
    }
}

static void aside_begin( const char *folder )
{
    const char *way = getenv( "PLAYCREST_ASIDE" ); /* "off", "strong", or "all" for tests */
    pthread_attr_t attr;
    pthread_t thread;
    sigset_t all, old;

    if (way && !strcmp( way, "off" )) return;
    aside_all = way && !strcmp( way, "all" );
    aside_strong = way && !strcmp( way, "strong" );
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
