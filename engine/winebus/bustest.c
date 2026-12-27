// Runs the driver's Linux half without Wine: ./bustest FOLDER, where FOLDER is an empty one.
// Built for the machine it runs on by bustest.py, which puts the driver's own files beside this one.
#include "config.h"
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wine/debug.h"
#include "wine/unixlib.h"
#include "unix_private.h"
#include "pads.h"

// What Wine's ntdll.so would offer.
unsigned char __wine_dbg_get_channel_flags(struct __wine_debug_channel *channel) { return 0; }
const char *__wine_dbg_strdup(const char *text) { return text; }
int __wine_dbg_output(const char *text) { return 0; }
int __wine_dbg_header(enum __wine_debug_class cls, struct __wine_debug_channel *channel, const char *function) { return -1; }

extern const unixlib_entry_t __wine_unix_call_funcs[];
static int failures;

static void check(const char *what, int ok) {
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static union { struct bus_event event; char room[70000]; } result;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER, taken = PTHREAD_COND_INITIALIZER;
static int waiting;       // an event for the test
static int ended;
static UINT64 made[8];
static int made_count, reports;
static struct device_desc desc;

// As the driver's Windows half does it.
static void *driver(void *unused) {
    for (;;) {
        NTSTATUS status = __wine_unix_call_funcs[sdl_wait](&result.event);
        pthread_mutex_lock(&lock);
        if (status != STATUS_PENDING) {
            ended = 1;
            pthread_cond_signal(&ready);
            pthread_mutex_unlock(&lock);
            return NULL;
        }
        waiting = 1;
        pthread_cond_signal(&ready);
        while (waiting) pthread_cond_wait(&taken, &lock);
        pthread_mutex_unlock(&lock);
    }
}

static int next(int milliseconds) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += milliseconds % 1000 * 1000000L;
    until.tv_sec += milliseconds / 1000 + until.tv_nsec / 1000000000;
    until.tv_nsec %= 1000000000;
    pthread_mutex_lock(&lock);
    while (!waiting && !ended && !pthread_cond_timedwait(&ready, &lock, &until)) {}
    int got = waiting ? (int)result.event.type : -1;
    pthread_mutex_unlock(&lock);
    return got;
}

static void done(void) {
    pthread_mutex_lock(&lock);
    waiting = 0;
    pthread_cond_signal(&taken);
    pthread_mutex_unlock(&lock);
}

static short word(int at) {
    // The first byte is the number of the report.
    return (short)(result.event.input_report.buffer[1 + at] | result.event.input_report.buffer[2 + at] << 8);
}

