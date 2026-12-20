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
// File: Image.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Image decoding (stb_image), PNG encoding (zlib) and resampling.
#include <NoobWarrior/Render/Image.h>

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_PSD
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include <stb_image.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

using namespace NoobWarrior::Render;

bool Image::HasTranslucency() const {
    for (size_t i = 3; i < Pixels.size(); i += 4)
        if (Pixels[i] < 250)
            return true;
    return false;
}

namespace {
uint32_t ReadU32(const std::vector<unsigned char> &data, size_t at) {
    return static_cast<uint32_t>(data[at]) | (static_cast<uint32_t>(data[at + 1]) << 8) |
           (static_cast<uint32_t>(data[at + 2]) << 16) | (static_cast<uint32_t>(data[at + 3]) << 24);
}

// S3TC blocks: variant 1 is DXT1 (punchThrough lets its 3-color blocks be transparent), 3 is DXT3,
// 5 is DXT5. Returns an empty image when the data is too short.
Image DecodeS3tc(const unsigned char *data, size_t size, int w, int h, int variant, bool punchThrough) {
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192)
        return {};
    const size_t blockSize = variant == 1 ? 8 : 16;
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    if (size < static_cast<size_t>(bw) * bh * blockSize)
        return {};

    Image img(w, h);
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            const unsigned char *b = data + (static_cast<size_t>(by) * bw + bx) * blockSize;
            uint8_t alpha[16];
            std::fill(alpha, alpha + 16, 255);
            if (variant == 3) {
                for (int i = 0; i < 16; ++i)
                    alpha[i] = static_cast<uint8_t>(((b[i / 2] >> ((i % 2) * 4)) & 0xF) * 17);
            } else if (variant == 5) {
                uint8_t a[8] = {b[0], b[1]};
                for (int i = 2; i < 8; ++i)
                    a[i] = a[0] > a[1] ? static_cast<uint8_t>(((8 - i) * a[0] + (i - 1) * a[1]) / 7)
                                       : (i < 6 ? static_cast<uint8_t>(((6 - i) * a[0] + (i - 1) * a[1]) / 5) : (i == 6 ? 0 : 255));
                uint64_t bits = 0;
                for (int i = 0; i < 6; ++i)
                    bits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
                for (int i = 0; i < 16; ++i)
                    alpha[i] = a[(bits >> (3 * i)) & 7];
            }
            const unsigned char *c = variant == 1 ? b : b + 8;
            const uint16_t c0 = static_cast<uint16_t>(c[0] | (c[1] << 8)), c1 = static_cast<uint16_t>(c[2] | (c[3] << 8));
            uint8_t pal[4][4];
            for (int k = 0; k < 2; ++k) {
                const uint16_t v = k ? c1 : c0;
                pal[k][0] = static_cast<uint8_t>(((v >> 11) & 31) * 255 / 31);
                pal[k][1] = static_cast<uint8_t>(((v >> 5) & 63) * 255 / 63);
                pal[k][2] = static_cast<uint8_t>((v & 31) * 255 / 31);
                pal[k][3] = 255;
            }
            const bool fourColor = variant != 1 || c0 > c1;
            for (int ch = 0; ch < 3; ++ch) {
                pal[2][ch] = static_cast<uint8_t>(fourColor ? (2 * pal[0][ch] + pal[1][ch]) / 3 : (pal[0][ch] + pal[1][ch]) / 2);
                pal[3][ch] = static_cast<uint8_t>(fourColor ? (pal[0][ch] + 2 * pal[1][ch]) / 3 : 0);
            }
            pal[2][3] = 255;
            pal[3][3] = (fourColor || !punchThrough) ? 255 : 0;
            const uint32_t idx = static_cast<uint32_t>(c[4] | (c[5] << 8) | (c[6] << 16)) | (static_cast<uint32_t>(c[7]) << 24);
            for (int i = 0; i < 16; ++i) {
                const int x = bx * 4 + i % 4, y = by * 4 + i / 4;
                if (x >= w || y >= h)
                    continue;
                uint8_t *px = img.At(x, y);
                const uint8_t *src = pal[(idx >> (2 * i)) & 3];
                px[0] = src[0]; px[1] = src[1]; px[2] = src[2];
                px[3] = variant == 1 ? src[3] : alpha[i];
            }
        }
    return img;
}

