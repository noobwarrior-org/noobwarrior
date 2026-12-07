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
        static const char *const kCacheKeys[4] = {
            "rbxasset://__surface_0", "rbxasset://__surface_1",
            "rbxasset://__surface_2", "rbxasset://__surface_3"
        };
        if (ImagePtr cached = mSource.GetCachedImage(kCacheKeys[0])) {
            mSurfaces[0] = cached;
            for (int i = 1; i < 4; ++i)
                mSurfaces[i] = mSource.GetCachedImage(kCacheKeys[i]);
            if (mSurfaces[1] && mSurfaces[2] && mSurfaces[3])
                return mSurfaces[section];
        }
        Image atlas;
        if (auto bytes = mSource.FetchEngineContent("PlatformContent/pc/textures/studs.dds"))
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
        }
    }
    if (drawRoot != root) {
        // A place: lit and set against the sky, not a transparent cut-out.
        mScene.Background.Transparent = false;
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

void SceneBuilder::ApplyLighting(Instance *lighting) {
    Lighting &l = mScene.Lighting;
    l.FollowsCamera = false;
    const Color3 ambient = Props::Color(lighting, {"Ambient"}).value_or(Color3::FromRGB(70, 70, 70));
    const Color3 outdoor = Props::Color(lighting, {"OutdoorAmbient"}).value_or(Color3::FromRGB(128, 128, 128));
    const float brightness = std::clamp(Props::Float(lighting, {"Brightness"}).value_or(2.0f), 0.0f, 10.0f);

    float clock = 14.0f;
    if (auto t = Props::Float(lighting, {"ClockTime"})) {
        clock = *t;
    } else if (Roblox::Property *tod = lighting->GetProperty("TimeOfDay")) {
        if (const std::string *s = tod->CastValue<std::string>()) {
            int h = 14, m = 0;
            if (std::sscanf(s->c_str(), "%d:%d", &h, &m) >= 1)
                clock = h + m / 60.0f;
        }
    }
    clock = std::fmod(std::fmod(clock, 24.0f) + 24.0f, 24.0f);

    // The sun rises in the east (+X... it travels across the sky in Roblox's -X direction by noon)
    // and is highest at 12:00; the latitude tilt is ignored.
    const float angle = (clock - 6.0f) / 12.0f * kPi;
    const bool day = clock > 6.0f && clock < 18.0f;
    Vector3 sun(-std::cos(angle), std::sin(angle), -0.35f);
    if (!day)
        sun = Vector3(std::cos(angle), -std::sin(angle), -0.35f); // the moon, opposite the sun
    l.SunDirection = sun.Unit();
    const float strength = std::clamp(0.22f * brightness, 0.1f, 0.9f) * (day ? 1.0f : 0.35f);
    l.SunColor = Color3(strength, strength * 0.98f, strength * 0.93f);
    const Color3 amb = (ambient + outdoor) * 0.5f;
    l.Ambient = Color3(std::clamp(0.25f + amb.R * 0.45f, 0.0f, 1.0f),
                       std::clamp(0.25f + amb.G * 0.45f, 0.0f, 1.0f),
                       std::clamp(0.25f + amb.B * 0.45f, 0.0f, 1.0f));
    if (!day) {
        mScene.Background.Top = Color3(0.03f, 0.05f, 0.12f);
        mScene.Background.Bottom = Color3(0.10f, 0.13f, 0.24f);
    }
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
        case 0: { // Head, sized from size * Scale like the engine (see Vanadium's Geometry/Shapes.cpp)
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
    // Hinge, Motor and SteppingMotor faces carry a yellow peg standing out of the face, and the
    // motors a grey disc under it (sizes from Vanadium's SceneView.cpp).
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
