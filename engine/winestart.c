// Starts Wine inside AndroPC.
//
// Android lets an app start programs only from its installed library folder, and never lets it
// run code pages that were loaded from a file and then changed. Wine needs both, so this small
// program is the "wine" that Wine starts (through a link in Wine's own folder), and it replaces
// mprotect with a version that moves changed code pages into plain memory first.
#include <dlfcn.h>
#include <errno.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define EXPORT __attribute__((visibility("default")))

// Wine looks this up to learn about memory reserved before it started. Nothing is.
EXPORT const void *wine_main_preload_info = NULL;

static int protect(void *start, size_t size, int prot) {
    return (int)syscall(__NR_mprotect, start, size, prot);
}

// Found before libc's own mprotect by every library this program loads.
EXPORT int mprotect(void *start, size_t size, int prot) {
    if (!protect(start, size, prot)) return 0;
    if (errno != EACCES || !(prot & PROT_EXEC)) return -1;

    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    if ((uintptr_t)start % page) {
        errno = EINVAL;
        return -1;
    }
    size = (size + page - 1) & ~(page - 1);
    // Build the copy elsewhere, then swap it in with one call, so that other threads
    // never see the range missing.
    void *copy = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (copy == MAP_FAILED) return -1;
    int failed = protect(start, size, PROT_READ);
    if (!failed) {
        memcpy(copy, start, size);
        __builtin___clear_cache((char *)copy, (char *)copy + size);
        failed = protect(copy, size, prot);
    }
    if (!failed) failed = mremap(copy, size, size, MREMAP_MAYMOVE | MREMAP_FIXED, start) == MAP_FAILED;
    if (failed) {
        int error = errno;
        munmap(copy, size);
        errno = error;
        return -1;
    }
    __builtin___clear_cache((char *)start, (char *)start + size);
    return 0;
}

int main(int argc, char **argv) {
    // Android gives large pieces of freed memory back at once, except in its own apps, where it waits a second. The graphics
    // driver frees and asks again all the time: while a game loaded, that was 430 MB a second, each page cleared anew.
    mallopt(M_DECAY_TIME, 1);

    const char *slash = strrchr(argv[0], '/');
    char *path;
    if (!slash || asprintf(&path, "%.*s/ntdll.so", (int)(slash - argv[0]), argv[0]) < 0) {
        fprintf(stderr, "winestart: needs a full path, got %s\n", argv[0]);
        return 1;
    }
    void *ntdll = dlopen(path, RTLD_NOW);
    if (!ntdll) {
        fprintf(stderr, "winestart: %s\n", dlerror());
        return 1;
    }
    void (*start)(int, char **) = (void (*)(int, char **))dlsym(ntdll, "__wine_main");
    if (start) start(argc, argv);
    fprintf(stderr, "winestart: Wine did not start\n");
    return 1;
}
