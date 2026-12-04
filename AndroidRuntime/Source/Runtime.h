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

#define SYSV __attribute__((sysv_abi))

namespace NoobWarrior::Android {

void Log(const char *fmt, ...);
[[noreturn]] void Fatal(const char *fmt, ...);
void FlushLog();

void RegisterSymbol(const char *name, void *address);
void *FindRegisteredSymbol(const char *name);

struct SymbolRegistrar {
    SymbolRegistrar(const char *name, void *address) { RegisterSymbol(name, address); }
};

struct SysvVaList {
    uint32_t gp_offset;
    uint32_t fp_offset;
    uint8_t *overflow_arg_area;
    uint8_t *reg_save_area;

    uint64_t NextGp();
    double NextFp();
};

std::string FormatSysv(const char *fmt, SysvVaList *ap);

int *ErrnoLocation();
void SetErrno(int linuxErrno);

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
