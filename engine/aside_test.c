/* Tests aside.h on Android with a program that does everything at once to memory that is being moved: threads check and
 * rewrite pages, add to counters without any lock, let Linux write into them, make them executable, and give them back.
 * One lost write or one wrong byte fails the test. With the argument "all", every page counts as unused, so that moves and
 * writes collide as often as possible. Without it, only what Android has packed is moved, as in a game. With "needed", half of the
 * memory is needed again and again while Android keeps packing all of it: that half has to come back and stay, the rest not. */
#define _GNU_SOURCE
#include <stdatomic.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>

static void aside_lock(void);
static void aside_unlock(void);
static size_t aside_plain( char *base, size_t size );
#include "aside.h"

#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif

enum { BLOCKS = 48, BLOCK = 4 << 20, THREADS = 6, WORDS = 512 };

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER; /* what Wine calls virtual_mutex */
static char *memory;
static atomic_int plain[BLOCKS];                          /* 0 while a block has another protection or none */
static pthread_rwlock_t users[BLOCKS];                    /* who works with a block, and who gives it back */
static atomic_flag *busy_pages;
static uint64_t *versions;
static size_t page, pages;
static atomic_int stop;
static atomic_long wrong, faults, added, checks, longest, returned, ran, reads, unexpected;

static void aside_lock(void) { pthread_mutex_lock( &mutex ); }
static void aside_unlock(void) { pthread_mutex_unlock( &mutex ); }

static size_t aside_plain( char *base, size_t size )
{
    size_t done = 0;

    while (done < size)
    {
        ptrdiff_t at = base + done - memory;

        if (at < 0 || at >= (ptrdiff_t)BLOCKS * BLOCK || !plain[at / BLOCK]) break;
        done += BLOCK - at % BLOCK;
    }
    return done < size ? done : size;
}

/* like Wine's virtual_handle_fault() */
static void fault( int signal, siginfo_t *info, void *context )
{
    char *at = (char *)((uintptr_t)info->si_addr & ~(page - 1));
    int fine;

    (void)signal;
    (void)context;
    aside_lock();
    fine = at >= memory && at < memory + (size_t)BLOCKS * BLOCK && plain[(at - memory) / BLOCK] && aside_touched( at );
    aside_unlock();
    if (fine)
    {
        faults++;
        return;
    }
    unexpected++;
    dprintf( 1, "TEST unexpected fault at %p\nTEST FAILED\n", info->si_addr );
    _exit( 3 );
}

