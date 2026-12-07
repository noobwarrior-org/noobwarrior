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
// File: AvatarAppearance.cpp
// Started by: Hattozo
// Started on: 6/18/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/Roblox/Api/Asset.h>
#include <NoobWarrior/Roblox/DataType/BrickColor.h>
#include <NoobWarrior/Roblox/DataType/Color3.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "FFlagJson/AvatarRules.json.inc.cpp"

using namespace NoobWarrior;
using AssetType = Roblox::AssetType;

namespace {

struct WornAsset {
    int64_t Id;
    int     TypeId; // Roblox::AssetType value
};

// The local player's appearance, assembled from the registry once, then formatted for either
// endpoint. Body colors are kept as BrickColor *names* (what the registry stores) and resolved to
// both the exact numeric BrickColor id and the exact hex on demand.
struct Appearance {
    std::vector<WornAsset> Worn;
    std::map<std::string, int64_t> Animations; // state name ("run", "walk", ...) -> animation asset id
    std::string HeadColor, TorsoColor, RightArmColor, LeftArmColor, RightLegColor, LeftLegColor;
    double Height, Width, Head, Depth, Proportion, BodyType;
    std::string AvatarType = "R6"; // "R6" or "R15"
    bool HasShirt = false, HasPants = false;
};

// Exact hex for a BrickColor name (no nearest-match: the registry only ever stores palette names).
std::string HexForBrickName(const std::string& name) {
    for (const auto& entry : Roblox::BrickColor::Palette)
        if (name == entry.name)
            return entry.hex;
    return "#A3A2A5"; // Medium stone grey
}

// Exact numeric BrickColor id for a name; defaults to Medium stone grey (194) for an unknown name.
int BrickColorIdForName(const std::string& name) {
    int n = Roblox::BrickColor::NumberForName(name);
    return n >= 0 ? n : 194;
}

// Resolves a worn asset's Roblox asset type from whichever mounted database holds it, defaulting to
// `fallback` when no mounted database knows the asset.
int ResolveType(Core* core, int64_t id, AssetType fallback) {
    if (auto summary = core->GetEmuDbManager()->GetAssetSummary(id); summary.has_value() && summary->Type != 0)
        return summary->Type;
    return static_cast<int>(fallback);
}

Appearance ReadAppearance(Core* core) {
    Appearance a{};
    Registry* reg = core->GetRegistry();

    auto regId = [&](const char* key) -> int64_t {
        return reg->GetKeyValue<int64_t>(key).value_or(0);
    };
    auto add = [&](int64_t id, int typeId) {
        if (id > 0) a.Worn.push_back({ id, typeId });
    };

    // Clothing (fixed types).
    int64_t shirt = regId("user.appearance.shirt");
    int64_t pants = regId("user.appearance.pants");
    a.HasShirt = shirt > 0;
    a.HasPants = pants > 0;
    add(shirt, static_cast<int>(AssetType::Shirt));
    add(pants, static_cast<int>(AssetType::Pants));
    add(regId("user.appearance.tshirt"), static_cast<int>(AssetType::TShirt));
    add(regId("user.appearance.face"),   static_cast<int>(AssetType::Face));

    // Body-part overrides: prefer the database's real type (could be a Package/DynamicHead),
    // falling back to the classic part type for the slot.
    struct BodySlot { const char* key; AssetType fallback; };
    const BodySlot bodySlots[] = {
        {"user.appearance.body.package",   AssetType::Package},
        {"user.appearance.body.head",      AssetType::Head},
        {"user.appearance.body.torso",     AssetType::Torso},
        {"user.appearance.body.left_arm",  AssetType::LeftArm},
        {"user.appearance.body.right_arm", AssetType::RightArm},
        {"user.appearance.body.left_leg",  AssetType::LeftLeg},
        {"user.appearance.body.right_leg", AssetType::RightLeg},
    };
    for (const auto& slot : bodySlots) {
        int64_t id = regId(slot.key);
        if (id > 0) add(id, ResolveType(core, id, slot.fallback));
    }

    // Animations: each per-state id is both worn as an asset of its animation type AND listed in the
    // animationAssetIds map keyed by state name (the engine reads the map).
    struct AnimSlot { const char* key; const char* name; AssetType type; };
    const AnimSlot animSlots[] = {
        {"user.appearance.animation.climb", "climb", AssetType::ClimbAnimation},
        {"user.appearance.animation.fall",  "fall",  AssetType::FallAnimation},
        {"user.appearance.animation.idle",  "idle",  AssetType::IdleAnimation},
        {"user.appearance.animation.jump",  "jump",  AssetType::JumpAnimation},
        {"user.appearance.animation.run",   "run",   AssetType::RunAnimation},
        {"user.appearance.animation.swim",  "swim",  AssetType::SwimAnimation},
        {"user.appearance.animation.walk",  "walk",  AssetType::WalkAnimation},
    };
    for (const auto& slot : animSlots) {
        int64_t animId = regId(slot.key);
        if (animId > 0) {
            add(animId, static_cast<int>(slot.type));
            a.Animations[slot.name] = animId;
        }
    }

    // Accessories: a Lua array of asset ids whose types are resolved from the databases.
    if (auto table = reg->GetKeyValue<sol::table>("user.appearance.accessories"); table.has_value()) {
        const std::size_t count = table->size();
        for (std::size_t i = 1; i <= count; ++i) {
            sol::object obj = (*table)[i];
            if (obj.get_type() != sol::type::number)
                continue;
            int64_t id = obj.as<int64_t>();
            add(id, ResolveType(core, id, AssetType::Hat));
        }
    }

    // Body colors (BrickColor names, resolved to exact id+hex when formatted).
    auto colorName = [&](const char* key, const char* def) -> std::string {
        return reg->GetKeyValue<std::string>(key).value_or(def);
    };
    a.HeadColor     = colorName("user.appearance.color.head",      "Bright yellow");
    a.TorsoColor    = colorName("user.appearance.color.torso",     "Bright blue");
    a.RightArmColor = colorName("user.appearance.color.right_arm", "Bright yellow");
    a.LeftArmColor  = colorName("user.appearance.color.left_arm",  "Bright yellow");
    a.RightLegColor = colorName("user.appearance.color.right_leg", "Br. yellowish green");
    a.LeftLegColor  = colorName("user.appearance.color.left_leg",  "Br. yellowish green");

    // Scales. The registry stores 0 as "unset"; the multiplicative scales (height/width/head/depth)
    // must be 1.0 in that case or the character renders zero-sized. Proportion/bodyType are additive
    // 0..1 morphs where 0 is the correct default.
    auto multScale = [&](const char* key) -> double {
        double v = reg->GetKeyValue<double>(key).value_or(0.0);
        return v > 0.0 ? v : 1.0;
    };
    a.Height     = multScale("user.appearance.scale.height");
    a.Width      = multScale("user.appearance.scale.width");
    a.Head       = multScale("user.appearance.scale.head");
    a.Depth      = multScale("user.appearance.scale.depth");
    a.Proportion = reg->GetKeyValue<double>("user.appearance.scale.proportion").value_or(0.0);
    a.BodyType   = reg->GetKeyValue<double>("user.appearance.scale.body_type").value_or(0.0);

    a.AvatarType = reg->GetKeyValue<std::string>("user.appearance.avatar_type").value_or("R6");
    if (a.AvatarType != "R6" && a.AvatarType != "R15")
        a.AvatarType = "R6";
    return a;
}

// The integer-id form (classic `bodyColors`): BrickColor palette numbers only. Kept as its own clean
// object so a strict engine-side parser never sees an unexpected field type.
nlohmann::json BodyColorIdsJson(const Appearance& a) {
    nlohmann::json j;
    j["headColorId"]    = BrickColorIdForName(a.HeadColor);
    j["torsoColorId"]   = BrickColorIdForName(a.TorsoColor);
    j["rightArmColorId"]= BrickColorIdForName(a.RightArmColor);
    j["leftArmColorId"] = BrickColorIdForName(a.LeftArmColor);
    j["rightLegColorId"]= BrickColorIdForName(a.RightLegColor);
    j["leftLegColorId"] = BrickColorIdForName(a.LeftLegColor);
    return j;
}

// The hex form (`bodyColor3s`): six-digit RRGGBB strings, no leading '#', matching Roblox. Separate
// object from the id form (Roblox never mixes the two).
nlohmann::json BodyColor3sJson(const Appearance& a) {
    auto stripHash = [](const std::string& hex) {
        return (!hex.empty() && hex.front() == '#') ? hex.substr(1) : hex;
    };
    nlohmann::json j;
    j["headColor3"]     = stripHash(HexForBrickName(a.HeadColor));
    j["torsoColor3"]    = stripHash(HexForBrickName(a.TorsoColor));
    j["rightArmColor3"] = stripHash(HexForBrickName(a.RightArmColor));
    j["leftArmColor3"]  = stripHash(HexForBrickName(a.LeftArmColor));
    j["rightLegColor3"] = stripHash(HexForBrickName(a.RightLegColor));
    j["leftLegColor3"]  = stripHash(HexForBrickName(a.LeftLegColor));
    return j;
}

nlohmann::json ScalesJson(const Appearance& a) {
    nlohmann::json j;
    j["height"]     = a.Height;
    j["width"]      = a.Width;
    j["head"]       = a.Head;
    j["depth"]      = a.Depth;
    j["proportion"] = a.Proportion;
    j["bodyType"]   = a.BodyType;
    return j;
}

nlohmann::json DefaultEmotesJson(Core* core) {
    nlohmann::json emotes = nlohmann::json::array();
    Registry* reg = core != nullptr ? core->GetRegistry() : nullptr;
    std::optional<sol::table> list = reg != nullptr ? reg->GetKeyValue<sol::table>("emu.avatar.emotes") : std::nullopt;
    if (!list.has_value())
        return emotes;
    for (const auto& [_, value] : *list) {
        if (value.get_type() != sol::type::table)
            continue;
        sol::table emote = value.as<sol::table>();
        int64_t id = emote.get<sol::optional<int64_t>>("asset_id").value_or(0);
        int position = emote.get<sol::optional<int>>("position").value_or(0);
        if (id <= 0 || position < 1 || position > 8)
            continue;
        nlohmann::json e;
        e["assetId"] = id;
        e["assetName"] = emote.get<sol::optional<std::string>>("name").value_or("");
        e["position"] = position;
        emotes.push_back(e);
    }
    return emotes;
}

// "both", "R6" or "R15" from emu.avatar.avatar_types.
std::string AllowedAvatarTypes(Core* core) {
    Registry* reg = core != nullptr ? core->GetRegistry() : nullptr;
    std::string types = reg != nullptr ? reg->GetKeyValue<std::string>("emu.avatar.avatar_types").value_or("both") : "both";
    return types == "R6" || types == "R15" ? types : "both";
}

void ApplyAvatarTypeRule(Core* core, Appearance& a) {
    std::string allowed = AllowedAvatarTypes(core);
    if (allowed != "both")
        a.AvatarType = allowed;
}

nlohmann::json BuildFetchJson(Core* core, Appearance a) {
    ApplyAvatarTypeRule(core, a);
    nlohmann::json j;
    j["resolvedAvatarType"] = a.AvatarType;
    j["equippedGearVersionIds"] = nlohmann::json::array();
    j["backpackGearVersionIds"] = nlohmann::json::array();

    nlohmann::json assetIds = nlohmann::json::array();
    for (const WornAsset& w : a.Worn) {
        nlohmann::json entry;
        entry["assetId"] = w.Id;
        entry["assetTypeId"] = w.TypeId;
        assetIds.push_back(entry);
    }
    j["assetAndAssetTypeIds"] = assetIds;

    nlohmann::json anims = nlohmann::json::object();
    for (const auto& [name, id] : a.Animations)
        anims[name] = id;
    j["animationAssetIds"] = anims;

    j["bodyColors"] = BodyColorIdsJson(a);
    j["bodyColor3s"] = BodyColor3sJson(a);
    j["scales"] = ScalesJson(a);
    j["emotes"] = nlohmann::json::array();
    return j;
}

// An avatar from emu.avatar.default or emu.avatar.guest. Anything missing or unusable in the registry
// keeps the built-in look, which matches what those keys are seeded with.
Appearance ReadPreset(Core* core, const char* preset) {
    const bool guest = std::string(preset) == "guest";
    Appearance a{};
    a.HeadColor = a.RightArmColor = a.LeftArmColor = guest ? "Institutional white" : "Bright yellow";
    a.TorsoColor = guest ? "Really black" : "Bright blue";
    a.RightLegColor = a.LeftLegColor = guest ? "Really black" : "Br. yellowish green";
    a.Height = a.Width = a.Head = a.Depth = 1.0;

    Registry* reg = core != nullptr ? core->GetRegistry() : nullptr;
    if (reg == nullptr)
        return a;
    const std::string base = std::format("emu.avatar.{}", preset);
    if (auto type = reg->GetKeyValue<std::string>(base + ".avatar_type"); type == "R6" || type == "R15")
        a.AvatarType = *type;
    auto color = [&](const char* part, std::string& out) {
        if (auto name = reg->GetKeyValue<std::string>(base + ".colors." + part);
            name.has_value() && Roblox::BrickColor::NumberForName(*name) >= 0)
            out = *name;
    };
    color("head", a.HeadColor);
    color("torso", a.TorsoColor);
    color("left_arm", a.LeftArmColor);
    color("right_arm", a.RightArmColor);
    color("left_leg", a.LeftLegColor);
    color("right_leg", a.RightLegColor);
    if (auto items = reg->GetKeyValue<sol::table>(base + ".items"); items.has_value()) {
        for (const auto& [_, value] : *items) {
            if (value.get_type() != sol::type::number)
                continue;
            int64_t id = value.as<int64_t>();
            if (id > 0)
                a.Worn.push_back({ id, ResolveType(core, id, AssetType::Hat) });
        }
    }
    return a;
}

Appearance ReadAppearanceFromDb(Core* core, int64_t userId) {
    Appearance a = ReadPreset(core, "default");
    EmuDb* db = core->GetEmuDbManager()->GetMasterDatabase();
    if (db == nullptr || db->Fail())
        return a;

    // Saving an avatar always writes body colours, so an account without any has never been changed
    // by its owner and keeps the whole default avatar, items and avatar type included.
    Statement saved = db->PrepareStatement("SELECT 1 FROM UserCharacterBodyColor WHERE Id = ? LIMIT 1;");
    saved.Bind(1, userId);
    if (saved.Step() != SQLITE_ROW)
        return a;
    a.Worn.clear();

    Statement items = db->PrepareStatement("SELECT AssetId FROM UserCharacterItem WHERE Id = ?;");
    items.Bind(1, userId);
    while (items.Step() == SQLITE_ROW) {
        int64_t assetId = items.GetInt64FromColumnIndex(0);
        if (assetId > 0)
            a.Worn.push_back({ assetId, ResolveType(core, assetId, AssetType::Hat) });
    }

    Statement colors = db->PrepareStatement("SELECT BodyPart, Color3 FROM UserCharacterBodyColor WHERE Id = ?;");
    colors.Bind(1, userId);
    while (colors.Step() == SQLITE_ROW) {
        int packed = static_cast<int>(colors.GetInt64FromColumnIndex(1));
        Roblox::Color3 c = Roblox::Color3::fromRGB((packed >> 16) & 0xFF, (packed >> 8) & 0xFF, packed & 0xFF);
        std::string name = Roblox::BrickColor(c).Name();
        switch (static_cast<UserCharacterBodyPart>(colors.GetIntFromColumnIndex(0))) {
        case UserCharacterBodyPart::Head:     a.HeadColor = name; break;
        case UserCharacterBodyPart::Torso:    a.TorsoColor = name; break;
        case UserCharacterBodyPart::RightArm: a.RightArmColor = name; break;
        case UserCharacterBodyPart::LeftArm:  a.LeftArmColor = name; break;
        case UserCharacterBodyPart::RightLeg: a.RightLegColor = name; break;
        case UserCharacterBodyPart::LeftLeg:  a.LeftLegColor = name; break;
        }
    }

    Statement scale = db->PrepareStatement(
        "SELECT CharacterBodyType, CharacterWidth, CharacterHeight, CharacterHead, CharacterProportions FROM User WHERE Id = ?;");
    scale.Bind(1, userId);
    if (scale.Step() == SQLITE_ROW) {
        auto mult = [&](int col) { double v = scale.GetDoubleFromColumnIndex(col); return v > 0.0 ? v : 1.0; };
        if (!scale.IsColumnIndexNull(0)) a.BodyType   = scale.GetDoubleFromColumnIndex(0);
        if (!scale.IsColumnIndexNull(1)) a.Width      = mult(1);
        if (!scale.IsColumnIndexNull(2)) a.Height     = mult(2);
        if (!scale.IsColumnIndexNull(3)) a.Head       = mult(3);
        if (!scale.IsColumnIndexNull(4)) a.Proportion = scale.GetDoubleFromColumnIndex(4);
    }
    a.AvatarType = a.BodyType >= 1.0 ? "R15" : "R6";
    return a;
}

}

