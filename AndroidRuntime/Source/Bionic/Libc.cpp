/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: Libc.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: bionic libc: memory, strings, wide characters, conversions,
//              environment, process and C++ runtime hooks.
#include "../ElfImage.h"
#include "Bionic.h"
#include "../Graphics/Vulkan.h"

#include "../Platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <malloc.h>
#else
#ifdef __linux__
#include <malloc.h>
#else
#include <malloc/malloc.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
#include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <unordered_set>
#include <vector>

using namespace NoobWarrior::Android;

namespace {

constexpr size_t kAlign = 16;

#ifdef _WIN32
void *HostAlloc(size_t n, size_t align) { return _aligned_malloc(n, align); }
void HostFree(void *p) { _aligned_free(p); }
void *HostRealloc(void *p, size_t n) { return _aligned_realloc(p, n, kAlign); }
size_t HostUsableSize(void *p) { return _aligned_msize(p, kAlign, 0); }
char *HostStrdup(const char *s) { return _strdup(s); }
#else
void *HostAlloc(size_t n, size_t align) {
    if (align <= kAlign)
        return malloc(n);
    void *p = nullptr;
    return posix_memalign(&p, align, n) == 0 ? p : nullptr;
}
void HostFree(void *p) { free(p); }
void *HostRealloc(void *p, size_t n) { return realloc(p, n); }
#ifdef __linux__
size_t HostUsableSize(void *p) { return malloc_usable_size(p); }
#else
size_t HostUsableSize(void *p) { return malloc_size(p); }
#endif
char *HostStrdup(const char *s) { return strdup(s); }
#endif

std::vector<char *> sEnvStorage;
char **sEnviron = nullptr;
uint64_t sStackChkGuard = 0x4e57'0f00'dead'beefull;
char *sOptarg = nullptr;
int sOptind = 1, sOpterr = 1, sOptopt = 0;
int sDaylight = 0;
long long sTimezone = 0;
char sTzStd[] = "UTC", sTzDst[] = "UTC";
char *sTzname[2] = {sTzStd, sTzDst};
uint8_t sIn6addrAny[16] = {};
uint8_t sIn6addrLoopback[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};

struct AtExit {
    SYSV void (*fn)(void *);
    void *arg;
    void *dso;
};
std::mutex sAtExitMutex;
std::vector<AtExit> sAtExit;

void BuildEnviron() {
    static const char *kVars[] = {"ANDROID_ROOT=/system", "ANDROID_DATA=/data", "PATH=/system/bin",
                                  "LANG=en_US.UTF-8", "TMPDIR=/data/local/tmp"};
    for (const char *v : kVars)
        sEnvStorage.push_back(HostStrdup(v));
    sEnvStorage.push_back(nullptr);
    sEnviron = sEnvStorage.data();
}

struct EnvInit {
    EnvInit() { BuildEnviron(); }
} sEnvInit;

size_t Utf8Decode(const char *s, size_t n, uint32_t *out) {
    const auto *u = (const uint8_t *)s;
    if (!n)
        return (size_t)-2;
    if (u[0] < 0x80) {
        *out = u[0];
        return 1;
    }
    int len = (u[0] & 0xe0) == 0xc0 ? 2 : (u[0] & 0xf0) == 0xe0 ? 3 : (u[0] & 0xf8) == 0xf0 ? 4 : 0;
    if (!len)
        return (size_t)-1;
    if (n < (size_t)len)
        return (size_t)-2;
    uint32_t cp = u[0] & (0x7f >> len);
    for (int i = 1; i < len; i++) {
        if ((u[i] & 0xc0) != 0x80)
            return (size_t)-1;
        cp = (cp << 6) | (u[i] & 0x3f);
    }
    *out = cp;
    return (size_t)len;
}

size_t Utf8Encode(uint32_t cp, char *out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3f)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xe0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[2] = (char)(0x80 | (cp & 0x3f)); return 3;
    }
    if (cp < 0x110000) {
        out[0] = (char)(0xf0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3f)); out[3] = (char)(0x80 | (cp & 0x3f)); return 4;
    }
    return (size_t)-1;
}

}

