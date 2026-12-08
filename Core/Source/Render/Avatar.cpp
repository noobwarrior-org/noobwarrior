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
// File: Avatar.cpp
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Character assembly. The character stands with its torso at the origin facing -Z
//              (its right hand at +X). Body attachment positions are the ones Roblox's own R6
//              thumbnail mannequin carries (content/models/Thumbnails/Mannequins/R6.rbxmx).
#include <NoobWarrior/Render/Avatar.h>
#include <NoobWarrior/Render/PropertyReader.h>
#include <NoobWarrior/Render/SceneBuilder.h>
#include <NoobWarrior/Roblox/DataType/BrickColor.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <map>
#include <optional>

using namespace NoobWarrior::Render;
namespace Roblox = NoobWarrior::Roblox;
using NoobWarrior::Roblox::Instance;

// ---------------------------------------------------------------------------------------------
// Descriptions

static std::optional<Color3> ParseHex(const nlohmann::json &v) {
    if (!v.is_string())
        return std::nullopt;
    std::string s = v.get<std::string>();
    if (!s.empty() && s[0] == '#')
        s.erase(0, 1);
    if (s.size() != 6 || !std::all_of(s.begin(), s.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); }))
        return std::nullopt;
    return Color3::FromHex(static_cast<int>(std::strtol(s.c_str(), nullptr, 16)));
}

static float ScaleValue(const nlohmann::json &scales, const char *key, float fallback) {
    if (!scales.is_object())
        return fallback;
    auto it = scales.find(key);
    if (it == scales.end() || !it->is_number())
        return fallback;
    return std::clamp(it->get<float>(), 0.3f, 3.0f);
}

AvatarDescription AvatarDescription::FromAvatarFetchJson(const nlohmann::json &j) {
    AvatarDescription a;
    if (!j.is_object())
        return a;
    const std::string rig = j.value("resolvedAvatarType", j.value("playerAvatarType", std::string("R6")));
    a.Rig = rig == "R15" ? RigType::R15 : RigType::R6;

    struct Slot { const char *hexKey; const char *idKey; Color3 AvatarDescription::*field; };
    const Slot slots[] = {
        {"headColor3", "headColorId", &AvatarDescription::HeadColor},
        {"torsoColor3", "torsoColorId", &AvatarDescription::TorsoColor},
        {"leftArmColor3", "leftArmColorId", &AvatarDescription::LeftArmColor},
        {"rightArmColor3", "rightArmColorId", &AvatarDescription::RightArmColor},
        {"leftLegColor3", "leftLegColorId", &AvatarDescription::LeftLegColor},
        {"rightLegColor3", "rightLegColorId", &AvatarDescription::RightLegColor},
    };
    const nlohmann::json &hex = j.contains("bodyColor3s") ? j["bodyColor3s"] : nlohmann::json();
    const nlohmann::json &ids = j.contains("bodyColors") ? j["bodyColors"] : nlohmann::json();
    for (const Slot &s : slots) {
        if (hex.is_object() && hex.contains(s.hexKey))
            if (auto c = ParseHex(hex[s.hexKey])) {
                a.*s.field = *c;
                continue;
            }
        if (ids.is_object() && ids.contains(s.idKey) && ids[s.idKey].is_number_integer()) {
            const int packed = Roblox::BrickColor::PackedRgbForNumber(ids[s.idKey].get<int>());
            if (packed >= 0)
                a.*s.field = Color3::FromHex(packed);
        }
    }

    for (const char *listKey : {"assetAndAssetTypeIds", "assets"}) {
        if (!j.contains(listKey) || !j[listKey].is_array())
            continue;
        for (const nlohmann::json &e : j[listKey]) {
            int64_t id = 0;
            if (e.is_object()) {
                if (e.contains("assetId") && e["assetId"].is_number_integer()) id = e["assetId"].get<int64_t>();
                else if (e.contains("id") && e["id"].is_number_integer()) id = e["id"].get<int64_t>();
            }
            if (id > 0 && std::find(a.Assets.begin(), a.Assets.end(), id) == a.Assets.end())
                a.Assets.push_back(id);
        }
    }

    const nlohmann::json &scales = j.contains("scales") ? j["scales"] : nlohmann::json();
    a.Height = ScaleValue(scales, "height", 1);
    a.Width = ScaleValue(scales, "width", 1);
    a.Depth = ScaleValue(scales, "depth", a.Width);
    a.Head = ScaleValue(scales, "head", 1);
    return a;
}

AvatarDescription AvatarDescription::FromEditorJson(const nlohmann::json &j) {
    AvatarDescription a;
    if (!j.is_object())
        return a;
    a.Rig = j.value("avatarType", std::string("R6")) == "R15" ? RigType::R15 : RigType::R6;
    if (j.contains("colors") && j["colors"].is_object()) {
        const nlohmann::json &c = j["colors"];
        const std::pair<const char *, Color3 AvatarDescription::*> keys[] = {
            {"head", &AvatarDescription::HeadColor}, {"torso", &AvatarDescription::TorsoColor},
            {"leftArm", &AvatarDescription::LeftArmColor}, {"rightArm", &AvatarDescription::RightArmColor},
            {"leftLeg", &AvatarDescription::LeftLegColor}, {"rightLeg", &AvatarDescription::RightLegColor}};
        for (auto &[key, field] : keys)
            if (c.contains(key))
                if (auto color = ParseHex(c[key]))
                    a.*field = *color;
    }
    if (j.contains("worn") && j["worn"].is_array())
        for (const nlohmann::json &e : j["worn"]) {
            int64_t id = 0;
            if (e.is_number_integer()) id = e.get<int64_t>();
            else if (e.is_number()) id = static_cast<int64_t>(e.get<double>());
            else if (e.is_string()) id = std::strtoll(e.get<std::string>().c_str(), nullptr, 10);
            if (id > 0 && a.Assets.size() < 64 && std::find(a.Assets.begin(), a.Assets.end(), id) == a.Assets.end())
                a.Assets.push_back(id);
        }
    const nlohmann::json &scales = j.contains("scales") ? j["scales"] : nlohmann::json();
    a.Height = ScaleValue(scales, "height", 1);
    a.Width = ScaleValue(scales, "width", 1);
    a.Depth = ScaleValue(scales, "depth", a.Width);
    a.Head = ScaleValue(scales, "head", 1);
    return a;
}

