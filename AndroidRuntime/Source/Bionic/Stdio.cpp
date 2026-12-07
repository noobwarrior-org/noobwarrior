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
// File: Stdio.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: bionic stdio: printf/scanf families driven by a System V va_list,
//              FILE streams and Android logging.
#include "../Runtime.h"
#include "Bionic.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

extern "C" SYSV long long bionic_read(int, void *, size_t);

using namespace NoobWarrior::Android;

namespace {

#ifdef _WIN32
long long HostTell(FILE *f) { return _ftelli64(f); }
int HostSeek(FILE *f, long long off, int whence) { return _fseeki64(f, off, whence); }
FILE *HostFdopen(int fd, const char *mode) { return _fdopen(fd, mode); }
int HostFileno(FILE *f) { return _fileno(f); }
#else
long long HostTell(FILE *f) { return ftello(f); }
int HostSeek(FILE *f, long long off, int whence) { return fseeko(f, off, whence); }
FILE *HostFdopen(int fd, const char *mode) { return fdopen(fd, mode); }
int HostFileno(FILE *f) { return fileno(f); }
#endif

}

namespace NoobWarrior::Android {

#if defined(__x86_64__)
uint64_t ElfVaList::NextGp() {
    uint64_t v;
    if (gp_offset < 48) {
        memcpy(&v, reg_save_area + gp_offset, 8);
        gp_offset += 8;
    } else {
        memcpy(&v, overflow_arg_area, 8);
        overflow_arg_area += 8;
    }
    return v;
}

double ElfVaList::NextFp() {
    double v;
    if (fp_offset < 176) {
        memcpy(&v, reg_save_area + fp_offset, 8);
        fp_offset += 16;
    } else {
        memcpy(&v, overflow_arg_area, 8);
        overflow_arg_area += 8;
    }
    return v;
}

double ElfVaList::NextLongDouble() {
    overflow_arg_area = (uint8_t *)(((uintptr_t)overflow_arg_area + 15) & ~uintptr_t(15));
    long double ld;
    memcpy(&ld, overflow_arg_area, 10);
    overflow_arg_area += 16;
    return (double)ld;
}
#elif defined(__aarch64__)
uint64_t ElfVaList::NextGp() {
    uint64_t v;
    if (gr_offs < 0) {
        memcpy(&v, gr_top + gr_offs, 8);
        gr_offs += 8;
    } else {
        memcpy(&v, stack, 8);
        stack += 8;
    }
    return v;
}

double ElfVaList::NextFp() {
    double v;
    if (vr_offs < 0) {
        memcpy(&v, vr_top + vr_offs, 8);
        vr_offs += 16;
    } else {
        memcpy(&v, stack, 8);
        stack += 8;
    }
    return v;
}

double ElfVaList::NextLongDouble() {
    ElfLongDouble q;
    if (vr_offs < 0) {
        memcpy(&q, vr_top + vr_offs, 16);
        vr_offs += 16;
    } else {
        stack = (uint8_t *)(((uintptr_t)stack + 15) & ~uintptr_t(15));
        memcpy(&q, stack, 16);
        stack += 16;
    }
    return LongDoubleToDouble(q);
}

double LongDoubleToDouble(ElfLongDouble v) {
    const uint64_t lo = v[0], hi = v[1];
    const uint64_t sign = hi >> 63;
    const int64_t exp = (int64_t)((hi >> 48) & 0x7fff);
    const uint64_t mant = ((hi & 0xffffffffffffull) << 4) | (lo >> 60);
    uint64_t bits;
    if (exp == 0x7fff)
        bits = (sign << 63) | (0x7ffull << 52) | (mant ? (1ull << 51) | mant : 0);
    else if (exp == 0)
        bits = sign << 63;
    else {
        const int64_t e = exp - 16383 + 1023;
        if (e >= 0x7ff)
            bits = (sign << 63) | (0x7ffull << 52);
        else if (e <= 0)
            return (sign ? -1.0 : 1.0) * __builtin_ldexp((double)((1ull << 52) | mant), (int)(exp - 16383 - 52));
        else
            bits = (sign << 63) | ((uint64_t)e << 52) | mant;
    }
    double d;
    memcpy(&d, &bits, 8);
    return d;
}

ElfLongDouble DoubleToLongDouble(double d) {
    uint64_t bits;
    memcpy(&bits, &d, 8);
    const uint64_t sign = bits >> 63;
    int64_t exp = (int64_t)((bits >> 52) & 0x7ff);
    uint64_t mant = bits & ((1ull << 52) - 1);
    uint64_t qexp;
    if (exp == 0x7ff)
        qexp = 0x7fff;
    else if (exp == 0 && mant == 0)
        qexp = 0;
    else {
        if (exp == 0) {
            int shift = __builtin_clzll(mant) - 11;
            mant = (mant << shift) & ((1ull << 52) - 1);
            exp = 1 - shift;
        }
        qexp = (uint64_t)(exp - 1023 + 16383);
    }
    ElfLongDouble q;
    q[0] = mant << 60;
    q[1] = (sign << 63) | (qexp << 48) | (mant >> 4);
    return q;
}
#endif

namespace {

enum class Len { None, HH, H, L, LL, J, Z, T, BigL };

void AppendUtf8(std::string &out, uint32_t cp) {
    if (cp < 0x80)
        out += (char)cp;
    else if (cp < 0x800) {
        out += (char)(0xc0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out += (char)(0xe0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    } else {
        out += (char)(0xf0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3f));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

template <typename T> void AppendFormatted(std::string &out, const std::string &spec, T value) {
    char small[256];
    int n = snprintf(small, sizeof(small), spec.c_str(), value);
    if (n < 0)
        return;
    if ((size_t)n < sizeof(small)) {
        out.append(small, (size_t)n);
        return;
    }
    std::vector<char> big((size_t)n + 1);
    snprintf(big.data(), big.size(), spec.c_str(), value);
    out.append(big.data(), (size_t)n);
}

}

std::string FormatVa(const char *fmt, ElfVaList *ap) {
    std::string out;
    if (!fmt)
        return out;
    const char *p = fmt;
    while (*p) {
        if (*p != '%') {
            out += *p++;
            continue;
        }
        p++;
        if (*p == '%') {
            out += '%';
            p++;
            continue;
        }
        std::string flags;
        while (*p && strchr("-+ #0'", *p)) {
            if (*p != '\'')
                flags += *p;
            p++;
        }
        int width = -1, prec = -1;
        if (*p == '*') {
            width = (int)ap->NextGp();
            p++;
            if (width < 0) {
                flags += '-';
                width = -width;
            }
        } else if (*p >= '0' && *p <= '9') {
            width = 0;
            while (*p >= '0' && *p <= '9')
                width = width * 10 + (*p++ - '0');
        }
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') {
                prec = (int)ap->NextGp();
                p++;
            } else
                while (*p >= '0' && *p <= '9')
                    prec = prec * 10 + (*p++ - '0');
        }
        Len len = Len::None;
        if (p[0] == 'h' && p[1] == 'h') { len = Len::HH; p += 2; }
        else if (p[0] == 'l' && p[1] == 'l') { len = Len::LL; p += 2; }
        else if (*p == 'h') { len = Len::H; p++; }
        else if (*p == 'l') { len = Len::L; p++; }
        else if (*p == 'j') { len = Len::J; p++; }
        else if (*p == 'z') { len = Len::Z; p++; }
        else if (*p == 't') { len = Len::T; p++; }
        else if (*p == 'L' || *p == 'q') { len = Len::BigL; p++; }
        char conv = *p ? *p++ : '\0';

        std::string base = "%" + flags;
        if (width >= 0)
            base += std::to_string(width);
        if (prec >= 0)
            base += "." + std::to_string(prec);
        bool wide64 = len == Len::L || len == Len::LL || len == Len::J || len == Len::Z || len == Len::T;

        switch (conv) {
        case 'd':
        case 'i': {
            uint64_t raw = ap->NextGp();
            long long v = wide64 ? (long long)raw
                        : len == Len::HH ? (long long)(signed char)raw
                        : len == Len::H ? (long long)(short)raw
                                        : (long long)(int)raw;
            AppendFormatted(out, base + "lld", v);
            break;
        }
        case 'u': case 'o': case 'x': case 'X': {
            uint64_t raw = ap->NextGp();
            unsigned long long v = wide64 ? raw
                                 : len == Len::HH ? (unsigned char)raw
                                 : len == Len::H ? (unsigned short)raw
                                                 : (unsigned int)raw;
            AppendFormatted(out, base + "ll" + conv, v);
            break;
        }
        case 'c': {
            uint32_t ch = (uint32_t)ap->NextGp();
            std::string s;
            if (len == Len::L)
                AppendUtf8(s, ch);
            else
                s += (char)ch;
            AppendFormatted(out, base + "s", s.c_str());
            break;
        }
        case 's': {
            const void *ptr = (const void *)ap->NextGp();
            if (!ptr) {
                AppendFormatted(out, base + "s", "(null)");
            } else if (len == Len::L) {
                std::string s;
                for (const uint32_t *w = (const uint32_t *)ptr; *w; w++)
                    AppendUtf8(s, *w);
                AppendFormatted(out, base + "s", s.c_str());
            } else
                AppendFormatted(out, base + "s", (const char *)ptr);
            break;
        }
        case 'p': {
            uint64_t v = ap->NextGp();
            char buf[32];
            snprintf(buf, sizeof(buf), "0x%llx", (unsigned long long)v);
            std::string pspec = "%" + flags;
            if (width >= 0)
                pspec += std::to_string(width);
            AppendFormatted(out, pspec + "s", buf);
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            double v;
            if (len == Len::BigL)
                v = ap->NextLongDouble();
            else
                v = ap->NextFp();
            AppendFormatted(out, base + conv, v);
            break;
        }
        case 'n': {
            void *ptr = (void *)ap->NextGp();
            if (ptr) {
                if (wide64) *(int64_t *)ptr = (int64_t)out.size();
                else if (len == Len::HH) *(signed char *)ptr = (signed char)out.size();
                else if (len == Len::H) *(short *)ptr = (short)out.size();
                else *(int *)ptr = (int)out.size();
            }
            break;
        }
        case 'm':
            AppendFormatted(out, base + "s", strerror(*ErrnoLocation()));
            break;
        default:
            out += '%';
            if (conv)
                out += conv;
            break;
        }
    }
    return out;
}

}

namespace {

alignas(16) uint8_t sStdStreams[3][152];

FILE *HostFile(void *f) {
    if (f == sStdStreams[0]) return stdin;
    if (f == sStdStreams[1]) return stdout;
    if (f == sStdStreams[2]) return stderr;
    return (FILE *)f;
}

int StoreScanned(void *dst, Len len, char conv, const char *text, size_t textLen, bool isFloat, double f,
                 long long i, unsigned long long u) {
    if (!dst)
        return 0;
    if (conv == 's' || conv == '[') {
        memcpy(dst, text, textLen);
        ((char *)dst)[textLen] = 0;
    } else if (conv == 'c')
        memcpy(dst, text, textLen);
    else if (isFloat) {
        if (len == Len::L || len == Len::BigL) *(double *)dst = f;
        else *(float *)dst = (float)f;
    } else {
        bool isSigned = conv == 'd' || conv == 'i';
        uint64_t v = isSigned ? (uint64_t)i : u;
        switch (len) {
        case Len::HH: *(uint8_t *)dst = (uint8_t)v; break;
        case Len::H: *(uint16_t *)dst = (uint16_t)v; break;
        case Len::None: *(uint32_t *)dst = (uint32_t)v; break;
        default: *(uint64_t *)dst = v; break;
        }
    }
    return 1;
}

int ScanVa(const char *input, const char *fmt, ElfVaList *ap, size_t *consumedOut = nullptr) {
    const char *s = input;
    const char *p = fmt;
    int assigned = 0;
    bool anyConversion = false;
    while (*p) {
        if (isspace((unsigned char)*p)) {
            while (isspace((unsigned char)*p)) p++;
            while (isspace((unsigned char)*s)) s++;
            continue;
        }
        if (*p != '%' || p[1] == '%') {
            if (*p == '%') p++;
            if (*s != *p)
                return (!anyConversion && !*s) ? -1 : assigned;
            s++;
            p++;
            continue;
        }
        p++;
        bool suppress = false;
        if (*p == '*') { suppress = true; p++; }
        int width = 0;
        while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
        Len len = Len::None;
        if (p[0] == 'h' && p[1] == 'h') { len = Len::HH; p += 2; }
        else if (p[0] == 'l' && p[1] == 'l') { len = Len::LL; p += 2; }
        else if (*p == 'h') { len = Len::H; p++; }
        else if (*p == 'l') { len = Len::L; p++; }
        else if (*p == 'j' || *p == 'z' || *p == 't') { len = Len::J; p++; }
        else if (*p == 'L') { len = Len::BigL; p++; }
        char conv = *p++;
        std::string set;
        if (conv == '[') {
            set = "[";
            if (*p == '^') set += *p++;
            if (*p == ']') set += *p++;
            while (*p && *p != ']') set += *p++;
            if (*p) set += *p++;
        }
        if (conv == 'n') {
            void *dst = suppress ? nullptr : (void *)ap->NextGp();
            if (dst) StoreScanned(dst, len, 'd', nullptr, 0, false, 0, (long long)(s - input), 0);
            continue;
        }
        if (!*s && conv != 'c')
            return anyConversion ? assigned : -1;
        anyConversion = true;
        std::string w = width ? std::to_string(width) : std::string();
        int consumed = 0;
        void *dst = suppress ? nullptr : (void *)ap->NextGp();
        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
            bool isSigned = conv == 'd' || conv == 'i';
            long long i = 0;
            unsigned long long u = 0;
            std::string spec = "%" + w + "ll" + (conv == 'X' ? 'x' : conv) + "%n";
            int r = isSigned ? sscanf(s, spec.c_str(), &i, &consumed) : sscanf(s, spec.c_str(), &u, &consumed);
            if (r != 1) return assigned;
            if (dst) assigned += StoreScanned(dst, len, conv, nullptr, 0, false, 0, i, u);
        } else if (strchr("feEgGaA", conv)) {
            double f = 0;
            std::string spec = "%" + w + "lf%n";
            if (sscanf(s, spec.c_str(), &f, &consumed) != 1) return assigned;
            if (dst) assigned += StoreScanned(dst, len, conv, nullptr, 0, true, f, 0, 0);
        } else if (conv == 's' || conv == '[') {
            std::vector<char> tmp(strlen(s) + 1);
            std::string spec = "%" + w + (conv == 's' ? std::string("s") : set) + "%n";
            if (sscanf(s, spec.c_str(), tmp.data(), &consumed) != 1) return assigned;
            if (dst) assigned += StoreScanned(dst, len, conv, tmp.data(), strlen(tmp.data()), false, 0, 0, 0);
        } else if (conv == 'c') {
            int n = width ? width : 1;
            if ((int)strlen(s) < n) return anyConversion && assigned ? assigned : -1;
            consumed = n;
            if (dst) assigned += StoreScanned(dst, len, conv, s, (size_t)n, false, 0, 0, 0);
        } else {
            Log("[scanf] unsupported conversion %%%c in \"%s\"", conv, fmt);
            return assigned;
        }
        s += consumed;
    }
    if (consumedOut)
        *consumedOut = (size_t)(s - input);
    return assigned;
}

}