BIONIC_DATA(environ, sEnviron);
BIONIC_DATA(__stack_chk_guard, sStackChkGuard);
BIONIC_DATA(optarg, sOptarg);
BIONIC_DATA(optind, sOptind);
BIONIC_DATA(daylight, sDaylight);
BIONIC_DATA(timezone, sTimezone);
BIONIC_DATA(tzname, sTzname);
BIONIC_DATA(in6addr_any, sIn6addrAny);
BIONIC_DATA(in6addr_loopback, sIn6addrLoopback);

namespace {
std::mutex sHostAllocMutex;
std::unordered_set<void *> sHostAllocs;
void *TrackAlloc(void *p) {
    if (p) {
        std::lock_guard lock(sHostAllocMutex);
        sHostAllocs.insert(p);
    }
    return p;
}
bool UntrackAlloc(void *p) {
    std::lock_guard lock(sHostAllocMutex);
    return sHostAllocs.erase(p) != 0;
}
}

namespace NoobWarrior::Android {
bool IsHostAllocation(void *p) {
    std::lock_guard lock(sHostAllocMutex);
    return sHostAllocs.count(p) != 0;
}
}

BIONIC_FN(void *, malloc, size_t n) { return TrackAlloc(HostAlloc(n ? n : 1, kAlign)); }
BIONIC_FN(void, free, void *p) {
    if (p && UntrackAlloc(p))
        HostFree(p);
}
BIONIC_FN(void *, calloc, size_t n, size_t sz) {
    size_t total = n * sz;
    void *p = HostAlloc(total ? total : 1, kAlign);
    if (p)
        memset(p, 0, total);
    return TrackAlloc(p);
}
BIONIC_FN(void *, realloc, void *p, size_t n) {
    if (!p)
        return TrackAlloc(HostAlloc(n ? n : 1, kAlign));
    if (!n) {
        bionic_free(p);
        return nullptr;
    }
    UntrackAlloc(p);
    return TrackAlloc(HostRealloc(p, n));
}
BIONIC_FN(size_t, malloc_usable_size, void *p) { return p ? HostUsableSize(p) : 0; }
BIONIC_FN(void *, memalign, size_t align, size_t n) { return TrackAlloc(HostAlloc(n ? n : 1, std::max(align, kAlign))); }
BIONIC_FN(int, posix_memalign, void **out, size_t align, size_t n) {
    *out = TrackAlloc(HostAlloc(n ? n : 1, std::max(align, kAlign)));
    return *out ? 0 : 12;
}
BIONIC_FN(void *, aligned_alloc, size_t align, size_t n) { return TrackAlloc(HostAlloc(n ? n : 1, std::max(align, kAlign))); }

struct BionicMallinfo { size_t f[10]; };
BIONIC_FN(BionicMallinfo, mallinfo) { return BionicMallinfo{}; }

