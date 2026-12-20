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
// File: LegacyStudioHandler.cpp
// Started by: Hattozo
// Started on: 12/19/2026
// Description: Endpoints 2016-era Studio calls that have no modern counterpart.
#include <NoobWarrior/HttpServer/Emulator/LegacyStudioHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <event2/util.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <format>
#include <optional>
#include <set>
#include <string>

using namespace NoobWarrior;

namespace {
std::optional<int64_t> QueryId(evhttp_request *req, const char *key) {
    std::optional<int64_t> out;
    evkeyvalq query;
    if (Handler::ParseQuery(evhttp_request_get_uri(req), &query) != 0)
        return out;
    for (evkeyval *kv = query.tqh_first; kv != nullptr; kv = kv->next.tqe_next) {
        if (evutil_ascii_strcasecmp(kv->key, key) != 0 || kv->value == nullptr || *kv->value == 0)
            continue;
        char *end = nullptr;
        const long long value = strtoll(kv->value, &end, 10);
        if (end != nullptr && *end == 0)
            out = value;
        break;
    }
    evhttp_clear_headers(&query);
    return out;
}

void Send(evhttp_request *req, int status, const char *contentType, const std::string &body) {
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", contentType);
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, body.data(), body.size());
    evhttp_send_reply(req, status, nullptr, reply);
    evbuffer_free(reply);
}

nlohmann::json AvatarFor(ServerEmulator *emu, int64_t userId) {
    Core *core = emu->GetCore();
    Registry *reg = core->GetRegistry();
    const int64_t localId = reg->GetKeyValue<int64_t>("user.id").value_or(1000);
    if (userId == 0 || userId == localId) {
        if (std::optional<std::string> primary = emu->GetPrimaryAvatar()) {
            nlohmann::json parsed = nlohmann::json::parse(*primary, nullptr, false);
            if (!parsed.is_discarded() && parsed.is_object())
                return parsed;
        }
    }
    if (userId < 0)
        return AvatarAppearance::BuildGuestAvatarFetchJson(core);
    const bool auth = reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false);
    if (!auth && userId == localId)
        return AvatarAppearance::BuildAvatarFetchJson(core);
    return AvatarAppearance::BuildAvatarFetchJsonForUser(core, userId);
}

// Asset types a 2016 character can wear: T-shirt, hat, shirt, pants, head, face, gear and accessories.
const std::set<int> kWearableTypes = { 2, 8, 11, 12, 17, 18, 19, 41, 42, 43, 44, 45, 46, 47 };
}

LegacyStudioHandler::LegacyStudioHandler(ServerEmulator *emu) : mEmu(emu) {}

