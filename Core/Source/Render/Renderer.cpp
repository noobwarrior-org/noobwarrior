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
// File: Renderer.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: High-level rendering of files, assets and avatars.
#include <NoobWarrior/Render/Renderer.h>
#include <NoobWarrior/Render/SceneBuilder.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <string_view>
#include <unordered_map>

using namespace NoobWarrior::Render;
namespace Roblox = NoobWarrior::Roblox;

Camera NoobWarrior::Render::ChooseCamera(const Scene &scene, const RenderOptions &options) {
    const float aspect = static_cast<float>(std::max(options.Width, 1)) / std::max(options.Height, 1);
    const Region3 bounds = scene.Bounds();
    if (options.Camera == CameraMode::Saved && scene.SavedCamera) {
        Camera camera = *scene.SavedCamera;
        camera.Near = 0.1f;
        camera.Far = bounds.Valid() ? std::max(1000.0f, (bounds.Center() - camera.CFrame.Position).Magnitude() + bounds.Size().Magnitude()) : 5000.0f;
        return camera;
    }
    return Cameras::Thumbnail(bounds, scene.Pivot, aspect);
}

RenderResult NoobWarrior::Render::RenderScene(Backend &backend, const Scene &scene, const RenderOptions &options) {
    RenderResult result;
    const int w = std::clamp(options.Width, 8, 4096), h = std::clamp(options.Height, 8, 4096);
    int ss = std::clamp(options.Supersample, 1, 4);
    while (ss > 1 && (w * ss > 8192 || h * ss > 8192))
        --ss;

    RenderOptions sized = options;
    sized.Width = w;
    sized.Height = h;
    Camera camera = options.CameraOverride ? *options.CameraOverride : ChooseCamera(scene, sized);
    if (options.CameraOverride)
        Cameras::FitClipPlanes(camera, scene.Bounds());

    const bool transparent = options.TransparentBackground.value_or(scene.Background.Transparent);
    const bool sky = !transparent && scene.Background.Sky != nullptr;
    const Scene *drawn = &scene;
    Scene copy;
    if (transparent != scene.Background.Transparent || sky) {
        copy = scene;
        copy.Background.Transparent = transparent || sky;
        drawn = &copy;
    }

    Image big;
    if (!backend.Draw(*drawn, camera, w * ss, h * ss, big, &result.Error))
        return result;
    if (sky)
        CompositeSky(big, *scene.Background.Sky, camera, ss);
    result.Picture = big.Downsample(ss);
    result.Ok = true;
    return result;
}

static bool IsMesh(const Bytes &data) {
    return std::string_view(reinterpret_cast<const char *>(data.data()), std::min<size_t>(data.size(), 8)) == "version ";
}

static void MeshScene(MeshPtr mesh, Scene &scene) {
    Material mat;
    mat.Color = Color3::FromRGB(163, 162, 165);
    scene.Items.push_back({std::move(mesh), Matrix4(), mat});
}

bool NoobWarrior::Render::BuildFileScene(const Bytes &data, ResourceCache &resources, Scene &scene, std::string *error) {
    if (IsMesh(data)) {
        Mesh mesh;
        if (!Meshes::Parse(data, mesh, error))
            return false;
        MeshScene(std::make_shared<const Mesh>(std::move(mesh)), scene);
        return true;
    }
    std::unique_ptr<Roblox::RobloxFile> file;
    const Roblox::FileResponse res = Roblox::RobloxFile::Open(file, data);
    if (res != Roblox::FileResponse::Success || !file) {
        if (error) *error = "not a place, model or mesh file";
        return false;
    }
    SceneBuilder builder(resources);
    builder.AddTree(file.get());
    scene = std::move(builder.GetScene());
    if (scene.Items.empty()) {
        if (error) *error = "nothing visible to render";
        return false;
    }
    return true;
}

RenderResult NoobWarrior::Render::RenderFile(Backend &backend, const Bytes &data, AssetSource &source, const RenderOptions &options) {
    ResourceCache resources(source);
    Scene scene;
    RenderResult result;
    if (!BuildFileScene(data, resources, scene, &result.Error))
        return result;
    result = RenderScene(backend, scene, options);
    result.Missing = resources.Missing;
    return result;
}

