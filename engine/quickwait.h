// Quick waiting for Wine on Android.
//
// Games wait for events, semaphores and mutexes thousands of times per second. Wine asks its
// server each time, which puts two processes to sleep and wakes them again. On a PC, newer Linux
// kernels do this work themselves (/dev/ntsync), but Android has no such device.
//
// Here the objects live in memory that the server shares with every Windows program. A program
// takes or signals a free object with one atomic operation, and only calls the kernel (a futex)
// when a thread really has to sleep or be woken.
//
// Included by Wine's server (server/inproc_sync.c) and by its programs
// (dlls/ntdll/unix/sync.c). engine/quickwait.py puts it there.
#ifndef ANDROPC_QUICKWAIT_H
#define ANDROPC_QUICKWAIT_H

#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

enum quick_kind { QUICK_FREE, QUICK_AUTO_EVENT, QUICK_MANUAL_EVENT, QUICK_SEMAPHORE, QUICK_MUTEX };

#define QUICK_WATCHERS 8

struct quick_object {
    // Automatic event: 1 when set. Semaphore: its count. Mutex: the thread that owns it, or 0.
    // Manual event: bit 0 when set, and above it how often it was set, so that a thread
    // which was asleep still notices an event that was set and reset at once.
    _Atomic unsigned int state;
    _Atomic unsigned int limit;     // semaphore: highest count; mutex: how often its owner took it
    _Atomic unsigned int users;     // the server, and every program that knows the object
    _Atomic unsigned int sleepers;  // threads asleep on "state"
    _Atomic unsigned int crowd;     // threads that found no place in "watchers"
    _Atomic unsigned int bell;      // a thread's own object: rung to wake a thread with many objects
    _Atomic unsigned int watchers[QUICK_WATCHERS];  // own objects of threads to ring
    _Atomic unsigned char kind;
    _Atomic unsigned char abandoned;  // mutex: its owner ended without releasing it
    unsigned char spare[6];
};

_Static_assert(sizeof(struct quick_object) == 64, "one cache line each");

#define QUICK_COUNT (1u << 20)
#define QUICK_SIZE ((size_t)QUICK_COUNT * sizeof(struct quick_object))

static struct quick_object *quick_objects;

static inline int quick_map(int fd) {
    void *memory = mmap(NULL, QUICK_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) return -1;
    quick_objects = memory;
    return 0;
}

static inline long quick_futex_wait(_Atomic unsigned int *word, unsigned int seen, uint64_t until) {
    struct timespec t = {(time_t)(until / 1000000000), (long)(until % 1000000000)};
    return syscall(__NR_futex, word, FUTEX_WAIT_BITSET, seen, &t, NULL, FUTEX_BITSET_MATCH_ANY);
}

static inline void quick_futex_wake(_Atomic unsigned int *word, int threads) {
    int error = errno;
    syscall(__NR_futex, word, FUTEX_WAKE, threads, NULL, NULL, 0);
    errno = error;
}

// ---- signalling ----

static inline void quick_ring(struct quick_object *o) {
    atomic_fetch_add(&o->bell, 1);
    quick_futex_wake(&o->bell, INT_MAX);
}

// After "state" has changed: wakes threads that may take the object now.
static inline void quick_wake(struct quick_object *o, int threads) {
    atomic_thread_fence(memory_order_seq_cst);
    if (atomic_load(&o->sleepers)) quick_futex_wake(&o->state, threads);
    for (int i = 0; i < QUICK_WATCHERS; i++) {
        unsigned int watcher = atomic_load(&o->watchers[i]);
        if (watcher && watcher < QUICK_COUNT) quick_ring(&quick_objects[watcher]);
    }
}

static inline int quick_is_event(const struct quick_object *o) {
    return o->kind == QUICK_AUTO_EVENT || o->kind == QUICK_MANUAL_EVENT;
}

// Returns whether the event was set before.
static inline unsigned int quick_set(struct quick_object *o) {
    if (o->kind == QUICK_MANUAL_EVENT) {
        unsigned int old = atomic_load(&o->state);
        do {
            if (old & 1) return 1;
        } while (!atomic_compare_exchange_weak(&o->state, &old, old + 3));
        quick_wake(o, INT_MAX);
        return 0;
    }
    if (atomic_exchange(&o->state, 1)) return 1;
    quick_wake(o, 1);
    return 0;
}

static inline unsigned int quick_reset(struct quick_object *o) {
    if (o->kind == QUICK_MANUAL_EVENT) return atomic_fetch_and(&o->state, ~1u) & 1;
    return atomic_exchange(&o->state, 0);
}

// Sets an event only for threads that are waiting at this moment.
static inline unsigned int quick_pulse(struct quick_object *o) {
    unsigned int old;
    if (o->kind == QUICK_MANUAL_EVENT) {
        old = atomic_load(&o->state);
        while (!atomic_compare_exchange_weak(&o->state, &old, (old & ~1u) + 2)) {}
        quick_wake(o, INT_MAX);
        return old & 1;
    }
    old = quick_set(o);
    for (int i = 0; i < 20 && atomic_load(&o->state); i++) sched_yield();
    atomic_store(&o->state, 0);
    return old;
}