std::string AvatarDescription::CacheKey() const {
    auto hex = [](const Color3 &c) {
        return std::format("{:02x}{:02x}{:02x}", static_cast<int>(c.R * 255 + 0.5f), static_cast<int>(c.G * 255 + 0.5f),
                           static_cast<int>(c.B * 255 + 0.5f));
    };
    std::string key = Rig == RigType::R15 ? "R15" : "R6";
    for (const Color3 *c : {&HeadColor, &TorsoColor, &LeftArmColor, &RightArmColor, &LeftLegColor, &RightLegColor})
        key += ":" + hex(*c);
    std::vector<int64_t> sorted = Assets;
    std::sort(sorted.begin(), sorted.end());
    for (int64_t id : sorted)
        key += "," + std::to_string(id);
    if (Rig == RigType::R15)
        key += std::format(";{:.2f},{:.2f},{:.2f},{:.2f}", Height, Width, Depth, Head);
    return key;
}

// ---------------------------------------------------------------------------------------------
// Assembly

namespace {
enum class Region { None, Torso, RightArm, LeftArm, RightLeg, LeftLeg };

constexpr float kTemplateW = 585.0f, kTemplateH = 559.0f;

struct PxRect { float X, Y, W, H; };

// The 585x559 shirt/pants template, by box face (Right, Top, Back, Left, Bottom, Front).
// Each strip wraps Front -> Left -> Back -> Right reading left to right.
const PxRect kTemplate[5][6] = {
    // Torso
    {{165, 74, 64, 128}, {231, 8, 128, 64}, {427, 74, 128, 128}, {361, 74, 64, 128}, {231, 204, 128, 64}, {231, 74, 128, 128}},
    // Right arm / right leg
    {{151, 355, 64, 128}, {217, 289, 64, 64}, {85, 355, 64, 128}, {19, 355, 64, 128}, {217, 485, 64, 64}, {217, 355, 64, 128}},
    // Left arm / left leg
    {{506, 355, 64, 128}, {308, 289, 64, 64}, {440, 355, 64, 128}, {374, 355, 64, 128}, {308, 485, 64, 64}, {308, 355, 64, 128}},
};

int TemplateIndex(Region r) {
    switch (r) {
    case Region::Torso: return 0;
    case Region::RightArm: case Region::RightLeg: return 1;
    default: return 2;
    }
}

// A limb, or one R15 segment of one: v0..v1 is the slice of the limb's side strips it covers.
std::array<UvRect, 6> TemplateFaces(Region region, float v0, float v1) {
    std::array<UvRect, 6> faces;
    const PxRect *rects = kTemplate[TemplateIndex(region)];
    for (int f = 0; f < 6; ++f) {
        PxRect r = rects[f];
        const bool cap = f == static_cast<int>(BoxFace::Top) || f == static_cast<int>(BoxFace::Bottom);
        if (cap) {
            // A cap between segments has no art of its own; give it the strip's edge row.
            const bool top = f == static_cast<int>(BoxFace::Top);
            if ((top && v0 > 0.001f) || (!top && v1 < 0.999f)) {
                const PxRect &front = rects[static_cast<int>(BoxFace::Front)];
                const float y = front.Y + front.H * (top ? v0 : v1);
                r = {front.X, y - 0.5f, front.W, 1.0f};
            }
        } else {
            r = {r.X, r.Y + r.H * v0, r.W, r.H * (v1 - v0)};
        }
        faces[f] = {r.X / kTemplateW, r.Y / kTemplateH, (r.X + r.W) / kTemplateW, (r.Y + r.H) / kTemplateH};
    }
    return faces;
}

void SampleBilinear(const Image &src, float u, float v, float &r, float &g, float &b, float &a) {
    const float fx = std::clamp(u, 0.0f, 1.0f) * (src.Width - 1);
    const float fy = std::clamp(v, 0.0f, 1.0f) * (src.Height - 1);
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, src.Width - 1), y1 = std::min(y0 + 1, src.Height - 1);
    const float tx = fx - x0, ty = fy - y0;
    const unsigned char *p00 = &src.Pixels[(static_cast<size_t>(y0) * src.Width + x0) * 4];
    const unsigned char *p10 = &src.Pixels[(static_cast<size_t>(y0) * src.Width + x1) * 4];
    const unsigned char *p01 = &src.Pixels[(static_cast<size_t>(y1) * src.Width + x0) * 4];
    const unsigned char *p11 = &src.Pixels[(static_cast<size_t>(y1) * src.Width + x1) * 4];
    const float w00 = (1.0f - tx) * (1.0f - ty), w10 = tx * (1.0f - ty);
    const float w01 = (1.0f - tx) * ty, w11 = tx * ty;
    constexpr float kInv255 = 1.0f / 255.0f;
    r = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11) * kInv255;
    g = (p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11) * kInv255;
    b = (p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11) * kInv255;
    a = (p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11) * kInv255;
}

