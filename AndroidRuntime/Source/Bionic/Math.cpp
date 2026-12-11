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
// File: Math.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: bionic libm and time functions. Android long double is IEEE
//              binary128 on 64-bit targets, so the *l variants take ElfLongDouble.
#include "Bionic.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#include <cerrno>
#include <cmath>
#include <cstring>
#include <ctime>

using namespace NoobWarrior::Android;

#define M1(n) BIONIC_FN(double, n, double a) { return std::n(a); }
#define M1F(n, h) BIONIC_FN(float, n, float a) { return std::h(a); }
#define M2(n) BIONIC_FN(double, n, double a, double b) { return std::n(a, b); }
#define M2F(n, h) BIONIC_FN(float, n, float a, float b) { return std::h(a, b); }

M1(acos) M1(asin) M1(atan) M1(cbrt) M1(cos) M1(cosh) M1(exp) M1(exp2) M1(expm1) M1(log) M1(log10)
M1(log2) M1(sin) M1(sinh) M1(tan) M1(tanh) M1(round)
M1F(acosf, acos) M1F(asinf, asin) M1F(atanf, atan) M1F(cbrtf, cbrt) M1F(ceilf, ceil) M1F(cosf, cos)
M1F(coshf, cosh) M1F(erfcf, erfc) M1F(erff, erf) M1F(exp2f, exp2) M1F(expf, exp) M1F(floorf, floor)
M1F(log10f, log10) M1F(log2f, log2) M1F(logf, log) M1F(sinf, sin) M1F(sinhf, sinh) M1F(tanf, tan)
M1F(tanhf, tanh)
M2(atan2) M2(fmod) M2(hypot) M2(pow)
M2F(atan2f, atan2) M2F(fmodf, fmod) M2F(hypotf, hypot) M2F(powf, pow) M2F(remainderf, remainder)
M2F(nextafterf, nextafter)

BIONIC_FN(int, finitef, float a) { return std::isfinite(a); }
BIONIC_FN(double, frexp, double a, int *e) { return std::frexp(a, e); }
BIONIC_FN(float, frexpf, float a, int *e) { return std::frexp(a, e); }
BIONIC_FN(double, ldexp, double a, int e) { return std::ldexp(a, e); }
BIONIC_FN(float, ldexpf, float a, int e) { return std::ldexp(a, e); }
BIONIC_FN(double, scalbn, double a, int e) { return std::scalbn(a, e); }
BIONIC_FN(int, ilogb, double a) { return std::ilogb(a); }
BIONIC_FN(double, modf, double a, double *i) { return std::modf(a, i); }
BIONIC_FN(float, modff, float a, float *i) { return std::modf(a, i); }
BIONIC_FN(long long, lround, double a) { return std::llround(a); }
BIONIC_FN(long long, lroundf, float a) { return std::llround(a); }
BIONIC_FN(long long, llround, double a) { return std::llround(a); }
BIONIC_FN(long long, llroundf, float a) { return std::llround(a); }
BIONIC_FN(double, nan, const char *) { return std::nan(""); }
BIONIC_FN(float, remquof, float a, float b, int *q) { return std::remquo(a, b, q); }
BIONIC_FN(void, sincos, double a, double *s, double *c) { *s = std::sin(a); *c = std::cos(a); }
BIONIC_FN(void, sincosf, float a, float *s, float *c) { *s = std::sin(a); *c = std::cos(a); }
BIONIC_FN(ElfLongDouble, powl, ElfLongDouble a, ElfLongDouble b) {
    return DoubleToLongDouble(std::pow(LongDoubleToDouble(a), LongDoubleToDouble(b)));
}
BIONIC_FN(ElfLongDouble, roundl, ElfLongDouble a) { return DoubleToLongDouble(std::round(LongDoubleToDouble(a))); }
BIONIC_FN(long long, llroundl, ElfLongDouble a) { return std::llround(LongDoubleToDouble(a)); }
BIONIC_FN(ElfLongDouble, fmal, ElfLongDouble a, ElfLongDouble b, ElfLongDouble c) {
    return DoubleToLongDouble(std::fma(LongDoubleToDouble(a), LongDoubleToDouble(b), LongDoubleToDouble(c)));
}

struct BionicTimespec {
    long long tv_sec, tv_nsec;
};
struct BionicTimeval {
    long long tv_sec, tv_usec;
};
struct BionicTm {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
    long long tm_gmtoff;
    const char *tm_zone;
};