BIONIC_FN(void *, memcpy, void *d, const void *s, size_t n) { return memcpy(d, s, n); }
BIONIC_FN(void *, memmove, void *d, const void *s, size_t n) { return memmove(d, s, n); }
BIONIC_FN(void *, memset, void *d, int c, size_t n) { return memset(d, c, n); }
BIONIC_FN(int, memcmp, const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
BIONIC_FN(void *, memchr, const void *s, int c, size_t n) { return (void *)memchr(s, c, n); }
BIONIC_FN(void *, memrchr, const void *s, int c, size_t n) {
    auto *p = (const uint8_t *)s;
    while (n--)
        if (p[n] == (uint8_t)c)
            return (void *)(p + n);
    return nullptr;
}
BIONIC_FN(void *, __memcpy_chk, void *d, const void *s, size_t n, size_t) { return memcpy(d, s, n); }
BIONIC_FN(void *, __memmove_chk, void *d, const void *s, size_t n, size_t) { return memmove(d, s, n); }
BIONIC_FN(void *, __memset_chk, void *d, int c, size_t n, size_t) { return memset(d, c, n); }

BIONIC_FN(size_t, strlen, const char *s) { return strlen(s); }
BIONIC_FN(size_t, __strlen_chk, const char *s, size_t) { return strlen(s); }
BIONIC_FN(size_t, strnlen, const char *s, size_t n) { return strnlen(s, n); }
BIONIC_FN(int, strcmp, const char *a, const char *b) { return strcmp(a, b); }
BIONIC_FN(int, strncmp, const char *a, const char *b, size_t n) { return strncmp(a, b, n); }
#ifdef _WIN32
BIONIC_FN(int, strcasecmp, const char *a, const char *b) { return _stricmp(a, b); }
BIONIC_FN(int, strncasecmp, const char *a, const char *b, size_t n) { return _strnicmp(a, b, n); }
#else
BIONIC_FN(int, strcasecmp, const char *a, const char *b) { return ::strcasecmp(a, b); }
BIONIC_FN(int, strncasecmp, const char *a, const char *b, size_t n) { return ::strncasecmp(a, b, n); }
#endif
BIONIC_FN(char *, strcpy, char *d, const char *s) { return strcpy(d, s); }
BIONIC_FN(char *, __strcpy_chk, char *d, const char *s, size_t) { return strcpy(d, s); }
BIONIC_FN(char *, strncpy, char *d, const char *s, size_t n) { return strncpy(d, s, n); }
BIONIC_FN(char *, __strncpy_chk, char *d, const char *s, size_t n, size_t) { return strncpy(d, s, n); }
BIONIC_FN(char *, __strncpy_chk2, char *d, const char *s, size_t n, size_t, size_t) { return strncpy(d, s, n); }
BIONIC_FN(char *, strcat, char *d, const char *s) { return strcat(d, s); }
BIONIC_FN(char *, __strcat_chk, char *d, const char *s, size_t) { return strcat(d, s); }
BIONIC_FN(char *, strncat, char *d, const char *s, size_t n) { return strncat(d, s, n); }
BIONIC_FN(char *, strchr, const char *s, int c) { return (char *)strchr(s, c); }
BIONIC_FN(char *, __strchr_chk, const char *s, int c, size_t) { return (char *)strchr(s, c); }
BIONIC_FN(char *, strrchr, const char *s, int c) { return (char *)strrchr(s, c); }
BIONIC_FN(char *, strstr, const char *h, const char *n) { return (char *)strstr(h, n); }
BIONIC_FN(char *, strpbrk, const char *s, const char *a) { return (char *)strpbrk(s, a); }
BIONIC_FN(size_t, strspn, const char *s, const char *a) { return strspn(s, a); }
BIONIC_FN(size_t, strcspn, const char *s, const char *a) { return strcspn(s, a); }
BIONIC_FN(int, strcoll_l, const char *a, const char *b, void *) { return strcmp(a, b); }
BIONIC_FN(size_t, strxfrm_l, char *d, const char *s, size_t n, void *) {
    size_t len = strlen(s);
    if (n) {
        size_t c = std::min(len, n - 1);
        memcpy(d, s, c);
        d[c] = 0;
    }
    return len;
}
BIONIC_FN(char *, strerror, int e) {
    static thread_local char buf[64];
    snprintf(buf, sizeof(buf), "Linux errno %d", e);
    return buf;
}
BIONIC_FN(int, strerror_r, int e, char *buf, size_t n) {
    snprintf(buf, n, "Linux errno %d", e);
    return 0;
}
BIONIC_FN(char *, __gnu_strerror_r, int e, char *buf, size_t n) {
    snprintf(buf, n, "Linux errno %d", e);
    return buf;
}

BIONIC_FN(long long, strtol, const char *s, char **end, int base) { return strtoll(s, end, base); }
BIONIC_FN(long long, strtoll, const char *s, char **end, int base) { return strtoll(s, end, base); }
BIONIC_FN(unsigned long long, strtoul, const char *s, char **end, int base) { return strtoull(s, end, base); }
BIONIC_FN(unsigned long long, strtoull, const char *s, char **end, int base) { return strtoull(s, end, base); }
BIONIC_FN(long long, strtoll_l, const char *s, char **end, int base, void *) { return strtoll(s, end, base); }
BIONIC_FN(unsigned long long, strtoull_l, const char *s, char **end, int base, void *) { return strtoull(s, end, base); }
BIONIC_FN(double, strtod, const char *s, char **end) { return strtod(s, end); }
BIONIC_FN(float, strtof, const char *s, char **end) { return strtof(s, end); }
BIONIC_FN(ElfLongDouble, strtold_l, const char *s, char **end, void *) { return DoubleToLongDouble(strtod(s, end)); }
BIONIC_FN(int, atoi, const char *s) { return atoi(s); }
BIONIC_FN(long long, atol, const char *s) { return atoll(s); }
BIONIC_FN(long long, atoll, const char *s) { return atoll(s); }
BIONIC_FN(double, atof, const char *s) { return atof(s); }

struct BionicLdiv { long long quot, rem; };
BIONIC_FN(BionicLdiv, ldiv, long long a, long long b) { return {a / b, a % b}; }

BIONIC_FN(int, isspace, int c) { return c >= 0 && c < 256 && isspace(c); }
BIONIC_FN(int, tolower, int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

#define WCTYPE_L(name, host)                                                                          \
    BIONIC_FN(int, name, uint32_t c, void *) { return c < 0x10000 && host((wint_t)c); }
WCTYPE_L(iswalpha_l, iswalpha)
WCTYPE_L(iswblank_l, iswblank)
WCTYPE_L(iswcntrl_l, iswcntrl)
WCTYPE_L(iswdigit_l, iswdigit)
WCTYPE_L(iswlower_l, iswlower)
WCTYPE_L(iswprint_l, iswprint)
WCTYPE_L(iswpunct_l, iswpunct)
WCTYPE_L(iswspace_l, iswspace)
WCTYPE_L(iswupper_l, iswupper)
WCTYPE_L(iswxdigit_l, iswxdigit)
BIONIC_FN(uint32_t, towlower_l, uint32_t c, void *) { return c < 0x10000 ? towlower((wint_t)c) : c; }
BIONIC_FN(uint32_t, towupper_l, uint32_t c, void *) { return c < 0x10000 ? towupper((wint_t)c) : c; }

BIONIC_FN(size_t, __ctype_get_mb_cur_max) { return 4; }
BIONIC_FN(size_t, wcslen, const uint32_t *s) {
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}
BIONIC_FN(uint32_t *, wmemchr, const uint32_t *s, uint32_t c, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (s[i] == c)
            return (uint32_t *)(s + i);
    return nullptr;
}
BIONIC_FN(int, wmemcmp, const uint32_t *a, const uint32_t *b, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
    return 0;
}
BIONIC_FN(int, wcscoll_l, const uint32_t *a, const uint32_t *b, void *) {
    while (*a && *a == *b) a++, b++;
    return *a < *b ? -1 : *a > *b ? 1 : 0;
}
BIONIC_FN(size_t, wcsxfrm_l, uint32_t *d, const uint32_t *s, size_t n, void *) {
    size_t len = 0;
    while (s[len]) len++;
    if (n) {
        size_t c = std::min(len, n - 1);
        memcpy(d, s, c * 4);
        d[c] = 0;
    }
    return len;
}
BIONIC_FN(size_t, mbrtowc, uint32_t *pwc, const char *s, size_t n, void *) {
    if (!s)
        return 0;
    uint32_t cp;
    size_t r = Utf8Decode(s, n, &cp);
    if (r == (size_t)-1)
        SetErrno(84);
    if (r <= 4 && pwc)
        *pwc = cp;
    return r <= 4 && cp == 0 ? 0 : r;
}
BIONIC_FN(size_t, mbrlen, const char *s, size_t n, void *ps) { return bionic_mbrtowc(nullptr, s, n, ps); }
BIONIC_FN(int, mbtowc, uint32_t *pwc, const char *s, size_t n) {
    if (!s)
        return 0;
    size_t r = bionic_mbrtowc(pwc, s, n, nullptr);
    return r > 4 ? -1 : (int)r;
}
BIONIC_FN(size_t, wcrtomb, char *s, uint32_t wc, void *) {
    char tmp[4];
    if (!s)
        return 1;
    size_t r = Utf8Encode(wc, tmp);
    if (r == (size_t)-1) {
        SetErrno(84);
        return r;
    }
    memcpy(s, tmp, r);
    return r;
}
BIONIC_FN(uint32_t, btowc, int c) { return c >= 0 && c < 0x80 ? (uint32_t)c : 0xffffffffu; }
BIONIC_FN(int, wctob, uint32_t c) { return c < 0x80 ? (int)c : -1; }
BIONIC_FN(size_t, mbsnrtowcs, uint32_t *dst, const char **src, size_t nms, size_t len, void *) {
    const char *s = *src;
    size_t count = 0;
    while (nms && (!dst || count < len)) {
        uint32_t cp;
        size_t r = Utf8Decode(s, nms, &cp);
        if (r == (size_t)-1) {
            SetErrno(84);
            *src = s;
            return r;
        }
        if (r == (size_t)-2)
            break;
        if (cp == 0) {
            if (dst) {
                dst[count] = 0;
                *src = nullptr;
            }
            return count;
        }
        if (dst)
            dst[count] = cp;
        count++;
        s += r;
        nms -= r;
    }
    if (dst)
        *src = s;
    return count;
}
BIONIC_FN(size_t, mbsrtowcs, uint32_t *dst, const char **src, size_t len, void *ps) {
    return bionic_mbsnrtowcs(dst, src, (size_t)-1, len, ps);
}
BIONIC_FN(size_t, wcsnrtombs, char *dst, const uint32_t **src, size_t nwc, size_t len, void *) {
    const uint32_t *s = *src;
    size_t count = 0;
    while (nwc--) {
        char tmp[4];
        if (*s == 0) {
            if (dst) {
                if (count < len)
                    dst[count] = 0;
                *src = nullptr;
            }
            return count;
        }
        size_t r = Utf8Encode(*s, tmp);
        if (r == (size_t)-1) {
            SetErrno(84);
            return r;
        }
        if (dst) {
            if (count + r > len)
                break;
            memcpy(dst + count, tmp, r);
        }
        count += r;
        s++;
    }
    if (dst)
        *src = s;
    return count;
}

BIONIC_FN(void *, newlocale, int, const char *, void *) {
    static int sLocale;
    return &sLocale;
}
BIONIC_FN(void, freelocale, void *) {}
BIONIC_FN(void *, uselocale, void *l) {
    static int sLocale;
    return &sLocale;
}
struct BionicLconv {
    const char *strs[10];
    char chars[14];
};
BIONIC_FN(void *, localeconv) {
    static BionicLconv lc = {{".", "", "", "", "", "", "", "", "", ""}, {}};
    for (char &c : lc.chars)
        c = (char)127;
    return &lc;
}

BIONIC_FN(char *, getenv, const char *name) {
    size_t n = strlen(name);
    for (char **e = sEnviron; e && *e; e++)
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=')
            return *e + n + 1;
    return nullptr;
}

BIONIC_FN(int, __system_property_get, const char *name, char *value) {
    struct Prop {
        const char *name, *value;
    };
    static const Prop kProps[] = {
        {"ro.build.version.sdk", "34"},          {"ro.build.version.release", "14"},
        {"ro.product.model", "noobWarrior"},     {"ro.product.manufacturer", "noobWarrior"},
        {"ro.product.brand", "noobWarrior"},     {"ro.product.device", kKernelMachine},
        {"ro.product.cpu.abi", kAndroidAbi},     {"ro.hardware", "ranchu"},
#if defined(__x86_64__)
        {"ro.build.fingerprint", "noobwarrior/x86_64/x86_64:14/NW/1:user/release-keys"},
#else
        {"ro.build.fingerprint", "noobwarrior/arm64/arm64:14/NW/1:user/release-keys"},
#endif
        {"ro.kernel.qemu", "0"},                 {"ro.debuggable", "0"},
        {"ro.secure", "1"},                      {"persist.sys.locale", "en-US"},
    };
    for (const Prop &p : kProps)
        if (strcmp(p.name, name) == 0) {
            strcpy(value, p.value);
            return (int)strlen(p.value);
        }
    value[0] = 0;
    return 0;
}

namespace {

#ifdef _WIN32
constexpr long long kPageSize = 4096;
constexpr unsigned long long kHwcap = 0x178bfbff;
long long CpuCount() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors;
}
unsigned long long TotalMemory() {
    MEMORYSTATUSEX ms{sizeof(ms)};
    GlobalMemoryStatusEx(&ms);
    return ms.ullTotalPhys;
}
unsigned long long AvailableMemory() {
    MEMORYSTATUSEX ms{sizeof(ms)};
    GlobalMemoryStatusEx(&ms);
    return ms.ullAvailPhys;
}
long long UptimeSeconds() { return (long long)(GetTickCount64() / 1000); }
#elif defined(__linux__)
constexpr long long kPageSize = 4096;
constexpr unsigned long long kHwcap = 0x178bfbff;
long long CpuCount() { return sysconf(_SC_NPROCESSORS_ONLN); }
unsigned long long TotalMemory() { return sysconf(_SC_PHYS_PAGES) * kPageSize; }
unsigned long long AvailableMemory() { return sysconf(_SC_AVPHYS_PAGES) * kPageSize; }
long long UptimeSeconds() { return TickMs() / 1000; }
#else
constexpr long long kPageSize = 16384;
constexpr unsigned long long kHwcap = 0x3fb3f7ff;
long long CpuCount() {
    int n = 0;
    size_t size = sizeof(n);
    return sysctlbyname("hw.logicalcpu", &n, &size, nullptr, 0) == 0 && n > 0 ? n : 8;
}
unsigned long long TotalMemory() {
    uint64_t total = 0;
    size_t size = sizeof(total);
    sysctlbyname("hw.memsize", &total, &size, nullptr, 0);
    return total;
}
unsigned long long AvailableMemory() {
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count);
    return (unsigned long long)(vm.free_count + vm.inactive_count + vm.purgeable_count) * vm_page_size;
}
long long UptimeSeconds() { return (long long)(TickMs() / 1000); }
#endif

}

