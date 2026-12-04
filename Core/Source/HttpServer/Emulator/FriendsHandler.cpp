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
// File: FriendsHandler.cpp
// Started by: Hattozo
// Started on: 12/3/2026
// Description: Friends lists, counts and presence. The offline player's friends come from the primary
//              server when one is set, and everyone else's from the UserFriends table, which backups
//              fill in. Players in our own game servers show as in that game. /emu/v1/presence takes
//              the heartbeat of an emulator that uses this one as its primary.
#include <NoobWarrior/HttpServer/Emulator/FriendsHandler.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace NoobWarrior;

namespace {

struct Friend {
    int64_t id = 0;
    std::string name, displayName;
    ServerEmulator::Presence now;
};

std::vector<Friend> ListFriends(Core *core, int64_t userId) {
    std::vector<Friend> friends;
    std::set<int64_t> seen;
    for (EmuDb *db : core->GetEmuDbManager()->GetMountedDatabases()) {
        Statement stmt = db->PrepareStatement(
            "SELECT f.Other, u.Name, u.DisplayName FROM ("
            "SELECT FriendId AS Other FROM UserFriends WHERE Id = ?1 AND UnfriendedSince IS NULL UNION "
            "SELECT Id AS Other FROM UserFriends WHERE FriendId = ?1 AND UnfriendedSince IS NULL) f "
            "LEFT JOIN User u ON u.Id = f.Other;");
        if (stmt.Fail())
            continue;
        stmt.Bind(1, userId);
        while (stmt.Step() == SQLITE_ROW) {
            Friend f;
            f.id = stmt.GetInt64FromColumnIndex(0);
            if (!seen.insert(f.id).second)
                continue;
            f.name = stmt.IsColumnIndexNull(1) ? "Player" : stmt.GetStringFromColumnIndex(1);
            f.displayName = stmt.IsColumnIndexNull(2) || stmt.GetStringFromColumnIndex(2).empty()
                ? f.name : stmt.GetStringFromColumnIndex(2);
            friends.push_back(f);
        }
    }
    for (Friend &f : friends)
        f.now = core->GetServerEmulator()->GetHostPresence(f.id);
    return friends;
}

bool PrimarySet(Core *core) {
    Registry *reg = core->GetRegistry();
    return reg != nullptr && !reg->GetKeyValue<std::string>("emu.primary_server").value_or("").empty();
}

// With a primary set, the offline player's friends are their friends there, even when that list is empty.
std::vector<Friend> FriendsOf(Core *core, int64_t userId) {
    ServerEmulator *emu = core->GetServerEmulator();
    if (emu == nullptr || !PrimarySet(core) || userId != AuthUtil::LocalPlayer(core).id)
        return ListFriends(core, userId);
    std::vector<Friend> friends;
    for (const ServerEmulator::PrimaryFriend &pal : emu->GetPrimaryFriends())
        friends.push_back({pal.User.id, pal.User.name, pal.User.displayName, pal.Now});
    return friends;
}

ServerEmulator::Presence PresenceOf(Core *core, int64_t userId) {
    ServerEmulator *emu = core->GetServerEmulator();
    for (const ServerEmulator::PrimaryFriend &pal : emu->GetPrimaryFriends())
        if (pal.User.id == userId)
            return pal.Now;
    return emu->GetHostPresence(userId);
}

nlohmann::json OrNull(int64_t id) {
    return id != 0 ? nlohmann::json(id) : nlohmann::json(nullptr);
}

nlohmann::json PresenceJson(int64_t userId, const ServerEmulator::Presence &now) {
    return {
        {"userPresenceType", now.Type},
        {"lastLocation", now.Type == 2 ? now.Location : (now.Type == 1 ? "Website" : "")},
        {"placeId", OrNull(now.PlaceId)},
        {"rootPlaceId", OrNull(now.PlaceId)},
        {"gameId", nullptr},
        {"universeId", OrNull(now.UniverseId)},
        {"userId", userId},
    };
}

std::string ReadBody(evhttp_request *req) {
    std::string raw;
    if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
        raw.resize(evbuffer_get_length(in));
        evbuffer_copyout(in, raw.data(), raw.size());
    }
    return raw;
}

