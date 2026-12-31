/* Tests later.h on Android without a graphics chip. The chip is played by a second view of the same memory, which shows zeros
 * where nothing is yet. Many threads write to many places at once, and are interrupted by signals all the time, as Wine does
 * it. Files are read straight into places that nobody touched, through a library that is called ntdll.so like Wine's
 * (later_test_ntdll.c). Faults that have nothing to do with us must reach the handler that was there before.
 *
 * Without an argument all of it; with "alone" what happens in a program without Wine: nothing. */
#define _GNU_SOURCE
#include "later.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <setjmp.h>
#include <sys/stat.h>
#include <sys/syscall.h>

enum { THREADS = 8, MB = 1 << 20 };

struct chip { char *view; int made, fail; };

static int bad;
static pthread_key_t jump_key; /* where a thread goes on after a fault that is its own fault */
static int interrupted, passed_on, finished, calm;

#define CHECK( what, fine ) check( what, !!(fine) )

static void check( const char *what, int fine )
{
    printf( "%s=%s\n", what, fine ? "ok" : "failed" );
    fflush( stdout );
    if (!fine) bad++;
}

static uint32_t later_give( struct later_place *place, size_t offset, size_t size )
{
    struct chip *chip = place->owner;
    int file;

    if (chip->fail) return 0;
    if ((file = (int)syscall( __NR_memfd_create, "piece", 1 )) < 0) return 0;
    if (ftruncate( file, (off_t)size ) ||
        mmap( chip->view + offset, size, PROT_READ, MAP_SHARED | MAP_FIXED, file, 0 ) == MAP_FAILED ||
        mmap( place->start + offset, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, file, 0 ) == MAP_FAILED)
    {
        close( file );
        return 0;
    }
    close( file );
    return (uint32_t)__atomic_add_fetch( &chip->made, 1, __ATOMIC_RELAXED );
}

static struct later_place *new_place( size_t size )
{
    struct chip *chip = calloc( 1, sizeof(*chip) );
    struct later_place *place;

    chip->view = mmap( NULL, size, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0 );
    if (!(place = later_add( size, chip )))
    {
        munmap( chip->view, size );
        free( chip );
    }
    return place;
}

static void end_place( struct later_place *place )
{
    struct chip *chip = place->owner;
    const size_t size = place->size;

    later_remove( place );
    munmap( chip->view, size );
    free( chip );
    free( place->pieces );
    free( place );
}

static struct chip *chip_of( const struct later_place *place ) { return place->owner; }

/* like Wine's handler for a fault: the program goes on elsewhere */
static void fault( int signal, siginfo_t *info, void *context )
{
    sigjmp_buf *jump = pthread_getspecific( jump_key );

    (void)signal;
    (void)info;
    (void)context;
    __atomic_add_fetch( &passed_on, 1, __ATOMIC_RELAXED );
    if (!jump) abort();
    siglongjmp( *jump, 1 );
}

static void interrupt( int signal )
{
    (void)signal;
    __atomic_add_fetch( &interrupted, 1, __ATOMIC_RELAXED );
}

/* Whether this address can be written to. */
static int can_write( volatile char *address )
{
    sigjmp_buf jump;
    int fine = 0;

    pthread_setspecific( jump_key, &jump );
    if (!sigsetjmp( jump, 1 ))
    {
        *address = 1;
        fine = 1;
    }
    pthread_setspecific( jump_key, NULL );
    return fine;
}

static uint64_t mark( size_t word ) { return (word + 1) * 0x9e3779b97f4a7c15ull; }

struct job { struct later_place *place; unsigned int seed; int tries; pthread_t thread; int stop; };