BIONIC_FN(unsigned long long, getauxval, unsigned long long type) {
    switch (type) {
    case 6: return (unsigned long long)kPageSize;
    case 16: return kHwcap;
    default: SetErrno(2); return 0;
    }
}

BIONIC_FN(long long, sysconf, int name) {
    switch (name) {
    case 0x06: return 100;
    case 0x0b: return 1024;
    case 0x27:
    case 0x28: return kPageSize;
    case 0x60:
    case 0x61: return CpuCount();
    case 0x62: return (long long)(TotalMemory() / kPageSize);
    case 0x63: return (long long)(AvailableMemory() / kPageSize);
    default: Log("[sysconf] unknown name 0x%x", name); SetErrno(22); return -1;
    }
}
BIONIC_FN(int, getpagesize) { return (int)kPageSize; }

struct BionicSysinfo {
    long long uptime;
    unsigned long long loads[3];
    unsigned long long totalram, freeram, sharedram, bufferram, totalswap, freeswap;
    uint16_t procs, pad;
    unsigned long long totalhigh, freehigh;
    uint32_t mem_unit;
};
static_assert(sizeof(BionicSysinfo) == 112);
BIONIC_FN(int, sysinfo, BionicSysinfo *info) {
    memset(info, 0, sizeof(*info));
    info->uptime = UptimeSeconds();
    info->totalram = TotalMemory();
    info->freeram = AvailableMemory();
    info->mem_unit = 1;
    info->procs = 1;
    return 0;
}

