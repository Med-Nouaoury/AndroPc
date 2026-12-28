// Quick file names for Wine on Android.
//
// Windows does not care about capital letters in file names, Android does. When Wine does not find
// a name as it is written, it reads the whole folder and compares every name, and it does so twice
// for each file that is missing. Games ask for missing files all the time: one looked for a library
// of its graphics card 570 times a second, and that took a tenth of all its processor time.
//
// Here the names of a folder are kept after they were read once. Before each use the folder's own
// date is asked for: it changes whenever a name in it is added, removed or changed, and then the
// folder is read again.
//
// Included by Wine's dlls/ntdll/unix/file.c, engine/quickwait.py puts it there. The including file
// provides quick_fold (a letter as Windows compares it) and quick_wide (UTF-8 to UTF-16).
#ifndef ANDROPC_QUICKNAMES_H
#define ANDROPC_QUICKNAMES_H

#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum quick_answer { QUICK_UNKNOWN, QUICK_ABSENT, QUICK_PRESENT };

#define QUICK_FOLDERS 48           // kept at the same time in each program
#define QUICK_MOST_NAMES 300000    // in all of them together
#define QUICK_LONGEST 255          // letters in one name
#define QUICK_SETTLED 2            // seconds without a change before a folder is kept

struct quick_name {
    uint32_t hash;  // of the name as Windows compares it
    uint32_t at;    // where it begins in "text"
};

struct quick_folder {
    dev_t device;
    ino_t number;
    struct timespec modified, changed;
    unsigned int count, used;
    struct quick_name *names;  // in the order of their hashes
    char *text;
};

static struct quick_folder quick_folders[QUICK_FOLDERS];
static unsigned int quick_clock, quick_total;

static uint32_t quick_hash(const WCHAR *name, int length) {
    uint32_t hash = 2166136261u;
    for (int i = 0; i < length; i++) hash = (hash ^ quick_fold(name[i])) * 16777619u;
    return hash;
}

static int quick_compare(const void *a, const void *b) {
    uint32_t x = ((const struct quick_name *)a)->hash, y = ((const struct quick_name *)b)->hash;
    return x < y ? -1 : x > y;
}

static int quick_same_time(struct timespec a, struct timespec b) {
    return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
}

static int quick_same(const struct quick_folder *f, const struct stat *s) {
    return f->names && f->number == s->st_ino && f->device == s->st_dev &&
           quick_same_time(f->modified, s->st_mtim) && quick_same_time(f->changed, s->st_ctim);
}

static void quick_free(struct quick_folder *f) {
    free(f->names);
    free(f->text);
    memset(f, 0, sizeof(*f));
}

static void quick_forget(struct quick_folder *f) {
    if (f->names) quick_total -= f->count;
    quick_free(f);
}

// Looks for a name. "found" receives it as the folder writes it.
static enum quick_answer quick_look(const struct quick_folder *f, const WCHAR *name, int length, char *found) {
    WCHAR wide[QUICK_LONGEST];
    uint32_t hash = quick_hash(name, length);
    unsigned int low = 0, high = f->count;
    while (low < high) {
        unsigned int middle = (low + high) / 2;
        if (f->names[middle].hash < hash) low = middle + 1;
        else high = middle;
    }
    for (; low < f->count && f->names[low].hash == hash; low++) {
        const char *text = f->text + f->names[low].at;
        int i = 0;
        if (quick_wide(text, (int)strlen(text), wide, QUICK_LONGEST) != length) continue;
        while (i < length && quick_fold(wide[i]) == quick_fold(name[i])) i++;
        if (i < length) continue;
        strcpy(found, text);
        return QUICK_PRESENT;
    }
    return QUICK_ABSENT;
}

