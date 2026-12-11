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
// File: MaterialTextureTest.cpp
// Started by: Hattozo
// Started on: 12/11/2026
// Description:
#include "../Core/Source/HttpServer/Emulator/MaterialTexture.h"
#include <NoobWarrior/Render/Image.h>
#include <gtest/gtest.h>

using namespace NoobWarrior::MaterialTexture;
using NoobWarrior::Render::Image;

namespace {
Bytes Pack() {
    const std::string xml = "<roblox><texturepack_version>2</texturepack_version>"
        "<color>1</color><normal>2</normal><roughness>3</roughness><metalness>4</metalness></roblox>";
    return {xml.begin(), xml.end()};
}

Bytes Channel(int64_t id) {
    Image image(8, 8);
    for (size_t i = 0; i < image.Pixels.size(); i += 4) {
        image.Pixels[i] = id * 40;
        image.Pixels[i + 1] = 150;
        image.Pixels[i + 3] = 255;
    }
    return image.EncodePng();
}
}

TEST(MaterialTexture, KeepsChannelsDistinctAndBuildsMipChain) {
    for (const auto *format : {"rbx-format/color_dxt", "ktx/dxt", "rbx-format/norm_dxt", "rbx-format/spec_dxt"}) {
        SCOPED_TRACE(format);
        auto body = Pack();
        ASSERT_TRUE(Resolve(format, body, Channel));
        ASSERT_EQ(body.size(), 64 + 4 * 4 + (4 + 1 + 1 + 1) * 16);
        EXPECT_EQ(body[56], 4);
        const auto decoded = Image::Decode(body);
        ASSERT_EQ(decoded.Width, 8);
        ASSERT_EQ(decoded.Height, 8);
        const auto *pixel = decoded.At(0, 0);
        if (std::string_view(format) == "rbx-format/norm_dxt") {
            EXPECT_NEAR(pixel[3], 80, 3);
            EXPECT_NEAR(pixel[1], 150, 4);
        } else if (std::string_view(format) == "rbx-format/spec_dxt") {
            EXPECT_NEAR(pixel[0], 160, 5);
            EXPECT_NEAR(pixel[1], 120, 4);
        } else {
            EXPECT_NEAR(pixel[0], 40, 5);
        }
    }
}

TEST(MaterialTexture, PreservesNativeResponsesAndRejectsMissingImages) {
    auto body = Pack();
    auto missing = [](int64_t) { return Bytes{}; };
    EXPECT_TRUE(Resolve("*/*", body, missing));
    EXPECT_EQ(body, Pack());
    EXPECT_FALSE(Resolve("rbx-format/norm_dxt", body, missing));
    auto image = Channel(1);
    body = image;
    EXPECT_TRUE(Resolve("rbx-format/color_dxt", body, missing));
    EXPECT_EQ(body, image);
}