/* All threads take the same way through the pieces, so that they meet in each. */
static void *write_marks( void *argument )
{
    struct job *job = argument;
    const size_t words = job->place->size / 8;
    int i;

    for (i = 0; i < job->tries; i++)
    {
        const size_t piece = (size_t)i * 7 % (job->place->size / LATER_PIECE);
        const size_t word = (piece * LATER_PIECE + (size_t)rand_r( &job->seed ) % LATER_PIECE) / 8;

        /* every third piece stays as it is */
        if (piece % 3 && word < words) ((volatile uint64_t *)job->place->start)[word] = mark( word );
    }
    /* Signals can only be sent to a thread that is still there. */
    __atomic_add_fetch( &finished, 1, __ATOMIC_RELEASE );
    while (!__atomic_load_n( &calm, __ATOMIC_ACQUIRE )) usleep( 200 );
    return NULL;
}

static void *disturb( void *argument )
{
    struct job *jobs = argument;
    int i;

    while (__atomic_load_n( &finished, __ATOMIC_ACQUIRE ) < THREADS)
        for (i = 0; i < THREADS; i++) pthread_kill( jobs[i].thread, SIGUSR1 );
    return NULL;
}

static int test_threads(void)
{
    struct job jobs[THREADS] = { 0 };
    struct later_place *place = new_place( 300 * (size_t)MB + 49152 );
    const uint64_t *ours, *chips;
    size_t word, wrong = 0, touched = 0, i;
    pthread_t disturber;

    const int before = bad;

    if (!place) return 1;
    finished = calm = 0;
    ours = (const uint64_t *)place->start;
    chips = (const uint64_t *)chip_of( place )->view;
    for (i = 0; i < THREADS; i++)
    {
        jobs[i].place = place;
        jobs[i].seed = (unsigned int)i + 1;
        jobs[i].tries = 30000;
        pthread_create( &jobs[i].thread, NULL, write_marks, &jobs[i] );
    }
    pthread_create( &disturber, NULL, disturb, jobs );
    pthread_join( disturber, NULL );
    __atomic_store_n( &calm, 1, __ATOMIC_RELEASE );
    for (i = 0; i < THREADS; i++) pthread_join( jobs[i].thread, NULL );

    for (i = 0; i * LATER_PIECE < place->size; i++) touched += place->pieces[i] != 0;
    if (touched != 200 || place->given != 200 * LATER_PIECE) bad++;
    for (word = 0; word < place->size / 8; word++)
    {
        if (chips[word] && chips[word] != mark( word )) wrong++;
        if (!place->pieces[word * 8 / LATER_PIECE] && chips[word]) wrong++;
        if (place->pieces[word * 8 / LATER_PIECE] && ours[word] != chips[word]) wrong++;
    }
    if (wrong) bad++;
    /* reading a new place, the last bytes, and right after the end */
    if (ours[0] || !place->pieces[0]) bad++;
    if ((place->start[place->size - 1] = 5) != 5 || chip_of( place )->view[place->size - 1] != 5) bad++;
    if (later_maybe( (uintptr_t)place->start + place->size, 1 )) bad++;
    end_place( place );
    return bad - before;
}

