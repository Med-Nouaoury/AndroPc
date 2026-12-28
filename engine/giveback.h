/* Gives memory that a program has freed back to the phone.
 *
 * Android's malloc keeps what is freed for the next request, and takes it back only from apps that it started itself.
 * Windows programs are started by us, so theirs is kept for good: after the driver has prepared a few hundred shaders,
 * half of its memory is free and still taken. A small thread in every program asks for it, but only while the phone is
 * short of memory, and less and less often where there is nothing to give. */
#ifndef ANDROPC_GIVEBACK_H
#define ANDROPC_GIVEBACK_H

#include <malloc.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GIVEBACK_PURGE     (-101) /* M_PURGE, since Android 9 */
#define GIVEBACK_PURGE_ALL (-104) /* M_PURGE_ALL, since Android 14 */
#define GIVEBACK_SHORTEST  20     /* seconds between two rounds */
#define GIVEBACK_LONGEST   320
#define GIVEBACK_WORTH     16     /* MB that make a round worth repeating soon */

/* MB of ordinary memory that this program has in the phone's memory now, or -1. */
static long giveback_held(void)
{
    long all = -1, resident = -1, shared = -1;
    FILE *file = fopen( "/proc/self/statm", "re" );

    if (!file) return -1;
    if (fscanf( file, "%ld %ld %ld", &all, &resident, &shared ) != 3) resident = shared = -1;
    fclose( file );
    return resident < 0 ? -1 : (resident - shared) / ((1 << 20) / sysconf( _SC_PAGESIZE ));
}

/* Whether less than a quarter of the phone's memory is left. */
static int giveback_short(void)
{
    char line[128];
    long value, total = 0, left = 0;
    FILE *file = fopen( "/proc/meminfo", "re" );

    if (!file) return 0;
    while ((!total || !left) && fgets( line, sizeof(line), file ))
    {
        if (sscanf( line, "MemTotal: %ld", &value ) == 1) total = value;
        else if (sscanf( line, "MemAvailable: %ld", &value ) == 1) left = value;
    }
    fclose( file );
    return total && left && left < total / 4;
}

/* One round. Returns the MB that came free. */
static long giveback_round(void)
{
    long before = giveback_held(), after;

    if (!mallopt( GIVEBACK_PURGE_ALL, 0 )) mallopt( GIVEBACK_PURGE, 0 );
    after = giveback_held();
    return before > after && after >= 0 ? before - after : 0;
}

static unsigned int giveback_next( unsigned int wait, long given )
{
    if (given >= GIVEBACK_WORTH) return GIVEBACK_SHORTEST;
    return wait * 2 < GIVEBACK_LONGEST ? wait * 2 : GIVEBACK_LONGEST;
}

static void *giveback_thread( void *arg )
{
    unsigned int wait = GIVEBACK_SHORTEST;

    (void)arg;
    pthread_setname_np( pthread_self(), "giveback" );
    for (;;)
    {
        sleep( wait );
        if (giveback_short()) wait = giveback_next( wait, giveback_round() );
    }
    return NULL;
}

static void giveback_start(void)
{
    const char *off = getenv( "ANDROPC_KEEP_FREED" );
    pthread_attr_t attr;
    pthread_t thread;
    sigset_t all, old;

    if (off && *off == '1') return;
    /* Wine talks to its threads by signals, and this is not one of them */
    sigfillset( &all );
    pthread_sigmask( SIG_SETMASK, &all, &old );
    pthread_attr_init( &attr );
    pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
    pthread_attr_setstacksize( &attr, 64 * 1024 );
    pthread_create( &thread, &attr, giveback_thread, NULL );
    pthread_attr_destroy( &attr );
    pthread_sigmask( SIG_SETMASK, &old, NULL );
}

#endif
