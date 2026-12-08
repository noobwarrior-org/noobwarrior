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
// File: Avatar.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Assembles an R6 or R15 character from an avatar description: body colours, body
//              parts, clothing, face, accessories and gear, posed the way thumbnails show them.
#pragma once
#include <NoobWarrior/Render/AssetSource.h>
#include <NoobWarrior/Render/Scene.h>

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace NoobWarrior::Render {
struct AvatarDescription {
    enum class RigType { R6, R15 } Rig {RigType::R6};

    Color3 HeadColor {Color3::FromHex(0xF5CD30)};
    Color3 TorsoColor {Color3::FromHex(0x0D69AC)};
    Color3 LeftArmColor {Color3::FromHex(0xF5CD30)};
    Color3 RightArmColor {Color3::FromHex(0xF5CD30)};
    Color3 LeftLegColor {Color3::FromHex(0xA4BD47)};
    Color3 RightLegColor {Color3::FromHex(0xA4BD47)};

    // Worn asset ids. What each one is gets worked out from its contents, so the asset type is
    // not needed.
    std::vector<int64_t> Assets;

    // R15 body scales; ignored for R6.
    float Height {1}, Width {1}, Depth {1}, Head {1};

    // The /v1.1/avatar-fetch body (AvatarAppearance::BuildAvatarFetchJsonForUser).
    static AvatarDescription FromAvatarFetchJson(const nlohmann::json &json);
    // The avatar editor's shape: { avatarType, colors = { head = "#RRGGBB", ... }, worn = {...},
    // scales = { height, width, head, ... } }.
    static AvatarDescription FromEditorJson(const nlohmann::json &json);

    // Stable across runs; two descriptions with the same key render identically.
    std::string CacheKey() const;
};

enum class AvatarView { FullBody, Headshot };

struct AvatarScene {
    Render::Scene Scene;
    // The head and whatever is attached to it.
    Region3 HeadBounds;
    // The head part's box (its Size, not its mesh), which a headshot is framed on.
    Region3 Head;
};

AvatarScene BuildAvatarScene(const AvatarDescription &avatar, ResourceCache &resources);
}
