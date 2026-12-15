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

namespace {
uint32_t PcgHash(uint32_t seed) {
    const uint32_t state = seed * 747796405u + 2891336453u;
    const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float RandomUnit(uint32_t seed) {
    return static_cast<float>(PcgHash(seed) >> 8u) / 16777216.0f;
}

Vector3 RandomDirection(uint32_t seed) {
    const float height = RandomUnit(seed) * 2.0f - 1.0f;
    const float angle = RandomUnit(seed ^ 0x68bc21ebu) * 6.28318530718f;
    const float radius = std::sqrt(std::max(0.0f, 1.0f - height * height));
    return {radius * std::cos(angle), height, radius * std::sin(angle)};
}

Color3 StarTint(float roll) {
    if (roll < 0.15f) return Color3::FromRGB(255, 204, 179);
    if (roll < 0.55f) return Color3(1, 1, 1);
    if (roll < 0.8f) return Color3::FromRGB(179, 204, 255);
    return Color3::FromRGB(191, 128, 255);
}

float ToByte(float v) {
    return std::floor(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f) / 255.0f;
}

void SampleClamped(const Image &img, float u, float v, float out[4]) {
    const float fx = std::clamp(u * img.Width - 0.5f, 0.0f, static_cast<float>(img.Width - 1));
    const float fy = std::clamp(v * img.Height - 0.5f, 0.0f, static_cast<float>(img.Height - 1));
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, img.Width - 1), y1 = std::min(y0 + 1, img.Height - 1);
    const float tx = fx - x0, ty = fy - y0;
    const uint8_t *a = img.At(x0, y0), *b = img.At(x1, y0), *c = img.At(x0, y1), *d = img.At(x1, y1);
    for (int i = 0; i < 4; ++i) {
        const float top = a[i] + (b[i] - a[i]) * tx;
        const float bottom = c[i] + (d[i] - c[i]) * tx;
        out[i] = (top + (bottom - top) * ty) / 255.0f;
    }
}

Color3 SkyboxColor(const Sky &sky, const Vector3 &world) {
    const Vector3 l = sky.ToSkybox * world;
    const float ax = std::abs(l.X), ay = std::abs(l.Y), az = std::abs(l.Z);
    const float major = std::max({ax, ay, az, 1e-6f});
    const Color3 tint = sky.Horizon.Lerp(sky.Top, std::clamp((l.Y / major + 1.0f) * 0.5f, 0.0f, 1.0f));

    const Vector3 c(-l.Z, l.Y, -l.X);
    const float cx = std::abs(c.X), cy = std::abs(c.Y), cz = std::abs(c.Z);
    int face;
    float sc, tc, ma;
    if (cx >= cy && cx >= cz) {
        face = c.X > 0 ? 0 : 1;
        sc = c.X > 0 ? -c.Z : c.Z;
        tc = -c.Y;
        ma = cx;
    } else if (cy >= cz) {
        face = c.Y > 0 ? 2 : 3;
        sc = c.X;
        tc = c.Y > 0 ? c.Z : -c.Z;
        ma = cy;
    } else {
        face = c.Z > 0 ? 4 : 5;
        sc = c.Z > 0 ? c.X : -c.X;
        tc = -c.Y;
        ma = cz;
    }
    const ImagePtr &img = sky.Faces[face];
    if (!img || img->Empty()) {
        const float t = std::clamp(world.Y * 0.5f + 0.5f, 0.0f, 1.0f);
        return Color3(0.80f, 0.88f, 0.96f).Lerp(Color3(0.47f, 0.66f, 0.89f), t) * tint;
    }
    float texel[4];
    SampleClamped(*img, (sc / ma + 1.0f) * 0.5f, (tc / ma + 1.0f) * 0.5f, texel);
    return Color3(texel[0], texel[1], texel[2]) * tint * texel[3];
}

void AddBody(const Sky::Body &body, const Vector3 &ray, Color3 &amp) {
    if (!body.Texture || body.Texture->Empty() || body.Tint <= 0.0f || body.HalfSize <= 0.0f)
        return;
    const float k = ray.Dot(body.Direction);
    if (k <= 1e-4f)
        return;
    const Vector3 toward = body.Direction;
    const Vector3 worldUp = std::abs(toward.Y) < 0.999f ? Vector3(0, 1, 0) : Vector3(0, 0, 1);
    const Vector3 right = toward.Cross(worldUp).Unit();
    const Vector3 up = right.Cross(toward);
    const Vector3 q = ray * (1.0f / k) - toward;
    const float x = q.Dot(right) / body.HalfSize, y = q.Dot(up) / body.HalfSize;
    if (std::abs(x) > 1.0f || std::abs(y) > 1.0f)
        return;
    float texel[4];
    SampleClamped(*body.Texture, x * 0.5f + 0.5f, -y * 0.5f + 0.5f, texel);
    amp = amp + Color3(texel[0], texel[1], texel[2]) * (texel[3] * body.Tint);
}
}