BIONIC_DATA(__sF, sStdStreams);

namespace {
void *sStdin = sStdStreams[0], *sStdout = sStdStreams[1], *sStderr = sStdStreams[2];
}
BIONIC_DATA(stdin, sStdin);
BIONIC_DATA(stdout, sStdout);
BIONIC_DATA(stderr, sStderr);

extern "C" void bionic_setjmp();
extern "C" void bionic_longjmp();
BIONIC_ALIAS(setjmp, bionic_setjmp);
BIONIC_ALIAS(longjmp, bionic_longjmp);

extern "C" SYSV int bionic_vfprintf_impl(void *f, const char *fmt, ElfVaList *ap) {
    std::string s = FormatVa(fmt, ap);
    FILE *host = HostFile(f);
    fwrite(s.data(), 1, s.size(), host);
    if (host == stdout || host == stderr)
        fflush(host);
    return (int)s.size();
}

extern "C" SYSV int bionic_vprintf_impl(const char *fmt, ElfVaList *ap) {
    return bionic_vfprintf_impl(sStdStreams[1], fmt, ap);
}

extern "C" SYSV int bionic_vsnprintf_impl(char *buf, size_t n, const char *fmt, ElfVaList *ap) {
    std::string s = FormatVa(fmt, ap);
    if (n) {
        size_t c = std::min(n - 1, s.size());
        memcpy(buf, s.data(), c);
        buf[c] = 0;
    }
    return (int)s.size();
}

