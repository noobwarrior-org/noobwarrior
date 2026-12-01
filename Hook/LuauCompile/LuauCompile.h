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
// File: LuauCompile.h
// Started by: Hattozo
// Started on: 11/30/2026
// Description: C ABI shared by the hook and its per-era Luau compiler sidecars.
#pragma once
#include <cstddef>

#define NOOB_LUAU_COMPILE_OK 0
#define NOOB_LUAU_COMPILE_SYNTAX_ERROR 1
#define NOOB_LUAU_COMPILE_INTERNAL_ERROR 2

typedef int (*NoobLuauCompileFn)(const char* source, size_t sourceSize,
                                 char** bytecode, size_t* bytecodeSize);
typedef void (*NoobLuauFreeFn)(char* bytecode);
typedef const char* (*NoobLuauProfileFn)();