void LegacyStudioHandler::OnRequest(evhttp_request *req, void *userdata) {
    const Kind kind = static_cast<Kind>(reinterpret_cast<intptr_t>(userdata));
    Core *core = mEmu->GetCore();
    EmuDbManager *dbm = core->GetEmuDbManager();

    switch (kind) {
    case Kind::CharacterFetch: {
        const int64_t userId = QueryId(req, "userId").value_or(core->GetRegistry()->GetKeyValue<int64_t>("user.id").value_or(1000));
        const nlohmann::json avatar = AvatarFor(mEmu, userId);
        std::string body = std::format("http://www.roblox.com/Asset/BodyColors.ashx?userId={}", userId);
        if (avatar.contains("assetAndAssetTypeIds") && avatar["assetAndAssetTypeIds"].is_array()) {
            for (const auto &entry : avatar["assetAndAssetTypeIds"]) {
                if (!entry.is_object())
                    continue;
                const auto idIt = entry.find("assetId");
                const auto typeIt = entry.find("assetTypeId");
                const int64_t id = (idIt != entry.end() && idIt->is_number_integer()) ? idIt->get<int64_t>() : 0;
                const int typeId = (typeIt != entry.end() && typeIt->is_number_integer()) ? typeIt->get<int>() : 0;
                if (id > 0 && kWearableTypes.contains(typeId))
                    body += std::format(";http://www.roblox.com/Asset/?id={}", id);
            }
        }
        Send(req, HTTP_OK, "text/plain", body);
        return;
    }
    case Kind::BodyColors: {
        const int64_t userId = QueryId(req, "userId").value_or(core->GetRegistry()->GetKeyValue<int64_t>("user.id").value_or(1000));
        const nlohmann::json avatar = AvatarFor(mEmu, userId);
        const auto colorsIt = avatar.find("bodyColors");
        const nlohmann::json colors = (colorsIt != avatar.end() && colorsIt->is_object()) ? *colorsIt : nlohmann::json::object();
        auto color = [&](const char *key, int fallback) {
            const auto it = colors.find(key);
            return (it != colors.end() && it->is_number_integer()) ? it->get<int>() : fallback;
        };
        const std::string body = std::format(
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<roblox xmlns:xmime=\"http://www.w3.org/2005/05/xmlmime\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
            "xsi:noNamespaceSchemaLocation=\"http://www.roblox.com/roblox.xsd\" version=\"4\">\n"
            "<External>null</External><External>nil</External>\n"
            "<Item class=\"BodyColors\"><Properties>"
            "<int name=\"HeadColor\">{}</int><int name=\"LeftArmColor\">{}</int><int name=\"LeftLegColor\">{}</int>"
            "<string name=\"Name\">Body Colors</string>"
            "<int name=\"RightArmColor\">{}</int><int name=\"RightLegColor\">{}</int><int name=\"TorsoColor\">{}</int>"
            "<bool name=\"archivable\">true</bool></Properties></Item>\n</roblox>",
            color("headColorId", 24), color("leftArmColorId", 24), color("leftLegColorId", 119),
            color("rightArmColorId", 24), color("rightLegColorId", 119), color("torsoColorId", 23));
        Send(req, HTTP_OK, "text/xml", body);
        return;
    }
    case Kind::UniverseContainingPlace: {
        const int64_t placeId = QueryId(req, "placeId").value_or(0);
        const int64_t universeId = placeId > 0 ? dbm->GetUniverseIdForPlace(placeId).value_or(placeId) : 0;
        Send(req, HTTP_OK, "application/json", nlohmann::json({ { "UniverseId", universeId } }).dump());
        return;
    }
    case Kind::UniverseInfo: {
        const int64_t placeId = QueryId(req, "placeId").value_or(0);
        std::string name = "Place";
        std::string description;
        int64_t rootPlace = placeId;
        if (placeId > 0) {
            if (std::optional<int64_t> universeId = dbm->GetUniverseIdForPlace(placeId)) {
                rootPlace = dbm->GetStartPlaceIdForUniverse(*universeId).value_or(placeId);
                name = dbm->GetItemName(ItemType::Universe, *universeId).value_or(name);
            }
            if (std::optional<EmuDb::AssetSummary> summary = dbm->GetAssetSummary(rootPlace)) {
                if (name == "Place") name = summary->Name;
                description = summary->Description;
            }
        }
        const nlohmann::json body = {
            { "Name", name },
            { "Description", description },
            { "RootPlace", rootPlace },
            { "StudioAccessToApisAllowed", true },
            { "CurrentUserHasEditPermissions", true },
            { "UniverseAvatarType", "MorphToR6" },
        };
        Send(req, HTTP_OK, "application/json", body.dump());
        return;
    }
    case Kind::CloudEditEnabled:
        Send(req, HTTP_OK, "application/json", R"({"enabled":false})");
        return;
    case Kind::Logout:
        Send(req, HTTP_OK, "text/html", "");
        return;
    // A 2016 game server refuses clients (ID 148) unless these lists, fetched from
    // versioncompatibility.api, admit their version.
    case Kind::SecurityVersions:
        Send(req, HTTP_OK, "application/json", R"({"data":["0.271.1pcplayer"]})");
        return;
    case Kind::SecurityKeys:
        Send(req, HTTP_OK, "application/json", R"({"data":["76E5A40C-3AE1-4028-9F10-7C62520BD94F"]})");
        return;
    case Kind::Md5Hashes:
        Send(req, HTTP_OK, "application/json", R"({"data":[]})");
        return;
    // A 2016 Player asks this before joining and reports "This game is not available" on a failure.
    case Kind::ValidateMachine:
        Send(req, HTTP_OK, "application/json", R"({"success":true,"message":""})");
        return;
    }
}
