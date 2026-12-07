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
// File: Mesh.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Triangle meshes for the renderer: the Roblox .mesh formats (1.00 through 7.00) and
//              the primitive shapes parts are drawn with.
#pragma once
#include <NoobWarrior/Render/Math.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace NoobWarrior::Render {
struct Vertex {
    Vector3 Pos;
    Vector3 Normal;
    Vector2 Uv; // v = 0 is the top row of the texture
    std::array<uint8_t, 4> Rgba {{255, 255, 255, 255}};
};

struct Mesh {
    std::vector<Vertex> Vertices;
    std::vector<uint32_t> Indices;
    Region3 Bounds;

    void ComputeBounds();
    bool Empty() const { return Vertices.empty() || Indices.size() < 3; }
};

using MeshPtr = std::shared_ptr<const Mesh>;

// Texture rectangle for one box face, in 0..1 texture space. (U0, V0) lands on the face's top-left
// as seen from outside the box, with up being +Y on the four side faces.
struct UvRect {
    float U0 {0}, V0 {0}, U1 {1}, V1 {1};
};

// Faces in NormalId order: Right, Top, Back, Left, Bottom, Front.
enum class BoxFace { Right = 0, Top, Back, Left, Bottom, Front };

namespace Meshes {
    // Decodes a Roblox mesh file. Draco-compressed 7.00 meshes are not supported and fail with an
    // error. LODs other than the highest are dropped.
    bool Parse(const std::vector<unsigned char> &data, Mesh &out, std::string *error = nullptr);

    // Unit shapes spanning -0.5..0.5 on every axis, scaled to a part's size by the draw transform.
    MeshPtr Box();
    Mesh BoxWithUvs(const std::array<UvRect, 6> &faces);
    // A box of a real size (not unit) whose edges are rounded over by radius, the way character
    // limbs are drawn. Texture rectangles cover each face including its rounded rim.
    Mesh RoundedBox(const Vector3 &size, float radius, const std::array<UvRect, 6> &faces);
    MeshPtr Sphere();
    MeshPtr CylinderX();   // Part.Shape = Cylinder: the axis runs along X
    MeshPtr CylinderY();   // SpecialMesh MeshType Cylinder
    MeshPtr Wedge();
    MeshPtr CornerWedge();
    MeshPtr Head();        // SpecialMesh MeshType Head, the classic rounded head

    // A box face's outward normal, the direction that is "right" on it and the direction that is
    // "up" on it, matching the layout clothing templates and decals use.
    void FaceBasis(BoxFace face, Vector3 &normal, Vector3 &right, Vector3 &up);
}
}
