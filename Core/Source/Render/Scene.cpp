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
// File: Scene.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Scene bounds, camera placement, background compositing and backend selection.
#include <NoobWarrior/Render/Backend.h>
#include <NoobWarrior/Render/Scene.h>

#include <algorithm>
#include <cctype>

using namespace NoobWarrior::Render;

Region3 Scene::Bounds() const {
    Region3 bounds;
    for (const DrawItem &item : Items) {
        if (!item.Mesh || !item.Mesh->Bounds.Valid())
            continue;
        const Region3 &b = item.Mesh->Bounds;
        for (int i = 0; i < 8; ++i)
            bounds.Add(item.World.PointToWorldSpace({(i & 1) ? b.Max.X : b.Min.X, (i & 2) ? b.Max.Y : b.Min.Y, (i & 4) ? b.Max.Z : b.Min.Z}));
    }
    return bounds;
}

Camera Cameras::Thumbnail(const Region3 &extents, const CFrame &pivot, float aspect, float fieldOfView) {
    Camera camera;
    camera.FieldOfView = fieldOfView;
    const float yaw = pivot.LookVector().Z <= 0 ? -153.659f : 26.341f;
    const CFrame rotation = CFrame::FromOrientation(Radians(-23.927f), Radians(yaw), 0);

    const Vector3 size = extents.Valid() ? extents.Size() : Vector3(4, 4, 4);
    const Vector3 center = extents.Valid() ? extents.Center() : Vector3();
    float halfFov = Radians(fieldOfView) * 0.5f;
    // Studio's formula is for the vertical FOV; a portrait image would crop the sides, so fit the
    // narrower horizontal FOV instead there.
    if (aspect < 1.0f)
        halfFov = std::atan(std::tan(halfFov) * aspect);
    const float distance = (size.Magnitude() * 0.5f) / std::tan(halfFov);

    camera.CFrame = CFrame(rotation.R, center - rotation.LookVector() * distance);
    FitClipPlanes(camera, extents);
    return camera;
}

Vector3 Cameras::HeadshotFocus(const Region3 &head) {
    return head.Valid() ? head.Center() : Vector3();
}

Camera Cameras::Headshot(const Region3 &head, const CFrame &pivot, float aspect, float fieldOfView) {
    const Vector3 size = head.Valid() ? head.Size() : Vector3(2, 1, 1);
    const Vector3 center = HeadshotFocus(head);
    // Face the front of the head, which looks along the pivot's LookVector.
    const Vector3 look = pivot.LookVector();
    const float yaw = std::atan2(look.X, look.Z) * 180.0f / kPi;
    float halfFov = Radians(fieldOfView) * 0.5f;
    if (aspect < 1.0f)
        halfFov = std::atan(std::tan(halfFov) * aspect);
    // Studio's zoom-to-extents on the head part, as in Thumbnail: backed off from its centre by
    // (|size| / 2) / tan(fov / 2). Being that close is what makes the face fill the frame.
    const float distance = (size.Magnitude() * 0.5f) / std::tan(halfFov);
    Camera camera = Orbit(center, yaw, kHeadshotPitch, distance, fieldOfView);
    camera.Near = 0.05f;
    camera.Far = distance + 50.0f;
    return camera;
}

Camera Cameras::Orbit(const Vector3 &focus, float yawDegrees, float pitchDegrees, float distance, float fieldOfView) {
    Camera camera;
    camera.FieldOfView = fieldOfView;
    const CFrame rotation = CFrame::FromOrientation(Radians(pitchDegrees), Radians(yawDegrees), 0);
    camera.CFrame = CFrame(rotation.R, focus - rotation.LookVector() * distance);
    return camera;
}

void Cameras::FitClipPlanes(Camera &camera, const Region3 &bounds) {
    if (!bounds.Valid())
        return;
    const float radius = std::max(bounds.Size().Magnitude() * 0.5f, 0.5f);
    const float distance = (bounds.Center() - camera.CFrame.Position).Magnitude();
    camera.Far = distance + radius * 1.5f + 1.0f;
    // Outside the bounds, the near plane can sit just short of the content; inside, keep it close.
    camera.Near = distance > radius ? std::max(0.05f, (distance - radius) * 0.5f) : 0.1f;
    camera.Near = std::min(camera.Near, camera.Far * 0.5f);
}

void NoobWarrior::Render::CompositeBackground(Image &image, const Background &background) {
    if (background.Transparent || image.Empty())
        return;
    constexpr float kInv255 = 1.0f / 255.0f;
    for (int y = 0; y < image.Height; ++y) {
        const float t = image.Height > 1 ? static_cast<float>(y) / (image.Height - 1) : 0.0f;
        const Color3 bg = background.Top.Lerp(background.Bottom, t);
        const float bgc[3] = {bg.R * 255.0f, bg.G * 255.0f, bg.B * 255.0f};
        const uint8_t bg8[3] = {static_cast<uint8_t>(std::clamp(bgc[0] + 0.5f, 0.0f, 255.0f)),
                                static_cast<uint8_t>(std::clamp(bgc[1] + 0.5f, 0.0f, 255.0f)),
                                static_cast<uint8_t>(std::clamp(bgc[2] + 0.5f, 0.0f, 255.0f))};
        uint8_t *row = image.At(0, y);
        for (int x = 0; x < image.Width; ++x) {
            uint8_t *p = row + x * 4;
            const uint8_t a8 = p[3];
            if (a8 == 255)
                continue;
            if (a8 == 0) {
                p[0] = bg8[0]; p[1] = bg8[1]; p[2] = bg8[2]; p[3] = 255;
                continue;
            }
            const float a = a8 * kInv255;
            const float invA = 1.0f - a;
            for (int c = 0; c < 3; ++c)
                p[c] = static_cast<uint8_t>(std::clamp(p[c] * a + bgc[c] * invA + 0.5f, 0.0f, 255.0f));
            p[3] = 255;
        }
    }
}

const char *NoobWarrior::Render::BackendTypeName(BackendType type) {
    switch (type) {
    case BackendType::Software: return "software";
    case BackendType::OpenGL:   return "opengl";
    default:                    return "auto";
    }
}

BackendType NoobWarrior::Render::ParseBackendType(const std::string &name) {
    std::string lower;
    for (char c : name)
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (lower == "software" || lower == "cpu")
        return BackendType::Software;
    if (lower == "opengl" || lower == "gl" || lower == "gpu" || lower == "hardware")
        return BackendType::OpenGL;
    return BackendType::Auto;
}

std::unique_ptr<Backend> NoobWarrior::Render::CreateBackend(BackendType type, std::string *error) {
    if (type == BackendType::Software)
        return CreateSoftwareBackend();
    std::string glError;
    if (auto gl = CreateOpenGlBackend(&glError))
        return gl;
    if (type == BackendType::OpenGL) {
        if (error)
            *error = glError;
        return nullptr;
    }
    return CreateSoftwareBackend();
}

Vector3 NoobWarrior::Render::SunDirectionFor(const Lighting &lighting, const Camera &camera) {
    if (!lighting.FollowsCamera)
        return lighting.SunDirection;
    // Above the camera and a little to its left.
    const CFrame &cf = camera.CFrame;
    return (-cf.LookVector() * 0.55f + Vector3(0, 1, 0) * 0.75f - cf.RightVector() * 0.35f).Unit();
}