nlohmann::json AvatarAppearance::BuildAvatarJson(Core* core) {
    Appearance a = ReadAppearance(core);
    ApplyAvatarTypeRule(core, a);

    nlohmann::json j;
    j["scales"] = ScalesJson(a);
    j["playerAvatarType"] = a.AvatarType;

    j["bodyColors"] = BodyColorIdsJson(a);
    j["bodyColor3s"] = BodyColor3sJson(a);

    nlohmann::json assets = nlohmann::json::array();
    for (const WornAsset& w : a.Worn) {
        nlohmann::json asset;
        asset["id"] = w.Id;
        asset["name"] = "";
        asset["currentVersionId"] = w.Id;
        asset["assetType"]["id"] = w.TypeId;
        asset["assetType"]["name"] = Roblox::AssetTypeAsTranslatableString(static_cast<AssetType>(w.TypeId));
        assets.push_back(asset);
    }
    j["assets"] = assets;

    j["defaultShirtApplied"] = !a.HasShirt;
    j["defaultPantsApplied"] = !a.HasPants;
    j["emotes"] = DefaultEmotesJson(core);
    return j;
}

nlohmann::json AvatarAppearance::BuildAvatarFetchJson(Core* core) {
    return BuildFetchJson(core, ReadAppearance(core));
}