namespace {

#ifdef _WIN32
constexpr long long kUnixEpochIn100ns = 116444736000000000LL;

long long RealtimeNs() {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    long long t = ((long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (t - kUnixEpochIn100ns) * 100;
}

long long MonotonicNs() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (long long)((__int128)c.QuadPart * 1000000000 / freq.QuadPart);
}

long long CpuTimeNs(bool thread) {
    FILETIME c, e, k, u;
    if (!thread) GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    else GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u);
    return ((((long long)k.dwHighDateTime << 32) | k.dwLowDateTime) +
            (((long long)u.dwHighDateTime << 32) | u.dwLowDateTime)) * 100;
}

void SleepNs(long long ns) { Sleep((DWORD)((ns + 999999) / 1000000)); }
#else
long long ClockNs(clockid_t id) {
    timespec ts{};
    clock_gettime(id, &ts);
    return ts.tv_sec * 1000000000ll + ts.tv_nsec;
}
long long RealtimeNs() { return ClockNs(CLOCK_REALTIME); }
#ifdef __APPLE__
long long MonotonicNs() { return ClockNs(CLOCK_UPTIME_RAW); }
#else
long long MonotonicNs() { return ClockNs(CLOCK_MONOTONIC); }
#endif
long long CpuTimeNs(bool thread) {
    return ClockNs(thread ? CLOCK_THREAD_CPUTIME_ID : CLOCK_PROCESS_CPUTIME_ID);
}
void SleepNs(long long ns) {
    timespec ts{(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}
#endif

void ToBionic(const tm &h, BionicTm *b, bool utc) {
    b->tm_sec = h.tm_sec; b->tm_min = h.tm_min; b->tm_hour = h.tm_hour; b->tm_mday = h.tm_mday;
    b->tm_mon = h.tm_mon; b->tm_year = h.tm_year; b->tm_wday = h.tm_wday; b->tm_yday = h.tm_yday;
    b->tm_isdst = h.tm_isdst;
    b->tm_gmtoff = 0;
    b->tm_zone = "UTC";
    (void)utc;
}

tm FromBionic(const BionicTm *b) {
    tm h{};
    h.tm_sec = b->tm_sec; h.tm_min = b->tm_min; h.tm_hour = b->tm_hour; h.tm_mday = b->tm_mday;
    h.tm_mon = b->tm_mon; h.tm_year = b->tm_year; h.tm_wday = b->tm_wday; h.tm_yday = b->tm_yday;
    h.tm_isdst = b->tm_isdst;
    return h;
}

}

BIONIC_FN(int, clock_gettime, int clk, BionicTimespec *ts) {
    long long ns;
    switch (clk) {
    case 0:
    case 5: ns = RealtimeNs(); break;
    case 2:
    case 3: ns = CpuTimeNs(clk == 3); break;
    default: ns = MonotonicNs(); break;
    }
    ts->tv_sec = ns / 1000000000;
    ts->tv_nsec = ns % 1000000000;
    return 0;
}
BIONIC_FN(int, gettimeofday, BionicTimeval *tv, void *) {
    long long ns = RealtimeNs();
    if (tv) {
        tv->tv_sec = ns / 1000000000;
        tv->tv_usec = (ns / 1000) % 1000000;
    }
    return 0;
}
BIONIC_FN(long long, time, long long *t) {
    long long s = RealtimeNs() / 1000000000;
    if (t) *t = s;
    return s;
}
BIONIC_FN(long long, clock) {
    BionicTimespec ts;
    bionic_clock_gettime(2, &ts);
    return ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
BIONIC_FN(double, difftime, long long a, long long b) { return (double)(a - b); }
BIONIC_FN(int, nanosleep, const BionicTimespec *req, BionicTimespec *rem) {
    SleepNs(req->tv_sec * 1000000000LL + req->tv_nsec);
    if (rem) rem->tv_sec = rem->tv_nsec = 0;
    return 0;
}
BIONIC_FN(int, usleep, unsigned us) {
    SleepNs((long long)us * 1000);
    return 0;
}
BIONIC_FN(void, tzset) {}
BIONIC_FN(BionicTm *, gmtime_r, const long long *t, BionicTm *out) {
    tm h;
#ifdef _WIN32
    __time64_t v = *t;
    _gmtime64_s(&h, &v);
#else
    time_t v = (time_t)*t;
    gmtime_r(&v, &h);
#endif
    ToBionic(h, out, true);
    return out;
}
BIONIC_FN(BionicTm *, gmtime, const long long *t) {
    static thread_local BionicTm r;
    return bionic_gmtime_r(t, &r);
}
BIONIC_FN(BionicTm *, localtime_r, const long long *t, BionicTm *out) { return bionic_gmtime_r(t, out); }
BIONIC_FN(BionicTm *, localtime, const long long *t) { return bionic_gmtime(t); }
BIONIC_FN(long long, mktime, BionicTm *b) {
    tm h = FromBionic(b);
#ifdef _WIN32
    return (long long)_mkgmtime64(&h);
#else
    return (long long)timegm(&h);
#endif
}
BIONIC_FN(size_t, strftime, char *buf, size_t n, const char *fmt, const BionicTm *b) {
    tm h = FromBionic(b);
    return strftime(buf, n, fmt, &h);
}
BIONIC_FN(size_t, strftime_l, char *buf, size_t n, const char *fmt, const BionicTm *b, void *) {
    return bionic_strftime(buf, n, fmt, b);
}