extern "C" SYSV int bionic_vsprintf_impl(char *buf, const char *fmt, ElfVaList *ap) {
    std::string s = FormatVa(fmt, ap);
    memcpy(buf, s.c_str(), s.size() + 1);
    return (int)s.size();
}

extern "C" SYSV int bionic_vasprintf_impl(char **out, const char *fmt, ElfVaList *ap) {
    std::string s = FormatVa(fmt, ap);
    *out = (char *)bionic_malloc(s.size() + 1);
    memcpy(*out, s.c_str(), s.size() + 1);
    return (int)s.size();
}

extern "C" SYSV int bionic_vsscanf_impl(const char *str, const char *fmt, ElfVaList *ap) {
    return ScanVa(str, fmt, ap);
}

extern "C" SYSV int bionic_vfscanf_impl(void *f, const char *fmt, ElfVaList *ap) {
    FILE *host = HostFile(f);
    long long start = HostTell(host);
    std::string rest;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), host)) > 0)
        rest.append(buf, n);
    if (rest.empty())
        return -1;
    size_t consumed = 0;
    int r = ScanVa(rest.c_str(), fmt, ap, &consumed);
    clearerr(host);
    HostSeek(host, start + (long long)consumed, SEEK_SET);
    return r;
}

extern "C" SYSV int bionic_android_log_vprint_impl(int prio, const char *tag, const char *fmt, ElfVaList *ap) {
    static const char kPrio[] = "??VDIWEF";
    std::string s = FormatVa(fmt, ap);
    Log("[%c/%s] %s", prio >= 0 && prio < 8 ? kPrio[prio] : '?', tag ? tag : "", s.c_str());
    return 1;
}

