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
// File: Gles.h
// Started by: Hattozo
// Started on: 12/2/2026
// Description: GLES/EGL on ANGLE and the Win32 window behind ANativeWindow.
#pragma once

#include <cstddef>
#include <cstdint>

namespace NoobWarrior::Android {

struct GlesThunk {
    const char *name;
    void *function;
};

extern const GlesThunk kGlesThunks[];
extern const size_t kGlesThunkCount;

void RegisterGlesThunks();
void *ResolveGles(const char *library, const char *name);


}