static void test_files( void *library )
{
    ssize_t (*wine_read)( int, void *, size_t ) = (ssize_t (*)( int, void *, size_t ))dlsym( library, "wine_read" );
    ssize_t (*wine_pread)( int, void *, size_t, off_t ) = (ssize_t (*)( int, void *, size_t, off_t ))dlsym( library, "wine_pread" );
    ssize_t (*wine_write)( int, const void *, size_t ) = (ssize_t (*)( int, const void *, size_t ))dlsym( library, "wine_write" );
    ssize_t (*wine_pwrite)( int, const void *, size_t, off_t ) = (ssize_t (*)( int, const void *, size_t, off_t ))dlsym( library, "wine_pwrite" );
    ssize_t (*wine_receive)( int, void *, size_t ) = (ssize_t (*)( int, void *, size_t ))dlsym( library, "wine_receive" );
    ssize_t (*wine_send)( int, const void *, size_t ) = (ssize_t (*)( int, const void *, size_t ))dlsym( library, "wine_send" );
    const size_t size = 10 * MB;
    struct later_place *place = new_place( 64 * MB );
    struct later_place *other = new_place( 64 * MB );
    char *plain = malloc( size ), *chip;
    int file = (int)syscall( __NR_memfd_create, "file", 1 ), pair[2];
    ssize_t part;
    size_t i;

    CHECK( "two places", place && other );
    if (!place || !other) return;
    chip = chip_of( place )->view;
    for (i = 0; i < size; i++) plain[i] = (char)(i * 31 + (i >> 12));
    CHECK( "a file", write( file, plain, size ) == (ssize_t)size && !lseek( file, 0, SEEK_SET ) );

    /* what would happen without: this is why later_open() is there */
    place->start[5 * MB - 1] = 1;
    part = pread( file, place->start + 5 * MB - 4096, 8192, 0 );
    printf( "Linux alone reads %zd of 8192 bytes\n", part );
    CHECK( "Linux alone does not read all", part != 8192 );

    CHECK( "read", wine_read( file, place->start + 5 * MB - 77, size ) == (ssize_t)size && !memcmp( chip + 5 * MB - 77, plain, size ) );
    CHECK( "pread", wine_pread( file, place->start + 30 * MB + 9, size - 100, 100 ) == (ssize_t)size - 100 && !memcmp( chip + 30 * MB + 9, plain + 100, size - 100 ) );
    CHECK( "nothing more was given", place->given == 21 * LATER_PIECE );
    CHECK( "write from an empty place", wine_write( file, place->start + 50 * MB, 5000 ) == 5000 );
    CHECK( "pwrite from an empty place", wine_pwrite( file, place->start + 55 * MB, 5000, 0 ) == 5000 );
    CHECK( "the file has zeros", pread( file, plain, 5000, 0 ) == 5000 && !plain[0] && !memcmp( plain, plain + 1, 4999 ) );
    CHECK( "a pair", !socketpair( AF_UNIX, SOCK_STREAM, 0, pair ) );
    CHECK( "send from an empty place", wine_send( pair[0], other->start + 3 * MB - 50, 100 ) == 100 );
    CHECK( "receive into an empty place", wine_receive( pair[1], other->start + 9 * MB - 50, 100 ) == 100 && other->given == 4 * LATER_PIECE );
    CHECK( "ordinary memory", wine_pread( file, plain, size, 0 ) == (ssize_t)size && wine_read( -1, plain, 1 ) == -1 && errno == EBADF );

    /* A failure must reach the program and not repeat for ever. Later there may be memory again. */
    chip_of( other )->fail = 1;
    CHECK( "no memory left", !can_write( other->start + 20 * MB ) && passed_on == 1 );
    CHECK( "reading a file then", wine_pread( file, other->start + 20 * MB, 100, 0 ) == -1 && errno == EFAULT );
    chip_of( other )->fail = 0;
    CHECK( "memory again", can_write( other->start + 20 * MB ) && chip_of( other )->view[20 * MB] == 1 );
    close( file );
    close( pair[0] );
    close( pair[1] );
    free( plain );
    end_place( place );
    end_place( other );
}

static void test_other_faults(void)
{
    struct later_place *place = new_place( 8 * MB );
    char *closed = mmap( NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 ), *old;
    sigjmp_buf jump;
    int before = passed_on;

    CHECK( "someone else's fault", !can_write( closed ) && passed_on == before + 1 );
    CHECK( "address zero", !can_write( (char *)8 ) && passed_on == before + 2 );
    CHECK( "ours still works", place && can_write( place->start + 100 ) );
    if (!place) return;
    /* A program that wants to run from there would come back for ever. */
    pthread_setspecific( jump_key, &jump );
    if (!sigsetjmp( jump, 1 )) ((void (*)(void))(place->start + 128))();
    pthread_setspecific( jump_key, NULL );
    CHECK( "running from there ends", passed_on == before + 3 );
    CHECK( "and it still works", can_write( place->start + 5 * MB ) );
    old = place->start;
    end_place( place );
    CHECK( "a place that is gone", !can_write( old ) && passed_on == before + 4 );
}

