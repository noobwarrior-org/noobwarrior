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
// File: PropertyReader.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Reads RobloxFile property values into render types. The binary and XML readers
//              store some types differently (an Enum is uint32 from both, but an int property can
//              arrive as int32, int64 or float depending on the file), so each getter accepts any
//              representation that makes sense and tries the names in order.
#pragma once
#include <NoobWarrior/Render/Math.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/CFrame.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/Color3.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/Color3uint8.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/Content.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/ContentId.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/Vector3.h>
#include <NoobWarrior/Roblox/FileFormat/Tree/Instance.h>

#include <initializer_list>
#include <optional>
#include <string>

namespace NoobWarrior::Render::Props {
namespace DT = Roblox::DataTypes;

inline const Roblox::Property *Find(Roblox::Instance *inst, std::initializer_list<const char *> names) {
    if (inst == nullptr)
        return nullptr;
    for (const char *name : names)
        if (const Roblox::Property *p = inst->GetProperty(name); p != nullptr && p->HasValue())
            return p;
    return nullptr;
}

inline std::optional<float> Float(Roblox::Instance *inst, std::initializer_list<const char *> names) {
    const Roblox::Property *p = Find(inst, names);
    if (!p) return std::nullopt;
    if (auto v = p->CastValue<float>()) return *v;
    if (auto v = p->CastValue<double>()) return static_cast<float>(*v);
    if (auto v = p->CastValue<int32_t>()) return static_cast<float>(*v);
    if (auto v = p->CastValue<int64_t>()) return static_cast<float>(*v);
    return std::nullopt;
}

inline std::optional<int64_t> Int(Roblox::Instance *inst, std::initializer_list<const char *> names) {
    const Roblox::Property *p = Find(inst, names);
    if (!p) return std::nullopt;
    if (auto v = p->CastValue<uint32_t>()) return static_cast<int64_t>(*v);
    if (auto v = p->CastValue<int32_t>()) return static_cast<int64_t>(*v);
    if (auto v = p->CastValue<int64_t>()) return *v;
    if (auto v = p->CastValue<float>()) return static_cast<int64_t>(*v);
    if (auto v = p->CastValue<double>()) return static_cast<int64_t>(*v);
    return std::nullopt;
}

inline std::optional<Vector3> Vec3(Roblox::Instance *inst, std::initializer_list<const char *> names) {
    const Roblox::Property *p = Find(inst, names);
    if (!p) return std::nullopt;
    if (auto v = p->CastValue<DT::Vector3>()) return Vector3(v->X, v->Y, v->Z);
    return std::nullopt;
}

inline std::optional<Color3> Color(Roblox::Instance *inst, std::initializer_list<const char *> names) {
    const Roblox::Property *p = Find(inst, names);
    if (!p) return std::nullopt;
    if (auto v = p->CastValue<DT::Color3>()) return Color3(v->R, v->G, v->B);
    if (auto v = p->CastValue<DT::Color3uint8>()) return Color3::FromRGB(v->R, v->G, v->B);
    return std::nullopt;
}

inline std::optional<Color3> Color3uint8(Roblox::Instance *inst, const char *name) {
    return Color(inst, {name});
}

// A content URL whichever way the file stored it: Content, ContentId or a plain string.
inline std::string Content(Roblox::Instance *inst, std::initializer_list<const char *> names) {
    if (inst == nullptr)
        return {};
    for (const char *name : names) {
        const Roblox::Property *p = inst->GetProperty(name);
        if (!p || !p->HasValue())
            continue;
        if (auto v = p->CastValue<DT::Content>(); v && !v->Uri.empty()) return v->Uri;
        if (auto v = p->CastValue<DT::ContentId>(); v && !v->Uri.empty()) return v->Uri;
        if (auto v = p->CastValue<std::string>(); v && !v->empty()) return *v;
    }
    return {};
}

inline std::optional<CFrame> GetCFrame(Roblox::Instance *inst, const char *name) {
    const Roblox::Property *p = Find(inst, {name});
    if (!p) return std::nullopt;
    if (auto v = p->CastValue<DT::CFrame>()) return CFrame::FromComponents(v->Components);
    return std::nullopt;
}
}