// Reads a folder. Returns 0 when that is not possible or its names need Wine's own way.
static int quick_read(int root, const char *path, struct quick_folder *f) {
    WCHAR wide[QUICK_LONGEST];
    struct stat before, after;
    unsigned int room = 0;
    size_t size = 0, space = 0;
    struct dirent *entry;
    DIR *folder;
    int fd = openat(root, path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    memset(f, 0, sizeof(*f));
    if (fd == -1) return 0;
#ifdef VFAT_IOCTL_READDIR_BOTH
    {
        KERNEL_DIRENT both[2];
        if (ioctl(fd, VFAT_IOCTL_READDIR_BOTH, (long)both) != -1) {  // this folder has its own short names
            close(fd);
            return 0;
        }
    }
#endif
    if (fstat(fd, &before) || !(folder = fdopendir(fd))) {
        close(fd);
        return 0;
    }
    while ((entry = readdir(folder))) {
        size_t bytes = strlen(entry->d_name) + 1;
        int length = quick_wide(entry->d_name, (int)bytes - 1, wide, QUICK_LONGEST);
        if (length < 0) continue;  // Windows cannot write this name
        if (f->count == room) {
            struct quick_name *more = realloc(f->names, (room = room ? room * 2 : 64) * sizeof(*more));
            if (!more) goto failed;
            f->names = more;
        }
        if (size + bytes > space) {
            char *more = realloc(f->text, space = (space + bytes) * 2);
            if (!more) goto failed;
            f->text = more;
        }
        memcpy(f->text + size, entry->d_name, bytes);
        f->names[f->count].hash = quick_hash(wide, length);
        f->names[f->count++].at = (uint32_t)size;
        size += bytes;
    }
    if (!f->count || fstat(dirfd(folder), &after)) goto failed;
    closedir(folder);
    qsort(f->names, f->count, sizeof(*f->names), quick_compare);
    f->device = before.st_dev;
    f->number = before.st_ino;
    f->modified = before.st_mtim;
    f->changed = before.st_ctim;
    // A change during the reading makes the names doubtful for later, but not for this one answer.
    if (!quick_same(f, &after)) f->modified.tv_sec = f->changed.tv_sec = INT32_MAX;
    return 1;

failed:
    closedir(folder);
    quick_free(f);
    return 0;
}

// Dates are not finer than some thousandths of a second. A folder that changed just now could change
// again without a new date, so it is only kept once it has been left alone for a while.
static int quick_settled(const struct quick_folder *f) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return f->modified.tv_sec + QUICK_SETTLED < now.tv_sec && f->changed.tv_sec + QUICK_SETTLED < now.tv_sec;
}

// Call with a lock held. "found" needs room for the longest name of a folder.
static enum quick_answer quick_find(int root, const char *path, const WCHAR *name, int length, char *found) {
    struct quick_folder fresh, *place = &quick_folders[0];
    enum quick_answer answer;
    struct stat s;

    if (length <= 0 || length > QUICK_LONGEST || fstatat(root, path, &s, 0) || !S_ISDIR(s.st_mode)) return QUICK_UNKNOWN;
    for (int i = 0; i < QUICK_FOLDERS; i++) {
        struct quick_folder *f = &quick_folders[i];
        if (quick_same(f, &s)) {
            f->used = ++quick_clock;
            return quick_look(f, name, length, found);
        }
        // An older state of this folder goes first, then what was not used for longest.
        if (f->names && f->number == s.st_ino && f->device == s.st_dev) quick_forget(f);
        if (f->used < place->used) place = f;
    }
    if (!quick_read(root, path, &fresh)) return QUICK_UNKNOWN;
    answer = quick_look(&fresh, name, length, found);
    if (!quick_settled(&fresh) || fresh.count > QUICK_MOST_NAMES / 4) {
        quick_free(&fresh);
        return answer;
    }
    quick_forget(place);
    if (quick_total + fresh.count > QUICK_MOST_NAMES) {
        for (int i = 0; i < QUICK_FOLDERS; i++) quick_forget(&quick_folders[i]);
    }
    *place = fresh;
    place->used = ++quick_clock;
    quick_total += fresh.count;
    return answer;
}

#endif
