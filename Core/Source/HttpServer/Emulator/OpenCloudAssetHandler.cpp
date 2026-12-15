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
// File: OpenCloudAssetHandler.cpp
// Started by: Hattozo
// Started on: 12/15/2026
// Description: Answers the Open Cloud asset lookup Studio uses to find a place's latest version (apis.roblox.com/assets/user-auth/v1/assets/{assetId}).
#include <NoobWarrior/HttpServer/Emulator/OpenCloudAssetHandler.h>
#include <NoobWarrior/HttpServer/Emulator/BuiltinPlaces.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdlib>
#include <format>
#include <string>

using namespace NoobWarrior;

static std::string AssetTypeName(int type) {
    switch (type) {
    case 1: return "Image";
    case 3: return "Audio";
    case 4: return "Mesh";
    case 9: return "Place";
    case 10: return "Model";
    case 13: return "Decal";
    case 24: return "Animation";
    case 38: return "Plugin";
    case 40: return "MeshPart";
    case 62: return "Video";
    default: return "Unknown";
    }
}

static std::string Rfc3339(int64_t epochSeconds) {
    if (epochSeconds <= 0)
        epochSeconds = 0;
    auto tp = std::chrono::sys_seconds{std::chrono::seconds{epochSeconds}};
    return std::format("{:%Y-%m-%dT%H:%M:%S}Z", tp);
}

OpenCloudAssetHandler::OpenCloudAssetHandler(ServerEmulator *srv, EmuDbManager *dbm) :
    mServerEmulator(srv),
    mEmuDbManager(dbm)
{}

void OpenCloudAssetHandler::OnRequest(evhttp_request *req, void *userdata) {
    const std::string idStr = mServerEmulator->GetRouteParam("assetId");
    char *endPtr = nullptr;
    int64_t id = strtoll(idStr.c_str(), &endPtr, 10);
    if (idStr.empty() || *endPtr != '\0' || id <= 0) {
        evhttp_send_error(req, 400, "Invalid asset id");
        return;
    }

    std::optional<int> version = mEmuDbManager->GetLatestAssetVersion(id);
    std::optional<EmuDb::AssetSummary> summary = mEmuDbManager->GetAssetSummary(id);
    const bool builtin = BuiltinPlaces::Find(id) != nullptr;

    if (!version.has_value() && !builtin) {
        auto notFound = [](evhttp_request *r) { evhttp_send_error(r, 404, "Asset not found"); };
        if (!mServerEmulator->TryProxyRequest(req, notFound))
            notFound(req);
        return;
    }

    int64_t creatorId = summary && summary->UserId ? *summary->UserId
        : mCore->GetRegistry()->GetKeyValue<int64_t>("user.id").value_or(1);
    int64_t updated = summary ? summary->Updated : 0;

    nlohmann::json creator;
    if (summary && summary->GroupId)
        creator["groupId"] = std::to_string(*summary->GroupId);
    else
        creator["userId"] = std::to_string(creatorId);

    nlohmann::json j = {
        {"path", "assets/" + std::to_string(id)},
        {"assetId", std::to_string(id)},
        {"revisionId", std::to_string(version.value_or(1))},
        {"revisionCreateTime", Rfc3339(updated)},
        {"displayName", summary ? summary->Name : BuiltinPlaces::GetName(id)},
        {"description", summary ? summary->Description : std::string()},
        {"assetType", AssetTypeName(summary ? summary->Type : 9)},
        {"creationContext", {{"creator", creator}}},
        {"moderationResult", {{"moderationState", "Approved"}}},
        {"state", "Active"},
    };

    const std::string body = j.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, body.data(), body.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}