/* Places come and go while others are in use. */
static void *come_and_go( void *argument )
{
    struct job *job = argument;
    int i;

    for (i = 0; i < job->tries; i++)
    {
        struct later_place *place = new_place( (4 + (size_t)rand_r( &job->seed ) % 40) * MB );
        const size_t at = place ? (size_t)rand_r( &job->seed ) % place->size : 0;

        if (!place || (place->start[at] = 7) != 7 || chip_of( place )->view[at] != 7 || place->given != LATER_PIECE) job->stop++;
        if (place) end_place( place );
    }
    return NULL;
}

static void test_changes(void)
{
    struct job jobs[THREADS] = { 0 };
    int i, wrong = 0;

    for (i = 0; i < THREADS; i++)
    {
        jobs[i].seed = (unsigned int)i + 50;
        jobs[i].tries = 1500;
        pthread_create( &jobs[i].thread, NULL, come_and_go, &jobs[i] );
    }
    for (i = 0; i < THREADS; i++)
    {
        pthread_join( jobs[i].thread, NULL );
        wrong += jobs[i].stop;
    }
    CHECK( "12000 places that come and go", !wrong );
    CHECK( "nothing is left", !later.count && !later.asked && !later.given );
}

static void test_many(void)
{
    static struct later_place *places[LATER_PLACES + 1];
    int i, made = 0;

    for (i = 0; i <= LATER_PLACES; i++) made += (places[i] = new_place( 4 * MB )) != NULL;
    CHECK( "a place too many", made == LATER_PLACES && !places[LATER_PLACES] );
    CHECK( "the last one", can_write( places[LATER_PLACES - 1]->start ) );
    for (i = 0; i < made; i++) end_place( places[i] );
}

/* Half of the threads ask for whole parts, as for what only the chip uses, and the others touch pieces of them meanwhile. */
static void *open_parts( void *argument )
{
    struct job *job = argument;
    int i;

    for (i = 0; i < job->tries; i++)
    {
        const size_t at = (size_t)rand_r( &job->seed ) % job->place->size;
        const size_t size = 1 + (size_t)rand_r( &job->seed ) % (9 * MB);
        size_t piece;

        /* A part may reach past the end, and then has the last piece as well. */
        if (at / (10 * MB) % 3 == 0) continue; /* nobody uses these */
        if (at / (10 * MB) != (at + size - 1) / (10 * MB) && at + size < job->place->size) continue;
        if (job->stop)
        {
            if (!later_fill_part( job->place, at, size )) bad++;
            for (piece = at / LATER_PIECE; piece * LATER_PIECE < at + size && piece * LATER_PIECE < job->place->size; piece++)
                if (!__atomic_load_n( &job->place->pieces[piece], __ATOMIC_ACQUIRE )) bad++;
        }
        else ((volatile uint64_t *)job->place->start)[at / 8] = mark( at / 8 );
    }
    return NULL;
}