// The top mip of a DXT1/DXT3/DXT5 .dds, which is how engines ship textures like studs.dds.
Image DecodeDds(const std::vector<unsigned char> &data) {
    if (data.size() < 128)
        return {};
    const int h = static_cast<int>(ReadU32(data, 12)), w = static_cast<int>(ReadU32(data, 16));
    const uint32_t fourcc = ReadU32(data, 84);
    int variant = 0;
    if (fourcc == 0x31545844) variant = 1;      // DXT1
    else if (fourcc == 0x33545844) variant = 3; // DXT3
    else if (fourcc == 0x35545844) variant = 5; // DXT5
    if (variant == 0)
        return {};
    return DecodeS3tc(data.data() + 128, data.size() - 128, w, h, variant, true);
}

// The top mip of a KTX 1.1 file. Roblox's asset delivery hands textures out in this container
// (DXT-compressed for desktop clients), so grabbed image assets are often stored this way.
Image DecodeKtx(const std::vector<unsigned char> &data) {
    if (data.size() < 68 || ReadU32(data, 12) != 0x04030201) // only little-endian files
        return {};
    const uint32_t glType = ReadU32(data, 16), glFormat = ReadU32(data, 24), internalFormat = ReadU32(data, 28);
    const int w = static_cast<int>(ReadU32(data, 36)), h = static_cast<int>(std::max<uint32_t>(ReadU32(data, 40), 1));
    const size_t keyValueBytes = ReadU32(data, 60);
    const size_t imageAt = 64 + keyValueBytes + 4;
    if (keyValueBytes > data.size() || data.size() < imageAt)
        return {};
    const size_t imageSize = std::min<size_t>(ReadU32(data, imageAt - 4), data.size() - imageAt);
    const unsigned char *image = data.data() + imageAt;

    switch (internalFormat) {
    case 0x83F0:
    case 0x8C4C: return DecodeS3tc(image, imageSize, w, h, 1, false); // COMPRESSED_RGB/SRGB_S3TC_DXT1
    case 0x83F1:
    case 0x8C4D: return DecodeS3tc(image, imageSize, w, h, 1, true);  // COMPRESSED_RGBA/SRGB_ALPHA_S3TC_DXT1
    case 0x83F2:
    case 0x8C4E: return DecodeS3tc(image, imageSize, w, h, 3, false); // COMPRESSED_RGBA/SRGB_ALPHA_S3TC_DXT3
    case 0x83F3:
    case 0x8C4F: return DecodeS3tc(image, imageSize, w, h, 5, false); // COMPRESSED_RGBA/SRGB_ALPHA_S3TC_DXT5
    default: break;
    }
    // Uncompressed 8-bit RGB or RGBA; rows are padded to 4 bytes.
    const int channels = glFormat == 0x1908 ? 4 : glFormat == 0x1907 ? 3 : 0;
    if (glType != 0x1401 || channels == 0 || w <= 0 || w > 8192 || h > 8192)
        return {};
    const size_t stride = (static_cast<size_t>(w) * channels + 3) & ~static_cast<size_t>(3);
    if (imageSize < stride * h)
        return {};
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const unsigned char *src = image + y * stride + x * channels;
            uint8_t *px = img.At(x, y);
            px[0] = src[0]; px[1] = src[1]; px[2] = src[2];
            px[3] = channels == 4 ? src[3] : 255;
        }
    return img;
}
}

Image Image::Decode(const std::vector<unsigned char> &data) {
    if (data.empty() || data.size() > static_cast<size_t>(INT32_MAX))
        return {};
    if (data.size() >= 4 && std::memcmp(data.data(), "DDS ", 4) == 0)
        return DecodeDds(data);
    static const unsigned char kKtx[12] = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    if (data.size() >= 12 && std::memcmp(data.data(), kKtx, 12) == 0)
        return DecodeKtx(data);
    int w = 0, h = 0, channels = 0;
    stbi_uc *pixels = stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &channels, 4);
    if (pixels == nullptr)
        return {};
    // A texture this large would only be a decompression bomb; nothing legitimate is over 8k.
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        stbi_image_free(pixels);
        return {};
    }
    Image img(w, h);
    std::memcpy(img.Pixels.data(), pixels, img.Pixels.size());
    stbi_image_free(pixels);
    return img;
}