struct BionicUtsname { char f[6][65]; };
BIONIC_FN(int, uname, BionicUtsname *u) {
    memset(u, 0, sizeof(*u));
    strcpy(u->f[0], "Linux");
    strcpy(u->f[1], "localhost");
    strcpy(u->f[2], "6.1.0-noobwarrior");
    strcpy(u->f[3], "#1 SMP PREEMPT");
    strcpy(u->f[4], kKernelMachine);
    strcpy(u->f[5], "localdomain");
    return 0;
}

#ifdef _WIN32
BIONIC_FN(int, getpid) { return (int)GetCurrentProcessId(); }
#else
BIONIC_FN(int, getpid) { return (int)::getpid(); }
#endif
BIONIC_FN(int, getppid) { return 1; }
BIONIC_FN(int, gettid) { return (int)HostThreadId(); }
BIONIC_FN(unsigned, getuid) { return 10123; }
BIONIC_FN(unsigned, geteuid) { return 10123; }
BIONIC_FN(int, getpriority, int, unsigned) { return 0; }
BIONIC_FN(int, setpriority, int, unsigned, int) { return 0; }
#ifdef _WIN32
BIONIC_FN(int, sched_getcpu) { return (int)GetCurrentProcessorNumber(); }
#else
BIONIC_FN(int, sched_getcpu) { return 0; }
#endif
#ifdef _WIN32
BIONIC_FN(int, sched_yield) { SwitchToThread(); return 0; }
#else
BIONIC_FN(int, sched_yield) { sched_yield(); return 0; }
#endif
BIONIC_FN(int, sched_get_priority_max, int) { return 0; }
BIONIC_FN(int, sched_get_priority_min, int) { return 0; }
BIONIC_FN(int, sched_getparam, int, int *p) { *p = 0; return 0; }
BIONIC_FN(int, sched_getscheduler, int) { return 0; }
BIONIC_FN(int, sched_setscheduler, int, int, const int *) { return 0; }

