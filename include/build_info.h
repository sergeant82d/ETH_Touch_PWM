#ifndef BUILD_INFO_H
#define BUILD_INFO_H

#include <stdint.h>

// Written by tools/build_info.py on every build into src/build_info.cpp (git-ignored).
// Constants, not macros, so a new build number recompiles only that one file.

// Build time and git commit, e.g. "2026-10-14 10:30, commit 39660c7 + changes"
extern const char BUILD_INFO[];

// git describe of the latest vX.Y.Z tag: "v1.2.0", "v1.2.0-3-g4a1b2c3", "...-dirty"
extern const char FW_VERSION[];
extern const char FW_BRANCH[];
extern const uint8_t FW_MAJOR, FW_MINOR, FW_PATCH;
extern const uint32_t FW_VERSION_NUM;   // (major << 16) | (minor << 8) | patch: compare these
extern const uint32_t FW_BUILD_NUMBER;  // local counter on the PC that built it; display only
extern const char FW_VERSION_MARKER[];  // "@@VER=<FW_VERSION>@@", found by /api/ota

// Packed number of a version string ("v1.2.3..." -> 0x010203), 0 if it doesn't start with one
inline uint32_t fwVersionNum(const char* v) {
    unsigned a = 0, b = 0, c = 0;
    if (!v || *v != 'v') return 0;
    const char* p = v + 1;
    unsigned* parts[3] = {&a, &b, &c};
    for (int i = 0; i < 3; i++) {
        if (*p < '0' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9') *parts[i] = *parts[i] * 10 + (*p++ - '0');
        if (i < 2 && *p++ != '.') return 0;
    }
    if (a > 255 || b > 255 || c > 255) return 0;
    return (a << 16) | (b << 8) | c;
}

#endif // BUILD_INFO_H
