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
// File: MsvcString.h
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Read-only view of a std::string owned by Roblox.
#pragma once
#include <windows.h>

#include <cstddef>
#include <cstring>
#include <string_view>

namespace NoobHook::MsvcString {

inline constexpr size_t kSizeOffset = 16;
inline constexpr size_t kCapacityOffset = 16 + sizeof(size_t);
inline constexpr size_t kObjectSize = 16 + 2 * sizeof(size_t);
inline constexpr size_t kMaxSize = 256u * 1024u * 1024u;

inline bool Readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi {};
    auto at = reinterpret_cast<uintptr_t>(p);
    const uintptr_t end = at + n;
    if (!p || end < at)
        return false;
    while (at < end) {
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof(mbi)) ||
            mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            return false;
        at = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    }
    return true;
}

inline bool Writable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi {};
    auto at = reinterpret_cast<uintptr_t>(p);
    const uintptr_t end = at + n;
    if (!p || end < at)
        return false;
    while (at < end) {
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof(mbi)) ||
            mbi.State != MEM_COMMIT ||
            !(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE)))
            return false;
        at = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    }
    return true;
}

inline bool View(const void* str, std::string_view& out) {
    if (!Readable(str, kObjectSize))
        return false;
    const auto* bytes = static_cast<const unsigned char*>(str);
    size_t size = 0, capacity = 0;
    std::memcpy(&size, bytes + kSizeOffset, sizeof(size));
    std::memcpy(&capacity, bytes + kCapacityOffset, sizeof(capacity));
    if (size > capacity || size > kMaxSize)
        return false;
    const char* data = reinterpret_cast<const char*>(bytes);
    if (capacity >= 16)
        std::memcpy(&data, bytes, sizeof(data));
    if (size && !Readable(data, size))
        return false;
    out = std::string_view(data, size);
    return true;
}

} // namespace NoobHook::MsvcString
