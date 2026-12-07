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
// File: Runtime.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Shared declarations for the Android runtime: System V calling
//              convention helpers, the bionic symbol registry and logging.
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <string>

#if defined(__x86_64__)
#define SYSV __attribute__((sysv_abi))
#else
#define SYSV
#endif

namespace NoobWarrior::Android {

#if defined(__x86_64__)
constexpr const char *kAndroidAbi = "x86_64";
constexpr const char *kKernelMachine = "x86_64";
#elif defined(__aarch64__)
constexpr const char *kAndroidAbi = "arm64-v8a";
constexpr const char *kKernelMachine = "aarch64";
#endif
constexpr const char *kLibraryPath = "/data/app/com.roblox.client/lib/" 
#if defined(__x86_64__)
    "x86_64"
#else
    "arm64"
#endif
    "/libroblox.so";

void Log(const char *fmt, ...);
[[noreturn]] void Fatal(const char *fmt, ...);
void FlushLog();

void RegisterSymbol(const char *name, void *address);
void *FindRegisteredSymbol(const char *name);

struct SymbolRegistrar {
    SymbolRegistrar(const char *name, void *address) { RegisterSymbol(name, address); }
};

#if defined(__x86_64__)
using ElfLongDouble = __float128;
inline double LongDoubleToDouble(ElfLongDouble v) { return (double)v; }
inline ElfLongDouble DoubleToLongDouble(double v) { return (ElfLongDouble)v; }

struct ElfVaList {
    uint32_t gp_offset;
    uint32_t fp_offset;
    uint8_t *overflow_arg_area;
    uint8_t *reg_save_area;

    uint64_t NextGp();
    double NextFp();
    double NextLongDouble();
    static ElfVaList Empty() { return {48, 176, nullptr, nullptr}; }
};
#elif defined(__aarch64__)
typedef uint64_t ElfLongDouble __attribute__((vector_size(16)));
double LongDoubleToDouble(ElfLongDouble v);
ElfLongDouble DoubleToLongDouble(double v);

struct ElfVaList {
    uint8_t *stack;
    uint8_t *gr_top;
    uint8_t *vr_top;
    int32_t gr_offs;
    int32_t vr_offs;

    uint64_t NextGp();
    double NextFp();
    double NextLongDouble();
    static ElfVaList Empty() { return {nullptr, nullptr, nullptr, 0, 0}; }
};
#endif

std::string FormatVa(const char *fmt, ElfVaList *ap);

int *ErrnoLocation();
void SetErrno(int linuxErrno);

constexpr size_t kJumpStubSize = 32;
void WriteJumpStub(uint8_t *at, uint64_t firstArgument, const void *handler);
uint8_t *AllocateCodePages(size_t size);
void SealCodePages(uint8_t *pages, size_t size);

uintptr_t ImageBase();
uintptr_t ImageEnd();
std::string DescribeAddress(uintptr_t address);

}

#define BIONIC_CONCAT_(a, b) a##b
#define BIONIC_CONCAT(a, b) BIONIC_CONCAT_(a, b)

#define BIONIC_REGISTER(nameStr, address)                                                            \
    static ::NoobWarrior::Android::SymbolRegistrar BIONIC_CONCAT(sBionicReg_, __COUNTER__)(nameStr,  \
                                                                                    (void *)(address))

#define BIONIC_FN(ret, name, ...)                                                                    \
    extern "C" SYSV ret bionic_##name(__VA_ARGS__);                                                  \
    BIONIC_REGISTER(#name, &bionic_##name);                                                          \
    extern "C" SYSV ret bionic_##name(__VA_ARGS__)

#define BIONIC_DATA(name, object) BIONIC_REGISTER(#name, &(object))
#define BIONIC_ALIAS(name, target) BIONIC_REGISTER(#name, &(target))