// Returns 0, or EOVERFLOW when the count would pass its limit.
static inline int quick_release_semaphore(struct quick_object *o, unsigned int count, unsigned int *before) {
    unsigned int old = atomic_load(&o->state), limit = atomic_load(&o->limit);
    do {
        if (count > limit - old) return EOVERFLOW;
    } while (!atomic_compare_exchange_weak(&o->state, &old, old + count));
    if (before) *before = old;
    if (count) quick_wake(o, count > INT_MAX ? INT_MAX : (int)count);
    return 0;
}

// Returns 0, or EPERM when another thread owns the mutex.
static inline int quick_release_mutex(struct quick_object *o, unsigned int thread, unsigned int *before) {
    if (atomic_load(&o->state) != thread) return EPERM;
    unsigned int taken = atomic_load(&o->limit);
    if (before) *before = taken;
    atomic_store(&o->limit, taken - 1);
    if (taken == 1) {
        atomic_store(&o->state, 0);
        quick_wake(o, 1);
    }
    return 0;
}

// ---- waiting ----

enum quick_result { QUICK_NO, QUICK_TAKEN, QUICK_TAKEN_ABANDONED };

// "start" is the state that a manual event had when the thread began to wait.
static inline enum quick_result quick_take(struct quick_object *o, unsigned int thread, unsigned int start) {
    unsigned int old = atomic_load(&o->state);
    switch (o->kind) {
    case QUICK_AUTO_EVENT:
        return old && atomic_compare_exchange_strong(&o->state, &old, 0) ? QUICK_TAKEN : QUICK_NO;
    case QUICK_MANUAL_EVENT:
        return (old & 1) || (old >> 1) != (start >> 1) ? QUICK_TAKEN : QUICK_NO;
    case QUICK_SEMAPHORE:
        while (old) {
            if (atomic_compare_exchange_weak(&o->state, &old, old - 1)) return QUICK_TAKEN;
        }
        return QUICK_NO;
    case QUICK_MUTEX:
        if (old == thread) {
            atomic_fetch_add(&o->limit, 1);
            return QUICK_TAKEN;
        }
        if (old || !atomic_compare_exchange_strong(&o->state, &old, thread)) return QUICK_NO;
        atomic_store(&o->limit, 1);
        return atomic_exchange(&o->abandoned, 0) ? QUICK_TAKEN_ABANDONED : QUICK_TAKEN;
    }
    return QUICK_NO;
}

static inline int quick_ready(struct quick_object *o, unsigned int thread) {
    unsigned int state = atomic_load(&o->state);
    if (o->kind == QUICK_MANUAL_EVENT) return state & 1;
    if (o->kind == QUICK_MUTEX) return !state || state == thread;
    return state != 0;
}

// Gives back what quick_take took, when a thread wanted several objects and missed one.
static inline void quick_give_back(struct quick_object *o, unsigned int thread, enum quick_result result) {
    if (o->kind == QUICK_AUTO_EVENT) quick_set(o);
    else if (o->kind == QUICK_SEMAPHORE) quick_release_semaphore(o, 1, NULL);
    else if (o->kind == QUICK_MUTEX) {
        if (result == QUICK_TAKEN_ABANDONED) atomic_store(&o->abandoned, 1);
        quick_release_mutex(o, thread, NULL);
    }
}

static inline uint64_t quick_now(clockid_t clock) {
    struct timespec t;
    clock_gettime(clock, &t);
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}

// Until when to sleep at most. A thread looks again after a while even without being woken,
// because the thread that should wake it may have been ended at the wrong moment.
static inline uint64_t quick_nap(uint64_t deadline, uint64_t longest) {
    uint64_t now = quick_now(CLOCK_MONOTONIC);
    return deadline - now > longest && deadline > now ? now + longest : deadline;
}

#define QUICK_LOOK_AGAIN 2000000000ull
#define QUICK_CROWDED 1000000ull
#define QUICK_TRIES 60

static inline void quick_pause(void) {
#ifdef __aarch64__
    __asm__ volatile("isb");
#endif
}

struct quick_wait {
    const int *objects;
    unsigned int count;
    int all;              // wait for all objects together, not for any one
    int own;              // the thread's own object, or 0 when it cannot be interrupted
    unsigned int thread;
    uint64_t deadline;    // CLOCK_MONOTONIC nanoseconds, 0 for "only look", or UINT64_MAX
    unsigned int index;   // out: the object that was taken, or "count" when interrupted
};