nlohmann::json AvatarAppearance::BuildAvatarFetchJsonForUser(Core* core, int64_t userId) {
    return BuildFetchJson(core, ReadAppearanceFromDb(core, userId));
}

nlohmann::json AvatarAppearance::BuildGuestAvatarFetchJson(Core* core) {
    return BuildFetchJson(core, ReadPreset(core, "guest"));
}

std::string AvatarAppearance::AssetTypeKey(const std::string& name) {
    std::string key;
    for (char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c)))
            key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (!key.empty() && key.back() != '_')
            key += '_';
    }
    while (!key.empty() && key.back() == '_')
        key.pop_back();
    return key;
}

bool AvatarAppearance::IsLimitFixed(int id) {
    switch (static_cast<AssetType>(id)) {
    case AssetType::TShirt: case AssetType::Shirt: case AssetType::Pants:
    case AssetType::Face: case AssetType::Head:
    case AssetType::Torso: case AssetType::RightArm: case AssetType::LeftArm:
    case AssetType::LeftLeg: case AssetType::RightLeg:
    case AssetType::Gear:
        return true;
    default:
        // The animation types (48-56 movement, 61 emotes, 78 mood) and dynamic heads (79).
        return (id >= 48 && id <= 56) || id == 61 || id == 78 || id == 79;
    }
}

