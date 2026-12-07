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
// File: Image.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: RGBA8 images for the renderer: decoding textures, encoding PNGs and resampling.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace NoobWarrior::Render {
struct Image {
    int Width {};
    int Height {};
    std::vector<uint8_t> Pixels; // RGBA8, rows top to bottom, straight (not premultiplied) alpha

    Image() = default;
    Image(int w, int h) : Width(w), Height(h), Pixels(static_cast<size_t>(w) * h * 4, 0) {}

    bool Empty() const { return Width <= 0 || Height <= 0 || Pixels.empty(); }
    uint8_t *At(int x, int y) { return &Pixels[(static_cast<size_t>(y) * Width + x) * 4]; }
    const uint8_t *At(int x, int y) const { return &Pixels[(static_cast<size_t>(y) * Width + x) * 4]; }

    // True when any texel is less than fully opaque, which decides whether a texture needs blending.
    bool HasTranslucency() const;

    // PNG, JPEG, BMP, TGA and GIF (first frame). Returns an empty image when undecodable.
    static Image Decode(const std::vector<unsigned char> &data);
    std::vector<unsigned char> EncodePng() const;

    // Box-filters an image rendered at factor x the target size down to the target size.
    Image Downsample(int factor) const;
    // Bilinear resize, for fitting a template onto another of a different size.
    Image Resized(int w, int h) const;
    // Straight-alpha "over" of src onto this image, src stretched to this image's size.
    void Composite(const Image &src);
};

using ImagePtr = std::shared_ptr<const Image>;
}
