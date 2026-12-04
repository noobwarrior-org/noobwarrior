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
// File: Etc1.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: Rewrites ETC1 KTX textures as BC1. The APK's default sky ships
//              as ETC1, which desktop Vulkan drivers do not sample, so the
//              engine's Vulkan renderer draws it with black holes. BC1 is a
//              same-size 4x4 block format every desktop GPU supports.
#include "Etc1.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace NoobWarrior::Android {

namespace {

struct Rgb {
    int r, g, b;
};

constexpr uint32_t kEtc1Rgb8 = 0x8d64;
constexpr uint32_t kBc1Rgb = 0x83f0;
constexpr uint8_t kKtxIdentifier[12] = {0xab, 0x4b, 0x54, 0x58, 0x20, 0x31, 0x31, 0xbb, 0x0d, 0x0a, 0x1a, 0x0a};
constexpr int kModifiers[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};

uint32_t Read32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

void Write32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (i * 8));
}

int Clamp(int v) { return std::clamp(v, 0, 255); }

// Pixels come out row-major (index y * 4 + x).
void DecodeEtc1(const uint8_t *block, std::array<Rgb, 16> &out) {
    Rgb base[2];
    if (block[3] & 2) {
        for (int c = 0; c < 3; c++) {
            const int b5 = block[c] >> 3;
            int d = block[c] & 7;
            if (d >= 4)
                d -= 8;
            const int values[2] = {b5, b5 + d};
            for (int s = 0; s < 2; s++) {
                const int v = (values[s] << 3) | (values[s] >> 2);
                (&base[s].r)[c] = v;
            }
        }
    } else {
        for (int c = 0; c < 3; c++) {
            (&base[0].r)[c] = (block[c] >> 4) * 17;
            (&base[1].r)[c] = (block[c] & 15) * 17;
        }
    }
    const int table[2] = {block[3] >> 5, (block[3] >> 2) & 7};
    const bool flip = block[3] & 1;
    const uint32_t msb = (block[4] << 8) | block[5];
    const uint32_t lsb = (block[6] << 8) | block[7];
    for (int x = 0; x < 4; x++)
        for (int y = 0; y < 4; y++) {
            const int bit = x * 4 + y;
            const int sub = flip ? (y >= 2) : (x >= 2);
            const int magnitude = kModifiers[table[sub]][(lsb >> bit) & 1];
            const int delta = ((msb >> bit) & 1) ? -magnitude : magnitude;
            out[y * 4 + x] = {Clamp(base[sub].r + delta), Clamp(base[sub].g + delta), Clamp(base[sub].b + delta)};
        }
}

uint16_t To565(const Rgb &c) { return (uint16_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3)); }

Rgb From565(uint16_t v) {
    const int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
}

void EncodeBc1(const std::array<Rgb, 16> &pixels, uint8_t *out) {
    Rgb lo = pixels[0], hi = pixels[0];
    for (const Rgb &p : pixels) {
        lo = {std::min(lo.r, p.r), std::min(lo.g, p.g), std::min(lo.b, p.b)};
        hi = {std::max(hi.r, p.r), std::max(hi.g, p.g), std::max(hi.b, p.b)};
    }
    uint16_t e0 = To565(hi), e1 = To565(lo);
    if (e0 < e1)
        std::swap(e0, e1);
    if (e0 == e1) {
        if (e0 < 0xffff)
            e0++;
        else
            e1--;
    }
    const Rgb c0 = From565(e0), c1 = From565(e1);
    const Rgb palette[4] = {c0, c1, {(2 * c0.r + c1.r) / 3, (2 * c0.g + c1.g) / 3, (2 * c0.b + c1.b) / 3},
                            {(c0.r + 2 * c1.r) / 3, (c0.g + 2 * c1.g) / 3, (c0.b + 2 * c1.b) / 3}};
    uint32_t indices = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0, bestDistance = 1 << 30;
        for (int k = 0; k < 4; k++) {
            const int dr = pixels[i].r - palette[k].r, dg = pixels[i].g - palette[k].g, db = pixels[i].b - palette[k].b;
            const int distance = dr * dr + dg * dg + db * db;
            if (distance < bestDistance) {
                bestDistance = distance;
                best = k;
            }
        }
        indices |= (uint32_t)best << (i * 2);
    }
    out[0] = (uint8_t)e0;
    out[1] = (uint8_t)(e0 >> 8);
    out[2] = (uint8_t)e1;
    out[3] = (uint8_t)(e1 >> 8);
    Write32(out + 4, indices);
}

}

bool TranscodeEtc1KtxToBc1(std::vector<uint8_t> &file) {
    constexpr size_t kHeader = 64;
    uint8_t *d = file.data();
    if (file.size() < kHeader || memcmp(d, kKtxIdentifier, 12) != 0 || Read32(d + 12) != 0x04030201 ||
        Read32(d + 28) != kEtc1Rgb8 || Read32(d + 52) != 1)
        return false;
    uint32_t width = Read32(d + 36), height = Read32(d + 40);
    const uint32_t levels = std::max<uint32_t>(1, Read32(d + 56));
    size_t offset = kHeader + Read32(d + 60);
    for (uint32_t level = 0; level < levels; level++) {
        if (offset + 4 > file.size())
            return false;
        const uint32_t size = Read32(d + offset);
        offset += 4;
        const size_t blocks = (size_t)((width + 3) / 4) * ((height + 3) / 4);
        if (size != blocks * 8 || offset + size > file.size())
            return false;
        std::array<Rgb, 16> pixels;
        for (size_t b = 0; b < blocks; b++) {
            DecodeEtc1(d + offset + b * 8, pixels);
            EncodeBc1(pixels, d + offset + b * 8);
        }
        offset += (size + 3) & ~3u;
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
    }
    Write32(d + 28, kBc1Rgb);
    return true;
}

}