static void PngChunk(std::vector<unsigned char> &png, const char *type, const unsigned char *data, size_t len) {
    auto be32 = [&](uint32_t v) {
        for (int shift = 24; shift >= 0; shift -= 8)
            png.push_back(static_cast<unsigned char>(v >> shift));
    };
    be32(static_cast<uint32_t>(len));
    const size_t typeAt = png.size();
    png.insert(png.end(), type, type + 4);
    if (len > 0)
        png.insert(png.end(), data, data + len);
    be32(static_cast<uint32_t>(crc32(0, png.data() + typeAt, static_cast<uInt>(png.size() - typeAt))));
}

std::vector<unsigned char> Image::EncodePng() const {
    if (Empty())
        return {};
    const size_t stride = static_cast<size_t>(Width) * 4;
    std::vector<unsigned char> raw((stride + 1) * Height);
    unsigned char *dst = raw.data();
    for (int y = 0; y < Height; ++y) {
        // Sub filter: cheap and compresses render output (large flat areas) much better than none.
        *dst++ = 1;
        const uint8_t *row = &Pixels[stride * y];
        for (size_t i = 0; i < 4 && i < stride; ++i)
            *dst++ = row[i];
        for (size_t i = 4; i < stride; ++i)
            *dst++ = static_cast<unsigned char>(row[i] - row[i - 4]);
    }
    uLongf packedSize = compressBound(static_cast<uLong>(raw.size()));
    std::vector<unsigned char> packed(packedSize);
    if (compress2(packed.data(), &packedSize, raw.data(), static_cast<uLong>(raw.size()), 3) != Z_OK)
        return {};
    packed.resize(packedSize);

    std::vector<unsigned char> out;
    out.reserve(packedSize + 64);
    out.insert(out.end(), {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'});
    const unsigned char ihdr[13] = {
        static_cast<unsigned char>(Width >> 24), static_cast<unsigned char>(Width >> 16),
        static_cast<unsigned char>(Width >> 8), static_cast<unsigned char>(Width),
        static_cast<unsigned char>(Height >> 24), static_cast<unsigned char>(Height >> 16),
        static_cast<unsigned char>(Height >> 8), static_cast<unsigned char>(Height),
        8, 6, 0, 0, 0};
    PngChunk(out, "IHDR", ihdr, sizeof(ihdr));
    PngChunk(out, "IDAT", packed.data(), packed.size());
    PngChunk(out, "IEND", nullptr, 0);
    return out;
}

Image Image::Downsample(int factor) const {
    if (factor <= 1 || Empty())
        return *this;
    const int w = Width / factor, h = Height / factor;
    Image out(w, h);
    if (factor == 2) {
        const size_t srcStride = static_cast<size_t>(Width) * 4;
        for (int y = 0; y < h; ++y) {
            const uint8_t *row0 = &Pixels[static_cast<size_t>(y * 2) * srcStride];
            const uint8_t *row1 = row0 + srcStride;
            uint8_t *dst = out.At(0, y);
            for (int x = 0; x < w; ++x) {
                const uint8_t *p00 = row0 + x * 8;
                const uint8_t *p10 = p00 + 4;
                const uint8_t *p01 = row1 + x * 8;
                const uint8_t *p11 = p01 + 4;
                const uint32_t a0 = p00[3], a1 = p10[3], a2 = p01[3], a3 = p11[3];
                uint8_t *o = dst + x * 4;
                if ((a0 & a1 & a2 & a3) == 255) {
                    o[0] = static_cast<uint8_t>((p00[0] + p10[0] + p01[0] + p11[0]) >> 2);
                    o[1] = static_cast<uint8_t>((p00[1] + p10[1] + p01[1] + p11[1]) >> 2);
                    o[2] = static_cast<uint8_t>((p00[2] + p10[2] + p01[2] + p11[2]) >> 2);
                    o[3] = 255;
                } else {
                    const uint32_t a = a0 + a1 + a2 + a3;
                    if (a > 0) {
                        o[0] = static_cast<uint8_t>((p00[0] * a0 + p10[0] * a1 + p01[0] * a2 + p11[0] * a3) / a);
                        o[1] = static_cast<uint8_t>((p00[1] * a0 + p10[1] * a1 + p01[1] * a2 + p11[1] * a3) / a);
                        o[2] = static_cast<uint8_t>((p00[2] * a0 + p10[2] * a1 + p01[2] * a2 + p11[2] * a3) / a);
                    }
                    o[3] = static_cast<uint8_t>(a >> 2);
                }
            }
        }
        return out;
    }
    const int n = factor * factor;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            // Alpha-weighted so a transparent background doesn't darken the silhouette's edge.
            uint32_t r = 0, g = 0, b = 0, a = 0;
            for (int sy = 0; sy < factor; ++sy)
                for (int sx = 0; sx < factor; ++sx) {
                    const uint8_t *p = At(x * factor + sx, y * factor + sy);
                    r += p[0] * p[3]; g += p[1] * p[3]; b += p[2] * p[3]; a += p[3];
                }
            uint8_t *o = out.At(x, y);
            if (a > 0) {
                o[0] = static_cast<uint8_t>(r / a);
                o[1] = static_cast<uint8_t>(g / a);
                o[2] = static_cast<uint8_t>(b / a);
            }
            o[3] = static_cast<uint8_t>(a / n);
        }
    }
    return out;
}