// Roblox's own limits, with accessories raised: noobWarrior's defaults before any server setting.
static void ApplyDefaultLimits(nlohmann::json& rules) {
    for (nlohmann::json& type : rules["wearableAssetTypes"]) {
        const int id = type.value("id", 0);
        // Hats and every accessory slot, rigid or layered; eyebrows and eyelashes are part of the
        // face and stay at one.
        if (id == 8 || (id >= 41 && id <= 47) || (id >= 64 && id <= 72))
            type["maxNumber"] = 10;
    }
}

// The engine wears exactly one of these (or none, for emotes), whatever a setting says.
static void ApplyFixedLimits(nlohmann::json& rules, const nlohmann::json& roblox) {
    for (nlohmann::json& type : rules["wearableAssetTypes"]) {
        const int id = type.value("id", 0);
        if (!AvatarAppearance::IsLimitFixed(id))
            continue;
        for (const nlohmann::json& original : roblox["wearableAssetTypes"])
            if (original.value("id", 0) == id)
                type["maxNumber"] = original.value("maxNumber", 1);
    }
}

nlohmann::json AvatarAppearance::BuildRulesJson(Core* core) {
    const nlohmann::json roblox = nlohmann::json::parse(AvatarRules_json);
    nlohmann::json j = roblox;
    ApplyDefaultLimits(j);
    Registry* reg = core != nullptr ? core->GetRegistry() : nullptr;
    if (reg == nullptr) {
        ApplyFixedLimits(j, roblox);
        return j;
    }

    std::string allowed = AllowedAvatarTypes(core);
    j["playerAvatarTypes"] = allowed == "both" ? nlohmann::json::array({ "R6", "R15" }) : nlohmann::json::array({ allowed });

    const std::pair<const char*, const char*> scales[] = {
        {"height", "height"}, {"width", "width"}, {"head", "head"}, {"proportion", "proportion"}, {"bodyType", "body_type"},
    };
    for (const auto& [jsonName, regName] : scales) {
        nlohmann::json& s = j["scales"][jsonName];
        double min = reg->GetKeyValue<double>(std::format("emu.avatar.scales.{}.min", regName)).value_or(s.value("min", 0.0));
        double max = reg->GetKeyValue<double>(std::format("emu.avatar.scales.{}.max", regName)).value_or(s.value("max", 1.0));
        if (min > max)
            std::swap(min, max);
        s["min"] = min;
        s["max"] = max;
    }

    if (auto limits = reg->GetKeyValue<sol::table>("emu.avatar.limits"); limits.has_value()) {
        for (nlohmann::json& type : j["wearableAssetTypes"]) {
            sol::object limit = (*limits)[AssetTypeKey(type.value("name", std::string()))];
            if (limit.get_type() == sol::type::number)
                type["maxNumber"] = std::max<int64_t>(0, limit.as<int64_t>());
        }
    }
    ApplyFixedLimits(j, roblox);
    return j;
}

