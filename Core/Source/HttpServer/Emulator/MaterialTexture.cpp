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
// File: MaterialTexture.cpp
// Started by: Hattozo
// Started on: 12/11/2026
// Description:
#include "MaterialTexture.h"
#include "../../algorithm/gzip.h"
#include <NoobWarrior/Render/Image.h>
#include <pugixml.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <cmath>

#define STB_DXT_IMPLEMENTATION
#include <stb_dxt.h>

namespace NoobWarrior::MaterialTexture {
using Render::Image;

namespace {
// 0.574 expects KTX 1 with a complete mip chain. The normal shader reads
// X from alpha and Y from green (DXT5nm). Swizzle after filtering each mip.
Bytes Encode(Image image, bool normal) {
    Bytes result{0xab, 'K', 'T', 'X', ' ', '1', '1', 0xbb, 13, 10, 26, 10};
    auto word = [&](uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8)
            result.push_back(static_cast<unsigned char>(value >> shift));
    };
    word(0x04030201);
    word(0); word(1); word(0); // compressed type, type size, format
    word(0x83f3); word(0x1908); // DXT5, RGBA
    word(image.Width); word(image.Height); word(0);
    word(0); word(1); // no array, one face
    word(std::bit_width(static_cast<unsigned>(std::max(image.Width, image.Height))));
    word(0); // no metadata
    for (;;) {
        const int w = image.Width, h = image.Height;
        word(((w + 3) / 4) * ((h + 3) / 4) * 16);
        for (int y = 0; y < h; y += 4) {
            for (int x = 0; x < w; x += 4) {
                unsigned char block[64];
                for (int i = 0; i < 16; ++i) {
                    auto *pixel = block + i * 4;
                    std::memcpy(pixel, image.At(std::min(w - 1, x + i % 4), std::min(h - 1, y + i / 4)), 4);
                    if (normal) {
                        pixel[3] = pixel[0];
                        pixel[0] = pixel[2] = 255;
                    }
                }
                result.resize(result.size() + 16);
                stb_compress_dxt_block(result.data() + result.size() - 16, block, 1, STB_DXT_NORMAL);
            }
        }
        if (w == 1 && h == 1)
            return result;
        image = w > 1 && h > 1 ? image.Downsample(2) : image.Resized(std::max(1, w / 2), std::max(1, h / 2));
    }
}
}

bool Resolve(std::string_view accept, Bytes &body, const FetchImage &fetch) {
    const bool normal = accept == "rbx-format/norm_dxt";
    const bool spec = accept == "rbx-format/spec_dxt";
    if (!normal && !spec && accept != "rbx-format/color_dxt" && accept != "ktx/dxt")
        return true;
    GunzipIfNeeded(body);
    if (body.size() > 16384 || std::string_view(reinterpret_cast<const char *>(body.data()), body.size())
                                    .find("<texturepack_version>") == std::string_view::npos)
        return true;

    pugi::xml_document xml;
    if (!xml.load_buffer(body.data(), body.size()))
        return false;
    const auto pack = xml.child("roblox");
    if (!pack.child("texturepack_version"))
        return false;
    auto read = [&](const char *field) -> Image {
        std::string_view value = pack.child_value(field);
        int64_t id = 0;
        auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), id);
        if (error != std::errc{} || end != value.data() + value.size() || id <= 0)
            return {};
        Bytes bytes = fetch(id);
        GunzipIfNeeded(bytes);
        return Image::Decode(bytes);
    };

    Image image = read(normal ? "normal" : spec ? "roughness" : "color");
    if (image.Empty())
        return false;
    if (spec) {
        Image metal;
        if (pack.child("metalness")) {
            metal = read("metalness");
            if (metal.Empty())
                return false;
            if (metal.Width != image.Width || metal.Height != image.Height)
                metal = metal.Resized(image.Width, image.Height);
        }
        for (size_t i = 0; i < image.Pixels.size(); i += 4) {
            image.Pixels[i + 1] = image.Pixels[i];
            image.Pixels[i] = metal.Empty() ? 0 : metal.Pixels[i];
            image.Pixels[i + 2] = 0;
            image.Pixels[i + 3] = 255;
        }
    }
    body = Encode(std::move(image), normal);
    return true;
}
}
