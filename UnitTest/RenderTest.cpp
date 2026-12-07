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
// File: RenderTest.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The place/avatar renderer: formats, camera placement, and both backends.
#include <gtest/gtest.h>

#include <NoobWarrior/Render/Renderer.h>
#include <NoobWarrior/Render/SceneBuilder.h>

#include <nlohmann/json.hpp>

#include <cstring>
#include <string>

using namespace NoobWarrior::Render;

namespace {
template <typename T>
void Put(Bytes &out, T value) {
    const auto *p = reinterpret_cast<const unsigned char *>(&value);
    out.insert(out.end(), p, p + sizeof(T));
}

void PutVertex(Bytes &out, float x, float y, float z, float u, float v) {
    for (float f : {x, y, z, 0.0f, 0.0f, -1.0f, u, v})
        Put(out, f);
    out.insert(out.end(), {0x7F, 0x7F, 0x00, 0xFE}); // tangent
    out.insert(out.end(), {255, 255, 255, 255});     // colour
}

Bytes Text(const std::string &s) { return Bytes(s.begin(), s.end()); }

// One red 4x2x2 block, facing -Z, at the origin.
const char *kRedBlock = R"(<roblox version="4">
  <Item class="Part" referent="RBX1">
    <Properties>
      <string name="Name">Block</string>
      <CoordinateFrame name="CFrame"><X>0</X><Y>0</Y><Z>0</Z><R00>1</R00><R01>0</R01><R02>0</R02><R10>0</R10><R11>1</R11><R12>0</R12><R20>0</R20><R21>0</R21><R22>1</R22></CoordinateFrame>
      <Vector3 name="size"><X>4</X><Y>2</Y><Z>2</Z></Vector3>
      <Color3uint8 name="Color3uint8">4294901760</Color3uint8>
      <token name="TopSurface">3</token>
    </Properties>
  </Item>
</roblox>)";
}

TEST(Render, PngRoundTrip) {
    Image img(5, 3);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 5; ++x) {
            uint8_t *p = img.At(x, y);
            p[0] = static_cast<uint8_t>(x * 40);
            p[1] = static_cast<uint8_t>(y * 80);
            p[2] = 7;
            p[3] = static_cast<uint8_t>(255 - x * 10);
        }
    const Image back = Image::Decode(img.EncodePng());
    ASSERT_EQ(back.Width, 5);
    ASSERT_EQ(back.Height, 3);
    EXPECT_EQ(back.Pixels, img.Pixels) << "PNG encoding must be lossless, alpha included.";
}

TEST(Render, ParseContentUrl) {
    EXPECT_EQ(ParseContentUrl("rbxassetid://1818").Id, 1818);
    EXPECT_EQ(ParseContentUrl("http://www.roblox.com/asset/?id=1028826").Id, 1028826);
    EXPECT_EQ(ParseContentUrl("https://assetdelivery.roblox.com/v1/asset/?ID=55&version=2").Id, 55);
    EXPECT_EQ(ParseContentUrl(" 42 ").Id, 42);
    const ContentRef engine = ParseContentUrl("rbxasset://textures\\face.png");
    EXPECT_EQ(engine.Type, ContentRef::Kind::Engine);
    EXPECT_EQ(engine.Path, "textures/face.png");
    EXPECT_EQ(ParseContentUrl("rbxthumb://type=Asset&id=1").Type, ContentRef::Kind::None)
        << "rbxthumb is a thumbnail request, not an asset to download";
    // "videoid=" must not be read as "id=".
    EXPECT_EQ(ParseContentUrl("https://example.com/watch?videoid=9").Type, ContentRef::Kind::None);
}

TEST(Render, ParseMeshVersion2) {
    Bytes data = Text("version 2.00\n");
    Put<uint16_t>(data, 12);
    data.push_back(40);
    data.push_back(12);
    Put<uint32_t>(data, 3);
    Put<uint32_t>(data, 1);
    PutVertex(data, 0, 0, 0, 0, 0);
    PutVertex(data, 1, 0, 0, 1, 0);
    PutVertex(data, 0, 2, 0, 0, 1);
    for (uint32_t i : {0u, 1u, 2u})
        Put(data, i);

    Mesh mesh;
    std::string error;
    ASSERT_TRUE(Meshes::Parse(data, mesh, &error)) << error;
    EXPECT_EQ(mesh.Vertices.size(), 3u);
    EXPECT_EQ(mesh.Indices.size(), 3u);
    EXPECT_FLOAT_EQ(mesh.Bounds.Max.Y, 2.0f);
    EXPECT_FLOAT_EQ(mesh.Vertices[1].Uv.X, 1.0f);
}

