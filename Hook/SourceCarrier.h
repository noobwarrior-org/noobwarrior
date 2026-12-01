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
// File: SourceCarrier.h
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Appends script source to replicated bytecode for client-side compilation.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace NoobHook::SourceCarrier {

inline constexpr char kMagic[4] = { 'N', 'W', 'S', '1' };
inline constexpr size_t kFooterSize = sizeof(uint32_t) + sizeof(kMagic);
inline constexpr size_t kMaxSourceSize = 16u * 1024u * 1024u;

inline bool Append(std::string& bytecode, std::string_view source) {
    if (source.size() > kMaxSourceSize)
        return false;
    const uint32_t size = static_cast<uint32_t>(source.size());
    char tail[kFooterSize];
    std::memcpy(tail, &size, sizeof(size));
    std::memcpy(tail + sizeof(size), kMagic, sizeof(kMagic));
    bytecode.append(source.data(), source.size());
    bytecode.append(tail, sizeof(tail));
    return true;
}

inline bool Extract(const void* data, size_t size, std::string_view& source,
                    size_t* bytecodeSize = nullptr) {
    const auto* bytes = static_cast<const char*>(data);
    if (!bytes || size < kFooterSize ||
        std::memcmp(bytes + size - sizeof(kMagic), kMagic, sizeof(kMagic)) != 0)
        return false;

    uint32_t sourceSize = 0;
    std::memcpy(&sourceSize, bytes + size - kFooterSize, sizeof(sourceSize));
    if (sourceSize > kMaxSourceSize || sourceSize > size - kFooterSize)
        return false;

    const size_t sourceOffset = size - kFooterSize - sourceSize;
    source = std::string_view(bytes + sourceOffset, sourceSize);
    if (bytecodeSize)
        *bytecodeSize = sourceOffset;
    return true;
}

} // namespace NoobHook::SourceCarrier