void NoobWarrior::Render::CompositeSky(Image &image, const Sky &sky, const Camera &camera, int supersample) {
    if (image.Empty())
        return;
    const int w = image.Width, h = image.Height;
    const float tanHalf = std::tan(camera.FieldOfView * 0.5f * 3.14159265358979f / 180.0f);
    const float aspect = static_cast<float>(w) / h;
    const Matrix3 &rot = camera.CFrame.R;
    const Vector3 right = rot.Column(0), up = rot.Column(1), back = rot.Column(2);

    std::vector<Color3> amp(static_cast<size_t>(w) * h, Color3(0, 0, 0));
    for (int y = 0; y < h; ++y) {
        const float ny = (1.0f - 2.0f * (y + 0.5f) / h) * tanHalf;
        for (int x = 0; x < w; ++x) {
            if (image.At(x, y)[3] == 255)
                continue;
            const float nx = (2.0f * (x + 0.5f) / w - 1.0f) * tanHalf * aspect;
            const Vector3 ray = (right * nx + up * ny - back).Unit();
            Color3 a = SkyboxColor(sky, ray);
            AddBody(sky.Sun, ray, a);
            AddBody(sky.Moon, ray, a);
            amp[static_cast<size_t>(y) * w + x] = a;
        }
    }

    if (sky.StarMode < 3 && sky.StarCount > 0) {
        const uint32_t count = static_cast<uint32_t>(std::min(sky.StarCount, 5000));
        const uint32_t twinkling = static_cast<uint32_t>(count * 0.2f);
        const uint32_t mode = static_cast<uint32_t>(sky.StarMode);
        const Matrix3 fromSkybox = sky.ToSkybox.Transposed();
        const int half = std::max(1, supersample);
        for (uint32_t star = 0; star < count; ++star) {
            const bool isTwinkling = star >= count - twinkling;
            if (isTwinkling && mode == 2)
                continue;
            Vector3 dir = RandomDirection(star * 7u);
            Color3 tint;
            float alpha;
            if (isTwinkling) {
                dir.Y = std::abs(dir.Y);
                const float height = dir.Y;
                const float dimming = height < 0.3f ? 0.7f : height < 0.6f ? 0.9f : 1.0f;
                const float base = (0.2f + 0.5f * RandomUnit(star * 7u + 1u)) * dimming;
                const float flicker = RandomUnit(PcgHash(star)) * 1.4f + 0.3f;
                alpha = ToByte(flicker * base * base * (mode == 1 ? 0.5f : 1.0f) + 0.2f);
                tint = StarTint(RandomUnit(PcgHash(star + 1u)));
            } else {
                const float height = std::abs(dir.Y);
                const float dimming = height < 0.15f ? 0.6f : height < 0.3f ? 0.75f : height < 0.6f ? 0.9f : 1.0f;
                const float base = (0.3f + 0.5f * RandomUnit(star * 7u + 1u)) * dimming;
                const float scales[3] = {1.5f, 0.375f, 0.6f};
                alpha = ToByte(scales[std::min(mode, 2u)] * base * base);
                tint = StarTint(RandomUnit(star * 7u + 2u + mode));
            }
            const Vector3 world = fromSkybox * dir;
            const float depth = -world.Dot(back);
            if (depth <= 1e-4f)
                continue;
            const float sx = world.Dot(right) / depth / (tanHalf * aspect);
            const float sy = world.Dot(up) / depth / tanHalf;
            const int px = static_cast<int>((sx * 0.5f + 0.5f) * w), py = static_cast<int>((0.5f - sy * 0.5f) * h);
            for (int y = py - half; y < py + half; ++y) {
                if (y < 0 || y >= h)
                    continue;
                for (int x = px - half; x < px + half; ++x) {
                    if (x < 0 || x >= w || image.At(x, y)[3] == 255)
                        continue;
                    Color3 &a = amp[static_cast<size_t>(y) * w + x];
                    a = tint * alpha + a * (1.0f - alpha);
                }
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t *p = image.At(x, y);
            if (p[3] == 255)
                continue;
            const Color3 a = amp[static_cast<size_t>(y) * w + x];
            const float lin[3] = {std::min(a.R, 2.0f), std::min(a.G, 2.0f), std::min(a.B, 2.0f)};
            const float alpha = p[3] / 255.0f;
            for (int c = 0; c < 3; ++c) {
                const float display = sky.Tone.Map(lin[c] * lin[c] * sky.Exposure) * 255.0f;
                p[c] = static_cast<uint8_t>(std::clamp(p[c] * alpha + display * (1.0f - alpha) + 0.5f, 0.0f, 255.0f));
            }
            p[3] = 255;
        }
    }
}

NormalCoords NoobWarrior::Render::NormalCoordsAt(const NormalMapping &mapping, const Vector3 &normal, const Vector3 &worldPos,
                                                 const Vector2 &meshUv, const Vector3 &tangentWorld) {
    NormalCoords coords;
    if (!mapping.Planar) {
        coords.Studs = {meshUv.X * mapping.FaceStuds.X, meshUv.Y * mapping.FaceStuds.Y};
        coords.UAxis = tangentWorld;
        return coords;
    }
    const Matrix3 toLocal = mapping.Frame.R.Transposed();
    const Vector3 local = toLocal * (worldPos - mapping.Frame.Position);
    const Vector3 ln = toLocal * normal;
    const float mx = std::abs(ln.X), my = std::abs(ln.Y), mz = std::abs(ln.Z);
    Vector3 u(ln.Z >= 0 ? 1.0f : -1.0f, 0, 0), v(0, -1, 0);
    if (my >= mx && my >= mz) {
        u = Vector3(-1, 0, 0);
        v = Vector3(0, 0, ln.Y >= 0 ? -1.0f : 1.0f);
    } else if (mx >= mz) {
        u = Vector3(0, 0, ln.X >= 0 ? -1.0f : 1.0f);
    }
    coords.Studs = {local.Dot(u), local.Dot(v)};
    coords.UAxis = mapping.Frame.R * u;
    coords.VAxis = mapping.Frame.R * v;
    return coords;
}

namespace {
float Flatness(float x, float y) {
    return std::sqrt(std::clamp(1.0f - x * x - y * y, 0.0f, 1.0f));
}
}

Vector3 NoobWarrior::Render::PerturbNormal(const NormalMapping &mapping, const Vector3 &normal, const NormalCoords &coords,
                                           const float *mapSample, const float *detailSample) {
    const Vector3 &n = normal;
    const Vector3 t0 = coords.UAxis - n * n.Dot(coords.UAxis);
    if (t0.Dot(t0) < 1e-8f)
        return n;
    const Vector3 tangent = t0.Unit();
    float x = 0, y = 0, z;
    Vector3 bitangent;
    if (mapping.Encoding == NormalEncoding::AlphaGreen) {
        if (mapSample) {
            x = mapSample[3] * 2.0f - 1.0f;
            y = 1.0f - mapSample[1] * 2.0f;
        }
        z = Flatness(x, y);
        if (detailSample) {
            x += (detailSample[3] * 2.0f - 1.0f) * mapping.DetailStrength;
            y += (1.0f - detailSample[1] * 2.0f) * mapping.DetailStrength;
        }
        bitangent = tangent.Cross(n);
    } else {
        if (mapSample) {
            x = mapSample[0] * 2.0f - 1.0f;
            y = mapSample[1] * 2.0f - 1.0f;
        }
        z = Flatness(x, y);
        if (detailSample) {
            x -= (detailSample[0] * 2.0f - 1.0f) * mapping.DetailStrength;
            y -= (detailSample[1] * 2.0f - 1.0f) * mapping.DetailStrength;
        }
        const Vector3 b0 = n * n.Dot(coords.VAxis) - coords.VAxis;
        if (b0.Dot(b0) < 1e-8f)
            return n;
        bitangent = b0.Unit();
    }
    const Vector3 out = tangent * x + bitangent * y + n * z;
    return out.Dot(out) > 1e-8f ? out.Unit() : n;
}