void RasterizeCompositeMesh(Image &dst, const Mesh &mesh, const Image &src) {
    if (dst.Empty() || src.Empty())
        return;
    const float h = static_cast<float>(dst.Height);
    for (size_t f = 0; f + 2 < mesh.Indices.size(); f += 3) {
        const Vertex &v0 = mesh.Vertices[mesh.Indices[f]];
        const Vertex &v1 = mesh.Vertices[mesh.Indices[f + 1]];
        const Vertex &v2 = mesh.Vertices[mesh.Indices[f + 2]];
        const float x0 = v0.Pos.X, y0 = h - v0.Pos.Y;
        const float x1 = v1.Pos.X, y1 = h - v1.Pos.Y;
        const float x2 = v2.Pos.X, y2 = h - v2.Pos.Y;
        const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
        if (std::abs(area) < 1e-5f)
            continue;
        const float invArea = 1.0f / area;
        const int minX = std::max(0, static_cast<int>(std::floor(std::min({x0, x1, x2}))));
        const int maxX = std::min(dst.Width - 1, static_cast<int>(std::ceil(std::max({x0, x1, x2}))));
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({y0, y1, y2}))));
        const int maxY = std::min(dst.Height - 1, static_cast<int>(std::ceil(std::max({y0, y1, y2}))));
        for (int py = minY; py <= maxY; ++py) {
            const float cy = py + 0.5f;
            for (int px = minX; px <= maxX; ++px) {
                const float cx = px + 0.5f;
                const float w0 = ((x1 - cx) * (y2 - cy) - (y1 - cy) * (x2 - cx)) * invArea;
                const float w1 = ((x2 - cx) * (y0 - cy) - (y2 - cy) * (x0 - cx)) * invArea;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f)
                    continue;
                const float u = w0 * v0.Uv.X + w1 * v1.Uv.X + w2 * v2.Uv.X;
                const float v = w0 * v0.Uv.Y + w1 * v1.Uv.Y + w2 * v2.Uv.Y;
                float r, g, b, a;
                SampleBilinear(src, u, v, r, g, b, a);
                if (a <= 0.0f)
                    continue;
                unsigned char *p = &dst.Pixels[(static_cast<size_t>(py) * dst.Width + px) * 4];
                if (a >= 0.999f || p[3] == 0) {
                    p[0] = static_cast<unsigned char>(std::clamp(r * 255.0f + 0.5f, 0.0f, 255.0f));
                    p[1] = static_cast<unsigned char>(std::clamp(g * 255.0f + 0.5f, 0.0f, 255.0f));
                    p[2] = static_cast<unsigned char>(std::clamp(b * 255.0f + 0.5f, 0.0f, 255.0f));
                    p[3] = static_cast<unsigned char>(std::clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
                } else {
                    const float da = p[3] / 255.0f;
                    const float oa = a + da * (1.0f - a);
                    if (oa > 0.0f) {
                        const float invOa = 1.0f / oa;
                        const float k = da * (1.0f - a);
                        p[0] = static_cast<unsigned char>(std::clamp((r * a + (p[0] / 255.0f) * k) * invOa * 255.0f + 0.5f, 0.0f, 255.0f));
                        p[1] = static_cast<unsigned char>(std::clamp((g * a + (p[1] / 255.0f) * k) * invOa * 255.0f + 0.5f, 0.0f, 255.0f));
                        p[2] = static_cast<unsigned char>(std::clamp((b * a + (p[2] / 255.0f) * k) * invOa * 255.0f + 0.5f, 0.0f, 255.0f));
                        p[3] = static_cast<unsigned char>(std::clamp(oa * 255.0f + 0.5f, 0.0f, 255.0f));
                    }
                }
            }
        }
    }
}

