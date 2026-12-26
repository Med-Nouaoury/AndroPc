// A 32-bit Windows program that checks what a game needs first, before any graphics.
// Prints key=value lines; the last one is result=ok or result=failed.
#include <windows.h>
#include <emmintrin.h>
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

int main(void) {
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
    __asm { fld two }
    __asm { fsqrt }
    __asm { fstp x87 }
    check("x87", fabs(x87 - 1.4142135623730951) < 1e-15);
    check("threads", threads());
    check("files", files());
    check("registry", registry());
    check("write to nothing", caught(write_null) == EXCEPTION_ACCESS_VIOLATION);
    check("write to low address", caught(write_low) == EXCEPTION_ACCESS_VIOLATION);
    check("read from nothing", caught(read_null) == EXCEPTION_ACCESS_VIOLATION);
    check("divide by zero", caught(divide) == EXCEPTION_INT_DIVIDE_BY_ZERO);
    check("raised error", caught(raise) == 0xE1234567);
    check("fix and carry on", carry_on());
    check("changed code", changed_code());
    void *big = VirtualAlloc(NULL, 512 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    check("memory", big && (memset(big, 1, 64 << 20), ((char *)big)[12345] == 1));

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