BIONIC_FN(void, arc4random_buf, void *buf, size_t n) { FillRandom(buf, n); }
BIONIC_FN(int, getentropy, void *buf, size_t n) {
    bionic_arc4random_buf(buf, n);
    return 0;
}
BIONIC_FN(int, rand) { return rand(); }
BIONIC_FN(void, srand, unsigned s) { srand(s); }

BIONIC_FN(void, qsort, void *base, size_t n, size_t size, SYSV int (*cmp)(const void *, const void *)) {
    if (n < 2)
        return;
    std::vector<uint8_t *> items(n);
    for (size_t i = 0; i < n; i++)
        items[i] = (uint8_t *)base + i * size;
    std::stable_sort(items.begin(), items.end(), [&](uint8_t *a, uint8_t *b) { return cmp(a, b) < 0; });
    std::vector<uint8_t> tmp(n * size);
    for (size_t i = 0; i < n; i++)
        memcpy(tmp.data() + i * size, items[i], size);
    memcpy(base, tmp.data(), n * size);
}
BIONIC_FN(void *, bsearch, const void *key, const void *base, size_t n, size_t size,
          SYSV int (*cmp)(const void *, const void *)) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const void *item = (const uint8_t *)base + mid * size;
        int r = cmp(key, item);
        if (r == 0)
            return (void *)item;
        if (r < 0) hi = mid;
        else lo = mid + 1;
    }
    return nullptr;
}