extern "C" SYSV void bionic_android_log_assert_impl(const char *cond, const char *tag, const char *fmt,
                                                    ElfVaList *ap) {
    std::string s = fmt ? FormatVa(fmt, ap) : std::string();
    Fatal("[assert/%s] %s %s", tag ? tag : "", cond ? cond : "", s.c_str());
}

extern "C" void bionic_printf_entry();
extern "C" void bionic_fprintf_entry();
extern "C" void bionic_snprintf_entry();
extern "C" void bionic_sprintf_entry();
extern "C" void bionic_asprintf_entry();
extern "C" void bionic_sscanf_entry();
extern "C" void bionic_fscanf_entry();
extern "C" void bionic_android_log_print_entry();
extern "C" void bionic_android_log_assert_entry();

BIONIC_ALIAS(printf, bionic_printf_entry);
BIONIC_ALIAS(fprintf, bionic_fprintf_entry);
BIONIC_ALIAS(snprintf, bionic_snprintf_entry);
BIONIC_ALIAS(sprintf, bionic_sprintf_entry);
BIONIC_ALIAS(asprintf, bionic_asprintf_entry);
BIONIC_ALIAS(sscanf, bionic_sscanf_entry);
BIONIC_ALIAS(fscanf, bionic_fscanf_entry);
BIONIC_ALIAS(__android_log_print, bionic_android_log_print_entry);
BIONIC_ALIAS(__android_log_assert, bionic_android_log_assert_entry);
BIONIC_ALIAS(vfprintf, bionic_vfprintf_impl);
BIONIC_ALIAS(vprintf, bionic_vprintf_impl);
BIONIC_ALIAS(vsnprintf, bionic_vsnprintf_impl);
BIONIC_ALIAS(vsprintf, bionic_vsprintf_impl);
BIONIC_ALIAS(vasprintf, bionic_vasprintf_impl);
BIONIC_ALIAS(vsscanf, bionic_vsscanf_impl);