namespace {
enum class AssetKind { Model, Worn, WornHead };

// Something worn on the body rather than shown alone. Accessories and gear show alone, the way
// the catalog shows them.
AssetKind Inspect(Roblox::Instance *root) {
    bool head = false;
    for (Roblox::Instance *inst : root->GetDescendants()) {
        const std::string &cls = inst->ClassName;
        if (cls == "Accessory" || cls == "Hat" || cls == "Accoutrement" || cls == "Tool" || cls == "HopperBin")
            return AssetKind::Model;
        if (cls == "Shirt" || cls == "Pants" || cls == "ShirtGraphic" || cls == "CharacterMesh")
            return AssetKind::Worn;
        if (inst->GetParent() == root && (cls == "SpecialMesh" || cls == "Decal"))
            head = true;
        if (cls == "Folder" && inst->Name.starts_with("R15"))
            return AssetKind::Worn;
    }
    return head ? AssetKind::WornHead : AssetKind::Model;
}

struct AssetScene {
    Scene Content;
    std::optional<Region3> Focus;
};

bool BuildAsset(int64_t assetId, ResourceCache &resources, AssetScene &out, std::string *error) {
    std::optional<Bytes> data = resources.FetchAsset(assetId);
    if (!data || data->empty()) {
        if (error) *error = "asset " + std::to_string(assetId) + " has no data";
        return false;
    }
    if (IsMesh(*data))
        return BuildFileScene(*data, resources, out.Content, error);

    std::shared_ptr<Roblox::RobloxFile> file = resources.GetModel(assetId);
    if (!file) {
        if (error) *error = "asset " + std::to_string(assetId) + " is not a model, place or mesh";
        return false;
    }
    const AssetKind kind = Inspect(file.get());
    if (kind == AssetKind::Model) {
        SceneBuilder builder(resources);
        builder.AddTree(file.get());
        out.Content = std::move(builder.GetScene());
        if (out.Content.Items.empty()) {
            if (error) *error = "nothing visible to render";
            return false;
        }
        return true;
    }

    AvatarDescription mannequin;
    const Color3 grey = Color3::FromRGB(163, 162, 165);
    mannequin.HeadColor = mannequin.TorsoColor = mannequin.LeftArmColor = mannequin.RightArmColor = grey;
    mannequin.LeftLegColor = mannequin.RightLegColor = grey;
    mannequin.Assets = {assetId};
    for (Roblox::Instance *inst : file->GetDescendants())
        if (inst->Name == "R15ArtistIntent" || inst->Name == "R15Fixed")
            mannequin.Rig = AvatarDescription::RigType::R15;
    AvatarScene avatar = BuildAvatarScene(mannequin, resources);
    out.Content = std::move(avatar.Scene);
    if (kind == AssetKind::WornHead)
        out.Focus = avatar.HeadBounds;
    return true;
}
}

bool NoobWarrior::Render::BuildAssetScene(int64_t assetId, ResourceCache &resources, Scene &scene, std::string *error) {
    AssetScene out;
    if (!BuildAsset(assetId, resources, out, error))
        return false;
    scene = std::move(out.Content);
    return true;
}

RenderResult NoobWarrior::Render::RenderAsset(Backend &backend, int64_t assetId, AssetSource &source, const RenderOptions &options) {
    ResourceCache resources(source);
    RenderResult result;

    // An image's thumbnail is the image, fitted inside the frame.
    if (std::optional<Bytes> data = resources.FetchAsset(assetId)) {
        Image picture = Image::Decode(*data);
        if (!picture.Empty()) {
            const float scale = std::min(static_cast<float>(options.Width) / picture.Width, static_cast<float>(options.Height) / picture.Height);
            const int w = std::max(1, static_cast<int>(picture.Width * scale)), h = std::max(1, static_cast<int>(picture.Height * scale));
            Image framed(options.Width, options.Height);
            const Image fitted = picture.Resized(w, h);
            const int ox = (options.Width - w) / 2, oy = (options.Height - h) / 2;
            for (int y = 0; y < h; ++y)
                std::copy_n(fitted.At(0, y), static_cast<size_t>(w) * 4, framed.At(ox, oy + y));
            result.Picture = std::move(framed);
            result.Ok = true;
            return result;
        }
    }

    AssetScene scene;
    if (!BuildAsset(assetId, resources, scene, &result.Error)) {
        result.Missing = resources.Missing;
        return result;
    }
    RenderOptions opts = options;
    if (scene.Focus && scene.Focus->Valid() && !opts.CameraOverride)
        opts.CameraOverride = Cameras::Thumbnail(*scene.Focus, scene.Content.Pivot,
                                                 static_cast<float>(opts.Width) / std::max(opts.Height, 1));
    result = RenderScene(backend, scene.Content, opts);
    result.Missing = resources.Missing;
    return result;
}