TEST(Render, ParseMeshVersion1FlipsVAndHalvesScale) {
    const Bytes data = Text("version 1.00\n1\n[2,0,0][0,0,-1][0,0.25,0][0,2,0][0,0,-1][1,0,0][0,0,0][0,0,-1][0,1,0]");
    Mesh mesh;
    ASSERT_TRUE(Meshes::Parse(data, mesh));
    ASSERT_EQ(mesh.Vertices.size(), 3u);
    EXPECT_FLOAT_EQ(mesh.Vertices[0].Pos.X, 1.0f) << "version 1.00 meshes are twice their real size";
    EXPECT_FLOAT_EQ(mesh.Vertices[0].Uv.Y, 0.75f) << "the text format stores V upside down";
}

TEST(Render, ParseMeshVersion7Draco) {
    static constexpr unsigned char kDraco[] = {
        0x44, 0x52, 0x41, 0x43, 0x4f, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x03, 0x01, 0x01, 0x01,
        0x00, 0x00, 0x01, 0x07, 0xff, 0x01, 0x11, 0x01, 0x01, 0x00, 0x02, 0xff, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x09, 0x03, 0x00, 0x00, 0x00, 0x01, 0x03, 0x09, 0x02, 0x00, 0x01, 0x00, 0x00,
        0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    Bytes data = Text("version 7.00\n");
    data.insert(data.end(), {'C', 'O', 'R', 'E', 'M', 'E', 'S', 'H'});
    Put<uint32_t>(data, 2);
    Put<uint32_t>(data, static_cast<uint32_t>(4 + sizeof(kDraco)));
    Put<uint32_t>(data, static_cast<uint32_t>(sizeof(kDraco)));
    data.insert(data.end(), kDraco, kDraco + sizeof(kDraco));

    Mesh mesh;
    std::string error;
    ASSERT_TRUE(Meshes::Parse(data, mesh, &error)) << error;
    EXPECT_EQ(mesh.Vertices.size(), 3u);
    EXPECT_EQ(mesh.Indices.size(), 3u);
    EXPECT_FLOAT_EQ(mesh.Bounds.Max.X, 1.0f);
    EXPECT_FLOAT_EQ(mesh.Bounds.Max.Y, 2.0f);
}

TEST(Render, SerializeAvatarSceneProducesValidJson) {
    MapAssetSource source;
    AvatarDescription desc;
    std::string error;
    const std::string payload = SerializeAvatarSceneJson(desc, source, &error);
    ASSERT_FALSE(payload.empty()) << error;
    const nlohmann::json j = nlohmann::json::parse(payload, nullptr, false);
    ASSERT_TRUE(j.is_object());
    EXPECT_EQ(j["items"].size(), 6u);
    EXPECT_GE(j["meshes"].size(), 1u);
    EXPECT_TRUE(j["bounds"]["min"].is_array());
    EXPECT_TRUE(j["bounds"]["max"].is_array());
}

TEST(Render, ParseMeshRejectsBadDraco) {
    Bytes data = Text("version 7.00\n");
    data.insert(data.end(), {'C', 'O', 'R', 'E', 'M', 'E', 'S', 'H'});
    Put<uint32_t>(data, 2);
    Put<uint32_t>(data, 8);
    Put<uint32_t>(data, 4);
    data.insert(data.end(), {'B', 'A', 'D', '!'});
    Mesh mesh;
    std::string error;
    EXPECT_FALSE(Meshes::Parse(data, mesh, &error));
    EXPECT_NE(error.find("Draco"), std::string::npos) << error;
}

TEST(Render, ThumbnailCameraMatchesThumbnailGenerator) {
    // The 2007 ThumbnailGenerator put the camera for a 4x3.6x4 part at (0, 2, 0) at
    // (-2.727, 4.727, -5.508): looking along (-23.927, -153.659, 0) at the extents' centre.
    Region3 extents;
    extents.Add({-2, 0.2f, -2});
    extents.Add({2, 3.8f, 2});
    const Camera cam = Cameras::Thumbnail(extents, CFrame(), 1.0f);
    const Vector3 offset = (cam.CFrame.Position - extents.Center()).Unit();
    const Vector3 expected = Vector3(-2.727f, 2.727f, -5.508f).Unit();
    EXPECT_NEAR(offset.X, expected.X, 0.002f);
    EXPECT_NEAR(offset.Y, expected.Y, 0.002f);
    EXPECT_NEAR(offset.Z, expected.Z, 0.002f);
    // Facing +Z instead puts the camera on the other side.
    const Camera flipped = Cameras::Thumbnail(extents, CFrame::FromOrientation(0, kPi, 0), 1.0f);
    EXPECT_GT(flipped.CFrame.Position.Z, extents.Center().Z);
}

TEST(Render, SoftwareRendersAPart) {
    MapAssetSource source;
    auto backend = CreateSoftwareBackend(2);
    RenderOptions opts;
    opts.Width = opts.Height = 64;
    opts.Supersample = 1;
    const RenderResult r = RenderFile(*backend, Text(kRedBlock), source, opts);
    ASSERT_TRUE(r.Ok) << r.Error;
    ASSERT_EQ(r.Picture.Width, 64);
    const uint8_t *center = r.Picture.At(32, 32);
    EXPECT_EQ(center[3], 255) << "the block should cover the middle of its own thumbnail";
    EXPECT_GT(center[0], center[1] + 60) << "and it should be red";
    EXPECT_EQ(r.Picture.At(0, 0)[3], 0) << "a model's thumbnail has a transparent background";
}

TEST(Render, BackendsAgree) {
    std::string why;
    auto gl = CreateOpenGlBackend(&why);
    if (!gl)
        GTEST_SKIP() << "no GPU context here: " << why;
    auto sw = CreateSoftwareBackend(2);
    MapAssetSource source;
    RenderOptions opts;
    opts.Width = opts.Height = 96;
    opts.Supersample = 1;
    const RenderResult a = RenderFile(*sw, Text(kRedBlock), source, opts);
    const RenderResult b = RenderFile(*gl, Text(kRedBlock), source, opts);
    ASSERT_TRUE(a.Ok && b.Ok);
    double diff = 0;
    for (size_t i = 0; i < a.Picture.Pixels.size(); ++i)
        diff += std::abs(int(a.Picture.Pixels[i]) - int(b.Picture.Pixels[i]));
    EXPECT_LT(diff / a.Picture.Pixels.size(), 6.0) << "software and OpenGL output should look the same";
}

TEST(Render, SurfaceAtlasIsEmptyWithoutAnEngine) {
    MapAssetSource source;
    ResourceCache resources(source);
    for (int section = 0; section < 4; ++section)
        EXPECT_FALSE(resources.GetSurfaceTexture(section));
    EXPECT_FALSE(resources.GetSurfaceTexture(4));
}

TEST(Render, StudsStaySmoothWithoutAnEngine) {
    MapAssetSource source;
    ResourceCache resources(source);
    Scene scene;
    ASSERT_TRUE(BuildFileScene(Text(kRedBlock), resources, scene, nullptr));
    EXPECT_EQ(scene.Items.size(), 1u);
}

TEST(Render, AvatarFromEditorJson) {
    const auto j = nlohmann::json::parse(R"({"avatarType":"R15","colors":{"head":"#FF0000","leftLeg":"00FF00"},
        "worn":[5, "7", 5, -1],"scales":{"height":1.05,"width":0.9}})");
    const AvatarDescription a = AvatarDescription::FromEditorJson(j);
    EXPECT_EQ(a.Rig, AvatarDescription::RigType::R15);
    EXPECT_FLOAT_EQ(a.HeadColor.R, 1.0f);
    EXPECT_FLOAT_EQ(a.LeftLegColor.G, 1.0f);
    EXPECT_EQ(a.Assets, (std::vector<int64_t> {5, 7})) << "duplicates and bad ids are dropped";
    EXPECT_FLOAT_EQ(a.Height, 1.05f);

    AvatarDescription reordered = a;
    std::reverse(reordered.Assets.begin(), reordered.Assets.end());
    EXPECT_EQ(a.CacheKey(), reordered.CacheKey()) << "wearing order does not change the picture";
}