static double now(void)
{
    struct timespec t;

    clock_gettime( CLOCK_MONOTONIC, &t );
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static uint64_t mix( uint64_t a, uint64_t b )
{
    a = (a ^ b * 0x9e3779b97f4a7c15ull) * 0xbf58476d1ce4e5b9ull;
    return a ^ a >> 29;
}

/* Every page: its counter, which everybody adds to at any time, then words that follow from its number and version. */
static uint64_t *words( size_t i ) { return (uint64_t *)(memory + i * page); }

static void fill( size_t i, uint64_t version )
{
    uint64_t *at = words( i );
    int k;

    for (k = 1; k < WORDS; k++) at[k] = mix( i * WORDS + k, version );
    versions[i] = version;
}

static void check( size_t i )
{
    const uint64_t *at = words( i );
    int k;

    for (k = 1; k < WORDS; k++) if (at[k] != mix( i * WORDS + k, versions[i] ))
    {
        wrong++;
        break;
    }
    checks++;
}

static void *work( void *arg )
{
    unsigned int seed = 1 + (unsigned int)(uintptr_t)arg;
    int zero = open( "/dev/zero", O_RDONLY );

    while (!stop)
    {
        size_t i = ((size_t)rand_r( &seed ) * 7919 + rand_r( &seed )) % pages, block = i * page / BLOCK;
        int what = rand_r( &seed ) % 100;
        double start;
        long took;

        pthread_rwlock_rdlock( &users[block] );
        if (plain[block])
        {
            start = now();
            /* no lock: a write must not get lost, whenever it comes */
            atomic_fetch_add( (_Atomic uint64_t *)words( i ), 1 );
            took = (long)((now() - start) * 1000);
            added++;
            if (took > longest) longest = took;
            if (what < 40 && !atomic_flag_test_and_set( &busy_pages[i] ))
            {
                check( i );
                if (what < 15) fill( i, versions[i] + 1 );
                else if (what < 18)
                {
                    /* Linux writes, and says EFAULT where a program would get a signal. Then Wine tries again with the lock. */
                    char *at = (char *)(words( i ) + WORDS / 2);
                    size_t size = WORDS / 2 * 8;

                    if (read( zero, at, size ) != (ssize_t)size)
                    {
                        aside_lock();
                        if (read( zero, at, size ) != (ssize_t)size) wrong++;
                        aside_unlock();
                    }
                    reads++;
                    for (took = 0; took < WORDS / 2; took++) if (((uint64_t *)at)[took]) { wrong++; break; }
                    fill( i, versions[i] + 1 );
                }
                atomic_flag_clear( &busy_pages[i] );
            }
        }
        pthread_rwlock_unlock( &users[block] );
        if (what > 90) usleep( 200 );
    }
    close( zero );
    return NULL;
}

/* Gives blocks back and takes new ones, forgets their contents, or makes them executable, all with the lock as Wine does. */
static void *change( void *arg )
{
    unsigned int seed = 99;
    long lost = 0;

    while (!stop)
    {
        size_t block = rand_r( &seed ) % BLOCKS, first = block * BLOCK / page, count = BLOCK / page, i;
        char *base = memory + block * BLOCK;
        int what = rand_r( &seed ) % 3;

        pthread_rwlock_wrlock( &users[block] );
        for (i = first; i < first + count; i++) check( i );
        if (what)
        {
            for (i = first; i < first + count; i++) lost += (long)*words( i );
            aside_lock();
            if (what == 1)
            {
                aside_forget( base, BLOCK );
                plain[block] = 0;
                mmap( base, BLOCK, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0 );
            }
            else
            {
                madvise( base, BLOCK, MADV_DONTNEED );
                aside_reset( base, BLOCK );
            }
            aside_unlock();
            usleep( 500 );
            aside_lock();
            if (what == 1) mprotect( base, BLOCK, PROT_READ | PROT_WRITE );
            plain[block] = 1;
            aside_unlock();
            /* new memory is empty, also where a file was before */
            for (i = first; i < first + count; i++) if (*words( i ) || words( i )[WORDS - 1]) wrong++;
            for (i = first; i < first + count; i++) fill( i, versions[i] + 1 );
            returned++;
        }
        else
        {
            aside_lock();
            plain[block] = 0;
            aside_before_exec( base, BLOCK );
            if (mprotect( base, BLOCK, PROT_READ | PROT_EXEC )) wrong++;
            aside_unlock();
            for (i = first; i < first + count; i++) check( i );
            aside_lock();
            mprotect( base, BLOCK, PROT_READ | PROT_WRITE );
            plain[block] = 1;
            aside_unlock();
            ran++;
        }
        pthread_rwlock_unlock( &users[block] );
        usleep( 100000 );
    }
    *(long *)arg = lost;
    return NULL;
}

/* MB of blocks [first] to [last] that are in the file. */
static long inside( size_t first, size_t last )
{
    size_t i, sum = 0;

    for (i = first * BLOCK / page; i < last * BLOCK / page; i++)
    {
        const struct aside_region *region = aside_find( memory + i * page, 0 );

        if (region) sum += aside_get( region->moved, aside_index( memory + i * page ));
    }
    return sum * page >> 20;
}

static atomic_int packing = 1;

static void *pack( void *arg )
{
    (void)arg;
    while (packing)
    {
        madvise( memory, (size_t)BLOCKS * BLOCK, MADV_PAGEOUT );
        usleep( 700000 );
    }
    return NULL;
}

static int needed(void)
{
    const size_t half = pages / 2;
    uint64_t *entries = malloc( 4096 * 8 );
    pthread_t thread;
    unsigned int seed = 5;
    size_t *order = malloc( half * sizeof(*order) ), i;
    double before = 0, after = 0, end;
    int round, passed;

    for (i = 0; i < half; i++) order[i] = i;
    for (i = half - 1; i; i--)
    {
        size_t k = ((size_t)rand_r( &seed ) * 7919 + rand_r( &seed )) % (i + 1), other = order[i];

        order[i] = order[k];
        order[k] = other;
    }
    madvise( memory, (size_t)BLOCKS * BLOCK, MADV_PAGEOUT );
    aside_round();
    aside_round();
    printf( "TEST needed: %ld MB of the first half in the file, %ld MB of the second\n", inside( 0, BLOCKS / 2 ), inside( BLOCKS / 2, BLOCKS ) );
    pthread_create( &thread, NULL, pack, NULL );
    /* On a busy computer Android packs a page again before anybody has seen it back, so it takes more rounds there. */
    for (round = 0; round < 24 || (round < 72 && inside( 0, BLOCKS / 2 ) >= 8); round++)
    {
        double start = now();

        /* half of it reads, half writes */
        for (i = 0; i < half; i++)
        {
            check( order[i] );
            if (order[i] & 1) fill( order[i], versions[order[i]] + 1 );
        }
        end = now() - start;
        if (round < 2) before += end / 2;
        after = round % 4 ? after + end / 4 : end / 4;
        aside_watch( entries );
        /* as aside_thread() does it: how much came back decides about the next round */
        if (round % 4 == 3)
        {
            aside_judge();
            aside_round();
        }
        usleep( 300000 );
    }
    packing = 0;
    pthread_join( thread, NULL );
    for (i = 0; i < pages; i++) check( i );
    printf( "TEST needed: %ld MB of the first half in the file at the end, %ld MB of the second; %llu MB came back, %llu MB stay, once through it %.0f ms, then %.0f ms, wrong pages %ld, %d rounds\n",
            inside( 0, BLOCKS / 2 ), inside( BLOCKS / 2, BLOCKS ), (unsigned long long)aside_returned >> 20, (unsigned long long)aside_kept >> 20, before, after, (long)wrong, round );
    passed = !wrong && !aside_over && inside( 0, BLOCKS / 2 ) < 8 && inside( BLOCKS / 2, BLOCKS ) > 80;
    puts( passed ? "TEST passed" : "TEST FAILED" );
    return !passed;
}

int main( int count, char **arguments )
{
    pthread_t threads[THREADS], changing;
    struct sigaction action = { .sa_sigaction = fault, .sa_flags = SA_SIGINFO };
    int seconds = count > 2 ? atoi( arguments[2] ) : 20, rounds = 0, passed;
    uint64_t *entries = malloc( 4096 * 8 );
    uint64_t sum = 0, back = 0;
    long lost = 0, before, packed;
    double end, longest_round = 0;
    size_t i, k;

    aside_all = count > 1 && !strcmp( arguments[1], "all" );
    /* This is about whether moving is right. When it is worth it, aside_judge() decides, and nobody asks it here. */
    aside_most = ASIDE_FASTEST;
    page = sysconf( _SC_PAGESIZE );
    pages = (size_t)BLOCKS * BLOCK / page;
    versions = calloc( pages, sizeof(*versions) );
    busy_pages = calloc( pages, sizeof(*busy_pages) );
    memory = mmap( NULL, (size_t)BLOCKS * BLOCK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
    for (i = 0; i < pages; i++) fill( i, 1 );
    for (i = 0; i < BLOCKS; i++)
    {
        pthread_rwlock_init( &users[i], NULL );
        plain[i] = 1;
    }
    sigaction( SIGSEGV, &action, NULL );
    if (!aside_prepare( "/data/local/tmp" )) return puts( "TEST FAILED: cannot start" ), 1;
    printf( "TEST pages of %zu bytes, %zu for an entry, %s\n", aside_page, aside_entry, aside_all ? "every page counts as unused" : "only packed pages" );

    if (count > 1 && !strcmp( arguments[1], "needed" )) return needed();
    if (!aside_all)
    {
        /* first what a game does most of the time: nothing with most of its memory */
        madvise( memory, (size_t)BLOCKS * BLOCK, MADV_PAGEOUT );
        before = packed = aside_packed();
        aside_round();
        aside_round();
        packed = aside_packed();
        printf( "TEST quiet: %ld MB packed before, %ld after, %llu MB moved\n", before >> 10, packed >> 10, (unsigned long long)aside_moved >> 20 );
        if (before >> 10 < 100) puts( "TEST this phone packs nothing" );
        for (i = 0; i < pages; i++) check( i );
        if (wrong) puts( "TEST broken already" );
    }

    for (i = 0; i < THREADS; i++) pthread_create( &threads[i], NULL, work, (void *)(uintptr_t)i );
    pthread_create( &changing, NULL, change, &lost );
    for (end = now() + seconds * 1000; now() < end; rounds++)
    {
        double start = now();

        if (!aside_all) madvise( memory + rounds % 4 * ((size_t)BLOCKS / 4 * BLOCK), (size_t)BLOCKS / 4 * BLOCK, MADV_PAGEOUT );
        aside_round();
        aside_watch( entries );
        if (now() - start > longest_round) longest_round = now() - start;
    }
    stop = 1;
    for (i = 0; i < THREADS; i++) pthread_join( threads[i], NULL );
    pthread_join( changing, NULL );
    for (i = 0; i < pages; i++)
    {
        check( i );
        sum += *words( i );
    }
    for (i = 0; i < ASIDE_REGIONS * 2; i++) if (aside_table[i]) for (k = 0; k < ASIDE_WORDS; k++) back += __builtin_popcountll( aside_table[i]->moved[k] );
    printf( "TEST %d rounds, %llu MB moved, %llu MB refused, file %llu MB, %llu MB in it now, borders %u%s\n", rounds, (unsigned long long)aside_moved >> 20,
            (unsigned long long)aside_refused >> 20, (unsigned long long)aside_held() >> 20, (unsigned long long)back * page >> 20, aside_borders, aside_over ? ", stopped" : "" );
    printf( "TEST %llu MB came back, %llu MB stay\n", (unsigned long long)aside_returned >> 20, (unsigned long long)aside_kept >> 20 );
    printf( "TEST %ld additions, %ld pages checked, %ld read by Linux, %ld blocks given back, %ld made executable\n", (long)added, (long)checks, (long)reads, (long)returned, (long)ran );
    printf( "TEST %ld writes had to wait, the longest for %ld us, wrong pages %ld, lost additions %ld\n", (long)faults, (long)longest, (long)wrong,
            (long)added - (long)sum - lost );
    passed = !wrong && (long)added == (long)sum + lost && aside_moved > 100ull << 20 && !aside_over;
    puts( passed ? "TEST passed" : "TEST FAILED" );
    return !passed;
}
