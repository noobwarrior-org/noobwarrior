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
// File: McpCoreTools.cpp
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Extended Core MCP tools (assets, Roblox DataModel files, engines, rendering, logs, registry, plugins).
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Engine.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Permission.h>
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Render/RenderService.h>
#include <NoobWarrior/Render/Renderer.h>
#include <NoobWarrior/Roblox/Api/Asset.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/DataTypes.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>
#include <NoobWarrior/SqlDb/Statement.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace NoobWarrior;
using json = nlohmann::json;

namespace {
std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::optional<size_t> ParseSize(const std::string &s) {
    size_t value {};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc() || ptr != s.data() + s.size())
        return std::nullopt;
    return value;
}

EmuDb *ResolveMountedDb(EmuDbManager *mgr, const json &selector) {
    if (mgr == nullptr)
        return nullptr;
    std::vector<EmuDb *> dbs = mgr->GetMountedDatabases();
    if (selector.is_number_integer()) {
        int64_t idx = selector.get<int64_t>();
        if (idx >= 0 && static_cast<size_t>(idx) < dbs.size())
            return dbs[static_cast<size_t>(idx)];
        return nullptr;
    }
    if (!selector.is_string())
        return nullptr;
    const std::string which = selector.get<std::string>();
    if (auto idx = ParseSize(which); idx.has_value() && *idx < dbs.size())
        return dbs[*idx];
    for (EmuDb *db : dbs) {
        std::string file = db->GetFileName();
        if (file == which || file == which + ".nwdb" || db->GetFilePath().string() == which)
            return db;
    }
    return nullptr;
}

Roblox::AssetType ParseAssetType(const json &val) {
    if (val.is_number_integer())
        return static_cast<Roblox::AssetType>(val.get<int>());
    if (!val.is_string())
        return Roblox::AssetType::None;
    const std::string want = ToLower(val.get<std::string>());
    static constexpr Roblox::AssetType kAll[] = {
        Roblox::AssetType::Image, Roblox::AssetType::TShirt, Roblox::AssetType::Audio,
        Roblox::AssetType::Mesh, Roblox::AssetType::Lua, Roblox::AssetType::Hat,
        Roblox::AssetType::Place, Roblox::AssetType::Model, Roblox::AssetType::Shirt,
        Roblox::AssetType::Pants, Roblox::AssetType::Decal, Roblox::AssetType::Head,
        Roblox::AssetType::Face, Roblox::AssetType::Gear, Roblox::AssetType::Badge,
        Roblox::AssetType::Animation, Roblox::AssetType::Torso, Roblox::AssetType::RightArm,
        Roblox::AssetType::LeftArm, Roblox::AssetType::LeftLeg, Roblox::AssetType::RightLeg,
        Roblox::AssetType::Package, Roblox::AssetType::Gamepass, Roblox::AssetType::Plugin,
        Roblox::AssetType::MeshPart, Roblox::AssetType::HairAccessory, Roblox::AssetType::FaceAccessory,
        Roblox::AssetType::NeckAccessory, Roblox::AssetType::ShoulderAccessory,
        Roblox::AssetType::FrontAccessory, Roblox::AssetType::BackAccessory,
        Roblox::AssetType::WaistAccessory, Roblox::AssetType::Video, Roblox::AssetType::SolidModel
    };
    for (Roblox::AssetType t : kAll) {
        std::string label = ToLower(Roblox::AssetTypeAsTranslatableString(t));
        std::string compact;
        for (char c : label) {
            if (c != ' ' && c != '-')
                compact.push_back(c);
        }
        if (want == label || want == compact)
            return t;
    }
    return Roblox::AssetType::None;
}

json AssetSummaryToJson(const EmuDb::AssetSummary &s) {
    return json {
        { "id", s.Id },
        { "name", s.Name },
        { "description", s.Description },
        { "type_id", s.Type },
        { "type", Roblox::AssetTypeAsTranslatableString(static_cast<Roblox::AssetType>(s.Type)) },
        { "user_id", s.UserId.has_value() ? json(*s.UserId) : json(nullptr) },
        { "group_id", s.GroupId.has_value() ? json(*s.GroupId) : json(nullptr) },
        { "created", s.Created },
        { "updated", s.Updated }
    };
}

const char *EngineOsName(EngineOs os) {
    switch (os) {
    case EngineOs::Windows: return "Windows";
    case EngineOs::Mac: return "Mac";
    case EngineOs::Linux: return "Linux";
    case EngineOs::Android: return "Android";
    case EngineOs::Ios: return "Ios";
    case EngineOs::Web: return "Web";
    }
    return "Unknown";
}

const char *EngineArchName(EngineArchitecture arch) {
    switch (arch) {
    case EngineArchitecture::x86: return "x86";
    case EngineArchitecture::x86_64: return "x86_64";
    case EngineArchitecture::arm64: return "arm64";
    case EngineArchitecture::wasm32: return "wasm32";
    }
    return "Unknown";
}

const char *EngineLaunchResponseName(EngineLaunchResponse resp) {
    switch (resp) {
    case EngineLaunchResponse::Success: return "Success";
    case EngineLaunchResponse::Failed: return "Failed";
    case EngineLaunchResponse::NotInstalled: return "NotInstalled";
    case EngineLaunchResponse::NoValidExecutable: return "NoValidExecutable";
    case EngineLaunchResponse::FailedToCreateProcess: return "FailedToCreateProcess";
    case EngineLaunchResponse::InjectFailed: return "InjectFailed";
    case EngineLaunchResponse::InjectDllMissing: return "InjectDllMissing";
    case EngineLaunchResponse::InjectCannotAccessProcess: return "InjectCannotAccessProcess";
    case EngineLaunchResponse::InjectWrongArchitecture: return "InjectWrongArchitecture";
    case EngineLaunchResponse::InjectCannotWriteToProcessMemory: return "InjectCannotWriteToProcessMemory";
    case EngineLaunchResponse::InjectFailedToGetModuleHandle: return "InjectFailedToGetModuleHandle";
    case EngineLaunchResponse::InjectFailedToGetFunctionAddress: return "InjectFailedToGetFunctionAddress";
    case EngineLaunchResponse::InjectCannotCreateThreadInProcess: return "InjectCannotCreateThreadInProcess";
    case EngineLaunchResponse::InjectThreadTimedOut: return "InjectThreadTimedOut";
    case EngineLaunchResponse::InjectCouldNotGetReturnValueOfLoadLibrary: return "InjectCouldNotGetReturnValueOfLoadLibrary";
    case EngineLaunchResponse::InjectFailedToLoadLibrary: return "InjectFailedToLoadLibrary";
    case EngineLaunchResponse::InjectFailedToResumeProcess: return "InjectFailedToResumeProcess";
    case EngineLaunchResponse::WineMissing: return "WineMissing";
    case EngineLaunchResponse::FailedToLoadPlace: return "FailedToLoadPlace";
    }
    return "Unknown";
}

json EngineToJson(const Engine &eng) {
    return json {
        { "source", eng.Source == EngineSource::Local ? "local" : "remote" },
        { "os", EngineOsName(eng.Os) },
        { "architecture", EngineArchName(eng.Architecture) },
        { "type", EngineTypeAsString(eng.Type) },
        { "side", EngineSideAsString(eng.Side) },
        { "version", eng.Version },
        { "hash", eng.Hash },
        { "file_path", eng.FilePath.string() },
        { "date", static_cast<int64_t>(eng.Date) }
    };
}

// ---------- RobloxFile helpers ----------

struct LoadedRobloxTarget {
    std::unique_ptr<Roblox::RobloxFile> File;
    bool FromFile { false };
    std::filesystem::path FilePath;
    EmuDb *Db { nullptr };
    int64_t AssetId { 0 };
    int Version { 0 };
};

