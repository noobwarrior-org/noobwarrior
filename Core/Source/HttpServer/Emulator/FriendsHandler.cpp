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
// Description: Friends lists and counts from the UserFriends table, which
//              backups fill in. Nobody is ever online.
#include <NoobWarrior/HttpServer/Emulator/FriendsHandler.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <set>
#include <string>
#include <vector>

using namespace NoobWarrior;

namespace {

struct Friend {
    int64_t id = 0;
    std::string name, displayName;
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
    return friends;
}

}

void FriendsHandler::OnRequest(evhttp_request *req, void *) {
    std::string path = evhttp_uri_get_path(evhttp_request_get_evhttp_uri(req));
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();

    nlohmann::json body {{"count", 0}};
    if (path.ends_with("/presence/users")) {
        std::string raw;
        if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
            raw.resize(evbuffer_get_length(in));
            evbuffer_copyout(in, raw.data(), raw.size());
        }
        const nlohmann::json request = nlohmann::json::parse(raw, nullptr, false);
        nlohmann::json presences = nlohmann::json::array();
        if (request.is_object() && request.contains("userIds") && request["userIds"].is_array())
            for (const nlohmann::json &id : request["userIds"])
                if (id.is_number_integer())
                    presences.push_back({{"userPresenceType", 0}, {"lastLocation", ""}, {"userId", id}});
        body = {{"userPresences", presences}};
    } else if (const size_t users = path.find("/users/"); users != std::string::npos) {
        const int64_t userId = std::atoll(path.c_str() + users + 7);
        const std::vector<Friend> friends = ListFriends(mCore, userId);
        if (path.ends_with("/friends/count")) {
            body = {{"count", friends.size()}};
        } else if (path.ends_with("/friends/online")) {
            body = {{"data", nlohmann::json::array()}};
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
                    {"isOnline", false},
                    {"presenceType", 0},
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
