// Checks quickwait.h with many threads and two processes. Ends with "all right", or says what is wrong.
//
// Build it with the NDK's clang (--target=aarch64-linux-android30 -D_GNU_SOURCE -O2) and run it on a phone:
// mistakes in the order of memory accesses show up on ARM processors, not on PCs.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include "quickwait.h"

#define CHECK(x) do { if (!(x)) { printf("wrong: line %d: %s\n", __LINE__, #x); fflush(stdout); _exit(1); } } while (0)
#define SECOND 1000000000ull

static _Atomic unsigned int next_object = 1;
static _Thread_local int own;

static int make(enum quick_kind kind, unsigned int state, unsigned int limit) {
    int index = (int)atomic_fetch_add(&next_object, 1);
    struct quick_object *o = &quick_objects[index];
    o->state = state;
    o->limit = limit;
    o->kind = kind;
    return index;
}

static int bell(void) {
    if (!own) own = make(QUICK_MANUAL_EVENT, 0, 0);
    return own;
}

static uint64_t in(uint64_t time) { return quick_now(CLOCK_MONOTONIC) + time; }

static unsigned int me(void) { return (unsigned int)gettid(); }

// Returns the index, 100 for "too late", or 200 + index for an abandoned mutex.
static int wait_for(const int *objects, unsigned int count, int all, uint64_t deadline, int alert) {
    struct quick_wait w = {.objects = objects, .count = count, .all = all, .own = alert ? bell() : 0, .thread = me(), .deadline = deadline};
    int result = quick_wait(&w, bell);
    CHECK(result == 0 || result == ETIMEDOUT || result == EOWNERDEAD);
    return result == ETIMEDOUT ? 100 : (int)w.index + (result ? 200 : 0);
}

static void take(int object) { CHECK(wait_for(&object, 1, 0, in(20 * SECOND), 0) == 0); }

static void simple(void) {
    int automatic = make(QUICK_AUTO_EVENT, 0, 0), manual = make(QUICK_MANUAL_EVENT, 0, 0);
    int semaphore = make(QUICK_SEMAPHORE, 1, 2), mutex = make(QUICK_MUTEX, 0, 0);
    unsigned int before;
    CHECK(wait_for(&automatic, 1, 0, 0, 0) == 100);
    uint64_t start = quick_now(CLOCK_MONOTONIC);
    CHECK(wait_for(&automatic, 1, 0, in(SECOND / 20), 0) == 100);
    uint64_t took = quick_now(CLOCK_MONOTONIC) - start;
    CHECK(took >= SECOND / 20 && took < SECOND);
    CHECK(quick_set(&quick_objects[automatic]) == 0 && quick_set(&quick_objects[automatic]) == 1);
    CHECK(wait_for(&automatic, 1, 0, 0, 0) == 0 && wait_for(&automatic, 1, 0, 0, 0) == 100);
    quick_set(&quick_objects[manual]);
    CHECK(wait_for(&manual, 1, 0, 0, 0) == 0 && wait_for(&manual, 1, 0, 0, 0) == 0);
    CHECK(quick_reset(&quick_objects[manual]) == 1 && quick_reset(&quick_objects[manual]) == 0);
    CHECK(wait_for(&manual, 1, 0, 0, 0) == 100);
    CHECK(quick_release_semaphore(&quick_objects[semaphore], 2, NULL) == EOVERFLOW);
    CHECK(quick_release_semaphore(&quick_objects[semaphore], 1, &before) == 0 && before == 1);
    CHECK(wait_for(&semaphore, 1, 0, 0, 0) == 0 && wait_for(&semaphore, 1, 0, 0, 0) == 0 && wait_for(&semaphore, 1, 0, 0, 0) == 100);
    CHECK(wait_for(&mutex, 1, 0, 0, 0) == 0 && wait_for(&mutex, 1, 0, 0, 0) == 0);
    CHECK(quick_release_mutex(&quick_objects[mutex], me() + 1, NULL) == EPERM);
    CHECK(quick_release_mutex(&quick_objects[mutex], me(), &before) == 0 && before == 2);
    CHECK(quick_release_mutex(&quick_objects[mutex], me(), &before) == 0 && before == 1);
    CHECK(quick_release_mutex(&quick_objects[mutex], me(), NULL) == EPERM);
    quick_objects[mutex].abandoned = 1;
    CHECK(wait_for(&mutex, 1, 0, 0, 0) == 200 && wait_for(&mutex, 1, 0, 0, 0) == 0);
    // Several objects: the first free one, and all or nothing.
    int some[] = {automatic, manual, semaphore};
    CHECK(wait_for(some, 3, 0, in(SECOND / 50), 0) == 100);
    quick_release_semaphore(&quick_objects[semaphore], 1, NULL);
    CHECK(wait_for(some, 3, 1, in(SECOND / 50), 0) == 100 && quick_objects[semaphore].state == 1);
    CHECK(wait_for(some, 3, 0, 0, 0) == 2);
    // An interruption counts only when no object is free.
    quick_set(&quick_objects[bell()]);
    CHECK(wait_for(some, 3, 0, in(SECOND), 1) == 3);
    quick_set(&quick_objects[automatic]);
    CHECK(wait_for(some, 3, 0, in(SECOND), 1) == 0);
    quick_reset(&quick_objects[bell()]);
    for (int i = 0; i < 3; i++) CHECK(quick_objects[some[i]].sleepers == 0 && quick_objects[some[i]].crowd == 0);
}

// Two sides hand a turn to each other. A lost wake-up shows as a wait of 2 seconds or more.
static int ping, pong, done_event, other;
static int rounds = 60000;