bool OpenRobloxTarget(Core *core, const json &args, LoadedRobloxTarget &out, std::string &error) {
    if (args.contains("file_path") && args["file_path"].is_string() && !args["file_path"].get<std::string>().empty()) {
        out.FromFile = true;
        out.FilePath = std::filesystem::path(args["file_path"].get<std::string>());
        Roblox::FileResponse res = Roblox::RobloxFile::Open(out.File, out.FilePath.string());
        if (res != Roblox::FileResponse::Success || !out.File) {
            error = "Failed to open Roblox file '" + out.FilePath.string() + "'";
            return false;
        }
        return true;
    }

    if (!args.contains("asset_id") || !args["asset_id"].is_number_integer()) {
        error = "Specify either 'asset_id' (integer) or 'file_path' (string).";
        return false;
    }

    EmuDbManager *mgr = core->GetEmuDbManager();
    if (mgr == nullptr) {
        error = "Database manager is not initialized.";
        return false;
    }

    out.AssetId = args["asset_id"].get<int64_t>();
    out.Version = args.value("version", 0);

    std::vector<unsigned char> data;
    SqlDb::Response dbRes = SqlDb::Response::NotFound;
    if (args.contains("db") && !args["db"].is_null()) {
        out.Db = ResolveMountedDb(mgr, args["db"]);
        if (out.Db == nullptr) {
            error = "Target mounted database not found.";
            return false;
        }
        dbRes = out.Db->RetrieveDecodedAssetData(out.AssetId, out.Version, &data);
        if (out.Version == 0) {
            if (auto latest = out.Db->GetLatestAssetVersion(out.AssetId))
                out.Version = *latest;
        }
    } else {
        out.Db = mgr->GetFirstDbWhereItemExists(ItemType::Asset, out.AssetId);
        if (out.Db != nullptr) {
            dbRes = out.Db->RetrieveDecodedAssetData(out.AssetId, out.Version, &data);
            if (out.Version == 0) {
                if (auto latest = out.Db->GetLatestAssetVersion(out.AssetId))
                    out.Version = *latest;
            }
        } else {
            dbRes = mgr->RetrieveAssetData(out.AssetId, out.Version, &data);
        }
    }

    if (dbRes != SqlDb::Response::Success || data.empty()) {
        error = "Could not load asset " + std::to_string(out.AssetId) + " data from mounted databases.";
        return false;
    }

    Roblox::FileResponse res = Roblox::RobloxFile::Open(out.File, data);
    if (res != Roblox::FileResponse::Success || !out.File) {
        error = "Asset " + std::to_string(out.AssetId) + " is not a valid Roblox place/model file.";
        return false;
    }
    return true;
}

bool SaveRobloxTarget(Core *core, LoadedRobloxTarget &target, const json &args, json &saveInfo, std::string &error) {
    if (target.FromFile) {
        Roblox::FileResponse res = target.File->Save(target.FilePath.string());
        if (res != Roblox::FileResponse::Success) {
            error = "Failed to save Roblox file '" + target.FilePath.string() + "': " + target.File->GetLastError();
            return false;
        }
        saveInfo = {
            { "file_path", target.FilePath.string() }
        };
        return true;
    }

    EmuDbManager *mgr = core->GetEmuDbManager();
    if (mgr == nullptr) {
        error = "Database manager is not initialized.";
        return false;
    }

    EmuDb *destDb = nullptr;
    if (args.contains("db") && !args["db"].is_null()) {
        destDb = ResolveMountedDb(mgr, args["db"]);
    } else {
        destDb = mgr->GetWritableDbForItem(ItemType::Asset, target.AssetId);
        if (destDb == nullptr)
            destDb = target.Db;
    }
    if (destDb == nullptr || destDb->IsReadOnly()) {
        error = "No writable database available to save asset " + std::to_string(target.AssetId) + ".";
        return false;
    }

    std::vector<unsigned char> outBytes;
    Roblox::FileResponse saveRes = target.File->Save(outBytes);
    if (saveRes != Roblox::FileResponse::Success || outBytes.empty()) {
        error = "Failed to serialize Roblox file: " + target.File->GetLastError();
        return false;
    }

    int targetVersion = 0;
    if (args.contains("save_version") && args["save_version"].is_number_integer()) {
        targetVersion = args["save_version"].get<int>();
    } else if (args.value("overwrite_version", false) && target.Version > 0) {
        targetVersion = target.Version;
    } else {
        const int latest = destDb->GetLatestAssetVersion(target.AssetId).value_or(target.Version);
        targetVersion = latest + 1;
    }

    if (!destDb->DoesItemExist(ItemType::Asset, target.AssetId) && target.Db != nullptr && target.Db != destDb) {
        EmuDb::ItemSnapshot snap;
        if (target.Db->ExportItem(ItemType::Asset, target.AssetId, &snap) == SqlDb::Response::Success)
            destDb->ImportItem(snap, false);
    }

    SqlDb::Response attachRes = destDb->AttachDataToAsset(target.AssetId, targetVersion, outBytes);
    if (attachRes != SqlDb::Response::Success) {
        error = "Failed to write asset " + std::to_string(target.AssetId) + " version " + std::to_string(targetVersion) + ".";
        return false;
    }
    destDb->MarkDirty();

    saveInfo = {
        { "asset_id", target.AssetId },
        { "version", targetVersion },
        { "database", destDb->GetFileName() },
        { "bytes", outBytes.size() }
    };
    return true;
}

std::string MakeInstancePath(Roblox::Instance *inst, Roblox::RobloxFile *root) {
    if (inst == nullptr || inst == root)
        return "";
    std::vector<std::string> parts;
    for (Roblox::Instance *cur = inst; cur != nullptr && cur != root; cur = cur->GetParent()) {
        std::string seg = cur->Name.empty() ? cur->ClassName : cur->Name;
        if (Roblox::Instance *parent = cur->GetParent()) {
            int sameIdx = 0;
            int totalSame = 0;
            for (Roblox::Instance *sib : parent->GetChildren()) {
                std::string sibName = sib->Name.empty() ? sib->ClassName : sib->Name;
                if (sibName == seg) {
                    if (sib == cur)
                        sameIdx = totalSame;
                    ++totalSame;
                }
            }
            if (totalSame > 1)
                seg += "[" + std::to_string(sameIdx) + "]";
        }
        parts.push_back(std::move(seg));
    }
    std::reverse(parts.begin(), parts.end());
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0)
            out.push_back('/');
        out += parts[i];
    }
    return out;
}

Roblox::Instance *ResolveInstancePath(Roblox::RobloxFile *root, const std::string &path) {
    if (root == nullptr)
        return nullptr;
    if (path.empty() || path == "/" || path == "DataModel")
        return root;

    Roblox::Instance *cur = root;
    size_t pos = 0;
    while (pos < path.size()) {
        while (pos < path.size() && (path[pos] == '/' || path[pos] == '\\'))
            ++pos;
        if (pos >= path.size())
            break;
        size_t next = path.find_first_of("/\\", pos);
        std::string segment = next == std::string::npos ? path.substr(pos) : path.substr(pos, next - pos);
        pos = next == std::string::npos ? path.size() : next + 1;

        if (segment == "DataModel" && cur == root)
            continue;

        std::string wantName = segment;
        size_t wantIndex = 0;
        if (size_t lb = segment.rfind('['); lb != std::string::npos && segment.back() == ']') {
            std::string idxStr = segment.substr(lb + 1, segment.size() - lb - 2);
            if (auto parsed = ParseSize(idxStr); parsed.has_value()) {
                wantName = segment.substr(0, lb);
                wantIndex = *parsed;
            }
        }

        Roblox::Instance *found = nullptr;
        size_t matchCount = 0;
        for (Roblox::Instance *child : cur->GetChildren()) {
            const std::string childName = child->Name.empty() ? child->ClassName : child->Name;
            if (childName == wantName || child->Name == wantName) {
                if (matchCount == wantIndex) {
                    found = child;
                    break;
                }
                ++matchCount;
            }
        }
        if (found == nullptr)
            return nullptr;
        cur = found;
    }
    return cur;
}

const char *PropertyTypeName(Roblox::PropertyType t) {
    using PT = Roblox::PropertyType;
    switch (t) {
    case PT::String: return "String";
    case PT::Bool: return "Bool";
    case PT::Int: return "Int";
    case PT::Float: return "Float";
    case PT::Double: return "Double";
    case PT::UDim: return "UDim";
    case PT::UDim2: return "UDim2";
    case PT::Ray: return "Ray";
    case PT::Faces: return "Faces";
    case PT::Axes: return "Axes";
    case PT::BrickColor: return "BrickColor";
    case PT::Color3: return "Color3";
    case PT::Vector2: return "Vector2";
    case PT::Vector3: return "Vector3";
    case PT::CFrame: return "CFrame";
    case PT::Quaternion: return "Quaternion";
    case PT::Enum: return "Enum";
    case PT::Ref: return "Ref";
    case PT::Vector3int16: return "Vector3int16";
    case PT::NumberSequence: return "NumberSequence";
    case PT::ColorSequence: return "ColorSequence";
    case PT::NumberRange: return "NumberRange";
    case PT::Rect: return "Rect";
    case PT::PhysicalProperties: return "PhysicalProperties";
    case PT::Color3uint8: return "Color3uint8";
    case PT::Int64: return "Int64";
    case PT::SharedString: return "SharedString";
    case PT::ProtectedString: return "ProtectedString";
    case PT::OptionalCFrame: return "OptionalCFrame";
    case PT::UniqueId: return "UniqueId";
    case PT::FontFace: return "FontFace";
    case PT::SecurityCapabilities: return "SecurityCapabilities";
    case PT::Content: return "Content";
    default: return "Unknown";
    }
}