BIONIC_FN(int, __cxa_atexit, SYSV void (*fn)(void *), void *arg, void *dso) {
    std::lock_guard lock(sAtExitMutex);
    sAtExit.push_back({fn, arg, dso});
    return 0;
}
BIONIC_FN(void, __cxa_finalize, void *dso) {
    std::vector<AtExit> run;
    {
        std::lock_guard lock(sAtExitMutex);
        run.swap(sAtExit);
    }
    for (auto it = run.rbegin(); it != run.rend(); ++it)
        it->fn(it->arg);
}
BIONIC_FN(int, __register_atfork, void *, void *, void *, void *) { return 0; }

BIONIC_FN(void, abort) { Fatal("abort() called from %s", DescribeAddress((uintptr_t)__builtin_return_address(0)).c_str()); }
BIONIC_FN(void, __stack_chk_fail) {
    Fatal("stack protector tripped in %s", DescribeAddress((uintptr_t)__builtin_return_address(0)).c_str());
}
BIONIC_FN(void, exit, int code) {
    Log("exit(%d)", code);
    FlushLog();
#ifdef _WIN32
    ExitProcess((UINT)code);
#else
    ::exit(code);
#endif
}
BIONIC_FN(void, _exit, int code) {
    Log("_exit(%d)", code);
    FlushLog();
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), (UINT)code);
#else
    ::_exit(code);
