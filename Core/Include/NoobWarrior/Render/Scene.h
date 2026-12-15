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

#include <algorithm>
#include <array>
#include <memory>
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

enum class NormalEncoding { AlphaGreen, RedGreen };

struct NormalMapping {
    ImagePtr Map;
    ImagePtr Detail;
    NormalEncoding Encoding {NormalEncoding::RedGreen};
    float DetailStrength {0};
    bool Planar {false};
    CFrame Frame;
    Vector3 Tangent {1, 0, 0};
    Vector2 FaceStuds {1, 1};
    Vector2 MapScale {1, 1};
    Vector2 DetailScale {1, 1};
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
    std::shared_ptr<const NormalMapping> Normals;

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

struct ToneCurve {
    float A {0.3f}, B {0.4f}, C {0.38f}, D {0.12f}, Scale {1.0f};
    static constexpr ToneCurve Retro() { return {0.88f, 0.16f, 1.34f, 0.028f, 2.18f}; }
    float Map(float x) const {
        x = std::max(x, 0.0f);
        return std::clamp(Scale * x * (A * x + B) / (x * (A * x + C) + D), 0.0f, 1.0f);
    }
};

struct Lighting {
    Color3 Ambient {0.62f, 0.62f, 0.63f};
    Color3 SunColor {0.45f, 0.45f, 0.44f};
    Vector3 SunDirection {Vector3(-0.45f, 0.8f, -0.4f).Unit()}; // points towards the light
    // Thumbnails are lit from over the camera's shoulder whichever way the subject faces; a
    // place keeps the sun its Lighting service describes.
    bool FollowsCamera {true};

    bool Physical {false};
    Color3 BackLight {0, 0, 0};
    float Exposure {1};
    ToneCurve Tone;
};

struct Sky {
    std::array<ImagePtr, 6> Faces;
    Matrix3 ToSkybox;
    Color3 Top {1, 1, 1};
    Color3 Horizon {1, 1, 1};
    float Exposure {1};
    ToneCurve Tone;

    struct Body {
        ImagePtr Texture;
        Vector3 Direction;
        float HalfSize {0};
        float Tint {0};
    } Sun, Moon;

    int StarCount {0};
    int StarMode {3};
};

struct Background {
    bool Transparent {true};
    Color3 Top {0.47f, 0.66f, 0.89f};
    Color3 Bottom {0.80f, 0.88f, 0.96f};
    std::shared_ptr<const Render::Sky> Sky;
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

void CompositeSky(Image &image, const Sky &sky, const Camera &camera, int supersample);

struct NormalCoords {
    Vector2 Studs;
    Vector3 UAxis, VAxis;
};
NormalCoords NormalCoordsAt(const NormalMapping &mapping, const Vector3 &normal, const Vector3 &worldPos, const Vector2 &meshUv,
                            const Vector3 &tangentWorld);
Vector3 PerturbNormal(const NormalMapping &mapping, const Vector3 &normal, const NormalCoords &coords, const float *mapSample,
                      const float *detailSample);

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
