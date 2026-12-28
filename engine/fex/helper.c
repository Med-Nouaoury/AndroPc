// The part of FEX that runs outside Windows, for Android. FEX finds it by its name, libarm64ecfex.so, among Wine's own
// libraries, and works without it too. Hangover brings one, but only for ordinary Linux.
// What each function gets and answers is fixed by FEX: Source/Windows/UnixLib/FEXUnixLib.h, as of FEX-2612.1.
#include <stdint.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <unistd.h>

typedef int32_t Status;
enum { SUCCESS = 0, NOT_SUPPORTED = (int32_t)0xC00000BB, FAILED = (int32_t)0xC00000E5 };

// Newer than Android's headers. A kernel that does not know them answers with an error.
enum { GET_MEMORY_MODEL = 0x6d4d444c, SET_MEMORY_MODEL = 0x4d4d444c, MODEL_DEFAULT = 0, MODEL_LIKE_X86 = 1 };

// A processor that can keep x86's order of memory by itself makes translated programs faster. Few phones have one.
static Status keepOrder(void* arguments) {
    const uint8_t* enable = arguments;
    int now = prctl(GET_MEMORY_MODEL, 0, 0, 0, 0);
    if (now < 0) return NOT_SUPPORTED;
    int wanted = *enable ? MODEL_LIKE_X86 : MODEL_DEFAULT;
    return now == wanted || !prctl(SET_MEMORY_MODEL, wanted, 0, 0, 0) ? SUCCESS : NOT_SUPPORTED;
}

// For values that lie across two lines of the cache, and for a processor number in a register: patches that FEX's makers
// have for their own kernels.
static Status notOnAndroid(void* arguments) {
    (void)arguments;
    return NOT_SUPPORTED;
}

static Status advise(void* arguments) {
    const struct { void* address; uint64_t size; int32_t advice; }* a = arguments;
    return madvise(a->address, a->size, a->advice) ? FAILED : SUCCESS;
}

// The kept code is read through this, which saves a call into Windows for every piece of it.
static Status mapFile(void* arguments) {
    struct { int32_t file; uint64_t size; void* result; }* a = arguments;
    a->result = mmap(0, a->size, PROT_READ, MAP_SHARED | MAP_NORESERVE, a->file, 0);
    close(a->file);
    if (a->result != MAP_FAILED) return SUCCESS;
    a->result = 0;
    return FAILED;
}

static Status processNumber(void* arguments) {
    *(uint32_t*)arguments = (uint32_t)getpid();
    return SUCCESS;
}

static Status hasProcessorNumber(void* arguments) {
    *(uint32_t*)arguments = 0;
    return SUCCESS;
}

__attribute__((visibility("default"))) Status (*const __wine_unix_call_funcs[])(void*) = {
    keepOrder,
    notOnAndroid,  // values across two lines
    advise,
    notOnAndroid,  // names for memory, for people who look for faults
    notOnAndroid,  // statistics
    notOnAndroid,  // and their end
    mapFile,
    processNumber,
    hasProcessorNumber,
};