#endif
}
#ifdef _WIN32
BIONIC_FN(void, _Exit, int code) { TerminateProcess(GetCurrentProcess(), (UINT)code); }
#else
BIONIC_FN(void, _Exit, int code) { ::_exit(code); }
#endif
BIONIC_FN(void, android_set_abort_message, const char *msg) { Log("[abort message] %s", msg ? msg : ""); }
BIONIC_FN(void, __assert, const char *file, int line, const char *expr) {
    Fatal("assertion failed: %s (%s:%d)", expr ? expr : "", file ? file : "", line);
}
BIONIC_FN(void, __assert2, const char *file, int line, const char *func, const char *expr) {
    Fatal("assertion failed: %s in %s (%s:%d)", expr ? expr : "", func ? func : "", file ? file : "", line);
}
BIONIC_FN(int, raise, int sig) { Fatal("raise(%d) called from %s", sig, DescribeAddress((uintptr_t)__builtin_return_address(0)).c_str()); }
BIONIC_FN(int, system, const char *cmd) { Log("[system] refused: %s", cmd ? cmd : ""); return -1; }
BIONIC_FN(int, fork) { SetErrno(38); return -1; }
BIONIC_FN(int, execv, const char *, char *const *) { SetErrno(38); return -1; }
BIONIC_FN(int, execve, const char *, char *const *, char *const *) { SetErrno(38); return -1; }
BIONIC_FN(int, waitpid, int, int *, int) { SetErrno(10); return -1; }
BIONIC_FN(long long, ptrace, int, int, void *, void *) { SetErrno(1); return -1; }

BIONIC_FN(void, openlog, const char *, int, int) {}
BIONIC_FN(void, closelog) {}
BIONIC_FN(void, syslog, int, const char *fmt) { Log("[syslog] %s", fmt ? fmt : ""); }

BIONIC_FN(void, ZSTD_trace_compress_begin) {}
BIONIC_FN(void, ZSTD_trace_compress_end) {}
BIONIC_FN(void, ZSTD_trace_decompress_begin) {}
BIONIC_FN(void, ZSTD_trace_decompress_end) {}
BIONIC_FN(void, __gcov_dump) {}
BIONIC_FN(void, __gcov_flush) {}

BIONIC_FN(void *, dlopen, const char *name, int flags) {
    Log("[dlopen] %s", name ? name : "(self)");
    if (name && strstr(name, "vulkan"))
        return OpenVulkan();
    static int sHandle;
    return &sHandle;
}
BIONIC_FN(void *, dlsym, void *handle, const char *name) {
    if (void *p = FindRegisteredSymbol(name))
        return p;
    if (ElfImage *img = LoadedImage())
        if (void *p = img->FindExport(name))
            return p;
    Log("[dlsym] %s not found", name);
    return nullptr;
}
BIONIC_FN(int, dlclose, void *) { return 0; }
BIONIC_FN(char *, dlerror) { return nullptr; }

struct BionicDlInfo {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
};
BIONIC_FN(int, dladdr, const void *addr, BionicDlInfo *info) {
    ElfImage *img = LoadedImage();
    auto a = (uintptr_t)addr;
    if (!img || a < img->Base() || a >= img->Base() + img->Size())
        return 0;
    static thread_local std::string sName;
    uintptr_t off;
    sName = img->NearestExport(a, &off);
    info->dli_fname = kLibraryPath;
    info->dli_fbase = (void *)img->Base();
    info->dli_sname = sName.empty() ? nullptr : sName.c_str();
    info->dli_saddr = sName.empty() ? nullptr : (void *)(a - off);
    return 1;
}

struct BionicDlPhdrInfo {
    uint64_t dlpi_addr;
    const char *dlpi_name;
    const void *dlpi_phdr;
    uint16_t dlpi_phnum;
    unsigned long long dlpi_adds, dlpi_subs;
    size_t dlpi_tls_modid;
    void *dlpi_tls_data;
};
BIONIC_FN(int, dl_iterate_phdr, SYSV int (*cb)(BionicDlPhdrInfo *, size_t, void *), void *data) {
    ElfImage *img = LoadedImage();
    if (!img)
        return 0;
    BionicDlPhdrInfo info{img->Base(), kLibraryPath,
                          img->ProgramHeaders(), img->ProgramHeaderCount(), 1, 0, 0, nullptr};
    return cb(&info, sizeof(info), data);
}