void BlitRectRotated90CCW(Image &dst, int dx, int dy, int dw, int dh, const Image &src, const PxRect &sr) {
    if (dst.Empty() || src.Empty())
        return;
    for (int py = 0; py < dh; ++py) {
        const int y = dy + py;
        if (y < 0 || y >= dst.Height)
            continue;
        const float su = (sr.X + (py + 0.5f) / dh * sr.W) / kTemplateW;
        for (int px = 0; px < dw; ++px) {
            const int x = dx + px;
            if (x < 0 || x >= dst.Width)
                continue;
            const float sv = (sr.Y + (1.0f - (px + 0.5f) / dw) * sr.H) / kTemplateH;
            float r, g, b, a;
            SampleBilinear(src, su, sv, r, g, b, a);
            if (a <= 0.0f)
                continue;
            unsigned char *p = &dst.Pixels[(static_cast<size_t>(y) * dst.Width + x) * 4];
            if (a >= 0.999f || p[3] == 0) {
                p[0] = static_cast<unsigned char>(std::clamp(r * 255.0f + 0.5f, 0.0f, 255.0f));
                p[1] = static_cast<unsigned char>(std::clamp(g * 255.0f + 0.5f, 0.0f, 255.0f));
                p[2] = static_cast<unsigned char>(std::clamp(b * 255.0f + 0.5f, 0.0f, 255.0f));
                p[3] = static_cast<unsigned char>(std::clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
            } else {
                const float da = p[3] / 255.0f;
                const float oa = a + da * (1.0f - a);
                if (oa > 0.0f) {
                    const float invOa = 1.0f / oa;
                    const float k = da * (1.0f - a);
                    p[0] = static_cast<unsigned char>(std::clamp((r * a + (p[0] / 255.0f) * k) * invOa * 255.0f + 0.5f, 0.0f, 255.0f));
                    p[1] = static_cast<unsigned char>(std::clamp((g * a + (p[1] / 255.0f) * k) * invOa * 255.0f + 0.5f, 0.0f, 255.0f));
                    p[2] = static_cast<unsigned char>(std::clamp((b * a + (p[2] / 255.0f) * k) * invOa * 255.0f + 0.5f, 0.0f, 255.0f));
                    p[3] = static_cast<unsigned char>(std::clamp(oa * 255.0f + 0.5f, 0.0f, 255.0f));
                }
            }
        }
    }
}

struct Limb {
    std::string Name;
    CFrame CF;
    Vector3 Size;
    Color3 Color;
    Region Clothing {Region::None};
    float V0 {0}, V1 {1};
    bool IsHead {false};
    std::optional<PartDescription> AssetPart; // geometry from a body-part asset
    std::string CharacterMeshId;               // R6 CharacterMesh
    std::string CharacterBaseId;
    std::string CharacterOverlayId;
    std::map<std::string, CFrame> Attachments; // part-local
};

struct Joint {
    const char *Parent, *Child, *Attachment;
    Vector3 Position; // where the blocky rig puts it, before body scaling
};

const Joint kR15Joints[] = {
    {"LowerTorso", "UpperTorso", "WaistRigAttachment", {0, -0.6f, 0}},
    {"UpperTorso", "Head", "NeckRigAttachment", {0, 1.0f, 0}},
    {"UpperTorso", "RightUpperArm", "RightShoulderRigAttachment", {1.0f, 0.76f, 0}},
    {"RightUpperArm", "RightLowerArm", "RightElbowRigAttachment", {1.5f, 0.0f, 0}},
    {"RightLowerArm", "RightHand", "RightWristRigAttachment", {1.5f, -0.7f, 0}},
    {"UpperTorso", "LeftUpperArm", "LeftShoulderRigAttachment", {-1.0f, 0.76f, 0}},
    {"LeftUpperArm", "LeftLowerArm", "LeftElbowRigAttachment", {-1.5f, 0.0f, 0}},
    {"LeftLowerArm", "LeftHand", "LeftWristRigAttachment", {-1.5f, -0.7f, 0}},
    {"LowerTorso", "RightUpperLeg", "RightHipRigAttachment", {0.5f, -1.0f, 0}},
    {"RightUpperLeg", "RightLowerLeg", "RightKneeRigAttachment", {0.5f, -2.0f, 0}},
    {"RightLowerLeg", "RightFoot", "RightAnkleRigAttachment", {0.5f, -2.7f, 0}},
    {"LowerTorso", "LeftUpperLeg", "LeftHipRigAttachment", {-0.5f, -1.0f, 0}},
    {"LeftUpperLeg", "LeftLowerLeg", "LeftKneeRigAttachment", {-0.5f, -2.0f, 0}},
    {"LeftLowerLeg", "LeftFoot", "LeftAnkleRigAttachment", {-0.5f, -2.7f, 0}},
};

// Accessory attachments, as world positions on the unscaled R6 layout, with the R6 and R15 part
// that carries each.
struct BodyAttachment { const char *Name, *R6Part, *R15Part; Vector3 Position; };
const BodyAttachment kBodyAttachments[] = {
    {"FaceCenterAttachment", "Head", "Head", {0, 1.5f, 0}},
    {"FaceFrontAttachment", "Head", "Head", {0, 1.5f, -0.6f}},
    {"HairAttachment", "Head", "Head", {0, 2.1f, 0}},
    {"HatAttachment", "Head", "Head", {0, 2.1f, 0}},
    {"NeckAttachment", "Torso", "UpperTorso", {0, 1, 0}},
    {"BodyFrontAttachment", "Torso", "UpperTorso", {0, 0, -0.5f}},
    {"BodyBackAttachment", "Torso", "UpperTorso", {0, 0, 0.5f}},
    {"LeftCollarAttachment", "Torso", "UpperTorso", {-1, 1, 0}},
    {"RightCollarAttachment", "Torso", "UpperTorso", {1, 1, 0}},
    {"WaistFrontAttachment", "Torso", "LowerTorso", {0, -1, -0.5f}},
    {"WaistCenterAttachment", "Torso", "LowerTorso", {0, -1, 0}},
    {"WaistBackAttachment", "Torso", "LowerTorso", {0, -1, 0.5f}},
    {"LeftShoulderAttachment", "Left Arm", "LeftUpperArm", {-1.5f, 1, 0}},
    {"RightShoulderAttachment", "Right Arm", "RightUpperArm", {1.5f, 1, 0}},
    {"LeftGripAttachment", "Left Arm", "LeftHand", {-1.5f, -1, 0}},
    {"RightGripAttachment", "Right Arm", "RightHand", {1.5f, -1, 0}},
    {"LeftFootAttachment", "Left Leg", "LeftFoot", {-0.5f, -3, 0}},
    {"RightFootAttachment", "Right Leg", "RightFoot", {0.5f, -3, 0}},
};

// Enum.BodyPart, as CharacterMesh.BodyPart stores it.
const char *const kCharacterMeshLimbs[] = {"Head", "Torso", "Left Arm", "Right Arm", "Left Leg", "Right Leg"};

std::string AssetUrl(int64_t id) { return id > 0 ? "rbxassetid://" + std::to_string(id) : std::string(); }

class AvatarAssembler {
public:
    AvatarAssembler(const AvatarDescription &avatar, ResourceCache &resources)
        : mAvatar(avatar), mResources(resources), mBuilder(resources) {}

    AvatarScene Build() {
        const bool r15 = mAvatar.Rig == AvatarDescription::RigType::R15;
        if (r15)
            LayoutR15();
        else
            LayoutR6();
        mFace = "rbxasset://textures/face.png";

        mResources.PrefetchAssets(mAvatar.Assets);
        for (int64_t id : mAvatar.Assets)
            if (auto model = mResources.GetModel(id)) {
                mModels.push_back(model);
                Classify(model.get(), 0);
            }

        if (r15)
            AssembleR15();
        if (mGear)
            RaiseRightArm(r15);

        AvatarScene out;
        DrawBody(out);
        DrawAccessories(out);
        DrawGear();
        out.Scene = std::move(mBuilder.GetScene());
        out.Scene.Background.Transparent = true;
        out.Scene.Pivot = CFrame(); // the character faces -Z
        return out;
    }

private:
    const AvatarDescription &mAvatar;
    ResourceCache &mResources;
    SceneBuilder mBuilder;
    std::vector<std::shared_ptr<Roblox::RobloxFile>> mModels; // keeps classified instances alive
    std::vector<Limb> mLimbs;

    std::string mShirt, mPants, mGraphic, mFace;
    Instance *mHeadMesh {nullptr};
    std::vector<Instance *> mAccessories;
    Instance *mGear {nullptr};

    Limb *FindLimb(const std::string &name) {
        for (Limb &l : mLimbs)
            if (l.Name == name)
                return &l;
        return nullptr;
    }

    void LayoutR6() {
        const Color3 &rArm = mAvatar.RightArmColor, &lArm = mAvatar.LeftArmColor;
        mLimbs = {
            {"Head", CFrame(Vector3(0, 1.5f, 0)), {2, 1, 1}, mAvatar.HeadColor, Region::None, 0, 1, true},
            {"Torso", CFrame(Vector3(0, 0, 0)), {2, 2, 1}, mAvatar.TorsoColor, Region::Torso},
            {"Right Arm", CFrame(Vector3(1.5f, 0, 0)), {1, 2, 1}, rArm, Region::RightArm},
            {"Left Arm", CFrame(Vector3(-1.5f, 0, 0)), {1, 2, 1}, lArm, Region::LeftArm},
            {"Right Leg", CFrame(Vector3(0.5f, -2, 0)), {1, 2, 1}, mAvatar.RightLegColor, Region::RightLeg},
            {"Left Leg", CFrame(Vector3(-0.5f, -2, 0)), {1, 2, 1}, mAvatar.LeftLegColor, Region::LeftLeg},
        };
        for (const BodyAttachment &a : kBodyAttachments)
            if (Limb *l = FindLimb(a.R6Part))
                l->Attachments[a.Name] = CFrame(a.Position - l->CF.Position);
    }

    Vector3 BodyScale() const { return {mAvatar.Width, mAvatar.Height, mAvatar.Depth}; }

    void LayoutR15() {
        const Vector3 s = BodyScale();
        const float hs = mAvatar.Head;
        auto at = [&](float x, float y, float z) { return CFrame(Vector3(x, y, z) * s); };
        auto sz = [&](float x, float y, float z) { return Vector3(x, y, z) * s; };
        const AvatarDescription &a = mAvatar;
        mLimbs = {
            {"Head", CFrame(Vector3(0, 1.0f * s.Y + 0.5f * hs, 0)), Vector3(2, 1, 1) * hs, a.HeadColor, Region::None, 0, 1, true},
            {"UpperTorso", at(0, 0.2f, 0), sz(2, 1.6f, 1), a.TorsoColor, Region::Torso, 0, 0.8f},
            {"LowerTorso", at(0, -0.8f, 0), sz(2, 0.4f, 1), a.TorsoColor, Region::Torso, 0.8f, 1},
            {"RightUpperArm", at(1.5f, 0.5f, 0), sz(1, 1, 1), a.RightArmColor, Region::RightArm, 0, 0.5f},
            {"RightLowerArm", at(1.5f, -0.35f, 0), sz(1, 0.7f, 1), a.RightArmColor, Region::RightArm, 0.5f, 0.85f},
            {"RightHand", at(1.5f, -0.85f, 0), sz(1, 0.3f, 1), a.RightArmColor, Region::RightArm, 0.85f, 1},
            {"LeftUpperArm", at(-1.5f, 0.5f, 0), sz(1, 1, 1), a.LeftArmColor, Region::LeftArm, 0, 0.5f},
            {"LeftLowerArm", at(-1.5f, -0.35f, 0), sz(1, 0.7f, 1), a.LeftArmColor, Region::LeftArm, 0.5f, 0.85f},
            {"LeftHand", at(-1.5f, -0.85f, 0), sz(1, 0.3f, 1), a.LeftArmColor, Region::LeftArm, 0.85f, 1},
            {"RightUpperLeg", at(0.5f, -1.5f, 0), sz(1, 1, 1), a.RightLegColor, Region::RightLeg, 0, 0.5f},
            {"RightLowerLeg", at(0.5f, -2.35f, 0), sz(1, 0.7f, 1), a.RightLegColor, Region::RightLeg, 0.5f, 0.85f},
            {"RightFoot", at(0.5f, -2.85f, 0), sz(1, 0.3f, 1), a.RightLegColor, Region::RightLeg, 0.85f, 1},
            {"LeftUpperLeg", at(-0.5f, -1.5f, 0), sz(1, 1, 1), a.LeftLegColor, Region::LeftLeg, 0, 0.5f},
            {"LeftLowerLeg", at(-0.5f, -2.35f, 0), sz(1, 0.7f, 1), a.LeftLegColor, Region::LeftLeg, 0.5f, 0.85f},
            {"LeftFoot", at(-0.5f, -2.85f, 0), sz(1, 0.3f, 1), a.LeftLegColor, Region::LeftLeg, 0.85f, 1},
        };
        // Both ends of every joint, so asset parts and blocky parts can be mixed.
        for (const Joint &j : kR15Joints) {
            Vector3 world = j.Position * s;
            if (std::string(j.Child) == "Head")
                world = Vector3(0, 1.0f * s.Y, 0);
            for (const char *name : {j.Parent, j.Child})
                if (Limb *l = FindLimb(name))
                    l->Attachments[j.Attachment] = CFrame(world - l->CF.Position);
        }
        for (const BodyAttachment &att : kBodyAttachments) {
            Limb *l = FindLimb(att.R15Part);
            if (!l)
                continue;
            Vector3 world = att.Position * s;
            if (l->IsHead) // head attachments follow the head's own scale from its centre
                world = l->CF.Position + (att.Position - Vector3(0, 1.5f, 0)) * mAvatar.Head;
            l->Attachments[att.Name] = CFrame(world - l->CF.Position);
        }
    }

    // Works out what an asset is from what it contains.
    void Classify(Instance *container, int depth) {
        for (Instance *child : container->GetChildren()) {
            const std::string &cls = child->ClassName;
            if (cls == "Accessory" || cls == "Hat" || cls == "Accoutrement") {
                mAccessories.push_back(child);
            } else if (cls == "Tool" || cls == "HopperBin") {
                if (!mGear) mGear = child;
            } else if (cls == "Shirt") {
                mShirt = Props::Content(child, {"ShirtTemplate"});
            } else if (cls == "Pants") {
                mPants = Props::Content(child, {"PantsTemplate"});
            } else if (cls == "ShirtGraphic") {
                mGraphic = Props::Content(child, {"Graphic"});
            } else if (cls == "Decal") {
                if (std::string tex = Props::Content(child, {"Texture"}); !tex.empty())
                    mFace = tex;
            } else if (cls == "SpecialMesh") {
                mHeadMesh = child;
            } else if (cls == "CharacterMesh") {
                ApplyCharacterMesh(child);
            } else if (cls == "MeshPart") {
                if (mAvatar.Rig == AvatarDescription::RigType::R15) {
                    ApplyR15Part(child);
                } else if (child->Name == "Head" && !mHeadMesh) {
                    if (Limb *head = FindLimb("Head")) {
                        PartDescription desc;
                        if (SceneBuilder::DescribePart(child, desc))
                            head->AssetPart = desc;
                    }
                }
            } else if (cls == "Folder" || cls == "Model") {
                const std::string &n = child->Name;
                if (n == "R6" && mAvatar.Rig == AvatarDescription::RigType::R15)
                    continue;
                if ((n == "R15Fixed" || n == "R15") && HasSibling(container, "R15ArtistIntent"))
                    continue;
                if ((n.starts_with("R15")) && mAvatar.Rig == AvatarDescription::RigType::R6)
                    continue;
                if (depth < 3)
                    Classify(child, depth + 1);
            }
        }
    }

    static bool HasSibling(Instance *container, const char *name) {
        for (Instance *c : container->GetChildren())
            if (c->Name == name)
                return true;
        return false;
    }

    void ApplyCharacterMesh(Instance *cm) {
        if (mAvatar.Rig != AvatarDescription::RigType::R6)
            return;
        const int64_t part = Props::Int(cm, {"BodyPart"}).value_or(-1);
        if (part < 1 || part > 5) // the head comes from a SpecialMesh, never a CharacterMesh
            return;
        Limb *limb = FindLimb(kCharacterMeshLimbs[part]);
        if (!limb)
            return;
        limb->CharacterMeshId = AssetUrl(Props::Int(cm, {"MeshId"}).value_or(0));
        limb->CharacterBaseId = AssetUrl(Props::Int(cm, {"BaseTextureId"}).value_or(0));
        limb->CharacterOverlayId = AssetUrl(Props::Int(cm, {"OverlayTextureId"}).value_or(0));
    }

    void ApplyR15Part(Instance *mp) {
        Limb *limb = FindLimb(mp->Name);
        PartDescription desc;
        if (!limb || !SceneBuilder::DescribePart(mp, desc))
            return;
        const Vector3 s = limb->IsHead ? Vector3(mAvatar.Head, mAvatar.Head, mAvatar.Head) : BodyScale();
        desc.Size = desc.Size * s;
        limb->Size = desc.Size;
        limb->AssetPart = desc;
        for (Instance *child : mp->GetChildren())
            if (child->ClassName == "Attachment")
                if (auto cf = Props::GetCFrame(child, "CFrame")) {
                    CFrame scaled = *cf;
                    scaled.Position = scaled.Position * s;
                    limb->Attachments[child->Name] = scaled;
                }
    }

    void AssembleR15() {
        // Walk out from the lower torso, placing each child so its end of the joint meets the
        // parent's. Blocky parts already agree with themselves; asset parts snap into place.
        for (const Joint &j : kR15Joints) {
            Limb *parent = FindLimb(j.Parent), *child = FindLimb(j.Child);
            if (!parent || !child)
                continue;
            auto pa = parent->Attachments.find(j.Attachment);
            auto ca = child->Attachments.find(j.Attachment);
            if (pa == parent->Attachments.end() || ca == child->Attachments.end())
                continue;
            child->CF = parent->CF * pa->second * ca->second.Inverse();
        }
    }

    void RaiseRightArm(bool r15) {
        // The "holding a tool" pose: the right arm swings forward to point straight ahead.
        const CFrame rotation = CFrame::Angles(kPi / 2, 0, 0);
        Vector3 pivot;
        std::vector<Limb *> arm;
        if (r15) {
            Limb *upper = FindLimb("RightUpperArm");
            if (!upper)
                return;
            auto it = upper->Attachments.find("RightShoulderRigAttachment");
            pivot = upper->CF.PointToWorldSpace(it != upper->Attachments.end() ? it->second.Position : Vector3(0, 0.5f, 0));
            for (const char *n : {"RightUpperArm", "RightLowerArm", "RightHand"})
                if (Limb *l = FindLimb(n)) arm.push_back(l);
        } else {
            Limb *a = FindLimb("Right Arm");
            if (!a)
                return;
            pivot = a->CF.PointToWorldSpace({0, 0.5f, 0});
            arm.push_back(a);
        }
        const CFrame about = CFrame(pivot) * rotation * CFrame(-pivot);
        for (Limb *l : arm)
            l->CF = about * l->CF;
    }

    ImagePtr BuildR6ClothingAtlas(const ImagePtr &shirt, const ImagePtr &pants, const ImagePtr &graphic) {
        if (!shirt && !pants && !graphic)
            return nullptr;
        Image atlas(1024, 512);
        bool drewAny = false;
        if (pants) {
            if (MeshPtr m = mResources.GetMesh("rbxasset://avatar/compositing/CompositPantsTemplate.mesh")) {
                RasterizeCompositeMesh(atlas, *m, *pants);
                drewAny = true;
            }
        }
        if (shirt) {
            if (MeshPtr m = mResources.GetMesh("rbxasset://avatar/compositing/CompositShirtTemplate.mesh")) {
                RasterizeCompositeMesh(atlas, *m, *shirt);
                drewAny = true;
            }
        }
        if (graphic) {
            if (MeshPtr m = mResources.GetMesh("rbxasset://avatar/compositing/CompositTShirt.mesh")) {
                RasterizeCompositeMesh(atlas, *m, *graphic);
                drewAny = true;
            }
        }
        if (!drewAny) {
            auto drawTorso = [&](const Image &img) {
                BlitRectRotated90CCW(atlas, 32, 0, 128, 64, img, kTemplate[0][static_cast<int>(BoxFace::Right)]);
                BlitRectRotated90CCW(atlas, 32, 64, 128, 128, img, kTemplate[0][static_cast<int>(BoxFace::Front)]);
                BlitRectRotated90CCW(atlas, 32, 192, 128, 64, img, kTemplate[0][static_cast<int>(BoxFace::Left)]);
                BlitRectRotated90CCW(atlas, 32, 256, 128, 128, img, kTemplate[0][static_cast<int>(BoxFace::Back)]);
                BlitRectRotated90CCW(atlas, 32, 384, 128, 64, img, kTemplate[0][static_cast<int>(BoxFace::Right)]);
            };
            if (pants)
                drawTorso(*pants);
            if (shirt)
                drawTorso(*shirt);
        }
        return std::make_shared<const Image>(std::move(atlas));
    }

    ImagePtr BuildR15ClothingAtlas(Region region, const ImagePtr &shirt, const ImagePtr &pants) {
        if (region == Region::Torso) {
            if (!shirt && !pants)
                return nullptr;
            MeshPtr m = mResources.GetMesh("rbxasset://avatar/compositing/R15CompositTorsoBase.mesh");
            if (!m)
                return nullptr;
            Image atlas(388, 268);
            if (pants)
                RasterizeCompositeMesh(atlas, *m, *pants);
            if (shirt)
                RasterizeCompositeMesh(atlas, *m, *shirt);
            return std::make_shared<const Image>(std::move(atlas));
        }
        const ImagePtr &src = (region == Region::LeftArm || region == Region::RightArm) ? shirt : pants;
        if (!src)
            return nullptr;
        const bool left = (region == Region::LeftArm || region == Region::LeftLeg);
        MeshPtr m = mResources.GetMesh(left ? "rbxasset://avatar/compositing/R15CompositLeftArmBase.mesh"
                                            : "rbxasset://avatar/compositing/R15CompositRightArmBase.mesh");
        if (!m)
            return nullptr;
        Image atlas(264, 284);
        RasterizeCompositeMesh(atlas, *m, *src);
        return std::make_shared<const Image>(std::move(atlas));
    }

    void DrawBody(AvatarScene &out) {
        const ImagePtr shirt = mShirt.empty() ? nullptr : mResources.GetImage(mShirt);
        const ImagePtr pants = mPants.empty() ? nullptr : mResources.GetImage(mPants);
        const ImagePtr graphic = mGraphic.empty() ? nullptr : mResources.GetImage(mGraphic);
        ImagePtr torsoCloth = shirt ? shirt : pants;
        if (shirt && pants) {
            // Pants underneath, shirt over them, the way the engine layers them.
            Image combined = *pants;
            combined.Composite(*shirt);
            torsoCloth = std::make_shared<const Image>(std::move(combined));
        }
        auto clothingFor = [&](Region region) -> const ImagePtr & {
            static const ImagePtr kNone;
            switch (region) {
            case Region::Torso: return torsoCloth;
            case Region::RightArm: case Region::LeftArm: return shirt;
            case Region::RightLeg: case Region::LeftLeg: return pants;
            default: return kNone;
            }
        };

        ImagePtr r6Atlas;
        bool r6AtlasBuilt = false;
        ImagePtr r15Atlases[6];
        bool r15Built[6] {};

        for (Limb &limb : mLimbs) {
            const size_t first = mBuilder.GetScene().Items.size();
            if (limb.IsHead) {
                DrawHead(limb);
            } else {
                const ImagePtr &cloth = clothingFor(limb.Clothing);
                const bool hasR15Mesh = limb.AssetPart && !limb.AssetPart->MeshId.empty() && mResources.GetMesh(limb.AssetPart->MeshId);
                const bool hasR6Mesh = !hasR15Mesh && !limb.CharacterMeshId.empty() && mResources.GetMesh(limb.CharacterMeshId);
                if (hasR15Mesh || hasR6Mesh) {
                    PartDescription desc;
                    if (hasR15Mesh) {
                        desc = *limb.AssetPart;
                    } else {
                        desc.Mesh = PartDescription::MeshKind::Special;
                        desc.SpecialMeshType = 5;
                        desc.MeshId = limb.CharacterMeshId;
                        desc.Size = limb.Size;
                    }
                    desc.CFrame = limb.CF;
                    desc.Color = limb.Color;
                    desc.Transparency = 0;
                    desc.Decals.clear();

                    ImagePtr overlay;
                    if (hasR6Mesh) {
                        if (!r6AtlasBuilt) {
                            r6Atlas = BuildR6ClothingAtlas(shirt, pants, graphic);
                            r6AtlasBuilt = true;
                        }
                        overlay = r6Atlas;
                        if (!overlay && !limb.CharacterBaseId.empty())
                            overlay = mResources.GetImage(limb.CharacterBaseId);
                        if (!limb.CharacterOverlayId.empty()) {
                            if (ImagePtr charOverlay = mResources.GetImage(limb.CharacterOverlayId)) {
                                if (overlay) {
                                    Image combined = *overlay;
                                    combined.Composite(*charOverlay);
                                    overlay = std::make_shared<const Image>(std::move(combined));
                                } else {
                                    overlay = charOverlay;
                                }
                            }
                        }
                    } else {
                        const int ri = static_cast<int>(limb.Clothing);
                        if (ri > 0 && ri < 6 && !r15Built[ri]) {
                            r15Atlases[ri] = BuildR15ClothingAtlas(limb.Clothing, shirt, pants);
                            r15Built[ri] = true;
                        }
                        if (ri > 0 && ri < 6 && r15Atlases[ri])
                            overlay = r15Atlases[ri];
                        else if (cloth)
                            overlay = cloth;
                    }
                    if (overlay) {
                        desc.TextureId.clear();
                        desc.OverlayTexture = overlay;
                    }
                    mBuilder.AddPart(desc);
                    if (hasR15Mesh && limb.Name == "UpperTorso")
                        DrawGraphic(limb);
                } else if (cloth) {
                    Material mat;
                    mat.Color = limb.Color;
                    mat.Texture = cloth;
                    mat.Mode = TextureMode::Overlay;
                    mBuilder.AddTexturedBox(limb.CF, limb.Size, TemplateFaces(limb.Clothing, limb.V0, limb.V1), mat, Bevel(limb));
                    if (limb.Name == "Torso" || limb.Name == "UpperTorso")
                        DrawGraphic(limb);
                } else {
                    PartDescription desc;
                    desc.Name = limb.Name;
                    desc.CFrame = limb.CF;
                    desc.Size = limb.Size;
                    desc.Color = limb.Color;
                    desc.R6Body = Bevel(limb);
                    mBuilder.AddPart(desc);
                    if (limb.Name == "Torso" || limb.Name == "UpperTorso")
                        DrawGraphic(limb);
                }
            }
            if (limb.IsHead) {
                // The head part's box, not its mesh: a headshot zooms to the part's extents, as Studio does.
                for (int i = 0; i < 8; ++i)
                    out.Head.Add(limb.CF.PointToWorldSpace({(i & 1 ? 0.5f : -0.5f) * limb.Size.X, (i & 2 ? 0.5f : -0.5f) * limb.Size.Y,
                                                            (i & 4 ? 0.5f : -0.5f) * limb.Size.Z}));
                out.HeadBounds.Add(ItemBounds(first));
            }
        }
    }

    // R6 limbs are drawn with the engine's bevelled body meshes.
    PartDescription::BodyPart Bevel(const Limb &limb) const {
        if (mAvatar.Rig != AvatarDescription::RigType::R6)
            return PartDescription::BodyPart::None;
        return limb.Name == "Torso" ? PartDescription::BodyPart::Torso : PartDescription::BodyPart::Limb;
    }

    static bool HasTag(Instance *inst, std::string_view tag) {
        const std::string raw = Props::Content(inst, {"Tags"});
        size_t pos = 0;
        while (pos <= raw.size()) {
            size_t next = raw.find('\0', pos);
            if (next == std::string::npos)
                next = raw.size();
            if (std::string_view(raw).substr(pos, next - pos) == tag)
                return true;
            pos = next + 1;
        }
        return false;
    }

    void DrawHead(const Limb &limb) {
        PartDescription head;
        head.Name = "Head";
        head.CFrame = limb.CF;
        head.Size = limb.Size;
        head.Color = limb.Color;
        if (limb.AssetPart && !limb.AssetPart->MeshId.empty() && mResources.GetMesh(limb.AssetPart->MeshId)) {
            head = *limb.AssetPart;
            head.CFrame = limb.CF;
            head.Color = limb.Color;
            head.Decals.clear();
            if (!head.TextureId.empty()) {
                if (ImagePtr tex = mResources.GetImage(head.TextureId)) {
                    head.OverlayTexture = tex;
                    head.TextureId.clear();
                }
            }
            mBuilder.AddPart(head);
            return;
        }
        head.Mesh = PartDescription::MeshKind::Special;
        head.SpecialMeshType = 0;
        head.MeshScale = {1.25f, 1.25f, 1.25f};
        bool suppressFace = false;
        if (mHeadMesh) {
            const int meshType = static_cast<int>(Props::Int(mHeadMesh, {"MeshType"}).value_or(5));
            const std::string meshId = Props::Content(mHeadMesh, {"MeshId", "MeshID"});
            if (meshType != 5 || (!meshId.empty() && mResources.GetMesh(meshId))) {
                head.SpecialMeshType = meshType;
                head.MeshId = meshId;
                const std::string texId = Props::Content(mHeadMesh, {"TextureId", "TextureID"});
                if (!texId.empty()) {
                    if (ImagePtr tex = mResources.GetImage(texId)) {
                        head.OverlayTexture = tex;
                        suppressFace = true;
                    }
                }
                if (HasTag(mHeadMesh, "NoFace"))
                    suppressFace = true;
                for (Instance *c : mHeadMesh->GetChildren())
                    if (c->Name == "NoFace")
                        suppressFace = true;
                head.MeshScale = Props::Vec3(mHeadMesh, {"Scale"}).value_or(Vector3(1, 1, 1));
                head.MeshOffset = Props::Vec3(mHeadMesh, {"Offset"}).value_or(Vector3());
                if (mAvatar.Rig == AvatarDescription::RigType::R15)
                    head.MeshScale = head.MeshScale * mAvatar.Head;
            }
        }
        if (!suppressFace && !mFace.empty() && mResources.GetImage(mFace)) {
            SurfaceDecal face;
            face.Face = BoxFace::Front;
            face.Texture = mFace;
            head.Decals.push_back(face);
        }
        mBuilder.AddPart(head);
    }

    void DrawGraphic(const Limb &torso) {
        if (mGraphic.empty())
            return;
        SurfaceDecal d;
        d.Face = BoxFace::Front;
        d.Texture = mGraphic;
        // A T-shirt covers the whole front of the R6 torso; on R15 the upper torso's front.
        mBuilder.AddProjectedDecal(Meshes::Box(), Matrix4::Scale(torso.Size), torso.CF, d);
    }

    Region3 ItemBounds(size_t first) {
        Region3 bounds;
        const auto &items = mBuilder.GetScene().Items;
        for (size_t idx = first; idx < items.size(); ++idx) {
            const DrawItem &item = items[idx];
            if (!item.Mesh || !item.Mesh->Bounds.Valid())
                continue;
            const Region3 &b = item.Mesh->Bounds;
            for (int i = 0; i < 8; ++i)
                bounds.Add(item.World.PointToWorldSpace({(i & 1) ? b.Max.X : b.Min.X, (i & 2) ? b.Max.Y : b.Min.Y,
                                                         (i & 4) ? b.Max.Z : b.Min.Z}));
        }
        return bounds;
    }

    std::optional<CFrame> BodyAttachmentWorld(const std::string &name) {
        for (const Limb &l : mLimbs) {
            auto it = l.Attachments.find(name);
            if (it != l.Attachments.end())
                return l.CF * it->second;
        }
        return std::nullopt;
    }

    // Moves every part under a container rigidly so that `handle` ends up at `target`.
    void DrawRigid(Instance *container, Instance *handle, const CFrame &target, Region3 *bounds) {
        PartDescription handleDesc;
        if (!SceneBuilder::DescribePart(handle, handleDesc))
            return;
        const CFrame delta = target * handleDesc.CFrame.Inverse();
        const size_t first = mBuilder.GetScene().Items.size();
        std::vector<Instance *> stack {container};
        while (!stack.empty()) {
            Instance *inst = stack.back();
            stack.pop_back();
            PartDescription desc;
            if (SceneBuilder::DescribePart(inst, desc)) {
                desc.CFrame = inst == handle ? target : delta * desc.CFrame;
                mBuilder.AddPart(desc);
            }
            for (Instance *c : inst->GetChildren())
                stack.push_back(c);
        }
        if (bounds)
            bounds->Add(ItemBounds(first));
    }

    static Instance *FindHandle(Instance *container) {
        for (Instance *c : container->GetChildren())
            if (c->Name == "Handle" && SceneBuilder::IsPart(c))
                return c;
        for (Instance *c : container->GetDescendants())
            if (SceneBuilder::IsPart(c))
                return c;
        return nullptr;
    }

    void DrawAccessories(AvatarScene &out) {
        for (Instance *acc : mAccessories) {
            Instance *handle = FindHandle(acc);
            if (!handle)
                continue;
            std::optional<CFrame> target;
            bool onHead = false;
            for (Instance *c : handle->GetChildren()) {
                if (c->ClassName != "Attachment")
                    continue;
                if (auto body = BodyAttachmentWorld(c->Name)) {
                    const CFrame local = Props::GetCFrame(c, "CFrame").value_or(CFrame());
                    target = *body * local.Inverse();
                    onHead = c->Name.starts_with("Hat") || c->Name.starts_with("Hair") || c->Name.starts_with("Face");
                    break;
                }
            }
            if (!target) {
                // Legacy hats: Head * (0, Head.Size.Y / 2, 0) * AttachmentPoint:Inverse().
                const Limb *head = FindLimb("Head");
                if (!head)
                    continue;
                const CFrame point = Props::GetCFrame(acc, "AttachmentPoint").value_or(CFrame());
                target = head->CF * CFrame(Vector3(0, head->Size.Y * 0.5f, 0)) * point.Inverse();
                onHead = true;
            }
            DrawRigid(acc, handle, *target, onHead ? &out.HeadBounds : nullptr);
        }
    }

    void DrawGear() {
        if (!mGear)
            return;
        Instance *handle = FindHandle(mGear);
        if (!handle)
            return;
        const Limb *hand = FindLimb(mAvatar.Rig == AvatarDescription::RigType::R15 ? "RightHand" : "Right Arm");
        if (!hand)
            return;
        // The RightGrip weld: C0 = (0, -Size.Y / 2, 0) * Angles(-pi/2, 0, 0), C1 = Tool.Grip.
        const CFrame c0 = CFrame(Vector3(0, -hand->Size.Y * 0.5f, 0)) * CFrame::Angles(-kPi / 2, 0, 0);
        const CFrame grip = Props::GetCFrame(mGear, "Grip").value_or(CFrame());
        DrawRigid(mGear, handle, hand->CF * c0 * grip.Inverse(), nullptr);
    }
};
}

AvatarScene NoobWarrior::Render::BuildAvatarScene(const AvatarDescription &avatar, ResourceCache &resources) {
    return AvatarAssembler(avatar, resources).Build();
}