Image Image::Resized(int w, int h) const {
    if (Empty() || w <= 0 || h <= 0)
        return {};
    if (w == Width && h == Height)
        return *this;
    Image out(w, h);
    std::vector<int> x0s(w), x1s(w);
    std::vector<float> txs(w);
    const float sx = static_cast<float>(Width) / w;
    const float sy = static_cast<float>(Height) / h;
    for (int x = 0; x < w; ++x) {
        const float fx = std::clamp((x + 0.5f) * sx - 0.5f, 0.0f, static_cast<float>(Width - 1));
        x0s[x] = static_cast<int>(fx);
        x1s[x] = std::min(x0s[x] + 1, Width - 1);
        txs[x] = fx - x0s[x];
    }
    for (int y = 0; y < h; ++y) {
        const float fy = std::clamp((y + 0.5f) * sy - 0.5f, 0.0f, static_cast<float>(Height - 1));
        const int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, Height - 1);
        const float ty = fy - y0;
        const uint8_t *r0 = At(0, y0), *r1 = At(0, y1);
        uint8_t *dst = out.At(0, y);
        for (int x = 0; x < w; ++x) {
            const uint8_t *p00 = r0 + x0s[x] * 4, *p10 = r0 + x1s[x] * 4;
            const uint8_t *p01 = r1 + x0s[x] * 4, *p11 = r1 + x1s[x] * 4;
            const float tx = txs[x];
            uint8_t *o = dst + x * 4;
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p10[c] - p00[c]) * tx;
                const float bot = p01[c] + (p11[c] - p01[c]) * tx;
                o[c] = static_cast<uint8_t>(top + (bot - top) * ty + 0.5f);
            }
        }
    }
    return out;
}

void Image::Composite(const Image &srcIn) {
    if (Empty() || srcIn.Empty())
        return;
    Image resized;
    const Image *srcPtr = &srcIn;
    if (srcIn.Width != Width || srcIn.Height != Height) {
        resized = srcIn.Resized(Width, Height);
        srcPtr = &resized;
    }
    const uint8_t *sp = srcPtr->Pixels.data();
    uint8_t *dp = Pixels.data();
    constexpr float kInv255 = 1.0f / 255.0f;
    for (size_t i = 0, n = Pixels.size(); i < n; i += 4) {
        const uint8_t sa8 = sp[i + 3];
        if (sa8 == 0)
            continue;
        if (sa8 == 255) {
            std::memcpy(dp + i, sp + i, 4);
            continue;
        }
        const float sa = sa8 * kInv255;
        const float da = dp[i + 3] * kInv255;
        const float invSa = 1.0f - sa;
        const float oa = sa + da * invSa;
        if (oa > 0.0f) {
            const float invOa = 1.0f / oa;
            const float wDst = da * invSa;
            for (int c = 0; c < 3; ++c)
                dp[i + c] = static_cast<uint8_t>((sp[i + c] * sa + dp[i + c] * wDst) * invOa + 0.5f);
        } else {
            dp[i] = dp[i + 1] = dp[i + 2] = 0;
        }
        dp[i + 3] = static_cast<uint8_t>(oa * 255.0f + 0.5f);
    }
}