json SerializePropertyValue(const Roblox::Property &prop, Roblox::RobloxFile *root) {
    namespace DT = Roblox::DataTypes;
    json entry = {
        { "type", PropertyTypeName(prop.Type) }
    };

    if (!prop.HasValue()) {
        entry["value"] = nullptr;
        if (prop.HasRawBuffer())
            entry["raw_bytes"] = prop.RawBuffer.size();
        return entry;
    }

    if (const auto *v = prop.CastValue<std::string>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<DT::ProtectedString>()) {
        entry["value"] = v->IsCompiled ? json("<compiled bytecode>") : json(v->ToString());
        entry["compiled"] = v->IsCompiled;
    } else if (const auto *v = prop.CastValue<bool>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<int32_t>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<uint32_t>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<int64_t>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<float>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<double>()) {
        entry["value"] = *v;
    } else if (const auto *v = prop.CastValue<DT::Vector2>()) {
        entry["value"] = { { "x", v->X }, { "y", v->Y } };
    } else if (const auto *v = prop.CastValue<DT::Vector3>()) {
        entry["value"] = { { "x", v->X }, { "y", v->Y }, { "z", v->Z } };
    } else if (const auto *v = prop.CastValue<DT::Color3>()) {
        entry["value"] = { { "r", v->R }, { "g", v->G }, { "b", v->B } };
    } else if (const auto *v = prop.CastValue<DT::Color3uint8>()) {
        entry["value"] = { { "r", v->R }, { "g", v->G }, { "b", v->B } };
    } else if (const auto *v = prop.CastValue<DT::BrickColor>()) {
        entry["value"] = v->Number;
    } else if (const auto *v = prop.CastValue<DT::UDim>()) {
        entry["value"] = { { "scale", v->Scale }, { "offset", v->Offset } };
    } else if (const auto *v = prop.CastValue<DT::UDim2>()) {
        entry["value"] = {
            { "x", { { "scale", v->X.Scale }, { "offset", v->X.Offset } } },
            { "y", { { "scale", v->Y.Scale }, { "offset", v->Y.Offset } } }
        };
    } else if (const auto *v = prop.CastValue<DT::NumberRange>()) {
        entry["value"] = { { "min", v->Min }, { "max", v->Max } };
    } else if (const auto *v = prop.CastValue<DT::CFrame>()) {
        json comps = json::array();
        for (float f : v->Components)
            comps.push_back(f);
        entry["value"] = {
            { "position", { { "x", v->Components[0] }, { "y", v->Components[1] }, { "z", v->Components[2] } } },
            { "components", std::move(comps) }
        };
    } else if (const auto *v = prop.CastValue<DT::ContentId>()) {
        entry["value"] = v->Uri;
    } else if (const auto *v = prop.CastValue<DT::Content>()) {
        entry["value"] = v->Uri;
    } else if (const auto *v = prop.CastValue<Roblox::Instance *>()) {
        entry["value"] = (*v != nullptr) ? json(MakeInstancePath(*v, root)) : json(nullptr);
    } else {
        entry["value"] = nullptr;
        entry["unserialized"] = true;
    }
    return entry;
}

bool ApplyPropertyValue(Roblox::Instance *inst, const std::string &propName,
                        const json &val, const std::string &explicitType, std::string &error) {
    namespace DT = Roblox::DataTypes;
    using PT = Roblox::PropertyType;

    if (propName == "Name") {
        if (!val.is_string()) {
            error = "Property 'Name' requires a string value.";
            return false;
        }
        inst->SetName(val.get<std::string>());
        return true;
    }

    Roblox::Property *existing = inst->GetProperty(propName);
    std::string typeStr = ToLower(explicitType);
    if (typeStr.empty() && existing != nullptr) {
        typeStr = ToLower(PropertyTypeName(existing->Type));
    }
    if (typeStr.empty()) {
        if (propName == "Source") typeStr = "protectedstring";
        else if (val.is_boolean()) typeStr = "bool";
        else if (val.is_number_integer()) typeStr = "int";
        else if (val.is_number_float()) typeStr = "float";
        else if (val.is_string()) typeStr = "string";
        else {
            error = "Cannot infer property type for '" + propName + "'; specify 'type'.";
            return false;
        }
    }

    if (typeStr == "string") {
        if (!val.is_string()) { error = "Expected string value."; return false; }
        inst->SetPropertyValue<std::string>(propName, PT::String, "string", val.get<std::string>());
    } else if (typeStr == "protectedstring" || typeStr == "protected_string") {
        if (!val.is_string()) { error = "Expected string value."; return false; }
        if (existing != nullptr && existing->Type == PT::String)
            inst->SetPropertyValue<std::string>(propName, PT::String, "string", val.get<std::string>());
        else
            inst->SetPropertyValue<DT::ProtectedString>(propName, PT::ProtectedString, "ProtectedString",
                                                        DT::ProtectedString(val.get<std::string>()));
    } else if (typeStr == "bool" || typeStr == "boolean") {
        if (!val.is_boolean()) { error = "Expected boolean value."; return false; }
        inst->SetPropertyValue<bool>(propName, PT::Bool, "bool", val.get<bool>());
    } else if (typeStr == "int" || typeStr == "int32") {
        if (!val.is_number_integer()) { error = "Expected integer value."; return false; }
        inst->SetPropertyValue<int32_t>(propName, PT::Int, "int", static_cast<int32_t>(val.get<int64_t>()));
    } else if (typeStr == "int64") {
        if (!val.is_number_integer()) { error = "Expected integer value."; return false; }
        inst->SetPropertyValue<int64_t>(propName, PT::Int64, "int64", val.get<int64_t>());
    } else if (typeStr == "enum") {
        if (!val.is_number_integer()) { error = "Expected integer enum value."; return false; }
        inst->SetPropertyValue<uint32_t>(propName, PT::Enum, "token", static_cast<uint32_t>(val.get<int64_t>()));
    } else if (typeStr == "float") {
        if (!val.is_number()) { error = "Expected numeric value."; return false; }
        inst->SetPropertyValue<float>(propName, PT::Float, "float", static_cast<float>(val.get<double>()));
    } else if (typeStr == "double") {
        if (!val.is_number()) { error = "Expected numeric value."; return false; }
        inst->SetPropertyValue<double>(propName, PT::Double, "double", val.get<double>());
    } else if (typeStr == "vector2") {
        if (!val.is_object()) { error = "Expected {x, y} object for Vector2."; return false; }
        inst->SetPropertyValue<DT::Vector2>(propName, PT::Vector2, "Vector2",
                                            DT::Vector2(val.value("x", 0.0f), val.value("y", 0.0f)));
    } else if (typeStr == "vector3") {
        if (!val.is_object()) { error = "Expected {x, y, z} object for Vector3."; return false; }
        inst->SetPropertyValue<DT::Vector3>(propName, PT::Vector3, "Vector3",
                                            DT::Vector3(val.value("x", 0.0f), val.value("y", 0.0f), val.value("z", 0.0f)));
    } else if (typeStr == "color3") {
        if (!val.is_object()) { error = "Expected {r, g, b} object for Color3."; return false; }
        inst->SetPropertyValue<DT::Color3>(propName, PT::Color3, "Color3",
                                           DT::Color3(val.value("r", 0.0f), val.value("g", 0.0f), val.value("b", 0.0f)));
    } else if (typeStr == "color3uint8") {
        if (!val.is_object()) { error = "Expected {r, g, b} object for Color3uint8."; return false; }
        inst->SetPropertyValue<DT::Color3uint8>(
            propName, PT::Color3uint8, "Color3uint8",
            DT::Color3uint8(static_cast<uint8_t>(std::clamp(val.value("r", 0), 0, 255)),
                            static_cast<uint8_t>(std::clamp(val.value("g", 0), 0, 255)),
                            static_cast<uint8_t>(std::clamp(val.value("b", 0), 0, 255))));
    } else if (typeStr == "brickcolor") {
        if (!val.is_number_integer()) { error = "Expected integer BrickColor number."; return false; }
        inst->SetPropertyValue<DT::BrickColor>(propName, PT::BrickColor, "int",
                                               DT::BrickColor(static_cast<int32_t>(val.get<int64_t>())));
    } else if (typeStr == "udim") {
        if (!val.is_object()) { error = "Expected {scale, offset} object for UDim."; return false; }
        inst->SetPropertyValue<DT::UDim>(propName, PT::UDim, "UDim",
                                         DT::UDim(val.value("scale", 0.0f), val.value("offset", 0)));
    } else if (typeStr == "udim2") {
        if (!val.is_object() || !val.contains("x") || !val.contains("y")) {
            error = "Expected {x: {scale, offset}, y: {scale, offset}} object for UDim2.";
            return false;
        }
        const json &x = val["x"];
        const json &y = val["y"];
        inst->SetPropertyValue<DT::UDim2>(
            propName, PT::UDim2, "UDim2",
            DT::UDim2(x.value("scale", 0.0f), x.value("offset", 0),
                      y.value("scale", 0.0f), y.value("offset", 0)));
    } else if (typeStr == "numberrange") {
        if (!val.is_object()) { error = "Expected {min, max} object for NumberRange."; return false; }
        inst->SetPropertyValue<DT::NumberRange>(propName, PT::NumberRange, "NumberRange",
                                                DT::NumberRange(val.value("min", 0.0f), val.value("max", 0.0f)));
    } else if (typeStr == "cframe") {
        if (!val.is_object()) { error = "Expected {position: {x, y, z}} or {components: [12 floats]} for CFrame."; return false; }
        DT::CFrame cf;
        if (val.contains("components") && val["components"].is_array() && val["components"].size() == 12) {
            for (size_t i = 0; i < 12; ++i)
                cf.Components[i] = static_cast<float>(val["components"][i].get<double>());
        } else if (val.contains("position") && val["position"].is_object()) {
            const json &p = val["position"];
            cf = DT::CFrame(DT::Vector3(p.value("x", 0.0f), p.value("y", 0.0f), p.value("z", 0.0f)));
        } else {
            error = "Expected 'components' (12 numbers) or 'position' ({x, y, z}) for CFrame.";
            return false;
        }
        inst->SetPropertyValue<DT::CFrame>(propName, PT::CFrame, "CoordinateFrame", cf);
    } else if (typeStr == "content" || typeStr == "contentid") {
        if (!val.is_string()) { error = "Expected URI string for Content."; return false; }
        if (existing != nullptr && existing->CastValue<DT::ContentId>() != nullptr)
            inst->SetPropertyValue<DT::ContentId>(propName, PT::Content, "Content", DT::ContentId(val.get<std::string>()));
        else
            inst->SetPropertyValue<DT::Content>(propName, PT::Content, "Content", DT::Content(val.get<std::string>()));
    } else {
        error = "Unsupported property type: " + typeStr;
        return false;
    }
    return true;
}