void RecordHeartbeat(Core *core, evhttp_request *req) {
    const char *cookie = evhttp_find_header(evhttp_request_get_input_headers(req), "Cookie");
    Registry *reg = core->GetRegistry();
    const int64_t ttlSeconds = reg != nullptr ? reg->GetKeyValue<int64_t>("emu.auth.session_ttl_days").value_or(30) * 86400 : 0;
    const std::optional<AuthUtil::SessionUser> user = AuthUtil::ResolveSessionUser(
        core->GetEmuDbManager()->GetMasterDatabase(), AuthUtil::ExtractCookieValue(cookie, ".ROBLOSECURITY"), ttlSeconds);
    if (!user.has_value()) {
        evhttp_send_error(req, 401, "Session is not valid");
        return;
    }
    const nlohmann::json body = nlohmann::json::parse(ReadBody(req), nullptr, false);
    std::string game;
    if (body.is_object() && body.contains("Game") && body["Game"].is_object())
        game = body["Game"].value("Name", std::string());
    core->GetServerEmulator()->RecordPresenceHeartbeat(user->id, game);
    evhttp_send_reply(req, 204, nullptr, nullptr);
}

}

void FriendsHandler::OnRequest(evhttp_request *req, void *) {
    std::string path = evhttp_uri_get_path(evhttp_request_get_evhttp_uri(req));
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();

    if (path == "/emu/v1/presence") {
        RecordHeartbeat(mCore, req);
        return;
    }

    nlohmann::json body {{"count", 0}};
    if (path.ends_with("/presence/users")) {
        const nlohmann::json request = nlohmann::json::parse(ReadBody(req), nullptr, false);
        nlohmann::json presences = nlohmann::json::array();
        if (request.is_object() && request.contains("userIds") && request["userIds"].is_array())
            for (const nlohmann::json &id : request["userIds"])
                if (id.is_number_integer())
                    presences.push_back(PresenceJson(id.get<int64_t>(), PresenceOf(mCore, id.get<int64_t>())));
        body = {{"userPresences", presences}};
    } else if (const size_t users = path.find("/users/"); users != std::string::npos) {
        const int64_t userId = std::atoll(path.c_str() + users + 7);
        const std::vector<Friend> friends = FriendsOf(mCore, userId);
        if (path.ends_with("/friends/count")) {
            body = {{"count", friends.size()}};
        } else if (path.ends_with("/friends/online")) {
            static const char *kTypes[] = {"Offline", "Online", "InGame"};
            nlohmann::json data = nlohmann::json::array();
            for (const Friend &f : friends) {
                if (f.now.Type <= 0)
                    continue;
                data.push_back({
                    {"id", f.id},
                    {"name", f.name},
                    {"displayName", f.displayName},
                    {"userPresence", {
                        {"UserPresenceType", kTypes[f.now.Type > 2 ? 2 : f.now.Type]},
                        {"UserLocationType", f.now.Type == 2 ? "Game" : "Website"},
                        {"lastLocation", f.now.Location},
                        {"placeId", OrNull(f.now.PlaceId)},
                        {"rootPlaceId", OrNull(f.now.PlaceId)},
                        {"gameInstanceId", nullptr},
                        {"universeId", OrNull(f.now.UniverseId)},
                    }},
                });
            }
            body = {{"data", data}};
        } else if (path.ends_with("/friends/find")) {
            nlohmann::json items = nlohmann::json::array();
            for (const Friend &f : friends)
                items.push_back({{"id", f.id}, {"hasVerifiedBadge", false}});
            body = {{"PreviousCursor", nullptr}, {"PageItems", items}, {"NextCursor", nullptr}, {"HasMore", false}};
        } else if (path.ends_with("/friends")) {
            nlohmann::json data = nlohmann::json::array();
            for (const Friend &f : friends)
                data.push_back({
                    {"id", f.id},
                    {"name", f.name},
                    {"displayName", f.displayName},
                    {"hasVerifiedBadge", false},
                    {"isOnline", f.now.Type > 0},
                    {"presenceType", f.now.Type},
                    {"isDeleted", false},
                    {"isBanned", false},
                    {"description", nullptr},
                    {"externalAppDisplayName", nullptr},
                });
            body = {{"data", data}};
        }
    }

    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, text.data(), text.size());
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
