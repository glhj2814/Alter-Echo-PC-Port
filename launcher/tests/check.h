#pragma once
#include <cstdio>
#include <cstdlib>

inline int g_failed = 0, g_checks = 0;
#define CHECK(x)                                                    \
    do {                                                            \
        g_checks++;                                                 \
        if (!(x)) {                                                 \
            g_failed++;                                             \
            std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #x); \
        }                                                           \
    } while (0)
#define SECTION(name) std::printf("- %s\n", name)
inline int Finish() {
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
