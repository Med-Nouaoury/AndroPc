/* Tests giveback.h on Android: free memory goes back, memory in use stays whole, and other threads can go on meanwhile.
 * Build for the phone with the NDK, copy it there and run it. Prints what it found, and returns 0 when all is well. */
#include <dirent.h>
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>
#include "giveback.h"

enum { BLOCKS = 200000, THREADS = 4 };

static atomic_int stop;
static atomic_long longest;

static double now(void)
{
    struct timespec t;

    clock_gettime( CLOCK_MONOTONIC, &t );
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void *busy( void *arg )
{
    unsigned int seed = (unsigned int)(uintptr_t)arg;

    while (!atomic_load( &stop ))
    {
        double start = now();
        size_t size = 16 + rand_r( &seed ) % 4000;
        char *block = malloc( size );
        long took;

        block[0] = 1;
        block[size - 1] = 2;
        free( block );
        took = (long)((now() - start) * 1000);
        if (took > atomic_load( &longest )) atomic_store( &longest, took );
    }
    return NULL;
}

/* The thread that Wine's programs get: is it there, and deaf to signals? */
static int deaf_thread(void)
{
    char path[300], line[200];
    struct dirent *entry;
    int found = 0, deaf = 0;
    DIR *folder = opendir( "/proc/self/task" );

    while (folder && (entry = readdir( folder )))
    {
        FILE *file;
        int ours = 0;
        unsigned long long blocked;

        snprintf( path, sizeof(path), "/proc/self/task/%s/status", entry->d_name );
        if (!(file = fopen( path, "re" ))) continue;
        while (fgets( line, sizeof(line), file ))
        {
            if (!strncmp( line, "Name:\tgiveback", 14 )) { ours = 1; found++; }
            if (ours && sscanf( line, "SigBlk: %llx", &blocked ) == 1 && (blocked >> (SIGUSR1 - 1) & 1) && (blocked >> (SIGQUIT - 1) & 1)) deaf++;
        }
        fclose( file );
    }
    if (folder) closedir( folder );
    return found == 1 && deaf == 1;
}

/* A round in a thread as small as the real one. */
static void *small_thread( void *given )
{
    giveback_short();
    *(long *)given = giveback_round();
    return NULL;
}

int main(void)
{
    static uint32_t *blocks[BLOCKS];
    static unsigned short words[BLOCKS];
    pthread_t threads[THREADS], small;
    pthread_attr_t attr;
    unsigned int seed = 7, i, k, broken = 0;
    long full, sparse, given, quiet;
    double start, took;

    for (i = 0; i < BLOCKS; i++)
    {
        words[i] = 4 + rand_r( &seed ) % 500;
        blocks[i] = malloc( words[i] * 4 );
        for (k = 0; k < words[i]; k++) blocks[i][k] = i ^ k;
    }
    full = giveback_held();
    /* a program frees most of it, but not all */
    for (i = 0; i < BLOCKS; i++) if (i % 64) { free( blocks[i] ); blocks[i] = NULL; }
    sparse = giveback_held();
    for (i = 0; i < THREADS; i++) pthread_create( &threads[i], NULL, busy, (void *)(uintptr_t)(i + 1) );
    sleep( 1 );
    quiet = atomic_exchange( &longest, 0 );
    start = now();
    pthread_attr_init( &attr );
    pthread_attr_setstacksize( &attr, 64 * 1024 );
    pthread_create( &small, &attr, small_thread, &given );
    pthread_join( small, NULL );
    took = now() - start;
    sleep( 1 );
    atomic_store( &stop, 1 );
    for (i = 0; i < THREADS; i++) pthread_join( threads[i], NULL );
    for (i = 0; i < BLOCKS; i++) if (blocks[i]) for (k = 0; k < words[i]; k++) broken += blocks[i][k] != (i ^ k);

    printf( "TEST full %ld MB, most of it freed %ld MB, given back %ld MB in %.1f ms\n", full, sparse, given, took );
    printf( "TEST longest request %ld us before, %ld us during\n", quiet, atomic_load( &longest ) );
    printf( "TEST broken words %u, short of memory %d, next after a good round %u s, after an empty one %u s, at most %u s\n",
            broken, giveback_short(), giveback_next( 160, 100 ), giveback_next( 20, 0 ), giveback_next( 320, 0 ) );
    giveback_start();
    usleep( 200000 );
    k = deaf_thread();
    printf( "TEST thread %s\n", k ? "is there and deaf to signals" : "MISSING" );
    i = k && !broken && given > full / 2 && giveback_next( 160, 100 ) == 20 && giveback_next( 20, 0 ) == 40 && giveback_next( 320, 0 ) == 320;
    puts( i ? "TEST passed" : "TEST FAILED" );
    return !i;
}
