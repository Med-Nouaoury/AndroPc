// Checks quicknames.h against a plain search, also while the folder changes, and compares their speed.
// Ends with "all right", or says what is wrong.
//
// Build it with the NDK's clang (--target=aarch64-linux-android30 -D_GNU_SOURCE -O2) and run it on a
// phone with a folder it may write to: quicknames_test FOLDER. It makes a folder "quicknames" there
// and removes it at the end.
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdatomic.h>

typedef unsigned short WCHAR;
static WCHAR quick_fold(WCHAR c) { return c < 128 ? (WCHAR)toupper(c) : c; }
static int quick_wide(const char *text, int size, WCHAR *wide, int most) {
    int n = size < most ? size : most;
    for (int i = 0; i < n; i++) wide[i] = (unsigned char)text[i];
    return n;
}
#include "quicknames.h"

#define CHECK(x) do { if (!(x)) { printf("wrong: line %d: %s\n", __LINE__, #x); fflush(stdout); _exit(1); } } while (0)

static char folder[200];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static enum quick_answer find(const char *name, char *found) {
    WCHAR wide[QUICK_LONGEST];
    int length = quick_wide(name, (int)strlen(name), wide, QUICK_LONGEST);
    pthread_mutex_lock(&lock);
    enum quick_answer answer = quick_find(AT_FDCWD, folder, wide, length, found);
    pthread_mutex_unlock(&lock);
    return answer;
}

// The plain search, as Wine does it.
static int plain(const char *name, char *written) {
    DIR *d = opendir(folder);
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) if ((found = !strcasecmp(e->d_name, name))) strcpy(written, e->d_name);
    closedir(d);
    return found;
}

// Both searches have to agree, on the name as the folder writes it too. Android's shared storage
// keeps the old capital letters when only those change.
static int there(const char *name) {
    char a[300] = "", b[300] = "";
    enum quick_answer answer = find(name, a);
    CHECK(answer == (plain(name, b) ? QUICK_PRESENT : QUICK_ABSENT) && !strcmp(a, b));
    return answer == QUICK_PRESENT;
}

static const char *in(const char *name) {
    static _Thread_local char path[2][500];
    static _Thread_local int turn;
    turn ^= 1;
    snprintf(path[turn], sizeof(path[0]), "%s/%s", folder, name);
    return path[turn];
}

static void make(const char *name) {
    int fd = open(in(name), O_CREAT | O_WRONLY, 0600);
    CHECK(fd != -1);
    close(fd);
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static atomic_int stop, asked;

static void *ask(void *unused) {
    char name[64], found[300];
    unsigned int seed = (unsigned int)gettid();
    while (!stop) {
        int n = rand_r(&seed) % 900;
        snprintf(name, sizeof(name), "TEXTURE_%03d.DDS", n);
        enum quick_answer answer = find(name, found);
        CHECK(answer == (n < 600 ? QUICK_PRESENT : QUICK_ABSENT));
        if (n < 600) CHECK(!strcasecmp(found, name) && strcmp(found, name));
        asked++;
    }
    return NULL;
}

int main(int count, char **words) {
    char name[64], found[300];
    snprintf(folder, sizeof(folder), "%s/quicknames", count > 1 ? words[1] : ".");
    CHECK(!mkdir(folder, 0700));
    for (int i = 0; i < 600; i++) {
        snprintf(name, sizeof(name), "Texture_%03d.dds", i);
        make(name);
    }

    // Changes that follow each other at once, long before the folder counts as settled.
    for (int i = 0; i < 200; i++) {
        make("Fresh.sav");
        CHECK(there("FRESH.SAV"));
        CHECK(!rename(in("Fresh.sav"), in("fResh.sav")));
        CHECK(there("fresh.sav"));
        CHECK(!unlink(in("fResh.sav")));
        CHECK(!there("FRESH.SAV"));
    }
    CHECK(!quick_total);

    // The same with a folder that is kept.
    for (int i = 0; i < 3; i++) {
        sleep(QUICK_SETTLED + 2);
        CHECK(find("NOTHING", found) == QUICK_ABSENT && quick_total == 602);
        CHECK(find("texture_599.dds", found) == QUICK_PRESENT && quick_total == 602);
        make("Later.sav");
        CHECK(there("LATER.SAV") && !quick_total);
        if (i == 1) {
            CHECK(!rename(in("Later.sav"), in("Other.sav")));
            CHECK(!there("LATER.SAV") && there("OTHER.SAV"));
            CHECK(!unlink(in("Other.sav")));
        } else CHECK(!unlink(in("Later.sav")));
        CHECK(!there("LATER.SAV"));
    }
    sleep(QUICK_SETTLED + 2);

    pthread_t threads[8];
    for (int i = 0; i < 8; i++) pthread_create(&threads[i], NULL, ask, NULL);
    sleep(2);
    stop = 1;
    for (int i = 0; i < 8; i++) pthread_join(threads[i], NULL);
    CHECK(asked > 1000 && quick_total == 602);

    double begin = now();
    for (int i = 0; i < 300; i++) CHECK(!plain("nvapi64.dll", found));
    double slow = (now() - begin) / 300;
    begin = now();
    for (int i = 0; i < 3000; i++) CHECK(find("nvapi64.dll", found) == QUICK_ABSENT);
    double quick = (now() - begin) / 3000;

    for (int i = 0; i < 600; i++) {
        snprintf(name, sizeof(name), "Texture_%03d.dds", i);
        CHECK(!unlink(in(name)));
    }
    CHECK(!rmdir(folder));
    printf("a missing name among 600: %.0f us by reading, %.1f us kept\nall right\n", slow * 1e6, quick * 1e6);
    return 0;
}
