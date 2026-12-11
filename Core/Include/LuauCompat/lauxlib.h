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
// File: lauxlib.h
// Started by: Hattozo
// Started on: 12/10/2026
// Description: Redirects sol2's <lauxlib.h> probe to Luau.
//
// sol2 includes <lauxlib.h> whenever the compiler can find one. Luau keeps its
// auxiliary API in lualib.h and does not ship lauxlib.h, so on machines with a
// Lua dev package the probe found the system header and pulled in system Lua
// alongside the Luau VM. This directory sits ahead of the system include paths,
// so the probe lands on Luau's lualib.h.
#pragma once

#include <lualib.h>