BIONIC_FN(int, __vsnprintf_chk, char *buf, size_t maxlen, int, size_t, const char *fmt, ElfVaList *ap) {
    return bionic_vsnprintf_impl(buf, maxlen, fmt, ap);
}

BIONIC_FN(int, __vsprintf_chk, char *buf, int, size_t, const char *fmt, ElfVaList *ap) {
    return bionic_vsprintf_impl(buf, fmt, ap);
}

BIONIC_FN(int, __android_log_write, int prio, const char *tag, const char *text) {
    static const char kPrio[] = "??VDIWEF";
    Log("[%c/%s] %s", prio >= 0 && prio < 8 ? kPrio[prio] : '?', tag ? tag : "", text ? text : "");
    return 1;
}

BIONIC_FN(int, __android_log_buf_write, int, int prio, const char *tag, const char *text) {
    return bionic___android_log_write(prio, tag, text);
}

// Bionic accepts glibc-style extras ("e" close-on-exec, "m" mmap) that the
// Windows CRT rejects outright, and Android has no text mode, so the mode is
// reduced to what the CRT understands and always opened binary.
std::string HostFileMode(const char *mode) {
    std::string m;
    for (const char *c = mode ? mode : "r"; *c; c++)
        if (strchr("rwa+x", *c) && m.find(*c) == std::string::npos)
            m += *c;
    if (m.empty())
        m = "r";
    return m + 'b';
}