std::string AvatarAppearance::ApplyRules(Core* core, nlohmann::json& avatar) {
    const nlohmann::json rules = BuildRulesJson(core);

    if (avatar.contains("scales") && avatar["scales"].is_object()) {
        for (auto& [name, value] : avatar["scales"].items()) {
            if (!value.is_number() || !rules["scales"].contains(name))
                continue;
            const nlohmann::json& range = rules["scales"][name];
            value = std::clamp(value.get<double>(), range.value("min", 0.0), range.value("max", 1.0));
        }
    }

    if (avatar.contains("assetAndAssetTypeIds") && avatar["assetAndAssetTypeIds"].is_array()) {
        std::map<int, int> worn;
        for (const auto& entry : avatar["assetAndAssetTypeIds"]) {
            int64_t id = entry.is_object() ? entry.value("assetId", static_cast<int64_t>(0)) : 0;
            if (id > 0)
                ++worn[ResolveType(core, id, AssetType::Hat)];
        }
        for (const nlohmann::json& type : rules["wearableAssetTypes"]) {
            int count = worn[type.value("id", 0)];
            int max = type.value("maxNumber", 0);
            if (count > max) {
                std::string name = type.value("name", std::string("item"));
                return max == 0 ? std::format("{} items can't be worn on this server.", name)
                                : std::format("You can only wear {} {} item{} at once.", max, name, max == 1 ? "" : "s");
            }
        }
    }
    return {};
}