int main(int count, char **names) {
    char path[600];
    setenv("WINEPREFIX", names[1], 1);
    snprintf(path, sizeof path, "%s/drive_c", names[1]); mkdir(path, 0700);
    strcat(path, "/windows"); mkdir(path, 0700);
    strcat(path, "/andropc-gamepad"); unlink(path);

    struct bus_options options = {0};
    pthread_t thread;
    check("starts before the app has controllers", !__wine_unix_call_funcs[sdl_init](&options));
    pthread_create(&thread, NULL, driver, NULL);
    check("says nothing without the app", next(300) == -1);

    // The app comes.
    struct pads zero = {0};
    zero.pad[0].connected = 1;
    FILE *file = fopen(path, "wb");
    fwrite(&zero, 1, sizeof zero, file);
    fclose(file);
    int fd = open(path, O_RDWR);
    struct pads *pads = mmap(NULL, sizeof *pads, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
#define TELL(i) (pads->pad[i].packet++, __atomic_add_fetch(&pads->changes, 1, __ATOMIC_SEQ_CST), syscall(__NR_futex, &pads->changes, FUTEX_WAKE, 100, NULL, NULL, 0))

    check("finds the first controller", next(1500) == BUS_EVENT_TYPE_DEVICE_CREATED);
    desc = result.event.device_created.desc;
    made[0] = result.event.device;
    check("as an Xbox controller", desc.vid == 0x45e && desc.pid == 0x28e && desc.is_gamepad && !desc.is_hidraw && desc.product[0] == 'C' && desc.serialnumber[3] == '0');
    BYTE descriptor[4096];
    UINT length = 0;
    struct device_descriptor_params about = {.device = made[0], .buffer = descriptor, .length = sizeof descriptor, .out_length = &length};
    check("describes it", !__wine_unix_call_funcs[device_get_report_descriptor](&about) && length > 100);
    if (count > 2) { FILE *out = fopen(names[2], "wb"); fwrite(descriptor, 1, length, out); fclose(out); }
    done();

    pads->pad[0].buttons = 0x1000;
    TELL(0);
    check("waits until Windows starts it", next(300) == -1);
    struct device_start_params begin = {.device = made[0]};
    __wine_unix_call_funcs[device_start](&begin);
    check("then tells its state", next(500) == BUS_EVENT_TYPE_INPUT_REPORT);
    done();
    check("only once", next(300) == -1);

    pads->pad[0].buttons = 0x1000 | 0x8 | 0x1 | 0x10;  // A, right and up, Menu
    pads->pad[0].triggers[0] = 255;
    pads->pad[0].triggers[1] = 51;
    pads->pad[0].sticks[0] = -32768; pads->pad[0].sticks[1] = 32767; pads->pad[0].sticks[2] = 100; pads->pad[0].sticks[3] = -200;
    double before = now();
    TELL(0);
    int type = next(500);
    double delay = now() - before;
    check("tells a change", type == BUS_EVENT_TYPE_INPUT_REPORT);
    printf("      after %.2f ms\n", delay);
    check("without waiting", delay < 20);
    printf("      report:");
    for (int i = 0; i < result.event.input_report.length; i++) printf(" %02x", result.event.input_report.buffer[i]);
    printf("\n");
    check("sticks", word(0) == -32768 && word(2) == 32767 && word(4) == 100 && word(6) == -200);
    check("triggers", word(8) == 32767 && word(10) == 6553);
    const BYTE *rest = result.event.input_report.buffer + 13;
    check("cross", (rest[0] & 15) == 2);  // 1 is up, clockwise
    check("buttons", rest[1] == 0x81 && rest[2] == 0x0c);
    done();

    BYTE bytes[9] = {0, 0x34, 0x12, 0x78, 0x56};
    HID_XFER_PACKET packet = {.reportBuffer = bytes, .reportBufferLen = 9};
    IO_STATUS_BLOCK io = {0};
    struct device_report_params shake = {.device = made[0], .packet = &packet, .io = &io};
    packet.reportId = ((struct unix_device *)(UINT_PTR)made[0])->hid_haptics.intensity_report;
    __wine_unix_call_funcs[device_set_output_report](&shake);
    check("vibrates", !io.Status && pads->pad[0].rumble[0] == 0x1234 && pads->pad[0].rumble[1] == 0x5678);
    memset(bytes, 0, 9);
    __wine_unix_call_funcs[device_set_output_report](&shake);
    check("and stops", !io.Status && !pads->pad[0].rumble[0] && !pads->pad[0].rumble[1]);

    pads->pad[2].connected = 1;
    TELL(2);
    check("finds another one", next(500) == BUS_EVENT_TYPE_DEVICE_CREATED && result.event.device_created.desc.serialnumber[3] == '2');
    made[1] = result.event.device;
    done();
    begin.device = made[1];
    __wine_unix_call_funcs[device_start](&begin);
    next(500); done();
    pads->pad[2].connected = 0;
    TELL(2);
    check("notices when it goes", next(500) == BUS_EVENT_TYPE_DEVICE_REMOVED && result.event.device == made[1]);
    struct device_remove_params gone = {.device = made[1]};
    __wine_unix_call_funcs[device_remove](&gone);
    done();
    pads->pad[2].connected = 1;
    TELL(2);
    check("and when it comes back", next(500) == BUS_EVENT_TYPE_DEVICE_CREATED);
    done();

    // The app changes things much faster than Windows takes them.
    unsigned short last = 0;
    for (int i = 0; i < 20000; i++) { pads->pad[0].buttons = i & 0xf000; TELL(0); }
    pads->pad[0].buttons = 0x8000;
    TELL(0);
    while (next(300) == BUS_EVENT_TYPE_INPUT_REPORT) { last = result.event.input_report.buffer[14]; reports++; done(); }
    printf("      %d reports for 20001 changes\n", reports);
    check("never misses the last change", last == 0x08);

    __wine_unix_call_funcs[sdl_stop](NULL);
    struct timespec moment = {.tv_nsec = 200000000};
    nanosleep(&moment, NULL);
    check("ends when Windows does", ended);
    printf("%d failures\n", failures);
    return failures;
}