BIONIC_FN(void *, fopen, const char *path, const char *mode) {
    std::string synthetic;
    if (SyntheticFileContents(path, &synthetic)) {
        FILE *t = tmpfile();
        if (t) {
            fwrite(synthetic.data(), 1, synthetic.size(), t);
            rewind(t);
        }
        return t;
    }
    std::string host = MapAndroidPath(path);
    FILE *f = fopen(host.c_str(), HostFileMode(mode).c_str());
    if (!f) {
        SetErrno(2);
        static std::mutex mutex;
        static std::unordered_set<std::string> logged;
        std::lock_guard lock(mutex);
        if (logged.insert(host).second)
            Log("[fopen] %s -> %s failed", path, host.c_str());
    }
    return f;
}

BIONIC_FN(void *, fdopen, int fd, const char *mode) {
    if (fd >= 512) {
        std::string data;
        char buf[4096];
        long long n;
        while ((n = bionic_read(fd, buf, sizeof(buf))) > 0)
            data.append(buf, (size_t)n);
        FILE *t = tmpfile();
        if (t) {
            fwrite(data.data(), 1, data.size(), t);
            rewind(t);
        }
        return t;
    }
    const std::string m = HostFileMode(mode);
    FILE *f = HostFdopen(fd, m.c_str());
    if (!f) {
        Log("[fdopen] fd %d mode %s failed", fd, m.c_str());
        SetErrno(9);
    }
    return f;
}

BIONIC_FN(int, fclose, void *f) { return fclose(HostFile(f)); }
BIONIC_FN(size_t, fread, void *buf, size_t sz, size_t n, void *f) { return fread(buf, sz, n, HostFile(f)); }
BIONIC_FN(size_t, fwrite, const void *buf, size_t sz, size_t n, void *f) {
    FILE *host = HostFile(f);
    size_t r = fwrite(buf, sz, n, host);
    if (host == stderr || host == stdout)
        fflush(host);
    return r;
}
BIONIC_FN(size_t, __fread_chk, void *buf, size_t, size_t sz, size_t n, void *f) { return fread(buf, sz, n, HostFile(f)); }
BIONIC_FN(size_t, __fwrite_chk, const void *buf, size_t, size_t sz, size_t n, void *f) {
    return fwrite(buf, sz, n, HostFile(f));
}
BIONIC_FN(int, fflush, void *f) { return fflush(f ? HostFile(f) : nullptr); }
BIONIC_FN(int, fseek, void *f, long long off, int whence) { return HostSeek(HostFile(f), off, whence); }
BIONIC_FN(int, fseeko, void *f, long long off, int whence) { return HostSeek(HostFile(f), off, whence); }
BIONIC_FN(long long, ftell, void *f) { return HostTell(HostFile(f)); }
BIONIC_FN(long long, ftello, void *f) { return HostTell(HostFile(f)); }
BIONIC_FN(void, rewind, void *f) { rewind(HostFile(f)); }
BIONIC_FN(int, feof, void *f) { return feof(HostFile(f)); }
BIONIC_FN(int, ferror, void *f) { return ferror(HostFile(f)); }
BIONIC_FN(void, clearerr, void *f) { clearerr(HostFile(f)); }
BIONIC_FN(int, fileno, void *f) {
    FILE *h = HostFile(f);
    return h == stdin ? 0 : h == stdout ? 1 : h == stderr ? 2 : h ? HostFileno(h) : -1;
}
BIONIC_FN(char *, fgets, char *buf, int n, void *f) { return fgets(buf, n, HostFile(f)); }
BIONIC_FN(int, fputs, const char *s, void *f) { return fputs(s, HostFile(f)); }
BIONIC_FN(int, fputc, int c, void *f) { return fputc(c, HostFile(f)); }
BIONIC_FN(int, putc, int c, void *f) { return fputc(c, HostFile(f)); }
BIONIC_FN(int, fgetc, void *f) { return fgetc(HostFile(f)); }
BIONIC_FN(int, getc, void *f) { return fgetc(HostFile(f)); }
BIONIC_FN(int, ungetc, int c, void *f) { return ungetc(c, HostFile(f)); }
BIONIC_FN(int, puts, const char *s) { int r = puts(s); fflush(stdout); return r; }
BIONIC_FN(int, putchar, int c) { return putchar(c); }
BIONIC_FN(int, setvbuf, void *f, char *buf, int mode, size_t size) { return 0; }
BIONIC_FN(void, perror, const char *s) { Log("[perror] %s: errno %d", s ? s : "", *ErrnoLocation()); }
BIONIC_FN(int, remove, const char *path) { return remove(MapAndroidPath(path).c_str()); }
