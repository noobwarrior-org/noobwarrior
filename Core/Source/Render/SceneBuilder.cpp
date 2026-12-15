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
// File: SceneBuilder.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: RobloxFile tree -> render Scene, and the content-URL/asset plumbing it relies on.
//              Properties are read by their serialized names (size, Color3uint8, shape), which is
//              what files store; the scripting aliases never appear in a file.
#include <NoobWarrior/Render/PropertyReader.h>
#include <NoobWarrior/Render/SceneBuilder.h>
#include <NoobWarrior/Roblox/DataType/BrickColor.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>

using namespace NoobWarrior::Render;
namespace Roblox = NoobWarrior::Roblox;
namespace DT = NoobWarrior::Roblox::DataTypes;
using NoobWarrior::Roblox::Instance;

// ---------------------------------------------------------------------------------------------
// Content URLs and the resource cache

std::optional<Bytes> MapAssetSource::FetchAsset(int64_t id) {
    auto it = Assets.find(id);
    return it == Assets.end() ? std::nullopt : std::optional<Bytes>(it->second);
}

std::optional<Bytes> MapAssetSource::FetchEngineContent(const std::string &path) {
    auto it = EngineContent.find(path);
    return it == EngineContent.end() ? std::nullopt : std::optional<Bytes>(it->second);
}