RenderResult NoobWarrior::Render::RenderAvatar(Backend &backend, const AvatarDescription &avatar, AvatarView view,
                                               AssetSource &source, const RenderOptions &options) {
    ResourceCache resources(source);
    AvatarScene scene = BuildAvatarScene(avatar, resources);
    RenderOptions opts = options;
    if (view == AvatarView::Headshot && scene.Head.Valid() && !opts.CameraOverride)
        opts.CameraOverride = Cameras::Headshot(scene.Head, scene.Scene.Pivot,
                                                static_cast<float>(opts.Width) / std::max(opts.Height, 1));
    RenderResult result = RenderScene(backend, scene.Scene, opts);
    result.Missing = resources.Missing;
    return result;
}

namespace {
std::string EncodeBase64(const unsigned char *data, size_t len) {
    static constexpr char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t b0 = data[i];
        const uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0;
        const uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0;
        const uint32_t n = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kChars[(n >> 18) & 63]);
        out.push_back(kChars[(n >> 12) & 63]);
        out.push_back((i + 1 < len) ? kChars[(n >> 6) & 63] : '=');
        out.push_back((i + 2 < len) ? kChars[n & 63] : '=');
    }
    return out;
}

int ModeToInt(TextureMode mode) {
    switch (mode) {
    case TextureMode::Multiply: return 1;
    case TextureMode::Overlay:  return 2;
    case TextureMode::Decal:    return 3;
    case TextureMode::Surface:  return 4;
    default:                    return 0;
    }
}

bool HasPartialAlpha(const Image &img) {
    for (size_t i = 3; i < img.Pixels.size(); i += 4)
        if (img.Pixels[i] > 1 && img.Pixels[i] < 250)
            return true;
    return false;
}

std::array<float, 9> ComputeNormalMatColMajor(const Matrix4 &w) {
    const float a = w(0, 0), b = w(0, 1), c = w(0, 2);
    const float d = w(1, 0), e = w(1, 1), f = w(1, 2);
    const float g = w(2, 0), h = w(2, 1), k = w(2, 2);
    const float c00 = e * k - f * h, c01 = -(d * k - f * g), c02 = d * h - e * g;
    const float c10 = -(b * k - c * h), c11 = a * k - c * g, c12 = -(a * h - b * g);
    const float c20 = b * f - c * e, c21 = -(a * f - c * d), c22 = a * e - b * d;
    const float det = a * c00 + b * c01 + c * c02;
    if (std::abs(det) < 1e-8f)
        return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float inv = 1.0f / det;
    // Cofactor matrix divided by det is inverse-transpose (row-major), transposed to column-major.
    return {c00 * inv, c10 * inv, c20 * inv,
            c01 * inv, c11 * inv, c21 * inv,
            c02 * inv, c12 * inv, c22 * inv};
}
}