static void test_parts(void)
{
    struct job jobs[THREADS] = { 0 };
    struct later_place *place;
    size_t i, inside, part, given = 0, wrong = 0, joined = 0;
    int turn;

    for (turn = 0; turn < 20; turn++)
    {
        if (!(place = new_place( 300 * (size_t)MB + 49152 ))) break;
        for (i = 0; i < THREADS; i++)
        {
            jobs[i].place = place;
            jobs[i].seed = (unsigned int)(turn * THREADS + i) + 1;
            jobs[i].tries = 300;
            jobs[i].stop = i % 2;
            pthread_create( &jobs[i].thread, NULL, open_parts, &jobs[i] );
        }
        for (i = 0; i < THREADS; i++) pthread_join( jobs[i].thread, NULL );
        for (i = 0; i * LATER_PIECE < place->size; i++)
        {
            const size_t size = place->size - i * LATER_PIECE < LATER_PIECE ? place->size - i * LATER_PIECE : LATER_PIECE;
            const uint32_t name = later_made( place, i * LATER_PIECE + 100, &inside, &part );
            size_t first = i;

            if (place->pieces[i]) given += size;
            if (place->pieces[i] == LATER_JOINED) joined++;
            while (place->pieces[first] == LATER_JOINED) first--;
            if (name != place->pieces[first] || inside != (i - first) * LATER_PIECE + 100 || !part || i * LATER_PIECE + 100 + part > place->size) wrong++;
            if (i / 10 % 3 == 0 && i < 300 && place->pieces[i]) wrong++;
        }
        for (i = 0; i < place->size / 8; i += 64)
            if (((const uint64_t *)chip_of( place )->view)[i] && ((const uint64_t *)chip_of( place )->view)[i] != mark( i )) wrong++;
        if (given != place->given || given != later.given) wrong++;
        given = 0;
        end_place( place );
    }
    CHECK( "whole parts at once", turn == 20 && !wrong && joined > 100 );
    if (!(place = new_place( 40 * MB ))) return;
    chip_of( place )->fail = 1;
    CHECK( "no memory for a part", !later_fill_part( place, 3 * MB, 9 * MB ) && !place->given );
    CHECK( "nothing made there", !later_made( place, 5 * MB, &inside, &part ) && part == MB && !inside );
    chip_of( place )->fail = 0;
    CHECK( "a part of 36 MB", later_fill_part( place, 4 * MB, ~(size_t)0 ) && place->given == 36 * MB && chip_of( place )->made == 3 );
    CHECK( "what was made for it", later_made( place, 21 * MB + 5, &inside, &part ) == 2 && inside == MB + 5 && part == 15 * MB - 5 );
    CHECK( "a part after the end", later_fill_part( place, 40 * MB, MB ) && place->given == 36 * MB );
    CHECK( "written there", can_write( place->start + 39 * MB ) && chip_of( place )->view[39 * MB] == 1 );
    end_place( place );
}

static double now(void)
{
    struct timespec time;

    clock_gettime( CLOCK_MONOTONIC, &time );
    return (double)time.tv_sec * 1e6 + (double)time.tv_nsec / 1e3;
}

int main( int count, char **words )
{
    static char stack[64 << 10];
    const stack_t other = { .ss_sp = stack, .ss_size = sizeof(stack) };
    struct sigaction action = { 0 };
    char path[512];
    void *library;

    pthread_key_create( &jump_key, NULL );
    sigaltstack( &other, NULL );
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    action.sa_sigaction = fault;
    sigaction( SIGSEGV, &action, NULL );
    action.sa_flags = SA_RESTART;
    action.sa_handler = interrupt;
    sigaction( SIGUSR1, &action, NULL );

    if (count > 1 && !strcmp( words[1], "alone" ))
    {
        CHECK( "without Wine nothing changes", !new_place( 8 * MB ) );
        sigaction( SIGSEGV, NULL, &action );
        CHECK( "nor does the handler", action.sa_sigaction == fault );
    }
    else
    {
        snprintf( path, sizeof(path), "%.*s/later_test_ntdll.so", (int)(strrchr( words[0], '/' ) - words[0]), words[0] );
        library = dlopen( path, RTLD_NOW );
        CHECK( "a library like Wine's", library );
        if (library)
        {
            int i, wrong = 0;

            for (i = 0; i < 12; i++) wrong += test_threads();
            CHECK( "12 places of 300 MB with 8 threads each", !wrong );
            printf( "signals meanwhile: %d\n", interrupted );
            CHECK( "many signals", interrupted > 1000 );
            test_files( library );
            test_other_faults();
            test_changes();
            test_many();
            test_parts();
            {
                struct later_place *place = new_place( 200 * (size_t)MB );
                const double start = now();
                size_t i;

                for (i = 0; place && i < place->size; i += LATER_PIECE) place->start[i] = 1;
                printf( "microseconds for a piece: %.0f\n", (now() - start) / 200 );
                if (place) end_place( place );
            }
        }
    }
    printf( "result=%s\n", bad ? "failed" : "ok" );
    return bad ? 1 : 0;
}