json BuildTreeNode(Roblox::Instance *inst, Roblox::RobloxFile *root, int depth, int maxDepth,
                   const std::string &classFilter, int &remainingNodes, bool &truncated) {
    const std::vector<Roblox::Instance *> children = inst->GetChildren();
    json node = {
        { "name", inst == root ? "DataModel" : (inst->Name.empty() ? inst->ClassName : inst->Name) },
        { "class_name", inst == root ? "DataModel" : inst->ClassName },
        { "path", MakeInstancePath(inst, root) },
        { "child_count", children.size() }
    };
    if (depth < maxDepth && !children.empty()) {
        json childArr = json::array();
        for (Roblox::Instance *child : children) {
            if (remainingNodes <= 0) {
                truncated = true;
                break;
            }
            if (!classFilter.empty() && child->ClassName != classFilter) {
                // Still recurse if descendants might match when filter is set.
                json sub = BuildTreeNode(child, root, depth + 1, maxDepth, classFilter, remainingNodes, truncated);
                if (sub.contains("children") && !sub["children"].empty())
                    childArr.push_back(std::move(sub));
                continue;
            }
            --remainingNodes;
            childArr.push_back(BuildTreeNode(child, root, depth + 1, maxDepth, classFilter, remainingNodes, truncated));
        }
        if (!childArr.empty())
            node["children"] = std::move(childArr);
    }
    return node;
}

bool ResolveLogFile(Core *core, const std::string &name, std::filesystem::path &out) {
    if (name.empty()) {
        out = core->GetLogPath();
        std::error_code ec;
        return std::filesystem::is_regular_file(out, ec);
    }
    if (name.find_first_of("/\\:") != std::string::npos || name.find("..") != std::string::npos)
        return false;
    std::filesystem::path file(name);
    if (file.extension() != ".log")
        return false;
    out = core->GetLogPath().parent_path() / file;
    std::error_code ec;
    return std::filesystem::is_regular_file(out, ec);
}

McpToolResult RenderResultToMcp(const Render::RenderResult &r, const json &meta) {
    if (!r.Ok)
        return McpToolResult::Error(r.Error.empty() ? "Render failed." : r.Error);
    std::vector<unsigned char> png = r.Picture.EncodePng();
    if (png.empty())
        return McpToolResult::Error("Failed to encode rendered PNG.");
    json info = meta;
    info["width"] = r.Picture.Width;
    info["height"] = r.Picture.Height;
    info["bytes"] = png.size();
    if (!r.Missing.empty())
        info["missing_assets"] = r.Missing;
    return McpToolResult::OkImageBytes(png, "image/png", info.dump(2), info);
}
} // namespace

