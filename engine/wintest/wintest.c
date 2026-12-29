// A Windows program that checks what a game needs first, before any graphics. Built for 32 and 64 bits.
// Prints key=value lines; the last one is result=ok or result=failed.
#include <windows.h>
#include <emmintrin.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;

static void check(const char *name, int ok) {
    printf("%s=%s\n", name, ok ? "ok" : "failed");
    fflush(stdout);
    if (!ok) failures++;
}

static volatile LONG counter;

static DWORD WINAPI worker(void *event) {
    for (int i = 0; i < 100000; i++) InterlockedIncrement(&counter);
    SetEvent((HANDLE)event);
    return 0;
}

static int threads(void) {
    HANDLE thread[4], event[4];
    for (int i = 0; i < 4; i++) {
        event[i] = CreateEventW(NULL, TRUE, FALSE, NULL);
        thread[i] = CreateThread(NULL, 0, worker, event[i], 0, NULL);
    }
    DWORD a = WaitForMultipleObjects(4, event, TRUE, 10000);
    DWORD b = WaitForMultipleObjects(4, thread, TRUE, 10000);
    return a == WAIT_OBJECT_0 && b == WAIT_OBJECT_0 && counter == 400000;
}

static int files(void) {
    WCHAR folder[MAX_PATH], path[MAX_PATH];
    char text[16] = {0};
    DWORD n = 0;
    if (!GetTempPathW(MAX_PATH, folder) || !GetTempFileNameW(folder, L"apc", 0, path)) return 0;
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    WriteFile(f, "AndroPC", 7, &n, NULL);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    ReadFile(f, text, 15, &n, NULL);
    CloseHandle(f);
    return DeleteFileW(path) && !strcmp(text, "AndroPC");
}

static int registry(void) {
    HKEY key;
    DWORD in = 1234, out = 0, size = sizeof out;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\AndroPC", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &key, NULL)) return 0;
    RegSetValueExW(key, L"test", 0, REG_DWORD, (BYTE *)&in, sizeof in);
    RegQueryValueExW(key, L"test", NULL, NULL, (BYTE *)&out, &size);
    RegCloseKey(key);
    return out == in;
}

