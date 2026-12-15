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
// File: BuiltinPlaces.h
// Started by: Hattozo
// Started on: 12/15/2026
// Description: Place files shipped inside noobWarrior, served when no mounted database has its own copy.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace NoobWarrior::BuiltinPlaces {
constexpr int64_t BaseplateTemplateId = 95206881;

const std::vector<unsigned char> &Baseplate();
const std::vector<unsigned char> *Find(int64_t id);
std::string GetName(int64_t id);
}
