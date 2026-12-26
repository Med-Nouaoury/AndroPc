// A PC (x86_64) program that AndroPC runs through Box64 to prove the engine works.
// Prints "key=value" lines; the last one is "result=ok" when every check passed.
#include <cpuid.h>
#include <emmintrin.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef __x86_64__
#error "build this for x86_64"
#endif

#define THREADS 4
#define PER_THREAD 100000

static int failures;

static void check(const char* name, int ok) {
    printf("%s=%s\n", name, ok ? "ok" : "failed");
    if (!ok) failures++;
}

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

// Written in x86 assembly, so it cannot pass unless PC instructions really run.
static uint64_t sum_to(uint64_t n) {
    uint64_t total = 0;
    __asm__ volatile("1: addq %1, %0\n\tdecq %1\n\tjnz 1b" : "+r"(total), "+r"(n) : : "cc");
    return total;
}

static int sse_works(void) {
    __m128d a = _mm_set_pd(9.0, 16.0);
    double out[2];
    _mm_storeu_pd(out, _mm_add_pd(_mm_sqrt_pd(a), _mm_set1_pd(0.5)));
    return out[0] == 4.5 && out[1] == 3.5;
}

static long counter;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static long atomic_counter;

static void* worker(void* unused) {
    (void)unused;
    for (int i = 0; i < PER_THREAD; i++) {
        __atomic_fetch_add(&atomic_counter, 1, __ATOMIC_SEQ_CST);
        if (i % 100 == 0) {
            pthread_mutex_lock(&lock);
            counter++;
            pthread_mutex_unlock(&lock);
        }
    }
    return NULL;
}

static int threads_work(void) {
    pthread_t t[THREADS];
    for (int i = 0; i < THREADS; i++) {
        if (pthread_create(&t[i], NULL, worker, NULL)) return 0;
    }
    for (int i = 0; i < THREADS; i++) pthread_join(t[i], NULL);
    return atomic_counter == (long)THREADS * PER_THREAD && counter == (long)THREADS * PER_THREAD / 100;
}

static int count_primes(int limit) {
    unsigned char* composite = calloc(limit, 1);
    int primes = 0;
    if (!composite) return -1;
    for (int i = 2; i < limit; i++) {
        if (composite[i]) continue;
        primes++;
        for (int64_t j = (int64_t)i * i; j < limit; j += i) composite[j] = 1;
    }
    free(composite);
    return primes;
}

int main(void) {
    unsigned a, b, c, d;
    char vendor[13] = {0};
    if (__get_cpuid(0, &a, &b, &c, &d)) {
        memcpy(vendor, &b, 4);
        memcpy(vendor + 4, &d, 4);
        memcpy(vendor + 8, &c, 4);
    }
    printf("arch=x86_64\ncpu=%s\n", vendor);
    check("integer", sum_to(100000) == 5000050000ull);
    check("sse", sse_works());
    check("math", fabs(sin(1.0) - 0.8414709848078965) < 1e-12);
    check("threads", threads_work());

    double start = now_ms();
    int primes = count_primes(20000000);
    check("primes", primes == 1270607);
    printf("primes_ms=%.0f\n", now_ms() - start);

    printf("result=%s\n", failures ? "failed" : "ok");
    return failures ? 1 : 0;
}