TEST(Render, DefaultR6AvatarHasSixLimbsWithoutEngineFace) {
    MapAssetSource source;
    ResourceCache resources(source);
    const AvatarScene avatar = BuildAvatarScene(AvatarDescription(), resources);
    EXPECT_EQ(avatar.Scene.Items.size(), 6u);
    EXPECT_TRUE(avatar.HeadBounds.Valid());
    EXPECT_GT(avatar.HeadBounds.Min.Y, 0.8f);
}

TEST(Render, ImageAssetThumbnailIsTheImage) {
    Image img(20, 10);
    for (size_t i = 0; i < img.Pixels.size(); ++i)
        img.Pixels[i] = 200;
    MapAssetSource source;
    source.Assets[77] = img.EncodePng();
    auto backend = CreateSoftwareBackend(1);
    RenderOptions opts;
    opts.Width = opts.Height = 40;
    const RenderResult r = RenderAsset(*backend, 77, source, opts);
    ASSERT_TRUE(r.Ok) << r.Error;
    EXPECT_EQ(r.Picture.Width, 40);
    EXPECT_EQ(r.Picture.At(20, 20)[3], 200) << "the image is letterboxed into the middle";
    EXPECT_EQ(r.Picture.At(20, 2)[3], 0);
}

TEST(Render, DecodesKtxDxt1) {
    // Roblox's asset delivery hands textures out as KTX 1.1 with DXT1 data. One 4x4 block, all red.
    Bytes data = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    for (uint32_t v : {0x04030201u, 0u, 1u, 0u, 0x83F0u, 0x1907u, 4u, 4u, 0u, 0u, 1u, 1u, 0u})
        Put(data, v);
    Put<uint32_t>(data, 8);
    data.insert(data.end(), {0x00, 0xF8, 0x00, 0x00, 0, 0, 0, 0});
    const Image img = Image::Decode(data);
    ASSERT_EQ(img.Width, 4);
    ASSERT_EQ(img.Height, 4);
    EXPECT_EQ(img.At(2, 3)[0], 255);
    EXPECT_EQ(img.At(2, 3)[1], 0);
    EXPECT_EQ(img.At(2, 3)[3], 255);
}

