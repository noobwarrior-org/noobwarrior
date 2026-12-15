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
// File: BuiltinPlaces.cpp
// Started by: Hattozo
// Started on: 12/15/2026
// Description: Place files shipped inside noobWarrior, served when no mounted database has its own copy.
#include <NoobWarrior/HttpServer/Emulator/BuiltinPlaces.h>

#include <cstring>

#include "BuiltinPlaces/Baseplate.rbxlx.inc.cpp"

namespace NoobWarrior::BuiltinPlaces {

const std::vector<unsigned char> &Baseplate() {
    static const std::vector<unsigned char> data(Baseplate_rbxlx, Baseplate_rbxlx + std::strlen(Baseplate_rbxlx));
    return data;
}

const std::vector<unsigned char> *Find(int64_t id) {
    if (id == BaseplateTemplateId)
        return &Baseplate();
    return nullptr;
}

std::string GetName(int64_t id) {
    if (id == BaseplateTemplateId)
        return "Baseplate";
    return {};
}

}
