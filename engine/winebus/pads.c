/* The controllers of the app, for every game that does not ask XInput: DirectInput, joyGetPos, raw input and
 * Windows.Gaming.Input all get theirs from this driver.
 *
 * Takes the place of Wine's bus_sdl.c, whose library SDL cannot see controllers without Android's Java side.
 * The app writes the state of its controllers into a small file. This maps the same file and sleeps until it changes. */

#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "ddk/hidtypes.h"

#include "wine/debug.h"
#include "wine/list.h"
#include "wine/unixlib.h"

#include "unix_private.h"
#include "pads.h"

WINE_DEFAULT_DEBUG_CHANNEL(hid);

C_ASSERT(sizeof(struct pad) == 32);

struct app_device
{
    struct unix_device unix_device;
    int index;
    BOOL started;
    UINT packet;  /* the last one that Windows knows */
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct list events = LIST_INIT(events);
static struct app_device *devices[PADS];
static struct pads *pads;
static BOOL stopping;

static struct app_device *device_of(struct unix_device *iface)
{
    return CONTAINING_RECORD(iface, struct app_device, unix_device);
}

/* The app does the same after it wrote something. */
static void announce(void)
{
    if (!pads) return;
    __atomic_add_fetch(&pads->changes, 1, __ATOMIC_SEQ_CST);
    syscall(__NR_futex, &pads->changes, FUTEX_WAKE, INT_MAX, NULL, NULL, 0);
}

static void map_pads(void)
{
    const char *prefix = getenv("WINEPREFIX");
    struct stat about;
    char path[PATH_MAX];
    void *memory;
    int file;

    if (!prefix) return;
    snprintf(path, sizeof(path), "%s/drive_c/windows/andropc-gamepad", prefix);
    if ((file = open(path, O_RDWR | O_CLOEXEC)) < 0) return;
    if (!fstat(file, &about) && about.st_size >= sizeof(*pads))
    {
        memory = mmap(NULL, sizeof(*pads), PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
        if (memory != MAP_FAILED) pads = memory;
    }
    close(file);
}

static void destroy(struct unix_device *iface)
{
}

static NTSTATUS start(struct unix_device *iface)
{
    struct app_device *device = device_of(iface);

    pthread_mutex_lock(&lock);
    device->started = TRUE;
    device->packet = pads->pad[device->index].packet - 1;
    pthread_mutex_unlock(&lock);
    announce();
    return STATUS_SUCCESS;
}

static void stop(struct unix_device *iface)
{
    struct app_device *device = device_of(iface);

    pthread_mutex_lock(&lock);
    device->started = FALSE;
    if (devices[device->index] == device) devices[device->index] = NULL;
    pthread_mutex_unlock(&lock);
}

static NTSTATUS haptics_start(struct unix_device *iface, UINT duration_ms, USHORT rumble_intensity, USHORT buzz_intensity,
                              USHORT left_intensity, USHORT right_intensity)
{
    struct pad *pad = &pads->pad[device_of(iface)->index];

    pad->rumble[0] = rumble_intensity;
    pad->rumble[1] = buzz_intensity;
    return STATUS_SUCCESS;
}

static NTSTATUS haptics_stop(struct unix_device *iface)
{
    return haptics_start(iface, 0, 0, 0, 0, 0);
}

static NTSTATUS physical_device_control(struct unix_device *iface, USAGE control)
{
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS physical_device_set_gain(struct unix_device *iface, BYTE percent)
{
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS physical_effect_control(struct unix_device *iface, BYTE index, USAGE control, BYTE iterations)
{
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS physical_effect_update(struct unix_device *iface, BYTE index, struct effect_params *params)
{
    return STATUS_NOT_SUPPORTED;
}

static const struct hid_device_vtbl vtbl =
{
    destroy,
    start,
    stop,
    haptics_start,
    haptics_stop,
    physical_device_control,
    physical_device_set_gain,
    physical_effect_control,
    physical_effect_update,
};

/* What the driver's other half expects of a gamepad, see hid_device_add_gamepad. */
static void write_report(struct app_device *device)
{
    static const struct { USHORT bit; BYTE button; } buttons[] =
    {
        {0x1000, 0}, {0x2000, 1}, {0x4000, 2}, {0x8000, 3}, {0x100, 4}, {0x200, 5}, {0x20, 6}, {0x10, 7}, {0x40, 8}, {0x80, 9},
        {0x1, 10}, {0x8, 11}, {0x2, 12}, {0x4, 13},
    };
    struct unix_device *iface = &device->unix_device;
    const struct pad *pad = &pads->pad[device->index];
    struct pad now;
    int i;

    /* Again when the app changed it in the meantime. */
    do
    {
        now.packet = __atomic_load_n(&pad->packet, __ATOMIC_ACQUIRE);
        now.buttons = pad->buttons;
        for (i = 0; i < 2; i++) now.triggers[i] = pad->triggers[i];
        for (i = 0; i < 4; i++) now.sticks[i] = pad->sticks[i];
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
    }
    while (now.packet != pad->packet);

    for (i = 0; i < 4; i++) hid_device_set_abs_axis(iface, i, now.sticks[i]);
    for (i = 0; i < 2; i++) hid_device_set_abs_axis(iface, 4 + i, now.triggers[i] * 32767 / 255);
    for (i = 0; i < ARRAY_SIZE(buttons); i++) hid_device_set_button(iface, buttons[i].button, !!(now.buttons & buttons[i].bit));
    hid_device_set_hatswitch_x(iface, 0, !!(now.buttons & 0x8) - !!(now.buttons & 0x4));
    hid_device_set_hatswitch_y(iface, 0, !!(now.buttons & 0x2) - !!(now.buttons & 0x1));
    device->packet = now.packet;
}

static void add_device(int index)
{
    static const USAGE_AND_PAGE usage = {.UsagePage = HID_USAGE_PAGE_GENERIC, .Usage = HID_USAGE_GENERIC_GAMEPAD};
    /* What Windows calls the controller that most games know. */
    static const char product[] = "Controller (XBOX 360 For Windows)", manufacturer[] = "Microsoft";
    struct device_desc desc = {.vid = 0x045e, .pid = 0x028e, .version = 0x0110, .input = -1, .bus_id = -1, .uid = index, .is_gamepad = TRUE};
    struct app_device *device;
    struct unix_device *iface;
    int i;

    for (i = 0; i < sizeof(product); i++) desc.product[i] = product[i];
    for (i = 0; i < sizeof(manufacturer); i++) desc.manufacturer[i] = manufacturer[i];
    for (i = 0; i < 4; i++) desc.serialnumber[i] = '0';
    desc.serialnumber[3] += index;

    if (!(iface = hid_device_create(&vtbl, sizeof(*device)))) return;
    device = device_of(iface);
    device->index = index;
    if (!hid_device_begin_report_descriptor(iface, &usage) || !hid_device_add_gamepad(iface) || !hid_device_add_haptics(iface) ||
        !hid_device_end_report_descriptor(iface))
    {
        ERR("no memory for controller %d\n", index);
        return;
    }
    write_report(device);
    devices[index] = device;
    TRACE("controller %d\n", index);
    bus_event_queue_device_created(&events, iface, &desc);
}

static void look(void)
{
    int i;

    for (i = 0; i < PADS; i++)
    {
        struct app_device *device = devices[i];

        if (!pads->pad[i].connected)
        {
            if (!device) continue;
            TRACE("controller %d is gone\n", i);
            devices[i] = NULL;
            bus_event_queue_device_removed(&events, &device->unix_device);
        }
        else if (!device) add_device(i);
        else if (device->started && device->packet != pads->pad[i].packet)
        {
            struct hid_device_state *state = &device->unix_device.hid_device_state;
            write_report(device);
            bus_event_queue_input_report(&events, &device->unix_device, state->report_buf, state->report_len);
        }
    }
}

NTSTATUS sdl_bus_init(void *args)
{
    stopping = FALSE;
    map_pads();
    if (!pads) WARN("the app has no controllers yet\n");
    return STATUS_SUCCESS;
}

NTSTATUS sdl_bus_wait(void *args)
{
    const struct timespec second = {.tv_sec = 1}, moment = {.tv_nsec = 200000000};
    struct bus_event *result = args;

    /* the one that was returned before */
    bus_event_cleanup(result);
    result->type = BUS_EVENT_TYPE_NONE;

    pthread_mutex_lock(&lock);
    while (!stopping && !bus_event_queue_pop(&events, result))
    {
        UINT seen;

        if (!pads)
        {
            pthread_mutex_unlock(&lock);
            nanosleep(&moment, NULL);
            pthread_mutex_lock(&lock);
            map_pads();
            continue;
        }
        seen = __atomic_load_n(&pads->changes, __ATOMIC_SEQ_CST);
        look();
        if (!list_empty(&events)) continue;
        pthread_mutex_unlock(&lock);
        syscall(__NR_futex, &pads->changes, FUTEX_WAIT, seen, &second, NULL, 0);
        pthread_mutex_lock(&lock);
    }
    if (stopping) bus_event_queue_destroy(&events);
    pthread_mutex_unlock(&lock);
    return stopping ? STATUS_SUCCESS : STATUS_PENDING;
}

NTSTATUS sdl_bus_stop(void *args)
{
    pthread_mutex_lock(&lock);
    stopping = TRUE;
    pthread_mutex_unlock(&lock);
    announce();
    return STATUS_SUCCESS;
}