// Tries to finish the wait now. Returns 0, EOWNERDEAD, or -1 when it has to go on.
static inline int quick_try(struct quick_wait *w, const unsigned int *starts) {
    enum quick_result results[64];
    if (!w->all) {
        for (unsigned int i = 0; i < w->count; i++) {
            enum quick_result result = quick_take(&quick_objects[w->objects[i]], w->thread, starts[i]);
            if (result == QUICK_NO) continue;
            w->index = i;
            return result == QUICK_TAKEN_ABANDONED ? EOWNERDEAD : 0;
        }
        return -1;
    }
    for (;;) {
        unsigned int i;
        int abandoned = 0;
        for (i = 0; i < w->count; i++) {
            if (!quick_ready(&quick_objects[w->objects[i]], w->thread)) return -1;
        }
        for (i = 0; i < w->count; i++) {
            struct quick_object *o = &quick_objects[w->objects[i]];
            results[i] = quick_take(o, w->thread, atomic_load(&o->state));
            if (results[i] == QUICK_NO) break;
            if (results[i] == QUICK_TAKEN_ABANDONED) abandoned = 1;
        }
        if (i == w->count) {
            w->index = 0;
            return abandoned ? EOWNERDEAD : 0;
        }
        while (i--) quick_give_back(&quick_objects[w->objects[i]], w->thread, results[i]);
        sched_yield();
    }
}

static inline int quick_interrupted(struct quick_wait *w) {
    if (!w->own || !(atomic_load(&quick_objects[w->own].state) & 1)) return 0;
    w->index = w->count;
    return 1;
}

static inline int quick_watch(struct quick_object *o, unsigned int own) {
    for (int i = 0; i < QUICK_WATCHERS; i++) {
        unsigned int free = 0;
        if (atomic_compare_exchange_strong(&o->watchers[i], &free, own)) return i;
    }
    atomic_fetch_add(&o->crowd, 1);
    return -1;
}

static inline void quick_unwatch(struct quick_object *o, int place) {
    if (place >= 0) atomic_store(&o->watchers[place], 0);
    else atomic_fetch_sub(&o->crowd, 1);
}

// One object and nothing that interrupts: sleep on the object itself.
static inline int quick_wait_one(struct quick_wait *w, const unsigned int *starts) {
    struct quick_object *o = &quick_objects[w->objects[0]];
    int result;
    atomic_fetch_add(&o->sleepers, 1);
    for (;;) {
        unsigned int state = atomic_load(&o->state);
        if ((result = quick_try(w, starts)) >= 0) break;
        // Not free any more or free again: look at the new state first.
        if (o->kind == QUICK_MUTEX ? !state : o->kind == QUICK_MANUAL_EVENT ? state & 1 : state) continue;
        if (quick_now(CLOCK_MONOTONIC) >= w->deadline) {
            result = ETIMEDOUT;
            break;
        }
        quick_futex_wait(&o->state, state, quick_nap(w->deadline, QUICK_LOOK_AGAIN));
    }
    atomic_fetch_sub(&o->sleepers, 1);
    return result;
}

// Several objects: every one of them gets this thread's bell to ring. "bell" is the thread's own object.
static inline int quick_wait_many(struct quick_wait *w, const unsigned int *starts, int bell) {
    struct quick_object *own = &quick_objects[bell];
    int places[65], result, crowded = 0;
    for (unsigned int i = 0; i < w->count; i++) {
        places[i] = quick_watch(&quick_objects[w->objects[i]], (unsigned int)bell);
        if (places[i] < 0) crowded = 1;
    }
    places[w->count] = quick_watch(own, (unsigned int)bell);
    if (places[w->count] < 0) crowded = 1;
    for (;;) {
        unsigned int seen = atomic_load(&own->bell);
        if ((result = quick_try(w, starts)) >= 0) break;
        if (quick_interrupted(w)) {
            result = 0;
            break;
        }
        if (quick_now(CLOCK_MONOTONIC) >= w->deadline) {
            result = ETIMEDOUT;
            break;
        }
        quick_futex_wait(&own->bell, seen, quick_nap(w->deadline, crowded ? QUICK_CROWDED : QUICK_LOOK_AGAIN));
    }
    for (unsigned int i = 0; i < w->count; i++) quick_unwatch(&quick_objects[w->objects[i]], places[i]);
    quick_unwatch(own, places[w->count]);
    return result;
}

// Returns 0, ETIMEDOUT or EOWNERDEAD. get_bell gives the thread's own object when it is needed.
static inline int quick_wait(struct quick_wait *w, int (*get_bell)(void)) {
    unsigned int starts[64];
    int result;
    for (unsigned int i = 0; i < w->count; i++) starts[i] = atomic_load(&quick_objects[w->objects[i]].state);
    for (int i = 0;; i++) {
        if ((result = quick_try(w, starts)) >= 0) return result;
        if (quick_interrupted(w)) return 0;
        if (!w->deadline) return ETIMEDOUT;
        if (i == QUICK_TRIES) break;
        quick_pause();
    }
    if (w->count == 1 && !w->own) return quick_wait_one(w, starts);
    return quick_wait_many(w, starts, w->own ? w->own : get_bell());
}

#endif
