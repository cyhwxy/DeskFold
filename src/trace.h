#pragma once
// Lightweight opt-in trace: set env DESKFOLD_TRACE=1, log goes to %TEMP%\deskfold_trace.log
#include <windows.h>
#include <cstdio>
#include <cstdarg>

inline bool TraceEnabled() {
    static int e = -1;
    if (e < 0) {
        wchar_t b[8]{};
        e = GetEnvironmentVariableW(L"DESKFOLD_TRACE", b, 8) > 0 ? 1 : 0;
    }
    return e != 0;
}

inline double QpcMs() {
    static LARGE_INTEGER freq{};
    static LARGE_INTEGER start{};
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)(now.QuadPart - start.QuadPart) * 1000.0 / (double)freq.QuadPart;
}

inline void Trace(const wchar_t* fmt, ...) {
    if (!TraceEnabled()) return;
    wchar_t path[MAX_PATH]{};
    GetTempPathW(MAX_PATH, path);
    wcscat_s(path, L"deskfold_trace.log");
    FILE* f = nullptr;
    _wfopen_s(&f, path, L"a, ccs=UTF-8");
    if (!f) return;
    fwprintf(f, L"[%9.2f] ", QpcMs());
    va_list ap;
    va_start(ap, fmt);
    vfwprintf(f, fmt, ap);
    va_end(ap);
    fwprintf(f, L"\n");
    fclose(f);
}