std::string NoobWarrior::Render::SerializeAvatarSceneJson(const AvatarDescription &avatar, AssetSource &source,
                                                          std::string *error) {
    ResourceCache resources(source);
    AvatarScene built = BuildAvatarScene(avatar, resources);
    const Scene &scene = built.Scene;
    if (scene.Items.empty()) {
        if (error)
            *error = "empty avatar scene";
        return {};
    }

    const Region3 bounds = scene.Bounds();
    const Region3 head = built.Head.Valid() ? built.Head : bounds;

    std::unordered_map<const Mesh *, int> meshMap;
    std::unordered_map<const Image *, int> texMap;
    std::unordered_map<const Image *, bool> texAlpha;
    nlohmann::json meshes = nlohmann::json::array();
    nlohmann::json textures = nlohmann::json::array();
    nlohmann::json items = nlohmann::json::array();

    for (const DrawItem &item : scene.Items) {
        if (!item.Mesh || item.Mesh->Empty() || item.Material.Transparency >= 0.999f)
            continue;

        int meshIdx = -1;
        if (auto it = meshMap.find(item.Mesh.get()); it != meshMap.end()) {
            meshIdx = it->second;
        } else {
            meshIdx = static_cast<int>(meshes.size());
            meshMap[item.Mesh.get()] = meshIdx;
            const Mesh &m = *item.Mesh;
            std::vector<float> verts;
            verts.reserve(m.Vertices.size() * 11);
            constexpr float kInv255 = 1.0f / 255.0f;
            for (const Vertex &v : m.Vertices) {
                verts.push_back(v.Pos.X);
                verts.push_back(v.Pos.Y);
                verts.push_back(v.Pos.Z);
                verts.push_back(v.Normal.X);
                verts.push_back(v.Normal.Y);
                verts.push_back(v.Normal.Z);
                verts.push_back(v.Uv.X);
                verts.push_back(v.Uv.Y);
                verts.push_back(v.Rgba[0] * kInv255);
                verts.push_back(v.Rgba[1] * kInv255);
                verts.push_back(v.Rgba[2] * kInv255);
            }
            const bool use32 = m.Vertices.size() > 65535;
            std::string idxB64;
            if (use32) {
                idxB64 = EncodeBase64(reinterpret_cast<const unsigned char *>(m.Indices.data()),
                                      m.Indices.size() * sizeof(uint32_t));
            } else {
                std::vector<uint16_t> idx16(m.Indices.size());
                for (size_t k = 0; k < m.Indices.size(); ++k)
                    idx16[k] = static_cast<uint16_t>(m.Indices[k]);
                idxB64 = EncodeBase64(reinterpret_cast<const unsigned char *>(idx16.data()),
                                      idx16.size() * sizeof(uint16_t));
            }
            meshes.push_back({
                {"v", EncodeBase64(reinterpret_cast<const unsigned char *>(verts.data()), verts.size() * sizeof(float))},
                {"i", std::move(idxB64)},
                {"n", m.Indices.size()},
                {"i32", use32},
            });
        }

        int texIdx = -1;
        bool partialAlpha = false;
        const Material &mat = item.Material;
        const int mode = (mat.Texture && !mat.Texture->Empty()) ? ModeToInt(mat.Mode) : 0;
        if (mode != 0) {
            if (auto it = texMap.find(mat.Texture.get()); it != texMap.end()) {
                texIdx = it->second;
                partialAlpha = texAlpha[mat.Texture.get()];
            } else {
                texIdx = static_cast<int>(textures.size());
                texMap[mat.Texture.get()] = texIdx;
                partialAlpha = HasPartialAlpha(*mat.Texture);
                texAlpha[mat.Texture.get()] = partialAlpha;
                const Bytes png = mat.Texture->EncodePng();
                textures.push_back("data:image/png;base64," + EncodeBase64(png.data(), png.size()));
            }
        }

        const bool translucent = mat.Transparency > 0.001f ||
                                 (mode != 0 && mat.Mode != TextureMode::Overlay && mat.Mode != TextureMode::Surface && partialAlpha);

        std::array<float, 16> worldCol {};
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                worldCol[c * 4 + r] = item.World(r, c);
        const std::array<float, 9> normalCol = ComputeNormalMatColMajor(item.World);
        const Vector3 center = item.World.PointToWorldSpace(item.Mesh->Bounds.Center());

        items.push_back({
            {"mesh", meshIdx},
            {"tex", texIdx},
            {"world", worldCol},
            {"normal", normalCol},
            {"center", {center.X, center.Y, center.Z}},
            {"color", {mat.Color.R, mat.Color.G, mat.Color.B}},
            {"opacity", 1.0f - mat.Transparency},
            {"mode", mode},
            {"unlit", mat.Unlit},
            {"tile", mat.Tile},
            {"uvScale", {mat.UvScale.X, mat.UvScale.Y}},
            {"uvOffset", {mat.UvOffset.X, mat.UvOffset.Y}},
            {"translucent", translucent},
        });
    }

    const Lighting &l = scene.Lighting;
    nlohmann::json root = {
        {"bounds", {{"min", {bounds.Min.X, bounds.Min.Y, bounds.Min.Z}}, {"max", {bounds.Max.X, bounds.Max.Y, bounds.Max.Z}}}},
        {"head", {{"min", {head.Min.X, head.Min.Y, head.Min.Z}}, {"max", {head.Max.X, head.Max.Y, head.Max.Z}}}},
        {"lighting", {
            {"ambient", {l.Ambient.R, l.Ambient.G, l.Ambient.B}},
            {"sunColor", {l.SunColor.R, l.SunColor.G, l.SunColor.B}},
            {"sunDir", {l.SunDirection.X, l.SunDirection.Y, l.SunDirection.Z}},
            {"sunFollowsCamera", l.FollowsCamera},
        }},
        {"meshes", std::move(meshes)},
        {"textures", std::move(textures)},
        {"items", std::move(items)},
    };
    return root.dump();
}
