#pragma once
#include <cstdio>
#include <string>
#include <windows.h>

namespace RAMFlux {
inline void markStartup(const char* step) {
    FILE* f = nullptr;
    fopen_s(&f, "RAMFlux_startup.log", "a");
    if(f) {
        fprintf(f, "[%lu] %s\n", GetTickCount(), step);
        fflush(f);
        fclose(f);
    }
}
}
