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
// File: ScriptBytecodeWire.h
// Started by: Hattozo
// Started on: 11/30/2026
// Description: RSB1 container and scheme-0 trailer shared with LocalRcc.
#pragma once

#define XXH_INLINE_ALL
#include <xxhash.h>
#include <zstd.h>

#include <blake3.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace NoobHook::ScriptBytecodeWire {

inline constexpr size_t kScheme0TrailerSize = 40;
inline constexpr size_t kMaxWireBytes = 16u * 1024u * 1024u;

inline uint32_t ReadU32(const char* p) {
    uint32_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

inline bool IsRawContainer(std::string_view wire) {
    static constexpr unsigned char kHeader[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
    return wire.size() >= 8 && std::memcmp(wire.data(), kHeader, sizeof(kHeader)) == 0;
}

inline bool Decode(std::string_view wire, std::string& raw) {
    if (wire.size() < 12)
        return false;

    if (IsRawContainer(wire)) {
        raw.assign(wire.data() + 8, wire.size() - 8);
        return true;
    }

    uint8_t key[4];
    for (int i = 0; i < 4; ++i)
        key[i] = static_cast<uint8_t>((static_cast<uint8_t>(wire[i]) ^ "RSB1"[i]) - i * 41);

    std::string plain(wire);
    for (size_t i = 0; i < plain.size(); ++i)
        plain[i] = static_cast<char>(plain[i] ^ static_cast<uint8_t>(key[i & 3] + i * 41));

    if (std::memcmp(plain.data(), "RSB1", 4) != 0)
        return false;

    const uint32_t rawSize = ReadU32(plain.data() + 4);
    if (rawSize == 0xFFFFFFFFu || rawSize == 0) {
        raw.assign(plain, 8);
        return true;
    }
    if (rawSize > kMaxWireBytes)
        return false;

    uint32_t expected;
    std::memcpy(&expected, key, sizeof(expected));
    if (XXH32(plain.data(), plain.size(), 42) != expected)
        return false;

    raw.resize(rawSize);
    const size_t got = ZSTD_decompress(raw.data(), raw.size(), plain.data() + 8, plain.size() - 8);
    return !ZSTD_isError(got) && got == rawSize;
}

inline void EncodeRaw(std::string_view raw, std::string& wire) {
    static constexpr unsigned char kHeader[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
    wire.assign(reinterpret_cast<const char*>(kHeader), sizeof(kHeader));
    wire.append(raw.data(), raw.size());
}

inline bool Encode(std::string_view raw, std::string& wire) {
    if (raw.size() > kMaxWireBytes)
        return false;

    std::string plain("RSB1", 4);
    const uint32_t rawSize = static_cast<uint32_t>(raw.size());
    plain.append(reinterpret_cast<const char*>(&rawSize), sizeof(rawSize));

    const size_t bound = ZSTD_compressBound(raw.size());
    plain.resize(8 + bound);
    const size_t written = ZSTD_compress(plain.data() + 8, bound, raw.data(), raw.size(),
                                         ZSTD_maxCLevel());
    if (ZSTD_isError(written))
        return false;
    plain.resize(8 + written);

    const uint32_t hash = XXH32(plain.data(), plain.size(), 42);
    uint8_t key[4];
    std::memcpy(key, &hash, sizeof(key));
    for (size_t i = 0; i < plain.size(); ++i)
        plain[i] = static_cast<char>(plain[i] ^ static_cast<uint8_t>(key[i & 3] + i * 41));

    wire = std::move(plain);
    return true;
}

inline uint8_t RotateLeft8(uint8_t value, unsigned count) {
    count &= 7;
    if (count == 0)
        return value;
    return static_cast<uint8_t>((value << count) | (value >> (8 - count)));
}

inline uint8_t SignatureByte(size_t index, uint8_t key, uint8_t digest) {
    const unsigned lane = static_cast<unsigned>(index & 3);
    const unsigned rotation = static_cast<unsigned>((key + index) & 3);
    if (lane == 0 || lane == 2) {
        const uint8_t mixed = static_cast<uint8_t>(digest ^ static_cast<uint8_t>(~key));
        return RotateLeft8(mixed, rotation + (lane == 0 ? 1 : 3));
    }
    const uint8_t mixed = static_cast<uint8_t>(key ^ static_cast<uint8_t>(~digest));
    return RotateLeft8(mixed, rotation + (lane == 1 ? 2 : 4));
}

inline bool AppendScheme0Trailer(std::string& bytecode) {
    static constexpr std::array<uint8_t, 4> kMarker = { 0x32, 0xc4, 0x6a, 0x94 };
    static constexpr std::array<uint8_t, 4> kKey = { 0x4E, 0x4F, 0x4F, 0x42 };

    std::array<uint8_t, BLAKE3_OUT_LEN> digest {};
    blake3_hasher hasher;
    blake3_hasher_init(&hasher);
    blake3_hasher_update(&hasher, bytecode.data(), bytecode.size());
    blake3_hasher_finalize(&hasher, digest.data(), digest.size());

    std::array<uint8_t, 32> signature {};
    for (size_t i = 0; i < signature.size(); ++i)
        signature[i] = SignatureByte(i, kKey[i & 3], digest[i]);

    std::array<uint8_t, kScheme0TrailerSize> trailer {};
    for (size_t i = 0; i < 4; ++i)
        trailer[i] = static_cast<uint8_t>(signature[i] ^ kMarker[i]);
    for (size_t i = 0; i < 4; ++i)
        trailer[4 + i] = static_cast<uint8_t>(signature[i] ^ kKey[i]);
    std::memcpy(trailer.data() + 8, signature.data(), 16);
    std::memcpy(trailer.data() + 24, signature.data() + 16, 16);

    bytecode.append(reinterpret_cast<const char*>(trailer.data()), trailer.size());
    return true;
}

}