void McpServer::RegisterExtendedCoreTools() {
    // =========================================================================
    // Assets (EmuDbManager)
    // =========================================================================
    RegisterTool({
        "asset_search",
        "Searches assets across mounted .nwdb databases by keyword and optional asset type.",
        {
            { "type", "object" },
            { "properties", {
                { "keyword", { { "type", "string" }, { "default", "" }, { "description", "Search keyword (empty matches all)." } } },
                { "asset_type", { { "description", "Optional AssetType integer ID or name (e.g. 'Place', 'Model', 'Image', 'Audio')." } } },
                { "limit", { { "type", "integer" }, { "default", 25 }, { "description", "Max results (1-200)." } } },
                { "offset", { { "type", "integer" }, { "default", 0 } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");
            const std::string keyword = args.value("keyword", "");
            const Roblox::AssetType type = args.contains("asset_type")
                                               ? ParseAssetType(args["asset_type"])
                                               : Roblox::AssetType::None;
            const int limit = std::clamp(args.value("limit", 25), 1, 200);
            const int offset = std::max(0, args.value("offset", 0));

            std::vector<int64_t> ids = mgr->SearchAssetIds(type, keyword, limit, offset);
            json items = json::array();
            for (int64_t id : ids) {
                if (auto summary = mgr->GetAssetSummary(id))
                    items.push_back(AssetSummaryToJson(*summary));
                else
                    items.push_back({ { "id", id } });
            }
            return McpToolResult::OkJson({
                { "count", items.size() },
                { "offset", offset },
                { "limit", limit },
                { "assets", std::move(items) }
            });
        }
    });

    RegisterTool({
        "asset_get",
        "Returns structured metadata, latest version, universe link, and database info for an asset ID.",
        {
            { "type", "object" },
            { "properties", {
                { "id", { { "type", "integer" }, { "description", "Roblox asset ID." } } }
            } },
            { "required", json::array({ "id" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            if (!args.contains("id") || !args["id"].is_number_integer())
                return McpToolResult::Error("Missing required integer parameter 'id'.");
            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");
            const int64_t id = args["id"].get<int64_t>();
            auto summary = mgr->GetAssetSummary(id);
            if (!summary.has_value())
                return McpToolResult::Error("Asset " + std::to_string(id) + " not found in mounted databases.");
            EmuDb *ownerDb = mgr->GetFirstDbWhereItemExists(ItemType::Asset, id);
            json out = AssetSummaryToJson(*summary);
            out["database"] = ownerDb != nullptr ? json(ownerDb->GetFileName()) : json(nullptr);
            auto latest = mgr->GetLatestAssetVersion(id);
            out["latest_version"] = latest.has_value() ? json(*latest) : json(nullptr);
            auto universeId = mgr->GetUniverseIdForPlace(id);
            out["universe_id"] = universeId.has_value() ? json(*universeId) : json(nullptr);
            out["has_thumbnail"] = ownerDb != nullptr && ownerDb->HasThumbnail(id);
            return McpToolResult::OkJson(out);
        }
    });

    RegisterTool({
        "asset_list_versions",
        "Lists all stored data versions and blob sizes for an asset ID.",
        {
            { "type", "object" },
            { "properties", {
                { "id", { { "type", "integer" }, { "description", "Roblox asset ID." } } },
                { "db", { { "description", "Optional mounted database index or file name." } } }
            } },
            { "required", json::array({ "id" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            if (!args.contains("id") || !args["id"].is_number_integer())
                return McpToolResult::Error("Missing required integer parameter 'id'.");
            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");
            const int64_t id = args["id"].get<int64_t>();
            EmuDb *db = args.contains("db") && !args["db"].is_null()
                            ? ResolveMountedDb(mgr, args["db"])
                            : mgr->GetFirstDbWhereItemExists(ItemType::Asset, id);
            if (db == nullptr)
                return McpToolResult::Error("Asset " + std::to_string(id) + " not found.");

            Statement stmt(db,
                "SELECT ad.Version, ad.DataHash, COALESCE(length(bs.Blob), 0) AS StoredBytes "
                "FROM AssetData ad LEFT JOIN BlobStorage bs ON bs.Hash = ad.DataHash "
                "WHERE ad.Id = ? ORDER BY ad.Version ASC");
            if (stmt.Fail())
                return McpToolResult::Error("Failed to query AssetData: " + db->GetLastErrorMsg());
            stmt.Bind(1, id);
            json versions = json::array();
            while (stmt.Step() == SQLITE_ROW) {
                versions.push_back({
                    { "version", stmt.GetIntFromColumnIndex(0) },
                    { "hash", stmt.GetStringFromColumnIndex(1) },
                    { "stored_bytes", static_cast<int64_t>(stmt.GetInt64FromColumnIndex(2)) }
                });
            }
            return McpToolResult::OkJson({
                { "asset_id", id },
                { "database", db->GetFileName() },
                { "versions", std::move(versions) }
            });
        }
    });

    // =========================================================================
    // Roblox File / DataModel inspection & editing (.rbxl/.rbxlx/.rbxm/.rbxmx)
    // =========================================================================
    RegisterTool({
        "roblox_get_tree",
        "Inspects the Roblox Instance hierarchy of a Place/Model asset in EmuDb or a local .rbxl/.rbxm/.rbxlx/.rbxmx file.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" }, { "description", "Asset ID in mounted databases." } } },
                { "version", { { "type", "integer" }, { "default", 0 }, { "description", "Asset version (0 = latest)." } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" }, { "description", "Alternative to asset_id: local Roblox file path." } } },
                { "root_path", { { "type", "string" }, { "default", "" }, { "description", "Subtree path like 'Workspace' or 'ServerScriptService'." } } },
                { "max_depth", { { "type", "integer" }, { "default", 4 }, { "description", "Maximum traversal depth (0-32)." } } },
                { "class_filter", { { "type", "string" }, { "default", "" }, { "description", "Optional Roblox ClassName filter (e.g. 'Script', 'ModuleScript')." } } },
                { "max_nodes", { { "type", "integer" }, { "default", 500 }, { "description", "Maximum nodes to return (1-5000)." } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string rootPath = args.value("root_path", "");
            Roblox::Instance *start = ResolveInstancePath(target.File.get(), rootPath);
            if (start == nullptr)
                return McpToolResult::Error("Instance not found at path: " + rootPath);

            const int maxDepth = std::clamp(args.value("max_depth", 4), 0, 32);
            const std::string classFilter = args.value("class_filter", "");
            int remaining = std::clamp(args.value("max_nodes", 500), 1, 5000);
            bool truncated = false;
            json tree = BuildTreeNode(start, target.File.get(), 0, maxDepth, classFilter, remaining, truncated);
            return McpToolResult::OkJson({
                { "truncated", truncated },
                { "tree", std::move(tree) }
            });
        }
    });

    RegisterTool({
        "roblox_get_instance",
        "Returns properties and direct children of a Roblox Instance at a given path in an asset or local Roblox file.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" } } },
                { "version", { { "type", "integer" }, { "default", 0 } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" } } },
                { "path", { { "type", "string" }, { "description", "Instance path, e.g. 'Workspace/Baseplate' or 'ServerScriptService/Main'." } } }
            } },
            { "required", json::array({ "path" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            if (!args.contains("path") || !args["path"].is_string())
                return McpToolResult::Error("Missing required string parameter 'path'.");
            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolveInstancePath(target.File.get(), path);
            if (inst == nullptr)
                return McpToolResult::Error("Instance not found at path: " + path);

            json props = json::object();
            for (const auto &[k, prop] : inst->GetProperties())
                props[k] = SerializePropertyValue(prop, target.File.get());

            json children = json::array();
            for (Roblox::Instance *child : inst->GetChildren()) {
                children.push_back({
                    { "name", child->Name.empty() ? child->ClassName : child->Name },
                    { "class_name", child->ClassName },
                    { "path", MakeInstancePath(child, target.File.get()) }
                });
            }

            return McpToolResult::OkJson({
                { "name", inst == target.File.get() ? "DataModel" : inst->Name },
                { "class_name", inst == target.File.get() ? "DataModel" : inst->ClassName },
                { "path", MakeInstancePath(inst, target.File.get()) },
                { "referent", inst->Referent },
                { "properties", std::move(props) },
                { "children", std::move(children) }
            });
        }
    });

    RegisterTool({
        "roblox_read_script",
        "Reads the Luau Source property of a Script, LocalScript, or ModuleScript in an asset or Roblox file.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" } } },
                { "version", { { "type", "integer" }, { "default", 0 } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" } } },
                { "path", { { "type", "string" }, { "description", "Instance path to the script." } } }
            } },
            { "required", json::array({ "path" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            if (!args.contains("path") || !args["path"].is_string())
                return McpToolResult::Error("Missing required string parameter 'path'.");
            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolveInstancePath(target.File.get(), path);
            if (inst == nullptr)
                return McpToolResult::Error("Instance not found at path: " + path);

            Roblox::Property *srcProp = inst->GetProperty("Source");
            if (srcProp == nullptr)
                return McpToolResult::Error("Instance '" + path + "' (" + inst->ClassName + ") has no Source property.");

            std::string source;
            bool compiled = false;
            if (const auto *ps = srcProp->CastValue<Roblox::DataTypes::ProtectedString>()) {
                compiled = ps->IsCompiled;
                source = compiled ? "" : ps->ToString();
            } else if (const auto *s = srcProp->CastValue<std::string>()) {
                source = *s;
            } else {
                return McpToolResult::Error("Source property on '" + path + "' is not readable as text.");
            }

            return McpToolResult::OkJson({
                { "path", MakeInstancePath(inst, target.File.get()) },
                { "name", inst->Name },
                { "class_name", inst->ClassName },
                { "disabled", inst->GetPropertyValue<bool>("Disabled", false) },
                { "compiled", compiled },
                { "source", source }
            });
        }
    });

    RegisterTool({
        "roblox_write_script",
        "Updates the Source (and optionally Disabled flag) of a script instance and saves the Roblox file or new asset version.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" } } },
                { "version", { { "type", "integer" }, { "default", 0 } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" } } },
                { "path", { { "type", "string" }, { "description", "Instance path to the script." } } },
                { "source", { { "type", "string" }, { "description", "New Luau source code." } } },
                { "disabled", { { "type", "boolean" }, { "description", "Optional new Disabled value." } } },
                { "overwrite_version", { { "type", "boolean" }, { "default", false } } },
                { "save_version", { { "type", "integer" } } }
            } },
            { "required", json::array({ "path", "source" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("path") || !args["path"].is_string() ||
                !args.contains("source") || !args["source"].is_string())
                return McpToolResult::Error("Missing required string parameters 'path' and 'source'.");

            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolveInstancePath(target.File.get(), path);
            if (inst == nullptr)
                return McpToolResult::Error("Instance not found at path: " + path);

            if (!ApplyPropertyValue(inst, "Source", args["source"], "protectedstring", err))
                return McpToolResult::Error(err);
            if (args.contains("disabled") && args["disabled"].is_boolean())
                inst->SetPropertyValue<bool>("Disabled", Roblox::PropertyType::Bool, "bool", args["disabled"].get<bool>());

            json saveInfo;
            if (!SaveRobloxTarget(mCore, target, args, saveInfo, err))
                return McpToolResult::Error(err);
            return McpToolResult::OkJson({
                { "updated", true },
                { "path", MakeInstancePath(inst, target.File.get()) },
                { "saved", saveInfo }
            });
        }
    });

    RegisterTool({
        "roblox_set_property",
        "Sets a property on a Roblox Instance inside an asset or local Roblox file and saves it.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" } } },
                { "version", { { "type", "integer" }, { "default", 0 } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" } } },
                { "path", { { "type", "string" } } },
                { "property", { { "type", "string" } } },
                { "value", { { "description", "New property value." } } },
                { "type", { { "type", "string" }, { "default", "" }, { "description", "Optional explicit Roblox PropertyType name." } } },
                { "overwrite_version", { { "type", "boolean" }, { "default", false } } },
                { "save_version", { { "type", "integer" } } }
            } },
            { "required", json::array({ "path", "property", "value" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("path") || !args["path"].is_string() ||
                !args.contains("property") || !args["property"].is_string() ||
                !args.contains("value"))
                return McpToolResult::Error("Missing required parameters 'path', 'property', or 'value'.");

            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolveInstancePath(target.File.get(), path);
            if (inst == nullptr)
                return McpToolResult::Error("Instance not found at path: " + path);

            const std::string propName = args["property"].get<std::string>();
            const std::string typeName = args.value("type", "");
            if (!ApplyPropertyValue(inst, propName, args["value"], typeName, err))
                return McpToolResult::Error(err);

            json saveInfo;
            if (!SaveRobloxTarget(mCore, target, args, saveInfo, err))
                return McpToolResult::Error(err);
            return McpToolResult::OkJson({
                { "updated", true },
                { "path", MakeInstancePath(inst, target.File.get()) },
                { "property", propName },
                { "saved", saveInfo }
            });
        }
    });

    RegisterTool({
        "roblox_create_instance",
        "Creates a new Roblox Instance under parent_path in an asset or local Roblox file and saves it.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" } } },
                { "version", { { "type", "integer" }, { "default", 0 } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" } } },
                { "parent_path", { { "type", "string" }, { "default", "" }, { "description", "Parent instance path (empty for DataModel root)." } } },
                { "class_name", { { "type", "string" }, { "description", "Roblox ClassName (e.g. 'Part', 'Folder', 'Script', 'ModuleScript')." } } },
                { "name", { { "type", "string" }, { "description", "Instance Name." } } },
                { "properties", { { "type", "object" }, { "description", "Optional initial properties map { propName: value }." } } },
                { "overwrite_version", { { "type", "boolean" }, { "default", false } } },
                { "save_version", { { "type", "integer" } } }
            } },
            { "required", json::array({ "class_name", "name" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("class_name") || !args["class_name"].is_string() ||
                !args.contains("name") || !args["name"].is_string())
                return McpToolResult::Error("Missing required string parameters 'class_name' and 'name'.");

            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string parentPath = args.value("parent_path", "");
            Roblox::Instance *parent = ResolveInstancePath(target.File.get(), parentPath);
            if (parent == nullptr)
                return McpToolResult::Error("Parent instance not found at path: " + parentPath);

            const std::string className = args["class_name"].get<std::string>();
            const std::string name = args["name"].get<std::string>();
            Roblox::Instance *created = target.File->CreateInstance(className, name, parent);
            if (created == nullptr)
                return McpToolResult::Error("Failed to create instance of class '" + className + "'.");

            if (args.contains("properties") && args["properties"].is_object()) {
                for (const auto &[k, v] : args["properties"].items()) {
                    if (!ApplyPropertyValue(created, k, v, "", err))
                        return McpToolResult::Error("Failed to set property '" + k + "': " + err);
                }
            }

            json saveInfo;
            if (!SaveRobloxTarget(mCore, target, args, saveInfo, err))
                return McpToolResult::Error(err);
            return McpToolResult::OkJson({
                { "created", true },
                { "class_name", created->ClassName },
                { "name", created->Name },
                { "path", MakeInstancePath(created, target.File.get()) },
                { "saved", saveInfo }
            });
        }
    });

    RegisterTool({
        "roblox_destroy_instance",
        "Destroys an Instance and its descendants in an asset or local Roblox file and saves it.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" } } },
                { "version", { { "type", "integer" }, { "default", 0 } } },
                { "db", { { "description", "Optional mounted database index or file name." } } },
                { "file_path", { { "type", "string" } } },
                { "path", { { "type", "string" } } },
                { "overwrite_version", { { "type", "boolean" }, { "default", false } } },
                { "save_version", { { "type", "integer" } } }
            } },
            { "required", json::array({ "path" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("path") || !args["path"].is_string())
                return McpToolResult::Error("Missing required string parameter 'path'.");
            LoadedRobloxTarget target;
            std::string err;
            if (!OpenRobloxTarget(mCore, args, target, err))
                return McpToolResult::Error(err);

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolveInstancePath(target.File.get(), path);
            if (inst == nullptr || inst == target.File.get())
                return McpToolResult::Error("Target instance not found or cannot destroy DataModel root.");

            target.File->DestroySubtree(inst);
            json saveInfo;
            if (!SaveRobloxTarget(mCore, target, args, saveInfo, err))
                return McpToolResult::Error(err);
            return McpToolResult::OkJson({
                { "destroyed", true },
                { "path", path },
                { "saved", saveInfo }
            });
        }
    });

    // =========================================================================
    // Engine & live game servers
    // =========================================================================
    RegisterTool({
        "engine_list",
        "Lists installed Roblox engines (and optionally all discovered/remote engines).",
        {
            { "type", "object" },
            { "properties", {
                { "include_all", { { "type", "boolean" }, { "default", false }, { "description", "If true, also returns discovered remote engines." } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            json installed = json::array();
            for (const Engine &e : mCore->GetInstalledEngines())
                installed.push_back(EngineToJson(e));

            json out = { { "installed", std::move(installed) } };
            if (args.value("include_all", false)) {
                json all = json::array();
                for (const Engine &e : mCore->GetAllEngines())
                    all.push_back(EngineToJson(e));
                out["all"] = std::move(all);
            }
            return McpToolResult::OkJson(out);
        }
    });

    RegisterTool({
        "engine_launch",
        "Launches an installed Roblox Client, Server, or Studio engine process.",
        {
            { "type", "object" },
            { "properties", {
                { "side", { { "type", "string" }, { "enum", json::array({ "Client", "Server", "Studio" }) }, { "description", "Which engine side to launch." } } },
                { "version", { { "type", "string" }, { "default", "" }, { "description", "Optional engine version/era string." } } },
                { "hash", { { "type", "string" }, { "default", "" }, { "description", "Optional engine version hash." } } },
                { "place_id", { { "type", "integer" }, { "description", "Optional PlaceId to host or join." } } },
                { "ip", { { "type", "string" }, { "default", "127.0.0.1" } } },
                { "port", { { "type", "integer" }, { "description", "Optional game port." } } },
                { "headless", { { "type", "boolean" }, { "description", "Optional headless override for Server launches." } } }
            } },
            { "required", json::array({ "side" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("side") || !args["side"].is_string())
                return McpToolResult::Error("Missing required string parameter 'side'.");
            const std::string sideStr = args["side"].get<std::string>();
            EngineSide side = EngineSide::Client;
            if (sideStr == "Client") side = EngineSide::Client;
            else if (sideStr == "Server") side = EngineSide::Server;
            else if (sideStr == "Studio") side = EngineSide::Studio;
            else return McpToolResult::Error("Invalid side: " + sideStr);

            Engine want {};
            want.Type = EngineType::Roblox;
            want.Side = side;
            want.Version = args.value("version", "");
            want.Hash = args.value("hash", "");

            std::optional<Engine> resolved = mCore->ResolveInstalledEngine(want);
            if (!resolved.has_value()) {
                // Studio can also host a Server launch if no dedicated Server engine is installed.
                if (side == EngineSide::Server) {
                    want.Side = EngineSide::Studio;
                    resolved = mCore->ResolveInstalledEngine(want);
                }
            }
            if (!resolved.has_value())
                return McpToolResult::Error("No matching installed engine found for side '" + sideStr + "'.");

            EngineStartParameters params {};
            params.Engine = *resolved;
            params.LaunchSide = side;
            params.Ip = args.value("ip", "127.0.0.1");
            if (args.contains("port") && args["port"].is_number_integer())
                params.Port = static_cast<uint16_t>(args["port"].get<int>());
            if (args.contains("place_id") && args["place_id"].is_number_integer())
                params.PlaceId = args["place_id"].get<int64_t>();
            if (args.contains("headless") && args["headless"].is_boolean())
                params.Headless = args["headless"].get<bool>();

            EngineLaunchResponse res = mCore->LaunchEngine(std::move(params));
            if (res != EngineLaunchResponse::Success)
                return McpToolResult::Error(std::string("LaunchEngine failed: ") + EngineLaunchResponseName(res));
            return McpToolResult::OkJson({
                { "launched", true },
                { "side", sideStr },
                { "engine", EngineToJson(*resolved) }
            });
        }
    });

    RegisterTool({
        "engine_stop",
        "Stops a running engine child process started by noobWarrior by its PID.",
        {
            { "type", "object" },
            { "properties", {
                { "pid", { { "type", "integer" }, { "description", "Process ID from server_status or game_servers_list." } } }
            } },
            { "required", json::array({ "pid" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("pid") || !args["pid"].is_number_integer())
                return McpToolResult::Error("Missing required integer parameter 'pid'.");
            const int pid = args["pid"].get<int>();
            const bool stopped = mCore->EndChildProcess(pid);
            if (!stopped)
                return McpToolResult::Error("Could not stop child process " + std::to_string(pid) + " (not a running noobWarrior child process).");
            return McpToolResult::OkJson({ { "stopped", true }, { "pid", pid } });
        }
    });

    RegisterTool({
        "game_servers_list",
        "Lists live Roblox game servers and connected engine instances reported to the local ServerEmulator.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &) {
            ServerEmulator *emu = mCore->GetServerEmulator();
            if (emu == nullptr)
                return McpToolResult::Error("Server emulator is not initialized.");

            json servers = json::array();
            for (const auto &s : emu->GetRunningGameServers()) {
                json row = {
                    { "pid", s.Pid },
                    { "version", s.Version },
                    { "ip", s.Ip },
                    { "port", s.Port.has_value() ? json(*s.Port) : json(nullptr) },
                    { "place_id", s.PlaceId.has_value() ? json(*s.PlaceId) : json(nullptr) },
                    { "studio_hosted", s.StudioHosted },
                    { "first_seen", static_cast<int64_t>(s.FirstSeen) },
                    { "last_seen", static_cast<int64_t>(s.LastSeen) }
                };
                if (s.PlayerIds.has_value()) {
                    json players = json::array();
                    for (int64_t uid : *s.PlayerIds)
                        players.push_back(uid);
                    row["player_ids"] = std::move(players);
                } else {
                    row["player_ids"] = nullptr;
                }
                servers.push_back(std::move(row));
            }

            json instances = json::array();
            for (const auto &inst : emu->GetRunningInstances()) {
                instances.push_back({
                    { "pid", inst.Pid },
                    { "side", EngineSideAsString(inst.Side) },
                    { "version", inst.Version },
                    { "ip", inst.Ip },
                    { "port", inst.Port.has_value() ? json(*inst.Port) : json(nullptr) },
                    { "place_id", inst.PlaceId.has_value() ? json(*inst.PlaceId) : json(nullptr) },
                    { "first_seen", static_cast<int64_t>(inst.FirstSeen) },
                    { "last_seen", static_cast<int64_t>(inst.LastSeen) }
                });
            }

            return McpToolResult::OkJson({
                { "game_servers", std::move(servers) },
                { "instances", std::move(instances) }
            });
        }
    });

    // =========================================================================
    // Visual / Render tools (return MCP image content blocks)
    // =========================================================================
    RegisterTool({
        "render_asset",
        "Renders a Roblox asset (model, mesh, accessory, place, etc.) by ID and returns a PNG image.",
        {
            { "type", "object" },
            { "properties", {
                { "id", { { "type", "integer" }, { "description", "Asset ID in mounted databases." } } },
                { "width", { { "type", "integer" }, { "default", 420 } } },
                { "height", { { "type", "integer" }, { "default", 420 } } },
                { "transparent", { { "type", "boolean" } } }
            } },
            { "required", json::array({ "id" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            if (!args.contains("id") || !args["id"].is_number_integer())
                return McpToolResult::Error("Missing required integer parameter 'id'.");
            Render::RenderService *svc = mCore->GetRenderService();
            if (svc == nullptr)
                return McpToolResult::Error("RenderService is not running.");
            const int64_t id = args["id"].get<int64_t>();
            const int w = std::clamp(args.value("width", 420), 16, 2048);
            const int h = std::clamp(args.value("height", 420), 16, 2048);
            Render::RenderOptions opts = svc->DefaultOptions(w, h);
            if (args.contains("transparent") && args["transparent"].is_boolean())
                opts.TransparentBackground = args["transparent"].get<bool>();
            Render::RenderResult res = svc->Run([id, opts](Render::Backend &b, Render::AssetSource &src) {
                return Render::RenderAsset(b, id, src, opts);
            });
            return RenderResultToMcp(res, { { "asset_id", id } });
        }
    });

    RegisterTool({
        "render_place",
        "Renders a Roblox place (by place_id or local file_path) and returns a PNG image.",
        {
            { "type", "object" },
            { "properties", {
                { "place_id", { { "type", "integer" }, { "description", "Place asset ID in mounted databases." } } },
                { "file_path", { { "type", "string" }, { "description", "Alternative to place_id: local .rbxl/.rbxlx/.rbxm/.rbxmx path." } } },
                { "width", { { "type", "integer" }, { "default", 768 } } },
                { "height", { { "type", "integer" }, { "default", 432 } } },
                { "camera", { { "type", "string" }, { "enum", json::array({ "thumbnail", "saved" }) }, { "default", "thumbnail" } } },
                { "transparent", { { "type", "boolean" } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            Render::RenderService *svc = mCore->GetRenderService();
            if (svc == nullptr)
                return McpToolResult::Error("RenderService is not running.");

            const int w = std::clamp(args.value("width", 768), 16, 2048);
            const int h = std::clamp(args.value("height", 432), 16, 2048);
            Render::RenderOptions opts = svc->DefaultOptions(w, h);
            if (args.value("camera", "thumbnail") == "saved")
                opts.Camera = Render::CameraMode::Saved;
            if (args.contains("transparent") && args["transparent"].is_boolean())
                opts.TransparentBackground = args["transparent"].get<bool>();

            if (args.contains("file_path") && args["file_path"].is_string() && !args["file_path"].get<std::string>().empty()) {
                const std::string fp = args["file_path"].get<std::string>();
                std::ifstream in(fp, std::ios::binary);
                if (!in.is_open())
                    return McpToolResult::Error("Could not open file: " + fp);
                Render::Bytes bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                Render::RenderResult res = svc->Run([bytes = std::move(bytes), opts](Render::Backend &b, Render::AssetSource &src) {
                    return Render::RenderFile(b, bytes, src, opts);
                });
                return RenderResultToMcp(res, { { "file_path", fp } });
            }

            if (!args.contains("place_id") || !args["place_id"].is_number_integer())
                return McpToolResult::Error("Specify either 'place_id' or 'file_path'.");
            const int64_t placeId = args["place_id"].get<int64_t>();
            EmuDbManager *mgr = mCore->GetEmuDbManager();
            if (mgr == nullptr)
                return McpToolResult::Error("Database manager is not initialized.");

            std::vector<unsigned char> data;
            EmuDb *ownerDb = mgr->GetFirstDbWhereItemExists(ItemType::Asset, placeId);
            SqlDb::Response dbRes = ownerDb != nullptr
                                        ? ownerDb->RetrieveDecodedAssetData(placeId, 0, &data)
                                        : mgr->RetrieveAssetData(placeId, 0, &data);
            if (dbRes != SqlDb::Response::Success || data.empty())
                return McpToolResult::Error("Place " + std::to_string(placeId) + " not found in mounted databases.");

            Render::RenderResult res = svc->Run([data = std::move(data), opts](Render::Backend &b, Render::AssetSource &src) {
                return Render::RenderFile(b, data, src, opts);
            });
            return RenderResultToMcp(res, { { "place_id", placeId } });
        }
    });

    RegisterTool({
        "render_avatar",
        "Renders a Roblox avatar (by user_id or explicit appearance description) and returns a PNG image.",
        {
            { "type", "object" },
            { "properties", {
                { "user_id", { { "type", "integer" }, { "description", "User ID in master DB." } } },
                { "avatar_type", { { "type", "string" }, { "enum", json::array({ "R6", "R15" }) }, { "default", "R6" } } },
                { "view", { { "type", "string" }, { "enum", json::array({ "full_body", "headshot" }) }, { "default", "full_body" } } },
                { "size", { { "type", "integer" }, { "default", 420 } } },
                { "worn", { { "type", "array" }, { "items", { { "type", "integer" } } } } },
                { "colors", { { "type", "object" } } },
                { "scales", { { "type", "object" } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            Render::RenderService *svc = mCore->GetRenderService();
            if (svc == nullptr)
                return McpToolResult::Error("RenderService is not running.");

            Render::AvatarDescription desc;
            json meta = json::object();
            if (args.contains("user_id") && args["user_id"].is_number_integer()) {
                const int64_t uid = args["user_id"].get<int64_t>();
                desc = Render::AvatarDescription::FromAvatarFetchJson(
                    AvatarAppearance::BuildAvatarFetchJsonForUser(mCore, uid));
                meta["user_id"] = uid;
            } else {
                json j;
                j["avatarType"] = args.value("avatar_type", "R6");
                if (args.contains("worn") && args["worn"].is_array())
                    j["worn"] = args["worn"];
                if (args.contains("colors") && args["colors"].is_object())
                    j["colors"] = args["colors"];
                if (args.contains("scales") && args["scales"].is_object())
                    j["scales"] = args["scales"];
                desc = Render::AvatarDescription::FromEditorJson(j);
            }

            const std::string viewStr = args.value("view", "full_body");
            const Render::AvatarView view = viewStr == "headshot"
                                                ? Render::AvatarView::Headshot
                                                : Render::AvatarView::FullBody;
            const int size = std::clamp(args.value("size", 420), 16, 2048);
            Render::RenderOptions opts = svc->DefaultOptions(size, size);
            meta["view"] = viewStr;
            return RenderResultToMcp(svc->RenderAvatarNow(desc, view, opts), meta);
        }
    });

    // =========================================================================
    // Logs, Registry & Plugins
    // =========================================================================
    RegisterTool({
        "logs_list",
        "Lists noobWarrior .log files in the logs directory, newest first.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &) {
            const std::filesystem::path current = mCore->GetLogPath();
            std::error_code ec;
            std::vector<std::filesystem::directory_entry> files;
            for (const auto &entry : std::filesystem::directory_iterator(current.parent_path(), ec)) {
                if (entry.is_regular_file(ec) && entry.path().extension() == ".log")
                    files.push_back(entry);
            }
            std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
                std::error_code e;
                return a.last_write_time(e) > b.last_write_time(e);
            });
            json out = json::array();
            for (const auto &entry : files) {
                const auto written = entry.last_write_time(ec);
                const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                    written - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
                out.push_back({
                    { "name", entry.path().filename().string() },
                    { "size", static_cast<int64_t>(entry.file_size(ec)) },
                    { "modified", static_cast<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count()) },
                    { "current", std::filesystem::equivalent(entry.path(), current, ec) }
                });
            }
            return McpToolResult::OkJson({ { "logs", std::move(out) } });
        }
    });

    RegisterTool({
        "logs_tail",
        "Reads the tail (or an offset slice) of the current or named noobWarrior .log file.",
        {
            { "type", "object" },
            { "properties", {
                { "name", { { "type", "string" }, { "default", "" }, { "description", "Log filename (empty = current session log)." } } },
                { "bytes", { { "type", "integer" }, { "default", 16384 }, { "description", "Maximum bytes to read (1-262144)." } } },
                { "offset", { { "type", "integer" }, { "description", "Optional byte offset (negative counts from end; omit to tail)." } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            std::filesystem::path path;
            const std::string name = args.value("name", "");
            if (!ResolveLogFile(mCore, name, path))
                return McpToolResult::Error("Log file not found or invalid name.");
            std::error_code ec;
            const int64_t size = static_cast<int64_t>(std::filesystem::file_size(path, ec));
            int64_t length = std::clamp<int64_t>(args.value<int64_t>("bytes", 16384), 1, 262144);
            int64_t offset = args.contains("offset") && args["offset"].is_number_integer()
                                 ? args["offset"].get<int64_t>()
                                 : -length;
            int64_t start = offset < 0 ? std::max<int64_t>(0, size + offset) : std::min(offset, size);
            length = std::min(length, size - start);

            std::ifstream file(path, std::ios::binary);
            std::string data(static_cast<size_t>(length), '\0');
            if (length > 0) {
                file.seekg(start);
                file.read(data.data(), length);
                data.resize(static_cast<size_t>(file.gcount()));
            }
            return McpToolResult::OkJson({
                { "name", path.filename().string() },
                { "size", size },
                { "start", start },
                { "length", data.size() },
                { "content", data }
            });
        }
    });

    RegisterTool({
        "registry_list",
        "Lists leaf keys in the noobWarrior Registry (optionally filtered by prefix), with comments.",
        {
            { "type", "object" },
            { "properties", {
                { "prefix", { { "type", "string" }, { "default", "" }, { "description", "Optional dotted key prefix filter (e.g. 'emu.')." } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            Registry *reg = mCore->GetRegistry();
            if (reg == nullptr)
                return McpToolResult::Error("Registry is not initialized.");
            const std::string prefix = args.value("prefix", "");
            json entries = json::array();
            for (const std::string &key : reg->ListLeafKeys()) {
                if (!prefix.empty() && !key.starts_with(prefix))
                    continue;
                const bool isSecret = LuaState::IsSecretRegistryKey(key);
                json value = nullptr;
                if (isSecret) {
                    value = "<redacted>";
                } else if (auto b = reg->GetKeyValue<bool>(key); b.has_value()) {
                    value = *b;
                } else if (auto d = reg->GetKeyValue<double>(key); d.has_value()) {
                    double whole = 0.0;
                    if (std::modf(*d, &whole) == 0.0 && std::abs(*d) < 9007199254740992.0)
                        value = static_cast<int64_t>(*d);
                    else
                        value = *d;
                } else if (auto s = reg->GetKeyValue<std::string>(key); s.has_value()) {
                    value = *s;
                }
                entries.push_back({
                    { "key", key },
                    { "value", value },
                    { "comment", reg->GetKeyComment(key) },
                    { "protected", LuaState::IsProtectedRegistryKey(key) }
                });
            }
            return McpToolResult::OkJson({
                { "count", entries.size() },
                { "keys", std::move(entries) }
            });
        }
    });

    RegisterTool({
        "registry_set",
        "Writes a scalar value (boolean, number, or string) to a non-protected noobWarrior Registry key and saves.",
        {
            { "type", "object" },
            { "properties", {
                { "key", { { "type", "string" } } },
                { "value", { { "description", "Scalar value (boolean, number, or string)." } } },
                { "save", { { "type", "boolean" }, { "default", true } } }
            } },
            { "required", json::array({ "key", "value" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("key") || !args["key"].is_string() || !args.contains("value"))
                return McpToolResult::Error("Missing required parameters 'key' and 'value'.");
            Registry *reg = mCore->GetRegistry();
            if (reg == nullptr)
                return McpToolResult::Error("Registry is not initialized.");
            const std::string key = args["key"].get<std::string>();
            if (!BaseRegistry::IsValidKey(key))
                return McpToolResult::Error("Invalid registry key: " + key);
            if (LuaState::IsProtectedRegistryKey(key))
                return McpToolResult::Error("Refusing to modify protected registry key via MCP: " + key);

            const json &val = args["value"];
            if (val.is_boolean())
                reg->SetKeyValue(key, val.get<bool>());
            else if (val.is_number_integer())
                reg->SetKeyValue(key, val.get<int64_t>());
            else if (val.is_number_float())
                reg->SetKeyValue(key, val.get<double>());
            else if (val.is_string())
                reg->SetKeyValue(key, val.get<std::string>());
            else
                return McpToolResult::Error("Value must be a boolean, number, or string.");

            const bool saved = args.value("save", true) ? (reg->Save() == RegistryResponse::Success) : false;
            return McpToolResult::OkJson({
                { "key", key },
                { "value", val },
                { "saved", saved }
            });
        }
    });

    RegisterTool({
        "plugin_list",
        "Lists all discovered and mounted noobWarrior plugins with their permissions and offered databases.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &) {
            PluginManager *pm = mCore->GetPluginManager();
            if (pm == nullptr)
                return McpToolResult::Error("Plugin manager is not initialized.");

            auto permsToJson = [](const std::vector<Permission> &perms) {
                json arr = json::array();
                for (Permission p : perms)
                    arr.push_back(std::string(GetPermissionInfo(p).Name));
                return arr;
            };

            json plugins = json::array();
            for (const Plugin::Properties &props : pm->GetAllPluginProperties()) {
                Plugin *mounted = pm->GetPluginFromIdentifier(props.Identifier);
                auto accepted = pm->GetAcceptedPermissions(props.Identifier);
                json entry = {
                    { "identifier", props.Identifier },
                    { "title", props.Title },
                    { "version", props.Version },
                    { "description", props.Description },
                    { "file_name", props.FileName },
                    { "privileged", props.IsPrivileged },
                    { "linked", props.IsLinked },
                    { "mounted", mounted != nullptr },
                    { "declared_permissions", permsToJson(props.DeclaredPermissions) },
                    { "accepted_permissions", accepted.has_value() ? permsToJson(*accepted) : json::array() },
                    { "pending_permissions", mounted != nullptr ? permsToJson(mounted->GetPendingPermissions()) : json::array() }
                };
                plugins.push_back(std::move(entry));
            }

            json offered = json::array();
            for (const Plugin::DeclaredDatabase &db : pm->GetOfferedDatabases()) {
                offered.push_back({
                    { "source_url", db.SourceUrl },
                    { "owner", db.OwnerIdentifier },
                    { "writable", db.Writable }
                });
            }

            return McpToolResult::OkJson({
                { "plugins", std::move(plugins) },
                { "offered_databases", std::move(offered) }
            });
        }
    });

    RegisterTool({
        "plugin_set_enabled",
        "Enables or disables a user plugin in plugins.selected (takes effect on next reload/restart).",
        {
            { "type", "object" },
            { "properties", {
                { "file_name", { { "type", "string" }, { "description", "Plugin file or folder name from plugin_list." } } },
                { "enabled", { { "type", "boolean" } } }
            } },
            { "required", json::array({ "file_name", "enabled" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("file_name") || !args["file_name"].is_string() ||
                !args.contains("enabled") || !args["enabled"].is_boolean())
                return McpToolResult::Error("Missing required parameters 'file_name' and 'enabled'.");
            PluginManager *pm = mCore->GetPluginManager();
            if (pm == nullptr)
                return McpToolResult::Error("Plugin manager is not initialized.");
            const std::string fileName = args["file_name"].get<std::string>();
            const bool enabled = args["enabled"].get<bool>();
            pm->SetPluginSelected(fileName, enabled);
            return McpToolResult::OkJson({
                { "file_name", fileName },
                { "enabled", enabled }
            });
        }
    });
}
