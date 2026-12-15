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
// File: SceneBuilder.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Turns a loaded place or model (the RobloxFile tree) into a render Scene: parts,
//              meshes, decals and textures, plus a place's lighting and saved camera.
#pragma once
#include <NoobWarrior/Render/AssetSource.h>
#include <NoobWarrior/Render/Scene.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace NoobWarrior::Roblox {
class Instance;
}

namespace NoobWarrior::Render {
enum class PartShape { Block, Ball, Cylinder, Wedge, CornerWedge };

struct SurfaceDecal {
    BoxFace Face {BoxFace::Front};
    std::string Texture;
    Color3 Color;
    float Transparency {0};
    // Used instead of Texture when set, or when Texture cannot be loaded.
    ImagePtr Image;
    // Set for Texture instances, which tile instead of stretching.
    bool Tiled {false};
    float StudsPerTileU {2}, StudsPerTileV {2}, OffsetU {0}, OffsetV {0};
};

// Everything about one BasePart the renderer needs, gathered from its properties and children.
struct PartDescription {
    std::string Name;
    std::string ClassName;
    CFrame CFrame;
    Vector3 Size {4, 1, 2};
    Color3 Color {Color3::FromRGB(163, 162, 165)};
    float Transparency {0};
    uint32_t Material {256};
    PartShape Shape {PartShape::Block};

    enum class MeshKind { None, Special, MeshPart, Block, Cylinder } Mesh {MeshKind::None};
    int SpecialMeshType {6};
    std::string MeshId;
    std::string TextureId;
    Vector3 MeshScale {1, 1, 1};
    Vector3 MeshOffset;
    Color3 VertexColor;

    // Painted over Color like clothing, for body parts wearing a shirt or pants.
    ImagePtr OverlayTexture;

    // Enum.SurfaceType per face, in BoxFace order (Right, Top, Back, Left, Bottom, Front).
    std::array<uint8_t, 6> Surfaces {};

    // Plain blocks named Torso / Left Arm / ... in a Model with a Humanoid are drawn with the
    // engine's bevelled R6 body meshes and show no surfaces.
    enum class BodyPart { None, Torso, Limb } R6Body {BodyPart::None};

    std::vector<SurfaceDecal> Decals;
};

class SceneBuilder {
public:
    explicit SceneBuilder(ResourceCache &resources) : mResources(resources) {}

    // Reads a BasePart. Returns false for anything that is not one.
    static bool DescribePart(Roblox::Instance *instance, PartDescription &out);
    static bool IsPart(Roblox::Instance *instance);

    // Draws every part under root. For a place, only Workspace is drawn and its lighting and
    // camera are picked up.
    void AddTree(Roblox::Instance *root);
    void AddPart(const PartDescription &part);
    // A box with its own texture rectangles per face (clothing on body parts).
    void AddTexturedBox(const CFrame &cframe, const Vector3 &size, const std::array<UvRect, 6> &faces,
                        const Material &material, PartDescription::BodyPart bevel = PartDescription::BodyPart::None);
    // Projects a decal onto the front-facing side of an already-built mesh.
    void AddProjectedDecal(const MeshPtr &mesh, const Matrix4 &meshToPart, const CFrame &partCFrame,
                           const SurfaceDecal &decal);

    Scene &GetScene() { return mScene; }
    size_t SkippedParts() const { return mSkipped; }

private:
    ResourceCache &mResources;
    Scene mScene;
    size_t mSkipped {};

    void ApplyLighting(Roblox::Instance *lighting);
    ImagePtr LoadSkyImage(const std::string &url, const char *fallback);
    std::shared_ptr<const NormalMapping> MaterialNormals(uint32_t material);
    ImagePtr TexturePackNormal(uint64_t packId);

    bool mUse2022Materials {false};
    std::map<uint32_t, std::shared_ptr<const NormalMapping>> mMaterialNormals;
    bool AddSurfacedBlock(const PartDescription &part, const Material &mat);
    void AddHingeMarkers(const PartDescription &part);
};
}