static std::string Lower(std::string s) {
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static int64_t LeadingId(const std::string &s, size_t from) {
    size_t end = from;
    while (end < s.size() && std::isdigit(static_cast<unsigned char>(s[end])))
        ++end;
    if (end == from || end - from > 18)
        return 0;
    return std::strtoll(s.substr(from, end - from).c_str(), nullptr, 10);
}

ContentRef NoobWarrior::Render::ParseContentUrl(const std::string &raw) {
    ContentRef ref;
    size_t b = 0, e = raw.size();
    while (b < e && std::isspace(static_cast<unsigned char>(raw[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
    const std::string url = raw.substr(b, e - b);
    if (url.empty())
        return ref;
    const std::string lower = Lower(url);

    if (lower.starts_with("rbxassetid://")) {
        ref.Id = LeadingId(url, 13);
    } else if (lower.starts_with("rbxasset://")) {
        ref.Type = ContentRef::Kind::Engine;
        ref.Path = url.substr(11);
        std::replace(ref.Path.begin(), ref.Path.end(), '\\', '/');
        return ref;
    } else if (lower.starts_with("rbxthumb://") || lower.starts_with("rbxhttp://")) {
        return ref;
    } else if (std::all_of(url.begin(), url.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        ref.Id = LeadingId(url, 0);
    } else {
        // .../asset/?id=123, .../asset?ID=123&version=1, assetdelivery .../v1/asset/?id=123
        for (size_t at = lower.find("id="); at != std::string::npos; at = lower.find("id=", at + 1)) {
            if (at > 0 && (lower[at - 1] == '?' || lower[at - 1] == '&')) {
                ref.Id = LeadingId(url, at + 3);
                break;
            }
        }
    }
    if (ref.Id > 0)
        ref.Type = ContentRef::Kind::Asset;
    return ref;
}

std::optional<Bytes> ResourceCache::Fetch(const std::string &url) {
    auto it = mBytes.find(url);
    if (it != mBytes.end())
        return it->second;
    const ContentRef ref = ParseContentUrl(url);
    std::optional<Bytes> bytes;
    if (ref.Type == ContentRef::Kind::Asset)
        bytes = mSource.FetchAsset(ref.Id);
    else if (ref.Type == ContentRef::Kind::Engine)
        bytes = mSource.FetchEngineContent(ref.Path);
    if (!bytes && ref.Type != ContentRef::Kind::None)
        Missing.push_back(url);
    return mBytes[url] = std::move(bytes);
}

std::optional<Bytes> ResourceCache::FetchAsset(int64_t id) {
    return Fetch("rbxassetid://" + std::to_string(id));
}

void ResourceCache::PrefetchAssets(const std::vector<int64_t> &ids) {
    std::vector<int64_t> missing;
    missing.reserve(ids.size());
    for (int64_t id : ids) {
        if (id <= 0 || mModels.contains(id) || mSource.GetCachedModel(id))
            continue;
        const std::string url = "rbxassetid://" + std::to_string(id);
        if (!mBytes.contains(url))
            missing.push_back(id);
    }
    if (!missing.empty())
        mSource.PrefetchAssets(missing);
}

MeshPtr ResourceCache::GetMesh(const std::string &url) {
    auto it = mMeshes.find(url);
    if (it != mMeshes.end())
        return it->second;
    if (MeshPtr cached = mSource.GetCachedMesh(url))
        return mMeshes[url] = cached;
    MeshPtr result;
    if (auto bytes = Fetch(url)) {
        Mesh mesh;
        std::string error;
        if (Meshes::Parse(*bytes, mesh, &error)) {
            result = std::make_shared<const Mesh>(std::move(mesh));
            mSource.PutCachedMesh(url, result);
        } else {
            Missing.push_back(url + " (" + error + ")");
        }
    }
    return mMeshes[url] = result;
}

ImagePtr ResourceCache::GetImage(const std::string &url) {
    return GetImage(url, 0);
}

ImagePtr ResourceCache::GetImage(const std::string &url, int depth) {
    auto it = mImages.find(url);
    if (it != mImages.end())
        return it->second;
    if (ImagePtr cached = mSource.GetCachedImage(url))
        return mImages[url] = cached;
    ImagePtr result;
    if (auto bytes = Fetch(url)) {
        Image image = Image::Decode(*bytes);
        if (!image.Empty()) {
            result = std::make_shared<const Image>(std::move(image));
        } else if (depth < 2) {
            std::unique_ptr<Roblox::RobloxFile> file;
            if (Roblox::RobloxFile::Open(file, *bytes) == Roblox::FileResponse::Success && file) {
                for (Instance *inst : file->GetDescendants()) {
                    for (const char *prop : {"Texture", "ShirtTemplate", "PantsTemplate", "Graphic"}) {
                        const std::string inner = Props::Content(inst, {prop});
                        if (!inner.empty() && inner != url) {
                            result = GetImage(inner, depth + 1);
                            break;
                        }
                    }
                    if (result)
                        break;
                }
            }
        }
        if (result)
            mSource.PutCachedImage(url, result);
    }
    return mImages[url] = result;
}

std::shared_ptr<NoobWarrior::Roblox::RobloxFile> ResourceCache::GetModel(int64_t id) {
    auto it = mModels.find(id);
    if (it != mModels.end())
        return it->second;
    if (auto cached = mSource.GetCachedModel(id))
        return mModels[id] = cached;
    std::shared_ptr<Roblox::RobloxFile> result;
    if (auto bytes = FetchAsset(id)) {
        std::unique_ptr<Roblox::RobloxFile> file;
        if (Roblox::RobloxFile::Open(file, *bytes) == Roblox::FileResponse::Success && file) {
            result = std::move(file);
            mSource.PutCachedModel(id, result);
        }
    }
    return mModels[id] = result;
}

ImagePtr ResourceCache::GetSurfaceTexture(int section) {
    if (section < 0 || section > 3)
        return nullptr;
    if (!mSurfacesLoaded) {
        mSurfacesLoaded = true;
        const bool lit = GetSurfaceNormal(0) != nullptr;
        static const char *const kStudKeys[4] = {
            "rbxasset://__surface_0", "rbxasset://__surface_1",
            "rbxasset://__surface_2", "rbxasset://__surface_3"
        };
        static const char *const kDiffuseKeys[4] = {
            "rbxasset://__surface_diffuse_0", "rbxasset://__surface_diffuse_1",
            "rbxasset://__surface_diffuse_2", "rbxasset://__surface_diffuse_3"
        };
        const char *const *kCacheKeys = lit ? kDiffuseKeys : kStudKeys;
        if (ImagePtr cached = mSource.GetCachedImage(kCacheKeys[0])) {
            mSurfaces[0] = cached;
            for (int i = 1; i < 4; ++i)
                mSurfaces[i] = mSource.GetCachedImage(kCacheKeys[i]);
            if (mSurfaces[1] && mSurfaces[2] && mSurfaces[3])
                return mSurfaces[section];
        }
        Image atlas;
        if (auto bytes = mSource.FetchEngineContent(lit ? "PlatformContent/pc/textures/plastic/diffuse.dds"
                                                        : "PlatformContent/pc/textures/studs.dds"))
            atlas = Image::Decode(*bytes);
        if (atlas.Width == 128 && atlas.Height == 2048) {
            for (int i = 0; i < 4; ++i) {
                Image part(128, 512);
                std::copy_n(atlas.At(0, i * 512), part.Pixels.size(), part.Pixels.data());
                mSurfaces[i] = std::make_shared<const Image>(std::move(part));
                mSource.PutCachedImage(kCacheKeys[i], mSurfaces[i]);
            }
        }
    }
    return mSurfaces[section];
}

ImagePtr ResourceCache::GetSurfaceNormal(int section) {
    if (section < 0 || section > 3)
        return nullptr;
    if (!mSurfaceNormalsLoaded) {
        mSurfaceNormalsLoaded = true;
        static const char *const kCacheKeys[4] = {
            "rbxasset://__surface_normal_0", "rbxasset://__surface_normal_1",
            "rbxasset://__surface_normal_2", "rbxasset://__surface_normal_3"
        };
        bool cached = true;
        for (int i = 0; i < 4; ++i)
            cached = (mSurfaceNormals[i] = mSource.GetCachedImage(kCacheKeys[i])) != nullptr && cached;
        if (!cached) {
            Image atlas;
            if (auto bytes = mSource.FetchEngineContent("PlatformContent/pc/textures/plastic/normal.dds"))
                atlas = Image::Decode(*bytes);
            if (atlas.Width == 128 && atlas.Height == 2048) {
                for (int i = 0; i < 4; ++i) {
                    Image part(128, 512);
                    std::copy_n(atlas.At(0, i * 512), part.Pixels.size(), part.Pixels.data());
                    mSurfaceNormals[i] = std::make_shared<const Image>(std::move(part));
                    mSource.PutCachedImage(kCacheKeys[i], mSurfaceNormals[i]);
                }
            } else {
                mSurfaceNormals = {};
            }
        }
    }
    return mSurfaceNormals[section];
}

ImagePtr ResourceCache::GetPlasticDetailNormal() {
    if (!mPlasticDetail) {
        static const char *const kKey = "rbxasset://__plastic_detail_normal";
        ImagePtr image = mSource.GetCachedImage(kKey);
        if (!image)
            if (auto bytes = mSource.FetchEngineContent("PlatformContent/pc/textures/plastic/normaldetail.dds")) {
                Image decoded = Image::Decode(*bytes);
                if (!decoded.Empty()) {
                    image = std::make_shared<const Image>(std::move(decoded));
                    mSource.PutCachedImage(kKey, image);
                }
            }
        mPlasticDetail = image;
    }
    return *mPlasticDetail;
}

// ---------------------------------------------------------------------------------------------
// Reading parts

namespace {
// Enum.PartType
constexpr uint32_t kShapeBall = 0, kShapeCylinder = 2, kShapeWedge = 3, kShapeCornerWedge = 4;
// Enum.Material
constexpr uint32_t kMaterialNeon = 288, kMaterialGlass = 1568, kMaterialForceField = 1584;

const char *const kNonPartClasses[] = {"Terrain", "NegateOperation", "Camera"};

// The engine's bevelled R6 body meshes are boxes of these sizes with every edge bevelled this much.
constexpr float kR6Bevel = 0.065f;

Vector3 R6BodyAuthoredSize(PartDescription::BodyPart part) {
    return part == PartDescription::BodyPart::Torso ? Vector3(2, 2, 1) : Vector3(1, 2, 1);
}

MeshPtr R6BodyMesh(PartDescription::BodyPart part) {
    static const MeshPtr torso = std::make_shared<const Mesh>(Meshes::RoundedBox({2, 2, 1}, kR6Bevel, {}));
    static const MeshPtr limb = std::make_shared<const Mesh>(Meshes::RoundedBox({1, 2, 1}, kR6Bevel, {}));
    return part == PartDescription::BodyPart::Torso ? torso : limb;
}

Color3 ColorOf(Instance *inst) {
    if (auto c = Props::Color3uint8(inst, "Color3uint8"))
        return *c;
    if (auto n = Props::Int(inst, {"BrickColor", "brickColor"})) {
        const int packed = Roblox::BrickColor::PackedRgbForNumber(static_cast<int>(*n));
        if (packed >= 0)
            return Color3::FromHex(packed);
    }
    if (auto c = Props::Color(inst, {"Color"}))
        return *c;
    return Color3::FromRGB(163, 162, 165);
}

bool HasChildMesh(Instance *inst, PartDescription &out) {
    for (Instance *child : inst->GetChildren()) {
        const std::string &cls = child->ClassName;
        if (cls == "SpecialMesh" || cls == "FileMesh") {
            out.Mesh = PartDescription::MeshKind::Special;
            out.SpecialMeshType = static_cast<int>(Props::Int(child, {"MeshType"}).value_or(cls == "FileMesh" ? 5 : 6));
        } else if (cls == "BlockMesh") {
            out.Mesh = PartDescription::MeshKind::Block;
        } else if (cls == "CylinderMesh") {
            out.Mesh = PartDescription::MeshKind::Cylinder;
        } else {
            continue;
        }
        out.MeshId = Props::Content(child, {"MeshId", "MeshID"});
        out.TextureId = Props::Content(child, {"TextureId", "TextureID"});
        out.MeshScale = Props::Vec3(child, {"Scale"}).value_or(Vector3(1, 1, 1));
        out.MeshOffset = Props::Vec3(child, {"Offset"}).value_or(Vector3());
        const Vector3 vc = Props::Vec3(child, {"VertexColor"}).value_or(Vector3(1, 1, 1));
        out.VertexColor = Color3(vc.X, vc.Y, vc.Z);
        return true;
    }
    return false;
}
}

bool SceneBuilder::IsPart(Instance *instance) {
    if (instance == nullptr)
        return false;
    for (const char *cls : kNonPartClasses)
        if (instance->ClassName == cls)
            return false;
    return instance->HasProperty("CFrame") && (instance->HasProperty("size") || instance->HasProperty("Size"));
}

bool SceneBuilder::DescribePart(Instance *inst, PartDescription &out) {
    if (!IsPart(inst))
        return false;
    out = {};
    out.Name = inst->Name;
    out.ClassName = inst->ClassName;
    out.CFrame = Props::GetCFrame(inst, "CFrame").value_or(CFrame());
    out.Size = Props::Vec3(inst, {"size", "Size"}).value_or(Vector3(4, 1, 2));
    out.Color = ColorOf(inst);
    out.Transparency = Props::Float(inst, {"Transparency"}).value_or(0.0f);
    out.Material = static_cast<uint32_t>(Props::Int(inst, {"Material"}).value_or(256));

    const std::string &cls = inst->ClassName;
    if (cls == "WedgePart") {
        out.Shape = PartShape::Wedge;
    } else if (cls == "CornerWedgePart") {
        out.Shape = PartShape::CornerWedge;
    } else if (auto shape = Props::Int(inst, {"shape", "Shape"})) {
        switch (static_cast<uint32_t>(*shape)) {
        case kShapeBall:        out.Shape = PartShape::Ball; break;
        case kShapeCylinder:    out.Shape = PartShape::Cylinder; break;
        case kShapeWedge:       out.Shape = PartShape::Wedge; break;
        case kShapeCornerWedge: out.Shape = PartShape::CornerWedge; break;
        default:                out.Shape = PartShape::Block; break;
        }
    }

    static const char *const kSurfaceProps[6] = {"RightSurface", "TopSurface", "BackSurface", "LeftSurface", "BottomSurface", "FrontSurface"};
    for (int f = 0; f < 6; ++f)
        out.Surfaces[f] = static_cast<uint8_t>(Props::Int(inst, {kSurfaceProps[f]}).value_or(0));

    if (cls == "MeshPart") {
        out.Mesh = PartDescription::MeshKind::MeshPart;
        out.MeshId = Props::Content(inst, {"MeshId", "MeshID", "MeshContent"});
        out.TextureId = Props::Content(inst, {"TextureID", "TextureId", "TextureContent"});
        if (out.TextureId.empty()) {
            for (Instance *child : inst->GetChildren()) {
                if (child->ClassName == "SurfaceAppearance") {
                    out.TextureId = Props::Content(child, {"ColorMap", "ColorMapContent"});
                    if (!out.TextureId.empty())
                        break;
                }
            }
        }
    } else {
        HasChildMesh(inst, out);
    }

    if (cls == "Part" && out.Shape == PartShape::Block && out.Mesh == PartDescription::MeshKind::None) {
        const bool torso = out.Name == "Torso";
        const bool limb = out.Name == "Left Arm" || out.Name == "Right Arm" || out.Name == "Left Leg" || out.Name == "Right Leg";
        Instance *parent = inst->GetParent();
        if ((torso || limb) && parent != nullptr && parent->ClassName == "Model")
            for (Instance *sibling : parent->GetChildren())
                if (sibling->ClassName == "Humanoid") {
                    out.R6Body = torso ? PartDescription::BodyPart::Torso : PartDescription::BodyPart::Limb;
                    break;
                }
    }

    for (Instance *child : inst->GetChildren()) {
        const bool isTexture = child->ClassName == "Texture";
        if (child->ClassName != "Decal" && !isTexture)
            continue;
        SurfaceDecal d;
        d.Texture = Props::Content(child, {"Texture", "TextureContent", "ColorMapContent"});
        if (d.Texture.empty())
            continue;
        d.Face = static_cast<BoxFace>(std::clamp<int64_t>(Props::Int(child, {"Face"}).value_or(5), 0, 5));
        d.Color = Props::Color(child, {"Color3"}).value_or(Color3());
        d.Transparency = Props::Float(child, {"Transparency"}).value_or(0.0f);
        if (isTexture) {
            d.Tiled = true;
            d.StudsPerTileU = std::max(0.01f, Props::Float(child, {"StudsPerTileU"}).value_or(2.0f));
            d.StudsPerTileV = std::max(0.01f, Props::Float(child, {"StudsPerTileV"}).value_or(2.0f));
            d.OffsetU = Props::Float(child, {"OffsetStudsU"}).value_or(0.0f);
            d.OffsetV = Props::Float(child, {"OffsetStudsV"}).value_or(0.0f);
        }
        out.Decals.push_back(std::move(d));
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Building

void SceneBuilder::AddTree(Instance *root) {
    if (root == nullptr)
        return;
    Instance *drawRoot = root;
    bool lit = false;
    for (Instance *child : root->GetChildren()) {
        if (child->ClassName == "Workspace") {
            drawRoot = child;
            for (Instance *ws : child->GetChildren())
                if (ws->ClassName == "Camera" && !mScene.SavedCamera) {
                    if (auto cf = Props::GetCFrame(ws, "CFrame")) {
                        Camera cam;
                        cam.CFrame = *cf;
                        cam.FieldOfView = std::clamp(Props::Float(ws, {"FieldOfView"}).value_or(70.0f), 1.0f, 120.0f);
                        mScene.SavedCamera = cam;
                    }
                }
        } else if (child->ClassName == "Lighting") {
            ApplyLighting(child);
            lit = true;
        } else if (child->ClassName == "MaterialService") {
            if (const Roblox::Property *p = Props::Find(child, {"Use2022Materials"}))
                if (auto v = p->CastValue<bool>())
                    mUse2022Materials = *v;
        }
    }
    if (drawRoot != root) {
        // A place: lit and set against the sky, not a transparent cut-out.
        mScene.Background.Transparent = false;
        if (!lit)
            ApplyLighting(nullptr);
    }

    // The pivot decides which way the thumbnail camera looks. A character's root part says where
    // it faces far more reliably than WorldPivotData, which is often left at identity on models
    // turned to face +Z (Roblox's own thumbnail mannequins are).
    std::optional<CFrame> pivot, rootPivot, firstPart;
    for (Instance *candidate : {drawRoot, root})
        if (Roblox::Property *p = candidate->GetProperty("WorldPivotData"); p && !pivot)
            if (const auto *v = p->CastValue<std::optional<DT::CFrame>>(); v && v->has_value())
                pivot = CFrame::FromComponents((*v)->Components);

    std::vector<Instance *> stack {drawRoot};
    while (!stack.empty()) {
        Instance *inst = stack.back();
        stack.pop_back();
        PartDescription part;
        if (DescribePart(inst, part)) {
            if (!rootPivot && (part.Name == "HumanoidRootPart" || part.Name == "Torso" || part.Name == "UpperTorso"))
                rootPivot = part.CFrame;
            if (!firstPart)
                firstPart = part.CFrame;
            AddPart(part);
        }
        const std::vector<Instance *> children = inst->GetChildren();
        // Reversed so siblings are drawn in file order.
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            stack.push_back(*it);
    }
    if (rootPivot)
        mScene.Pivot = *rootPivot;
    else if (pivot)
        mScene.Pivot = *pivot;
    else if (firstPart)
        mScene.Pivot = *firstPart;
}

namespace {
struct ColorKey {
    float Seconds;
    Color3 Color;
};

Color3 Grey(float v) {
    return {v, v, v};
}

Color3 SampleKeys(const ColorKey *keys, size_t count, float seconds) {
    if (seconds <= keys[0].Seconds)
        return keys[0].Color;
    for (size_t i = 1; i < count; ++i)
        if (seconds <= keys[i].Seconds)
            return keys[i - 1].Color.Lerp(keys[i].Color, (seconds - keys[i - 1].Seconds) / (keys[i].Seconds - keys[i - 1].Seconds));
    return keys[count - 1].Color;
}

Color3 Squared(const Color3 &c) {
    return c * c;
}

Color3 MaxColor(const Color3 &a, const Color3 &b) {
    return {std::max(a.R, b.R), std::max(a.G, b.G), std::max(a.B, b.B)};
}

float Length(const Color3 &c) {
    return std::sqrt(c.R * c.R + c.G * c.G + c.B * c.B);
}

Color3 ApplyColorShift(const Color3 &light, const Color3 &base, const Color3 &shift, float diffuseScale) {
    const float magnitude = Length(light);
    const Color3 difference = shift + Grey(-(shift.R + shift.G + shift.B) * 0.3333f);
    const Color3 shifted = light + difference * magnitude;
    const Color3 environment = base + (shift * magnitude + base * -1.0f) * Length(difference);
    return shifted + (environment + shifted * -1.0f) * diffuseScale;
}

struct SkyColors {
    Color3 Light, Top, Horizon;
};

SkyColors GetSkyColors(float seconds, float e) {
    const ColorKey light[] {
        {0, Grey(0.2f)}, {18000, Grey(0.1f)}, {21600, Grey(0.0f)}, {22050, Color3(0.6f, 0.6f, 0.0f)}, {23400, Grey(0.75f)},
        {63000, Grey(0.75f)}, {63900, Color3(0.1f, 0.1f, 0.075f)}, {64800, Color3(0.1f, 0.05f, 0.05f)}, {66600, Grey(0.1f)},
        {86400, Grey(0.2f)},
    };
    const float night = 0.1f * e;
    const ColorKey top[] {
        {0, Grey(0.2f * e)}, {14400, Grey(night)}, {18000, Color3(night + 0.07f, night + 0.07f, night + 0.1f)},
        {19800, Color3(0.2f + night, 0.15f + night, night + 0.01f)}, {21600, Color3(0.2f + night, 0.15f + night, night + 0.01f)},
        {23400, Grey(1.0f)}, {63000, Grey(1.0f)}, {64800, Color3(0.4f + night, 0.2f + night, night + 0.05f)}, {66000, Grey(night)},
        {86400, Grey(0.2f * e)},
    };
    const ColorKey horizon[] {
        {0, Grey(night)}, {10800, Grey(0.2f * e)}, {14400, Color3(0.21f, 0.21f, 0.28f)}, {19800, Color3(0.4f, 0.3f, 0.3f)},
        {21600, Color3(0.3f, 0.2f, 0.3f)}, {23400, Grey(1.0f)}, {63000, Grey(1.0f)}, {64800, Color3(0.4f, 0.3f, 0.2f)},
        {66000, Color3(0.3f, 0.2f, 0.3f)}, {72000, Color3(0.3f, 0.2f, 0.3f)}, {75600, Grey(0.2f * e)}, {86400, Grey(night)},
    };
    return {MaxColor(SampleKeys(light, std::size(light), seconds), Grey(0.35f * e)),
            SampleKeys(top, std::size(top), seconds), SampleKeys(horizon, std::size(horizon), seconds)};
}

Vector3 CelestialDirection(float clock, float latitude) {
    const float hourAngle = (clock - 6.0f) * 15.0f * kPi / 180.0f;
    const float tilt = (latitude - 23.5f) * kPi / 180.0f;
    return Vector3(std::cos(tilt) * std::cos(hourAngle), std::cos(tilt) * std::sin(hourAngle), std::sin(tilt)).Unit();
}

std::optional<bool> Bool(Instance *inst, const char *name) {
    if (const Roblox::Property *p = Props::Find(inst, {name}))
        if (auto v = p->CastValue<bool>())
            return *v;
    return std::nullopt;
}

Color3 MeanSkyIrradiance(const std::array<ImagePtr, 6> &faces) {
    constexpr int kSize = 32;
    Color3 total = Grey(0.0f);
    for (const ImagePtr &face : faces) {
        if (!face || face->Empty())
            return Grey(0.0f);
        const Image small = face->Resized(kSize, kSize);
        const float texel = 2.0f / kSize;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) {
                const float s = (x + 0.5f) * texel - 1.0f, t = (y + 0.5f) * texel - 1.0f;
                const float lengthSquared = 1.0f + s * s + t * t;
                const float length = std::sqrt(lengthSquared);
                const float solidAngle = texel * texel / (lengthSquared * length);
                const float axes = (1.0f + std::abs(s) + std::abs(t)) / length;
                const uint8_t *p = small.At(x, y);
                const Color3 c = Color3::FromRGB(p[0], p[1], p[2]);
                total = total + Squared(c) * (solidAngle * axes);
            }
    }
    return total * (1.0f / (kPi * 6.0f));
}
}

ImagePtr SceneBuilder::LoadSkyImage(const std::string &url, const char *fallback) {
    if (!url.empty())
        if (ImagePtr img = mResources.GetImage(url); img && !img->Empty())
            return img;
    const std::string rbxasset = "rbxasset://";
    if (url.starts_with(rbxasset + "textures/"))
        if (ImagePtr img = mResources.GetImage(rbxasset + "PlatformContent/pc/" + url.substr(rbxasset.size())); img && !img->Empty())
            return img;
    if (fallback != nullptr)
        if (ImagePtr img = mResources.GetImage(rbxasset + fallback); img && !img->Empty())
            return img;
    return nullptr;
}

void SceneBuilder::ApplyLighting(Instance *lighting) {
    Lighting &l = mScene.Lighting;
    l.FollowsCamera = false;
    l.Physical = true;

    float clock = 14.0f;
    if (auto t = Props::Float(lighting, {"ClockTime"})) {
        clock = *t;
    } else if (Roblox::Property *tod = lighting ? lighting->GetProperty("TimeOfDay") : nullptr) {
        if (const std::string *s = tod->CastValue<std::string>()) {
            int h = 14, m = 0, sec = 0;
            if (std::sscanf(s->c_str(), "%d:%d:%d", &h, &m, &sec) >= 1)
                clock = h + m / 60.0f + sec / 3600.0f;
        }
    }
    clock = std::fmod(std::fmod(clock, 24.0f) + 24.0f, 24.0f);
    const float seconds = clock * 3600.0f;
    const float latitude = Props::Float(lighting, {"GeographicLatitude"}).value_or(41.7333f);
    const float diffuseScale = std::clamp(Props::Float(lighting, {"EnvironmentDiffuseScale"}).value_or(0.0f), 0.0f, 1.0f);
    float brightness = std::max(0.0f, Props::Float(lighting, {"Brightness"}).value_or(1.0f));
    float exposure = Props::Float(lighting, {"ExposureCompensation"}).value_or(0.0f);

    ToneCurve tone;
    if (Props::Int(lighting, {"Technology"}).value_or(2) == 2) {
        const float b = std::clamp(brightness, 0.0f, 5.0f);
        brightness = b < 0.5f ? b * 1.4461137f
                              : 3.1352661f - 2.5746918f / std::pow(std::pow(b / 92.749222f, 3.400255f) + 1.0f, 3365850.0f);
        exposure = 0.0f;
        tone = ToneCurve::Retro();
    }
    Instance *skyInst = nullptr;
    if (lighting != nullptr)
        for (Instance *child : lighting->GetChildren()) {
            if (child->ClassName == "Sky" && skyInst == nullptr)
                skyInst = child;
            if (child->ClassName == "ColorGradingEffect" && Bool(child, "Enabled").value_or(true))
                tone = Props::Int(child, {"TonemapperPreset"}).value_or(0) == 1 ? ToneCurve::Retro() : ToneCurve {};
        }
    l.Tone = tone;
    l.Exposure = std::exp2(exposure);

    const Vector3 sunDir = CelestialDirection(clock, latitude);
    const Vector3 moonDir = CelestialDirection(clock + 12.0f, latitude);
    l.SunDirection = sunDir.Y > -0.3f ? sunDir : moonDir;

    const SkyColors colors = GetSkyColors(seconds, diffuseScale);
    const Color3 sun = Squared(colors.Light);
    const Color3 shiftTop = Squared(Props::Color(lighting, {"ColorShift_Top"}).value_or(Grey(0.0f)));
    const Color3 shiftBottom = Squared(Props::Color(lighting, {"ColorShift_Bottom"}).value_or(Grey(0.0f)));
    l.SunColor = ApplyColorShift(sun, sun, shiftTop, diffuseScale) * (0.9f * brightness);
    l.BackLight = ApplyColorShift(sun, Grey(0.0f), shiftBottom, diffuseScale) * (0.36f * brightness);

    const Color3 ambient = Squared(Props::Color(lighting, {"Ambient"}).value_or(Grey(0.5f)));
    const Color3 outdoorSquared = Squared(Props::Color(lighting, {"OutdoorAmbient"}).value_or(Grey(0.5f)));
    const Color3 outdoor = MaxColor(outdoorSquared + ambient * -1.0f, Grey(0.0f));

    auto sky = std::make_shared<Sky>();
    static const char *kFaceProps[6] = {"SkyboxFt", "SkyboxBk", "SkyboxUp", "SkyboxDn", "SkyboxRt", "SkyboxLf"};
    static const char *kFaceNames[6] = {"ft", "bk", "up", "dn", "rt", "lf"};
    for (int i = 0; i < 6; ++i) {
        std::string url = Props::Content(skyInst, {kFaceProps[i]});
        if (url.empty())
            url = std::string("rbxasset://textures/sky/sky512_") + kFaceNames[i] + ".tex";
        const std::string old = std::string("sky/null_plainsky512_") + kFaceNames[i] + ".jpg";
        sky->Faces[i] = LoadSkyImage(url, old.c_str());
    }
    const Vector3 orientation = Props::Vec3(skyInst, {"SkyboxOrientation"}).value_or(Vector3());
    const float rad = kPi / 180.0f;
    sky->ToSkybox = (Matrix3::RotationZ(orientation.Z * rad) * Matrix3::RotationX(orientation.X * rad)
                     * Matrix3::RotationY(orientation.Y * rad)).Transposed();

    Color3 skyLight = Grey(0.0f);
    if (diffuseScale >= 0.001f)
        skyLight = MeanSkyIrradiance(sky->Faces) * ((Squared(colors.Top) + Squared(colors.Horizon)) * (0.5f * diffuseScale));
    l.Ambient = ambient + outdoor + skyLight;

    sky->Top = colors.Top;
    sky->Horizon = colors.Horizon;
    sky->Exposure = l.Exposure;
    sky->Tone = tone;
    if (Bool(skyInst, "CelestialBodiesShown").value_or(true)) {
        const auto halfSize = [](float degrees) { return std::tan(std::clamp(degrees, 0.0f, 60.0f) * kPi / 360.0f); };
        std::string sunUrl = Props::Content(skyInst, {"SunTextureId"});
        std::string moonUrl = Props::Content(skyInst, {"MoonTextureId"});
        sky->Sun.Texture = LoadSkyImage(sunUrl.empty() ? "rbxasset://sky/sun.jpg" : sunUrl, nullptr);
        sky->Moon.Texture = LoadSkyImage(moonUrl.empty() ? "rbxasset://sky/moon.jpg" : moonUrl, nullptr);
        sky->Sun.Direction = sunDir;
        sky->Moon.Direction = moonDir;
        sky->Sun.HalfSize = halfSize(Props::Float(skyInst, {"SunAngularSize"}).value_or(21.0f));
        sky->Moon.HalfSize = halfSize(Props::Float(skyInst, {"MoonAngularSize"}).value_or(11.0f));
        sky->Sun.Tint = std::clamp((sunDir.Y + 0.1f) * 10.0f, 0.0f, 1.0f) * 0.8f;
        sky->Moon.Tint = std::min(1.0f, 1.0f - colors.Top.G + 0.1f);
        sky->StarCount = static_cast<int>(std::clamp<int64_t>(Props::Int(skyInst, {"StarCount"}).value_or(3000), 0, 5000));
        sky->StarMode = moonDir.Y <= -0.3f ? 3 : moonDir.Y <= -0.1f ? 2 : moonDir.Y <= 0.2f ? 1 : 0;
    }
    mScene.Background.Sky = std::move(sky);
}

namespace {
struct MaterialPacks {
    uint32_t Material;
    uint64_t Pack;
    float TileStuds;
    uint64_t Detail;
    float DetailFrequency, DetailStrength;
    uint64_t Pack2022;
    uint64_t Detail2022;
    float DetailFrequency2022, DetailStrength2022;
};

constexpr float kConcreteFabricTile = 20.0f / 3.0f;
constexpr uint64_t kGenericDetail = 9438453972;

constexpr MaterialPacks kMaterialPacks[] {
    {512, 7547303225, 5.0f, 7547298786, 7.0f, 0.6f, 9920625499, 9439649548, 7.0f, 0.1f},
    {528, 7547332968, 8.0f, 0, 0, 0, 9920626896, 0, 0, 0},
    {784, 7547177270, 10.0f, 0, 0, 0, 9873292869, 0, 0, 0},
    {788, 9873270487, 8.0f, 9438413638, 15.0f, 0.15f, 9920482224, 9438413638, 15.0f, 0.15f},
    {800, 7547298114, 10.0f, 7547298323, 5.0f, 1.0f, 9920600052, 9439613006, 5.0f, 1.0f},
    {804, 9438582231, 8.0f, 0, 0, 0, 9920485426, 0, 0, 0},
    {816, 7546653951, kConcreteFabricTile, 7546654144, 10.0f, 1.0f, 9920484334, kGenericDetail, 10.0f, 0.1f},
    {820, 9873289812, 8.0f, 0, 0, 0, 9920561624, 0, 0, 0},
    {832, 7547164710, 10.0f, 0, 0, 0, 9920550720, 0, 0, 0},
    {836, 9873322398, 8.0f, 0, 0, 0, 9920580094, 0, 0, 0},
    {848, 7546650097, 8.0f, 0, 0, 0, 9920482992, 0, 0, 0},
    {864, 7547291361, 10.0f, 0, 0, 0, 9920581197, kGenericDetail, 6.0f, 1.5f},
    {880, 7546652947, 14.8f, 0, 0, 0, 9919719550, 0, 0, 0},
    {896, 9873515198, 8.0f, 0, 0, 0, 10129366149, 0, 0, 0},
    {912, 9873521380, 8.0f, 0, 0, 0, 9920596353, 0, 0, 0},
    {1040, 7547184629, 10.0f, 0, 0, 0, 9920589512, 0, 0, 0},
    {1056, 7547162198, 5.0f, 0, 0, 0, 10237721036, 0, 0, 0},
    {1072, 7546645012, 10.0f, 0, 0, 0, 9873266399, 0, 0, 0},
    {1088, 7547288171, 5.0f, 0, 0, 0, 9920574966, 0, 0, 0},
    {1280, 7547169285, 10.25f, 0, 0, 0, 9920552044, 0, 0, 0},
    {1284, 9873288083, 8.0f, 0, 0, 0, 9920558145, 0, 0, 0},
    {1296, 7547295153, 10.0f, 0, 0, 0, 9920591862, 0, 0, 0},
    {1312, 7547101130, kConcreteFabricTile, 0, 0, 0, 9920517963, kGenericDetail, 0.1f, 0.1f},
    {1328, 9439632387, 8.0f, 0, 0, 0, 9920620451, 0, 0, 0},
    {1344, 9873319819, 8.0f, 0, 0, 0, 9920578676, 0, 0, 0},
    {1360, 9439044431, 8.0f, 0, 0, 0, 9920554695, 0, 0, 0},
    {1376, 9873267379, 8.0f, 9438410548, 7.0f, 0.6f, 9930003180, 9438410548, 7.0f, 0.6f},
    {1392, 9439566986, 8.0f, 0, 0, 0, 9920590478, 0, 0, 0},
    {1536, 7547171356, 10.0f, 0, 0, 0, 9920556429, 0, 0, 0},
    {1552, 9438851661, 8.0f, 0, 0, 0, 9920518995, 0, 0, 0},
    {1568, 7547304948, 4.0f, 0, 0, 0, 9873284556, 0, 0, 0},
    {2304, 14108654559, 8.0f, 0, 0, 0, 14108654559, 0, 0, 0},
    {2305, 14108663921, 8.0f, 0, 0, 0, 14108663921, 0, 0, 0},
    {2306, 17429458668, 8.0f, 0, 0, 0, 17429458668, 0, 0, 0},
    {2307, 18147685875, 8.0f, 0, 0, 0, 18147685875, 0, 0, 0},
    {2308, 91579661064923, 8.0f, 0, 0, 0, 91579661064923, 0, 0, 0},
    {2309, 14108671010, 8.0f, 0, 0, 0, 14108671010, 0, 0, 0},
    {2310, 14108672569, 8.0f, 0, 0, 0, 14108672569, 0, 0, 0},
    {2311, 14108675388, 8.0f, 0, 0, 0, 14108675388, 0, 0, 0},
};

constexpr uint32_t kMaterialPlastic = 256;
constexpr float kPlasticDetailTileStuds = 0.77f;
}

ImagePtr SceneBuilder::TexturePackNormal(uint64_t packId) {
    if (packId == 0)
        return nullptr;
    const std::optional<Bytes> bytes = mResources.FetchAsset(static_cast<int64_t>(packId));
    if (!bytes || bytes->empty())
        return nullptr;
    pugi::xml_document doc;
    if (!doc.load_buffer(bytes->data(), bytes->size()))
        return nullptr;
    const pugi::xml_node root = doc.child("roblox");
    if (!root || !root.child("texturepack_version"))
        return nullptr;
    const std::string id = root.child("normal").text().as_string();
    if (id.empty())
        return nullptr;
    ImagePtr image = mResources.GetImage(id.find("://") != std::string::npos ? id : "rbxassetid://" + id);
    return image && !image->Empty() ? image : nullptr;
}

std::shared_ptr<const NormalMapping> SceneBuilder::MaterialNormals(uint32_t material) {
    if (auto it = mMaterialNormals.find(material); it != mMaterialNormals.end())
        return it->second;
    std::shared_ptr<NormalMapping> mapping;
    if (material == kMaterialPlastic) {
        if (mScene.Lighting.Physical)
            if (ImagePtr detail = mResources.GetPlasticDetailNormal()) {
                mapping = std::make_shared<NormalMapping>();
                mapping->Encoding = NormalEncoding::AlphaGreen;
                mapping->Planar = true;
                mapping->Detail = detail;
                mapping->DetailStrength = 0.5f;
                mapping->DetailScale = {1.0f / kPlasticDetailTileStuds, 1.0f / kPlasticDetailTileStuds};
            }
    } else {
        for (const MaterialPacks &packs : kMaterialPacks) {
            if (packs.Material != material)
                continue;
            const float tile = mUse2022Materials ? 8.0f : packs.TileStuds;
            ImagePtr map = TexturePackNormal(mUse2022Materials ? packs.Pack2022 : packs.Pack);
            if (!map)
                break;
            mapping = std::make_shared<NormalMapping>();
            mapping->Encoding = NormalEncoding::RedGreen;
            mapping->Planar = true;
            mapping->Map = map;
            mapping->MapScale = {1.0f / tile, 1.0f / tile};
            const uint64_t detail = mUse2022Materials ? packs.Detail2022 : packs.Detail;
            if (ImagePtr detailMap = TexturePackNormal(detail)) {
                const float frequency = mUse2022Materials ? packs.DetailFrequency2022 : packs.DetailFrequency;
                mapping->Detail = detailMap;
                mapping->DetailStrength = mUse2022Materials ? packs.DetailStrength2022 : packs.DetailStrength;
                mapping->DetailScale = {-frequency / tile, -frequency / tile};
            }
            break;
        }
    }
    return mMaterialNormals[material] = mapping;
}

void SceneBuilder::AddPart(const PartDescription &part) {
    if (part.Transparency >= 0.999f) {
        // Invisible parts can still carry visible decals.
        if (part.Decals.empty())
            return;
    }

    Material mat;
    mat.Color = part.Color;
    mat.Transparency = part.Transparency;
    mat.Unlit = part.Material == kMaterialNeon;
    if (part.Material == kMaterialForceField)
        mat.Transparency = std::max(mat.Transparency, 0.6f);
    else if (part.Material == kMaterialGlass)
        mat.Transparency = std::max(mat.Transparency, std::min(0.3f + part.Transparency, 0.95f));

    if (!mat.Unlit)
        if (std::shared_ptr<const NormalMapping> normals = MaterialNormals(part.Material)) {
            auto placed = std::make_shared<NormalMapping>(*normals);
            placed->Frame = part.CFrame;
            mat.Normals = std::move(placed);
        }

    MeshPtr mesh;
    Matrix4 meshToPart = Matrix4::Scale(part.Size);
    bool surfaced = false; // the block's faces were already drawn one by one
    const Vector3 &s = part.Size;

    switch (part.Mesh) {
    case PartDescription::MeshKind::MeshPart:
        mesh = part.MeshId.empty() ? nullptr : mResources.GetMesh(part.MeshId);
        if (mesh && mesh->Bounds.Valid()) {
            // A MeshPart stretches its mesh's bounding box to Size, centred on the part.
            const Vector3 b = mesh->Bounds.Size();
            const Vector3 scale(b.X > 1e-6f ? s.X / b.X : 1, b.Y > 1e-6f ? s.Y / b.Y : 1, b.Z > 1e-6f ? s.Z / b.Z : 1);
            meshToPart = Matrix4::Scale(scale) * Matrix4::Translation(-mesh->Bounds.Center());
        }
        if (!part.TextureId.empty()) {
            mat.Texture = mResources.GetImage(part.TextureId);
            mat.Mode = TextureMode::Overlay;
        }
        break;
    case PartDescription::MeshKind::Special: {
        const Vector3 &sc = part.MeshScale;
        switch (part.SpecialMeshType) {
        case 0: {
            const Vector3 st = s * sc;
            const float diameter = std::min(st.X, st.Z), width = std::max(st.X, st.Z);
            if (st.Y > 2.8284271f * width) {
                mesh = Meshes::CylinderY();
                meshToPart = Matrix4::Scale({diameter, st.Y, diameter});
            } else {
                const float headWidth = 2.0f * 0.48125f * diameter;
                mesh = Meshes::Head();
                meshToPart = Matrix4::Scale({headWidth, 2.0f * 0.48125f * st.Y, headWidth});
            }
            break;
        }
        case 2: case 7: case 9: case 10: mesh = Meshes::Wedge(); meshToPart = Matrix4::Scale(s * sc); break;
        case 3: mesh = Meshes::Sphere(); meshToPart = Matrix4::Scale(s * sc); break;
        case 4: mesh = Meshes::CylinderY(); meshToPart = Matrix4::Scale(s * sc); break;
        case 8: case 11: mesh = Meshes::CornerWedge(); meshToPart = Matrix4::Scale(s * sc); break;
        case 5: // FileMesh: mesh units are studs, Scale multiplies them directly
            mesh = part.MeshId.empty() ? nullptr : mResources.GetMesh(part.MeshId);
            meshToPart = Matrix4::Scale(sc);
            break;
        default: mesh = Meshes::Box(); meshToPart = Matrix4::Scale(s * sc); break;
        }
        meshToPart = Matrix4::Translation(part.MeshOffset) * meshToPart;
        if (!part.TextureId.empty()) {
            if ((mat.Texture = mResources.GetImage(part.TextureId))) {
                mat.Mode = TextureMode::Multiply;
                mat.Color = part.VertexColor;
            }
        } else if (part.SpecialMeshType == 5) {
            mat.Color = part.Color * part.VertexColor;
        }
        break;
    }
    case PartDescription::MeshKind::Block:
        mesh = Meshes::Box();
        meshToPart = Matrix4::Translation(part.MeshOffset) * Matrix4::Scale(s * part.MeshScale);
        break;
    case PartDescription::MeshKind::Cylinder:
        mesh = Meshes::CylinderY();
        meshToPart = Matrix4::Translation(part.MeshOffset) * Matrix4::Scale(s * part.MeshScale);
        break;
    case PartDescription::MeshKind::None:
        switch (part.Shape) {
        case PartShape::Ball: {
            const float d = std::min({s.X, s.Y, s.Z});
            mesh = Meshes::Sphere();
            meshToPart = Matrix4::Scale({d, d, d});
            break;
        }
        case PartShape::Cylinder: {
            const float d = std::min(s.Y, s.Z);
            mesh = Meshes::CylinderX();
            meshToPart = Matrix4::Scale({s.X, d, d});
            break;
        }
        case PartShape::Wedge:       mesh = Meshes::Wedge(); break;
        case PartShape::CornerWedge: mesh = Meshes::CornerWedge(); break;
        default:
            if (part.R6Body != PartDescription::BodyPart::None) {
                const Vector3 authored = R6BodyAuthoredSize(part.R6Body);
                mesh = R6BodyMesh(part.R6Body);
                meshToPart = Matrix4::Scale({s.X / authored.X, s.Y / authored.Y, s.Z / authored.Z});
            } else {
                mesh = Meshes::Box();
                if (part.ClassName != "TrussPart" && AddSurfacedBlock(part, mat))
                    surfaced = true;
            }
            break;
        }
        break;
    }

    if (part.OverlayTexture && !mat.Texture) {
        mat.Texture = part.OverlayTexture;
        mat.Mode = TextureMode::Overlay;
        mat.Color = part.Color;
    }

    // A mesh that failed to load would leave a hole; Roblox shows nothing either, so skip it.
    if (!mesh) {
        ++mSkipped;
        return;
    }

    const Matrix4 partWorld = Matrix4::FromCFrame(part.CFrame);
    if (part.Transparency < 0.999f && !surfaced)
        mScene.Items.push_back({mesh, partWorld * meshToPart, mat});
    AddHingeMarkers(part);
    for (const SurfaceDecal &decal : part.Decals)
        AddProjectedDecal(mesh, meshToPart, part.CFrame, decal);
}

void SceneBuilder::AddTexturedBox(const CFrame &cframe, const Vector3 &size, const std::array<UvRect, 6> &faces,
                                  const Material &material, PartDescription::BodyPart bevel) {
    if (bevel == PartDescription::BodyPart::None) {
        auto mesh = std::make_shared<const Mesh>(Meshes::BoxWithUvs(faces));
        mScene.Items.push_back({mesh, Matrix4::FromCFrame(cframe, size), material});
        return;
    }
    const Vector3 authored = R6BodyAuthoredSize(bevel);
    auto mesh = std::make_shared<const Mesh>(Meshes::RoundedBox(authored, kR6Bevel, faces));
    mScene.Items.push_back({mesh, Matrix4::FromCFrame(cframe, {size.X / authored.X, size.Y / authored.Y, size.Z / authored.Z}), material});
}

void SceneBuilder::AddHingeMarkers(const PartDescription &part) {
    if (part.R6Body != PartDescription::BodyPart::None)
        return;
    for (int f = 0; f < 6; ++f) {
        const uint8_t type = part.Surfaces[f];
        if (type != 6 && type != 7 && type != 8)
            continue;
        Vector3 n, right, up;
        Meshes::FaceBasis(static_cast<BoxFace>(f), n, right, up);
        // A frame whose +Y points out of the face.
        Matrix3 rotation;
        const Vector3 z = right.Cross(n);
        rotation.M = {right.X, n.X, z.X, right.Y, n.Y, z.Y, right.Z, n.Z, z.Z};
        const Vector3 faceCenter = n * (std::abs(n.Dot(part.Size)) * 0.5f);
        const CFrame frame = part.CFrame * CFrame(rotation, faceCenter);

        Material peg;
        peg.Color = Color3(1, 1, 0);
        mScene.Items.push_back({Meshes::CylinderY(), Matrix4::FromCFrame(frame, {0.4f, 1.0f, 0.4f}), peg});
        if (type != 6) {
            Material disc;
            disc.Color = Color3(0.5f, 0.5f, 0.5f);
            mScene.Items.push_back({Meshes::CylinderY(), Matrix4::FromCFrame(frame, {0.8f, 0.3f, 0.8f}), disc});
        }
    }
}

bool SceneBuilder::AddSurfacedBlock(const PartDescription &part, const Material &mat) {
    // Enum.SurfaceType -> section of the surface atlas.
    auto section = [](uint8_t type) {
        switch (type) {
        case 3: return 0;         // Studs
        case 1: case 2: return 1; // Glue, Weld
        case 4: return 2;         // Inlet
        case 5: return 3;         // Universal
        default: return -1;       // Smooth, hinges and motors
        }
    };
    if (std::none_of(part.Surfaces.begin(), part.Surfaces.end(), [&](uint8_t t) { return section(t) >= 0; }))
        return false;
    if (!mResources.GetSurfaceTexture(0))
        return false;
    if (part.Transparency >= 0.999f)
        return true;

    const Matrix4 world = Matrix4::FromCFrame(part.CFrame, part.Size);
    for (int f = 0; f < 6; ++f) {
        Vector3 n, right, up;
        Meshes::FaceBasis(static_cast<BoxFace>(f), n, right, up);
        const int sec = section(part.Surfaces[f]);
        UvRect uv {};
        Material faceMat = mat;
        if (sec >= 0) {
            if (ImagePtr atlas = mResources.GetSurfaceTexture(sec)) {
                // A section is 2 studs wide and 8 tall, so a face spans size/2 by size/8 of it.
                const float w = std::abs(part.Size.Dot(right)), h = std::abs(part.Size.Dot(up));
                uv = {0, 0, w / 2.0f, h / 8.0f};
                faceMat.Texture = atlas;
                faceMat.Mode = TextureMode::Surface;
                faceMat.Tile = true;
                if (ImagePtr normal = mResources.GetSurfaceNormal(sec)) {
                    auto studs = std::make_shared<NormalMapping>();
                    studs->Encoding = NormalEncoding::AlphaGreen;
                    studs->Map = normal;
                    studs->Tangent = right;
                    studs->FaceStuds = {2.0f, 8.0f};
                    studs->MapScale = {0.5f, 0.125f};
                    if (mat.Normals && mat.Normals->Encoding == NormalEncoding::AlphaGreen && mat.Normals->Detail) {
                        studs->Detail = mat.Normals->Detail;
                        studs->DetailStrength = mat.Normals->DetailStrength;
                        studs->DetailScale = mat.Normals->DetailScale;
                    }
                    faceMat.Normals = std::move(studs);
                }
            }
        }
        const Vector3 c = n * 0.5f, hr = right * 0.5f, hu = up * 0.5f;
        Mesh face;
        face.Vertices = {
            {c - hr + hu, n, {uv.U0, uv.V0}},
            {c + hr + hu, n, {uv.U1, uv.V0}},
            {c + hr - hu, n, {uv.U1, uv.V1}},
            {c - hr - hu, n, {uv.U0, uv.V1}},
        };
        face.Indices = {0, 3, 2, 0, 2, 1};
        face.ComputeBounds();
        mScene.Items.push_back({std::make_shared<const Mesh>(std::move(face)), world, faceMat});
    }
    return true;
}

void SceneBuilder::AddProjectedDecal(const MeshPtr &mesh, const Matrix4 &meshToPart, const CFrame &partCFrame,
                                     const SurfaceDecal &decal) {
    if (!mesh || decal.Transparency >= 0.999f)
        return;
    ImagePtr texture = decal.Image ? decal.Image : mResources.GetImage(decal.Texture);
    if (!texture)
        return;

    Vector3 normal, right, up;
    Meshes::FaceBasis(decal.Face, normal, right, up);

    // The decal spans the mesh's extent on that face, in part space.
    Region3 local;
    for (int i = 0; i < 8; ++i) {
        const Region3 &b = mesh->Bounds;
        local.Add(meshToPart.PointToWorldSpace({(i & 1) ? b.Max.X : b.Min.X, (i & 2) ? b.Max.Y : b.Min.Y, (i & 4) ? b.Max.Z : b.Min.Z}));
    }
    const Vector3 extent = local.Size();
    const Vector3 center = local.Center();
    const float width = std::max(std::abs(extent.Dot(right)), 1e-4f);
    const float height = std::max(std::abs(extent.Dot(up)), 1e-4f);

    const Matrix3 normalMatrix = meshToPart.NormalMatrix();
    Mesh projected;
    for (size_t f = 0; f + 2 < mesh->Indices.size(); f += 3) {
        Vertex tri[3];
        Vector3 faceNormal;
        for (int k = 0; k < 3; ++k) {
            const Vertex &src = mesh->Vertices[mesh->Indices[f + k]];
            tri[k] = src;
            tri[k].Pos = meshToPart.PointToWorldSpace(src.Pos);
            tri[k].Normal = (normalMatrix * src.Normal).Unit();
            faceNormal += tri[k].Normal;
        }
        if (faceNormal.Unit().Dot(normal) < 0.2f)
            continue;
        for (Vertex &v : tri) {
            const Vector3 rel = v.Pos - center;
            float u = rel.Dot(right) / width + 0.5f;
            float vv = 0.5f - rel.Dot(up) / height;
            if (decal.Tiled) {
                u = (rel.Dot(right) + width * 0.5f) / decal.StudsPerTileU;
                vv = (height * 0.5f - rel.Dot(up)) / decal.StudsPerTileV;
            }
            v.Uv = {u, vv};
            v.Rgba = {255, 255, 255, 255};
            // Lifted off the surface so it doesn't fight the part for depth.
            v.Pos = v.Pos + v.Normal * 0.01f;
            const uint32_t index = static_cast<uint32_t>(projected.Vertices.size());
            projected.Vertices.push_back(v);
            projected.Indices.push_back(index);
        }
    }
    if (projected.Empty())
        return;
    projected.ComputeBounds();

    Material mat;
    mat.Color = decal.Color;
    mat.Transparency = decal.Transparency;
    mat.Texture = texture;
    mat.Mode = TextureMode::Decal;
    if (decal.Tiled) {
        mat.Tile = true;
        mat.UvOffset = {decal.OffsetU / decal.StudsPerTileU, decal.OffsetV / decal.StudsPerTileV};
    }
    mScene.Items.push_back({std::make_shared<const Mesh>(std::move(projected)), Matrix4::FromCFrame(partCFrame), mat});
}