TEST(Render, BackendsAgreeOnAvatar) {
    std::string why;
    auto gl = CreateOpenGlBackend(&why);
    if (!gl)
        GTEST_SKIP() << "no GPU context here: " << why;
    auto sw = CreateSoftwareBackend(4);
    MapAssetSource source;
    RenderOptions opts;
    opts.Width = opts.Height = 128;
    opts.Supersample = 2;
    const RenderResult a = RenderAvatar(*sw, AvatarDescription(), AvatarView::FullBody, source, opts);
    const RenderResult b = RenderAvatar(*gl, AvatarDescription(), AvatarView::FullBody, source, opts);
    ASSERT_TRUE(a.Ok && b.Ok);
    double diff = 0;
    for (size_t i = 0; i < a.Picture.Pixels.size(); ++i)
        diff += std::abs(int(a.Picture.Pixels[i]) - int(b.Picture.Pixels[i]));
    EXPECT_LT(diff / a.Picture.Pixels.size(), 6.0);
}

TEST(Render, Downsample2xMatchesGeneral) {
    Image img(4, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            uint8_t *p = img.At(x, y);
            p[0] = static_cast<uint8_t>(x * 60 + 20);
            p[1] = static_cast<uint8_t>(y * 50 + 10);
            p[2] = 120;
            p[3] = (x < 2 && y < 2) ? 255 : ((x == 2 && y == 2) ? 0 : 128);
        }
    const Image ds = img.Downsample(2);
    ASSERT_EQ(ds.Width, 2);
    ASSERT_EQ(ds.Height, 2);
    EXPECT_EQ(ds.At(0, 0)[3], 255);
    EXPECT_EQ(ds.At(0, 0)[0], (20 + 80 + 20 + 80) / 4);
    EXPECT_EQ(ds.At(1, 1)[3], (0 + 128 + 128 + 128) / 4);
}

#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>

TEST(AvatarRules, DefaultLimits) {
    using NoobWarrior::AvatarAppearance::BuildRulesJson;
    using NoobWarrior::AvatarAppearance::IsLimitFixed;
    const nlohmann::json rules = BuildRulesJson(nullptr);
    auto limitOf = [&](int id) {
        for (const auto &t : rules["wearableAssetTypes"])
            if (t.value("id", 0) == id)
                return t.value("maxNumber", -1);
        return -1;
    };
    EXPECT_EQ(limitOf(8), 10) << "hats";
    EXPECT_EQ(limitOf(41), 10) << "hair";
    EXPECT_EQ(limitOf(67), 10) << "jackets";
    EXPECT_EQ(limitOf(76), 1) << "eyebrows stay at one";
    EXPECT_EQ(limitOf(11), 1) << "classic shirts";
    EXPECT_TRUE(IsLimitFixed(11));
    EXPECT_TRUE(IsLimitFixed(2));
    EXPECT_TRUE(IsLimitFixed(51)) << "animations";
    EXPECT_TRUE(IsLimitFixed(79)) << "dynamic heads";
    EXPECT_FALSE(IsLimitFixed(8));
    EXPECT_TRUE(IsLimitFixed(19)) << "gear has no setting";
    EXPECT_EQ(limitOf(19), 1) << "one piece of gear";
}
