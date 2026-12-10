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
// File: Scene.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: What a renderer backend draws: meshes with materials, lighting, a background and a
//              camera, plus the ThumbnailGenerator camera placement.
#pragma once
#include <NoobWarrior/Render/Image.h>
#include <NoobWarrior/Render/Math.h>
#include <NoobWarrior/Render/Mesh.h>

#include <optional>
#include <vector>

namespace NoobWarrior::Render {
enum class TextureMode {
    None,
    // texture.rgb * Color, texture alpha cuts through. SpecialMesh and MeshPart textures.
    Multiply,
    // Texture painted over Color by its alpha, the surface stays opaque. Clothing templates.
    Overlay,
    // texture.rgb * Color, texture alpha blends with what is behind. Decals and Textures.
    Decal,
    // Color * texture.rgb * 2, so mid-grey leaves the colour alone. Studs, inlets and the other
    // surface types, from the engine's grey surface atlas.
    Surface,
};

struct Material {
    Color3 Color;
    float Transparency {0};
    ImagePtr Texture;
    TextureMode Mode {TextureMode::None};
    bool Unlit {false}; // Neon
    bool Tile {false};  // repeat the texture instead of clamping (Texture instances)
    Vector2 UvScale {1, 1};
    Vector2 UvOffset {0, 0};

    // Drawn in the blended pass, after everything opaque, back to front.
    bool IsTranslucent() const {
        if (Transparency > 0.001f)
            return true;
        return Texture && (Mode == TextureMode::Multiply || Mode == TextureMode::Decal) && Texture->HasTranslucency();
    }
};

struct DrawItem {
    MeshPtr Mesh;
    Matrix4 World;
    Render::Material Material;
};

struct Lighting {
    Color3 Ambient {0.62f, 0.62f, 0.63f};
    Color3 SunColor {0.45f, 0.45f, 0.44f};
    Vector3 SunDirection {Vector3(-0.45f, 0.8f, -0.4f).Unit()}; // points towards the light
    // Thumbnails are lit from over the camera's shoulder whichever way the subject faces; a
    // place keeps the sun its Lighting service describes.
    bool FollowsCamera {true};
};

struct Background {
    bool Transparent {true};
    Color3 Top {0.47f, 0.66f, 0.89f};
    Color3 Bottom {0.80f, 0.88f, 0.96f};
};

struct Camera {
    Render::CFrame CFrame;
    float FieldOfView {70}; // vertical, degrees, like Camera.FieldOfView
    float Near {0.1f};
    float Far {10000};
};

struct Scene {
    std::vector<DrawItem> Items;
    Render::Lighting Lighting;
    Render::Background Background;
    // The camera the content itself asks for (a place's Workspace.CurrentCamera), if any.
    std::optional<Render::Camera> SavedCamera;
    // The orientation the thumbnail camera is chosen from: a model's pivot, a character's root.
    CFrame Pivot;

    Region3 Bounds() const;
};

// The direction towards the light for this camera, honouring Lighting::FollowsCamera.
Vector3 SunDirectionFor(const Lighting &lighting, const Camera &camera);

namespace Cameras {
    // ThumbnailGenerator:Click(): a fixed orientation, (-23.927, -153.659, 0) for content facing
    // -Z or (-23.927, 26.341, 0) for content facing +Z, then Studio's zoom-to-extents, which
    // backs the camera off from the centre of the extents by (|size| / 2) / tan(fov / 2).
    // https://devforum.roblox.com/t/how-does-the-thumbnailgenerator-service-set-the-cameras-positionangle-relative-to-a-models-size/2862899/3
    Camera Thumbnail(const Region3 &extents, const CFrame &pivot, float aspect, float fieldOfView = 70);

    // An avatar headshot: straight at the face, zoomed to the head part's extents the way Thumbnail
    // zooms to the whole character. The full-body thumbnail uses Thumbnail.
    Camera Headshot(const Region3 &head, const CFrame &pivot, float aspect, float fieldOfView = 70);
    // The point a headshot camera looks at, and how far it looks down on it, in degrees.
    Vector3 HeadshotFocus(const Region3 &head);
    inline constexpr float kHeadshotPitch = 0.0f;

    // Orbits around a point: yaw/pitch in degrees, distance in studs. For interactive previews.
    Camera Orbit(const Vector3 &focus, float yawDegrees, float pitchDegrees, float distance, float fieldOfView = 70);

    // Tightens Near/Far around the scene so decals don't z-fight on large places.
    void FitClipPlanes(Camera &camera, const Region3 &bounds);
}
}
