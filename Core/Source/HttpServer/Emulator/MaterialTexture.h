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
// File: MaterialTexture.h
// Started by: Hattozo
// Started on: 12/11/2026
// Description:
#pragma once

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace NoobWarrior::MaterialTexture {
using Bytes = std::vector<unsigned char>;
using FetchImage = std::function<Bytes(int64_t)>;

// Leave native textures untouched. A recognized but unusable pack is a miss.
bool Resolve(std::string_view accept, Bytes &body, const FetchImage &fetch);
}