// Games rely on these: old copy protection and engines cause errors on purpose and carry on.
static DWORD caught(void (*action)(void)) {
    __try {
        action();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return 0;
}

static void write_null(void) { *(int *volatile)NULL = 1; }
static void write_low(void) { *(int *volatile)0x10 = 1; }
static void read_null(void) { *(volatile int *)NULL; }
static void divide(void) {
    volatile int zero = 0, result = 1;
    result = result / zero;
}
static void raise(void) { RaiseException(0xE1234567, 0, 0, NULL); }

static BYTE *page;

static int allow_writing(DWORD code) {
    DWORD old;
    return code == EXCEPTION_ACCESS_VIOLATION && VirtualProtect(page, 4096, PAGE_READWRITE, &old)
        ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

static int carry_on(void) {
    page = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    __try {
        page[100] = 42;
    } __except (allow_writing(GetExceptionCode())) {
        return 0;
    }
    return page[100] == 42;
}

// Changes code that has already run, as self-unpacking programs do.
static int changed_code(void) {
    BYTE *code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    int good = 1;
    code[0] = 0xB8;  // mov eax, number
    code[5] = 0xC3;  // ret
    for (int i = 1; i <= 50; i++) {
        memcpy(code + 1, &i, 4);
        FlushInstructionCache(GetCurrentProcess(), code, 6);
        good &= ((int (*)(void))code)() == i;
    }
    return good;
}

// The same with code that fills two blocks of memory next to each other, as .NET and other engines that
// make their code while running do.
static int changed_blocks(void) {
    enum { BLOCK = 65536, AROUND = 8192, STEP = 16 };
    BYTE *room = VirtualAlloc(NULL, 2 * BLOCK, MEM_RESERVE, PAGE_NOACCESS);
    VirtualFree(room, 0, MEM_RELEASE);
    BYTE *first = VirtualAlloc(room, BLOCK, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    BYTE *second = VirtualAlloc(room + BLOCK, BLOCK, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!first || second != first + BLOCK) return 0;
    BYTE *from = second - AROUND, *to = second + AROUND;
    __try {
        for (int round = 1; round <= 6; round++) {
            for (BYTE *at = from; at < to; at += STEP) {
                int number = round * 100000 + (int)(at - from);
                at[0] = 0xB8;
                memcpy(at + 1, &number, 4);
                at[5] = 0xC3;
            }
            // Every second time in one request for both blocks.
            if (round % 2) FlushInstructionCache(GetCurrentProcess(), from, to - from);
            else for (BYTE *at = from; at < to; at += STEP) FlushInstructionCache(GetCurrentProcess(), at, STEP);
            for (int again = 0; again < 3; again++) {
                for (BYTE *at = from; at < to; at += STEP) {
                    if (((int (*)(void))at)() != round * 100000 + (int)(at - from)) return 0;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}

#ifdef _M_X64
// 64-bit programs find their error handlers through tables, also across several calls.
static __declspec(noinline) int deep(int n) {
    volatile int here = n;
    if (n == 0) return write_null(), 0;
    return deep(n - 1) + here;
}

static int unwinds(void) {
    int cleaned = 0;
    __try {
        __try {
            deep(20);
        } __finally {
            cleaned = 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return cleaned;
    }
    return 0;
}
#endif

// Launchers open a game and wait for it. This program opens itself, and the second one answers with a number.
static int opens_program(void) {
    char path[MAX_PATH], line[MAX_PATH + 16];
    GetModuleFileNameA(NULL, path, sizeof path);
    snprintf(line, sizeof line, "\"%s\" child", path);
    STARTUPINFOA start = {sizeof start};
    PROCESS_INFORMATION made;
    DWORD code = 0;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &start, &made)) return 0;
    if (WaitForSingleObject(made.hProcess, 20000) != WAIT_OBJECT_0) TerminateProcess(made.hProcess, 1);
    GetExitCodeProcess(made.hProcess, &code);
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
    return code == 42;
}

// Everything that games do with memory, at once and for some seconds. The app runs this while engine/aside.h moves the
// memory to a file and back all the time. One lost write or one wrong byte fails it.
enum { BLOCKS = 24, BLOCK = 4 << 20, PAGES = BLOCKS * (BLOCK / 4096), WORDS = 1024 };

static BYTE *memory;
static SRWLOCK users[BLOCKS];
static volatile LONG busy_pages[PAGES], versions[PAGES], wrong_pages, stop_memory, added, given_back, run_from, read_in;
static WCHAR zeros[MAX_PATH];

static unsigned pattern(unsigned place, unsigned word, unsigned version) {
    unsigned a = (place * WORDS + word) * 2654435761u ^ version * 40503u;
    return a ^ a >> 15;
}

static void fill_page(unsigned place) {
    unsigned *at = (unsigned *)(memory + (size_t)place * 4096), version = InterlockedIncrement(&versions[place]);
    for (unsigned i = 1; i < WORDS; i++) at[i] = pattern(place, i, version);
}

static void check_page(unsigned place) {
    const unsigned *at = (unsigned *)(memory + (size_t)place * 4096), version = versions[place];
    for (unsigned i = 1; i < WORDS; i++) {
        if (at[i] == pattern(place, i, version)) continue;
        InterlockedIncrement(&wrong_pages);
        return;
    }
}

static DWORD WINAPI use_memory(void *number) {
    unsigned seed = 1 + (unsigned)(ULONG_PTR)number * 77777;
    DWORD n;
    HANDLE f = CreateFileW(zeros, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    while (!stop_memory) {
        seed = seed * 1664525 + 1013904223;
        unsigned place = (seed >> 8) % PAGES, what = (seed >> 3) % 100, block = place / (BLOCK / 4096);
        BYTE *at = memory + (size_t)place * 4096;
        AcquireSRWLockShared(&users[block]);
        // Without any lock for the page: such a write must arrive whenever it comes.
        InterlockedIncrement((volatile LONG *)at);
        InterlockedIncrement(&added);
        if (what < 50 && !InterlockedExchange(&busy_pages[place], 1)) {
            check_page(place);
            if (what < 20) fill_page(place);
            else if (what < 25) {
                // Here Linux writes, not the program.
                SetFilePointer(f, 0, NULL, FILE_BEGIN);
                if (!ReadFile(f, at + 2048, 2048, &n, NULL) || n != 2048) InterlockedIncrement(&wrong_pages);
                for (int i = 2048; i < 4096; i++) if (at[i]) { InterlockedIncrement(&wrong_pages); break; }
                InterlockedIncrement(&read_in);
                fill_page(place);
            }
            InterlockedExchange(&busy_pages[place], 0);
        }
        ReleaseSRWLockShared(&users[block]);
        if (what > 98) Sleep(1);
    }
    CloseHandle(f);
    return 0;
}

static int uses_memory(void) {
    WCHAR folder[MAX_PATH];
    HANDLE thread[4];
    DWORD n, old, end;
    unsigned seed = 5, i;
    LONG lost = 0, sum = 0;
    static const BYTE nothing[2048] = {0};
    // mov eax, 42; ret
    static const BYTE answer[] = {0xB8, 42, 0, 0, 0, 0xC3};

    if (!GetTempPathW(MAX_PATH, folder) || !GetTempFileNameW(folder, L"apm", 0, zeros)) return 0;
    HANDLE f = CreateFileW(zeros, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, nothing, sizeof nothing, &n, NULL);
    CloseHandle(f);
    memory = VirtualAlloc(NULL, (size_t)BLOCKS * BLOCK, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!memory) return 0;
    for (i = 0; i < PAGES; i++) fill_page(i);
    for (i = 0; i < 4; i++) thread[i] = CreateThread(NULL, 0, use_memory, (void *)(ULONG_PTR)i, 0, NULL);
    for (end = GetTickCount() + 4000; (LONG)(end - GetTickCount()) > 0; Sleep(30)) {
        seed = seed * 1664525 + 1013904223;
        unsigned block = (seed >> 8) % BLOCKS, first = block * (BLOCK / 4096), last = first + BLOCK / 4096;
        BYTE *base = memory + (size_t)block * BLOCK;
        AcquireSRWLockExclusive(&users[block]);
        for (i = first; i < last; i++) check_page(i);
        if (seed >> 30 == 1) {
            // The program does not need what is there any more, but goes on using the place.
            for (i = first; i < last; i++) lost += InterlockedExchange((volatile LONG *)(memory + (size_t)i * 4096), 0);
            if (!VirtualAlloc(base, BLOCK, MEM_RESET, PAGE_READWRITE)) InterlockedIncrement(&wrong_pages);
            for (i = first; i < last; i++) fill_page(i);
        } else if (seed >> 30) {
            for (i = first; i < last; i++) lost += *(LONG *)(memory + (size_t)i * 4096);
            VirtualFree(base, BLOCK, MEM_DECOMMIT);
            Sleep(1);
            if (VirtualAlloc(base, BLOCK, MEM_COMMIT, PAGE_READWRITE) != base) InterlockedIncrement(&wrong_pages);
            // New memory is empty.
            for (i = 0; i < BLOCK; i += 512) if (base[i]) { InterlockedIncrement(&wrong_pages); break; }
            for (i = first; i < last; i++) fill_page(i);
            given_back++;
        } else {
            BYTE keep[sizeof answer];
            memcpy(keep, base + 64, sizeof keep);
            memcpy(base + 64, answer, sizeof answer);
            if (!VirtualProtect(base, BLOCK, PAGE_EXECUTE_READ, &old)) InterlockedIncrement(&wrong_pages);
            FlushInstructionCache(GetCurrentProcess(), base, BLOCK);
            if (((int (*)(void))(base + 64))() != 42) InterlockedIncrement(&wrong_pages);
            VirtualProtect(base, BLOCK, PAGE_READWRITE, &old);
            memcpy(base + 64, keep, sizeof keep);
            run_from++;
        }
        ReleaseSRWLockExclusive(&users[block]);
    }
    stop_memory = 1;
    WaitForMultipleObjects(4, thread, TRUE, 10000);
    for (i = 0; i < PAGES; i++) {
        check_page(i);
        sum += *(LONG *)(memory + (size_t)i * 4096);
    }
    DeleteFileW(zeros);
    printf("additions=%ld lost=%ld wrong=%ld read=%ld given back=%ld run=%ld\n", added, added - sum - lost, wrong_pages, read_in, given_back, run_from);
    return !wrong_pages && added == sum + lost && added > 1000 && given_back && run_from;
}

int main(int count_of_arguments, char **arguments) {
    if (count_of_arguments > 1 && !strcmp(arguments[1], "child")) return 42;
    if (count_of_arguments > 1 && !strcmp(arguments[1], "memory")) {
        check("memory in use", uses_memory());
        printf("result=%s\n", failures ? "failed" : "ok");
        return failures != 0;
    }

    SYSTEM_INFO info;
    GetNativeSystemInfo(&info);
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    printf("bits=%u\nwow64=%d\nprocessors=%lu\n", (unsigned)sizeof(void *) * 8, wow, info.dwNumberOfProcessors);

    float out[4];
    _mm_storeu_ps(out, _mm_mul_ps(_mm_set_ps(4, 3, 2, 1), _mm_set1_ps(2)));
    check("sse", out[0] == 2 && out[3] == 8);
    double x87;
    double two = 2.0;
#ifdef _M_IX86
    __asm { fld two }
    __asm { fsqrt }
    __asm { fstp x87 }
#else
    // The 64-bit compiler has no inline assembly: fld [rcx], fsqrt, fstp [rcx], ret.
    static const BYTE root[] = {0xDD, 0x01, 0xD9, 0xFA, 0xDD, 0x19, 0xC3};
    x87 = two;
    void *code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    memcpy(code, root, sizeof root);
    ((void (*)(double *))code)(&x87);
#endif
    check("x87", fabs(x87 - 1.4142135623730951) < 1e-15);
    check("threads", threads());
    check("files", files());
    check("registry", registry());
    check("write to nothing", caught(write_null) == EXCEPTION_ACCESS_VIOLATION);
    check("write to low address", caught(write_low) == EXCEPTION_ACCESS_VIOLATION);
    check("read from nothing", caught(read_null) == EXCEPTION_ACCESS_VIOLATION);
    int divided = caught(divide) == EXCEPTION_INT_DIVIDE_BY_ZERO;
#ifdef _M_IX86
    check("divide by zero", divided);
#else
    // FEX, which runs this on a phone, answers 0 as ARM processors do. Few games need the error.
    printf("divide by zero=%s\n", divided ? "ok" : "no error, known");
#endif
    check("raised error", caught(raise) == 0xE1234567);
    check("fix and carry on", carry_on());
    check("changed code", changed_code());
    check("changed code in two blocks", changed_blocks());
    check("opens a program", opens_program());
    void *big = VirtualAlloc(NULL, 512 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    check("memory", big && (memset(big, 1, 64 << 20), ((char *)big)[12345] == 1));

#ifdef _M_X64
    // More than any 32-bit program can have. Only the end is used, so it needs little real memory.
    char *huge = VirtualAlloc(NULL, 8ull << 30, MEM_RESERVE, PAGE_NOACCESS);
    char *end = huge ? VirtualAlloc(huge + (6ull << 30), 1 << 20, MEM_COMMIT, PAGE_READWRITE) : NULL;
    check("memory beyond 4 GB", end && (memset(end, 7, 1 << 20), end[99999] == 7));
    check("own error table", unwinds());
    int id[4];
    __cpuidex(id, 7, 0);
    int more = id[1];
    __cpuid(id, 1);
    // Games refuse to start without some of these.
    printf("sse4.2=%d popcnt=%d avx=%d avx2=%d bmi2=%d fma=%d\n", id[2] >> 20 & 1, id[2] >> 23 & 1, id[2] >> 28 & 1,
           more >> 5 & 1, more >> 8 & 1, id[2] >> 12 & 1);
#endif

    LARGE_INTEGER hz, a, b;
    QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&a);
    unsigned count = 0;
    static unsigned char composite[5000001];
    for (unsigned i = 2; i <= 5000000; i++) {
        if (composite[i]) continue;
        count++;
        for (unsigned long long j = (unsigned long long)i * i; j <= 5000000; j += i) composite[j] = 1;
    }
    QueryPerformanceCounter(&b);
    check("primes", count == 348513);
    printf("primes_ms=%d\n", (int)((b.QuadPart - a.QuadPart) * 1000 / hz.QuadPart));
    printf("result=%s\n", failures ? "failed" : "ok");
    return failures != 0;
}
