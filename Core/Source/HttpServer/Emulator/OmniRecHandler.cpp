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
// File: OmniRecHandler.cpp
// Started by: Hattozo
// Started on: 6/6/2026
// Description: The home feed. Shape taken from the app's own parser, which is
//              strict in ways worth recording: "pageType" must be the literal
//              "Home" or the whole response is discarded before any sort is
//              read, and a game is looked up by its universeId, so each
//              recommendation's contentId must be the universeId rather than
//              the place. Sorts are listed from the mounted databases so the
//              feed shows the user's own games.
#include <NoobWarrior/HttpServer/Emulator/OmniRecHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <nlohmann/json.hpp>

#include <limits>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

using namespace NoobWarrior;

OmniRecHandler::OmniRecHandler() {}

namespace {
nlohmann::json GameCard(int64_t universeId, int64_t rootPlaceId, const std::string &name, int64_t playerCount,
                        int64_t creatorId, const std::string &creatorName, const std::string &creatorType) {
    return {
        {"universeId", universeId},
        {"rootPlaceId", rootPlaceId},
        {"name", name},
        {"playerCount", playerCount},
        {"totalUpVotes", 0},
        {"totalDownVotes", 0},
        {"creatorId", creatorId},
        {"creatorName", creatorName},
        {"creatorType", creatorType},
        {"creatorHasVerifiedBadge", false},
        {"isSponsored", false},
        {"isShowSponsoredLabel", false},
        {"price", nullptr},
        {"minimumAge", 0},
        {"ageRecommendationDisplayName", "All Ages"},
    };
}
}

GameCreator NoobWarrior::ResolveGameCreator(Core *core, int64_t universeId) {
    EmuDbManager *dbManager = core != nullptr ? core->GetEmuDbManager() : nullptr;
    Registry *registry = core != nullptr ? core->GetRegistry() : nullptr;
    const std::optional<EmuDb::UniverseSummary> summary =
        dbManager != nullptr ? dbManager->GetUniverseSummary(universeId) : std::nullopt;
    if (summary && summary->GroupId && *summary->GroupId != 0)
        return {*summary->GroupId, dbManager->GetItemName(ItemType::Group, *summary->GroupId).value_or("Group"), "Group"};

    const int64_t selfUserId = registry != nullptr ? registry->GetKeyValue<int64_t>("user.id").value_or(1) : 1;
    const std::string selfUserName = AuthUtil::LocalPlayer(core).name;
    const int64_t userId = summary && summary->UserId && *summary->UserId != 0 ? *summary->UserId : selfUserId;
    std::optional<std::string> name = dbManager != nullptr ? dbManager->GetItemName(ItemType::User, userId) : std::nullopt;
    return {userId, name.value_or(selfUserName), "User"};
}

std::map<int64_t, int64_t> NoobWarrior::CountPlayersByUniverse(Core *core) {
    std::map<int64_t, int64_t> playersByUniverse;
    EmuDbManager *dbManager = core != nullptr ? core->GetEmuDbManager() : nullptr;
    ServerEmulator *emu = core != nullptr ? core->GetServerEmulator() : nullptr;
    if (emu != nullptr && dbManager != nullptr)
        for (const RunningInstance &server : emu->GetRunningGameServers())
            if (server.PlaceId.has_value() && server.PlayerIds.has_value())
                playersByUniverse[dbManager->GetUniverseIdForPlace(*server.PlaceId).value_or(*server.PlaceId)]
                    += static_cast<int64_t>(server.PlayerIds->size());
    return playersByUniverse;
}

std::vector<AppGame> NoobWarrior::ListAppGames(Core *core) {
    std::vector<AppGame> games;
    EmuDbManager *dbManager = core != nullptr ? core->GetEmuDbManager() : nullptr;
    ServerEmulator *emu = core != nullptr ? core->GetServerEmulator() : nullptr;
    std::map<int64_t, int64_t> playersByUniverse = CountPlayersByUniverse(core);

    if (dbManager != nullptr) {
        std::unordered_set<int64_t> seen;
        for (const bool groupOwned : {false, true}) {
            for (const int64_t universeId :
                 dbManager->ListUniverseIds(groupOwned, std::numeric_limits<int>::max(), 0)) {
                if (!seen.insert(universeId).second)
                    continue;
                if (games.size() >= 60)
                    break;

                const std::vector<int64_t> placeIds = dbManager->ListUniversePlaceIds(universeId);
                if (placeIds.empty())
                    continue;

                const std::optional<EmuDb::UniverseSummary> summary =
                    dbManager->GetUniverseSummary(universeId);
                const GameCreator creator = ResolveGameCreator(core, universeId);
                const std::string name = summary && !summary->Name.empty()
                    ? summary->Name
                    : dbManager->GetItemName(ItemType::Asset, placeIds.front()).value_or("noobWarrior Place");
                games.push_back({GameCard(universeId, placeIds.front(), name, playersByUniverse[universeId],
                    creator.Id, creator.Name, creator.Type), ""});
            }
        }
    }

    if (emu != nullptr) {
        for (const ServerEmulator::RemoteGame &remote : emu->GetRemoteGames()) {
            std::string row = remote.EmulatorName;
            if (!remote.PeerDomain.empty())
                row += " (" + remote.PeerDomain + ")";
            games.push_back({GameCard(remote.UniverseId, remote.RootPlaceId, remote.Name, remote.Players, 0,
                remote.CreatorName, remote.CreatorType), row});
        }
    }
    return games;
}

void OmniRecHandler::OnRequest(evhttp_request *req, void *userdata) {
    nlohmann::json j;
    j["pageType"] = "Home";
    j["requestId"] = "00000000-0000-0000-0000-000000000000";
    j["nextPageToken"] = "";
    j["isSessionExpired"] = false;
    // FIntLuaAppHomeFeedFriendsPosition is 0, so the friends row only comes from the feed.
    j["sorts"] = nlohmann::json::array({{
        {"topic", "Friends"},
        {"topicId", 600000000},
        {"treatmentType", "FriendCarousel"},
        {"recommendationList", nlohmann::json::array()},
    }});
    j["contentMetadata"]["Game"] = nlohmann::json::object();

    // Our games first, then one row per emulator on the primary server, like a server browser.
    std::map<std::string, nlohmann::json> rows;
    std::vector<std::string> order;
    for (AppGame &game : ListAppGames(mCore)) {
        if (!rows.contains(game.Row))
            order.push_back(game.Row);
        const int64_t universeId = game.Card["universeId"].get<int64_t>();
        rows[game.Row].push_back({{"contentType", "Game"}, {"contentId", universeId}});
        j["contentMetadata"]["Game"][std::to_string(universeId)] = std::move(game.Card);
    }
    if (!rows.contains(""))
        order.insert(order.begin(), "");
    for (size_t i = 0; i < order.size(); ++i) {
        const bool local = order[i].empty();
        j["sorts"].push_back({
            {"topic", local ? "Experiences" : order[i]},
            {"topicId", local ? 100000003 : 100000100 + static_cast<int64_t>(i)},
            {"treatmentType", "Carousel"},
            {"numberOfRows", local ? -1 : 1},
            {"recommendationList", rows.contains(order[i]) ? std::move(rows[order[i]]) : nlohmann::json::array()},
        });
    }

    const std::string body = j.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, body.data(), body.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}