static void *answer(void *many) {
    int objects[] = {other, ping};
    for (int i = 0; i < rounds; i++) {
        if (many) CHECK(wait_for(objects, 2, 0, in(20 * SECOND), i & 1) == 1);
        else take(ping);
        quick_set(&quick_objects[pong]);
    }
    return NULL;
}

static double turns(int many, int processes) {
    pthread_t thread;
    pid_t child = 0;
    uint64_t start = quick_now(CLOCK_MONOTONIC);
    if (processes && !(child = fork())) {
        own = 0;
        answer(many ? &many : NULL);
        _exit(0);
    }
    if (!processes) pthread_create(&thread, NULL, answer, many ? &many : NULL);
    for (int i = 0; i < rounds; i++) {
        uint64_t before = quick_now(CLOCK_MONOTONIC);
        quick_set(&quick_objects[ping]);
        take(pong);
        CHECK(quick_now(CLOCK_MONOTONIC) - before < 3 * SECOND / 2);
    }
    if (processes) {
        int status;
        waitpid(child, &status, 0);
        CHECK(status == 0);
    } else pthread_join(thread, NULL);
    return (double)(quick_now(CLOCK_MONOTONIC) - start) / rounds / 1000;
}

// Many threads take from and give to the same objects; nothing may get lost or double.
static int stock, gate, pool, plain;
static _Atomic int inside, taken;

static void *worker(void *number) {
    int kind = (int)(intptr_t)number % 3, both[] = {gate, pool};
    for (int i = 0; i < 4000; i++) {
        if (kind == 0) take(gate);
        else if (kind == 1) CHECK(wait_for(both, 2, 1, in(20 * SECOND), 0) == 0);
        else {
            int first[] = {other, gate};
            CHECK(wait_for(first, 2, 0, in(20 * SECOND), i & 1) == 1);
        }
        CHECK(atomic_fetch_add(&inside, 1) == 0);
        plain++;
        CHECK(atomic_fetch_sub(&inside, 1) == 1);
        if (kind == 1) quick_release_semaphore(&quick_objects[pool], 1, NULL);
        CHECK(quick_release_mutex(&quick_objects[gate], me(), NULL) == 0);
    }
    return NULL;
}

static void *buyer(void *unused) {
    int objects[] = {stock, done_event};
    (void)unused;
    while (wait_for(objects, 2, 0, in(20 * SECOND), 0) == 0) atomic_fetch_add(&taken, 1);
    return NULL;
}

// Every thread that waits for a manual event wakes, even when it is reset at once.
static _Atomic int woken, ready;
static void *sleeper(void *many) {
    int objects[] = {other, ping};
    atomic_fetch_add(&ready, 1);
    CHECK(many ? wait_for(objects, 2, 0, in(5 * SECOND), 0) == 1 : wait_for(&ping, 1, 0, in(5 * SECOND), 0) == 0);
    atomic_fetch_add(&woken, 1);
    return NULL;
}

int main(void) {
    int fd = memfd_create("test", 0);
    CHECK(fd >= 0 && !ftruncate(fd, (off_t)QUICK_SIZE) && !quick_map(fd));
    pthread_t threads[24];
    simple();

    other = make(QUICK_MANUAL_EVENT, 0, 0);
    for (int mode = 0; mode < 4; mode++) {
        ping = make(QUICK_AUTO_EVENT, 0, 0);
        pong = make(QUICK_AUTO_EVENT, 0, 0);
        double time = turns(mode & 1, mode & 2);
        printf("%s, %s: %.1f microseconds for two turns\n", mode & 2 ? "two processes" : "two threads", mode & 1 ? "two objects" : "one object", time);
        fflush(stdout);
    }

    gate = make(QUICK_MUTEX, 0, 0);
    pool = make(QUICK_SEMAPHORE, 3, 3);
    for (intptr_t i = 0; i < 12; i++) pthread_create(&threads[i], NULL, worker, (void *)i);
    for (int i = 0; i < 12; i++) pthread_join(threads[i], NULL);
    CHECK(plain == 48000 && quick_objects[pool].state == 3 && quick_objects[gate].state == 0);

    stock = make(QUICK_SEMAPHORE, 0, 1000000);
    done_event = make(QUICK_MANUAL_EVENT, 0, 0);
    for (int i = 0; i < 12; i++) pthread_create(&threads[i], NULL, buyer, NULL);  // more than there are watchers
    for (int i = 0; i < 20000; i++) quick_release_semaphore(&quick_objects[stock], 1 + (i & 1), NULL);
    while (quick_objects[stock].state) usleep(1000);
    quick_set(&quick_objects[done_event]);
    for (int i = 0; i < 12; i++) pthread_join(threads[i], NULL);
    CHECK(taken == 30000);

    for (int mode = 0; mode < 4; mode++) {
        ping = make(QUICK_MANUAL_EVENT, 0, 0);
        ready = woken = 0;
        for (int i = 0; i < 6; i++) pthread_create(&threads[i], NULL, sleeper, mode & 1 ? &ready : NULL);
        while (ready < 6) usleep(1000);
        usleep(50000);
        if (mode & 2) quick_pulse(&quick_objects[ping]);
        else { quick_set(&quick_objects[ping]); quick_reset(&quick_objects[ping]); }
        for (int i = 0; i < 6; i++) pthread_join(threads[i], NULL);
        CHECK(woken == 6);
    }
    for (unsigned int i = 1; i < next_object; i++) {
        CHECK(!quick_objects[i].sleepers && !quick_objects[i].crowd);
        for (int k = 0; k < QUICK_WATCHERS; k++) CHECK(!quick_objects[i].watchers[k]);
    }
    puts("all right");
    return 0;
}
