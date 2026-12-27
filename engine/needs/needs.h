// Shared by the files of this program. Include after windows.h.
#pragma once
#include <stdio.h>

inline int failures;

inline bool check(const char *name, bool ok, long code = 0) {
    if (ok) printf("  %s=ok\n", name);
    else printf("  %s=failed %08lx\n", name, code);
    fflush(stdout);
    if (!ok) failures++;
    return ok;
}

inline bool check(const char *name, HRESULT result) { return check(name, SUCCEEDED(result), result); }

template <class T> T function(const wchar_t *library, const char *name) {
    HMODULE module = LoadLibraryW(library);
    return module ? reinterpret_cast<T>(reinterpret_cast<void *>(GetProcAddress(module, name))) : nullptr;
}

inline HWND make_window(int width = 320, int height = 240) {
    WNDCLASSW c = {CS_OWNDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, L"needs"};
    RegisterClassW(&c);
    return CreateWindowW(L"needs", L"needs", WS_POPUP, 0, 0, width, height, nullptr, nullptr, c.hInstance, nullptr);
}

// In old.cpp, because the headers of DirectX 7 and 9 do not go together.
void directdraw();
