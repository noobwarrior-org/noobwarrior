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
// File: ScriptSourceEmbed.h
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Carries replicated script source inside the Luau bytecode string table.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace NoobHook::ScriptSourceEmbed {

inline constexpr char kMarker[] = "\x1eNW719SRC";
inline constexpr size_t kMarkerSize = sizeof(kMarker) - 1;

inline bool ReadVarInt(std::string_view data, size_t& offset, uint32_t& value) {
    value = 0;
    unsigned shift = 0;
    while (offset < data.size() && shift < 35) {
        const uint8_t byte = static_cast<uint8_t>(data[offset++]);
        value |= static_cast<uint32_t>(byte & 0x7F) << shift;
        if (!(byte & 0x80))
            return true;
        shift += 7;
    }
    return false;
}

inline void WriteVarInt(uint32_t value, std::string& out) {
    while (value >= 0x80) {
        out.push_back(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<char>(value));
}

inline bool Embed(std::string& bytecode, std::string_view source) {
    if (bytecode.size() < 4 || source.size() > 0x00FFFFFFu)
        return false;

    size_t offset = 2;
    uint32_t stringCount = 0;
    if (!ReadVarInt(bytecode, offset, stringCount))
        return false;

    const size_t tableStart = offset;
    size_t cursor = offset;
    for (uint32_t i = 0; i < stringCount; ++i) {
        uint32_t length = 0;
        if (!ReadVarInt(bytecode, cursor, length) || cursor + length > bytecode.size())
            return false;
        cursor += length;
    }

    std::string out;
    out.reserve(bytecode.size() + source.size() + 16);
    out.append(bytecode, 0, 2);    WriteVarInt(stringCount + 1, out);
    out.append(bytecode, tableStart, cursor - tableStart);
    WriteVarInt(static_cast<uint32_t>(kMarkerSize + source.size()), out);
    out.append(kMarker, kMarkerSize);
    out.append(source.data(), source.size());
    out.append(bytecode, cursor, bytecode.size() - cursor);

    bytecode = std::move(out);
    return true;
}

inline bool Extract(std::string_view bytecode, std::string_view& source) {    if (bytecode.size() < 4)
        return false;

    size_t offset = 2;
    uint32_t stringCount = 0;
    if (!ReadVarInt(bytecode, offset, stringCount))
        return false;

    for (uint32_t i = 0; i < stringCount; ++i) {
        uint32_t length = 0;
        if (!ReadVarInt(bytecode, offset, length) || offset + length > bytecode.size())
            return false;
        const std::string_view value = bytecode.substr(offset, length);
        offset += length;
        if (value.size() >= kMarkerSize && std::memcmp(value.data(), kMarker, kMarkerSize) == 0) {
            source = value.substr(kMarkerSize);
            return true;
        }
    }
    return false;
}

inline bool Contains(std::string_view bytecode, std::string_view needle) {
    if (bytecode.size() < 4 || needle.empty())
        return false;
    size_t offset = 2;
    uint32_t stringCount = 0;
    if (!ReadVarInt(bytecode, offset, stringCount))
        return false;
    for (uint32_t i = 0; i < stringCount; ++i) {
        uint32_t length = 0;
        if (!ReadVarInt(bytecode, offset, length) || offset + length > bytecode.size())
            return false;
        if (static_cast<size_t>(length) == needle.size() &&
            std::memcmp(bytecode.data() + offset, needle.data(), length) == 0)
            return true;
        offset += length;
    }
    return false;
}

}
