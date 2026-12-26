// Prints the texts of all open windows. Wine does not draw windows on a phone, so when a game waits
// for an answer to a message, this is the only way to read it.
#include <windows.h>
#include <stdio.h>

static void print(const char *start, HWND window) {
    WCHAR text[1024] = L"", class[64] = L"";
    char line[4096];
    DWORD_PTR length;
    GetClassNameW(window, class, ARRAYSIZE(class));
    // The window may belong to a program that hangs.
    if (!SendMessageTimeoutW(window, WM_GETTEXT, ARRAYSIZE(text), (LPARAM)text, SMTO_ABORTIFHUNG, 500, &length))
        GetWindowTextW(window, text, ARRAYSIZE(text));
    for (WCHAR *c = text; *c; c++) if (*c < ' ') *c = ' ';
    WideCharToMultiByte(CP_UTF8, 0, text, -1, line, sizeof(line), NULL, NULL);
    printf("%s [%ls] %s\n", start, class, line);
    fflush(stdout);
}

static BOOL CALLBACK part(HWND window, LPARAM unused) {
    (void)unused;
    if (GetWindowTextLengthW(window) > 0) print("window:    ", window);
    return TRUE;
}

static BOOL CALLBACK whole(HWND window, LPARAM unused) {
    DWORD process;
    (void)unused;
    if (!IsWindowVisible(window)) return TRUE;
    GetWindowThreadProcessId(window, &process);
    char start[64];
    snprintf(start, sizeof(start), "window: program %lx%s", process, IsHungAppWindow(window) ? ", does not answer," : "");
    print(start, window);
    EnumChildWindows(window, part, 0);
    return TRUE;
}

int main(void) {
    EnumWindows(whole, 0);
    printf("window: end\n");
    return 0;
}
