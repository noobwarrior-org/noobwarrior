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
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

using namespace NoobWarrior;

OmniRecHandler::OmniRecHandler() {}

void OmniRecHandler::OnRequest(evhttp_request *req, void *userdata) {
    nlohmann::json games = nlohmann::json::object();
    nlohmann::json recommendations = nlohmann::json::array();

    EmuDbManager *dbManager = mCore != nullptr ? mCore->GetEmuDbManager() : nullptr;
    Registry *registry = mCore != nullptr ? mCore->GetRegistry() : nullptr;
    const int64_t selfUserId = registry != nullptr
        ? registry->GetKeyValue<int64_t>("user.id").value_or(1) : 1;
    const std::string selfUserName = registry != nullptr
        ? registry->GetKeyValue<std::string>("user.name").value_or("Player") : "Player";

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
                const bool ownedByGroup = summary && summary->GroupId && *summary->GroupId != 0;
                int64_t creatorId;
                std::string creatorName;
                if (ownedByGroup) {
                    creatorId = *summary->GroupId;
                    creatorName = dbManager->GetItemName(ItemType::Group, creatorId).value_or("Group");
                } else {
                    creatorId = summary && summary->UserId && *summary->UserId != 0
                        ? *summary->UserId : selfUserId;
                    creatorName = dbManager->GetItemName(ItemType::User, creatorId).value_or(selfUserName);
                }

                nlohmann::json game;
                game["universeId"] = universeId;
                game["rootPlaceId"] = placeIds.front();
                game["name"] = summary && !summary->Name.empty()
                    ? summary->Name
                    : dbManager->GetItemName(ItemType::Asset, placeIds.front())
                          .value_or("noobWarrior Place");
                game["playerCount"] = 0;
                game["totalUpVotes"] = 0;
                game["totalDownVotes"] = 0;
                game["creatorId"] = creatorId;
                game["creatorName"] = creatorName;
                game["creatorType"] = ownedByGroup ? "Group" : "User";
                game["creatorHasVerifiedBadge"] = false;
                game["isSponsored"] = false;
                game["isShowSponsoredLabel"] = false;
                game["price"] = nullptr;
                game["minimumAge"] = 0;
                game["ageRecommendationDisplayName"] = "All Ages";

                games[std::to_string(universeId)] = std::move(game);
                recommendations.push_back({{"contentType", "Game"}, {"contentId", universeId}});
            }
        }
    }

    nlohmann::json sort;
    sort["topic"] = "Experiences";
    sort["topicId"] = 100000003;
    sort["treatmentType"] = "Carousel";
    sort["numberOfRows"] = -1;
    sort["recommendationList"] = std::move(recommendations);

    nlohmann::json j;
    j["pageType"] = "Home";
    j["requestId"] = "00000000-0000-0000-0000-000000000000";
    j["nextPageToken"] = "";
    j["isSessionExpired"] = false;
    // FIntLuaAppHomeFeedFriendsPosition is 0, so the friends row only comes from the feed.
    nlohmann::json friends {
        {"topic", "Friends"},
        {"topicId", 600000000},
        {"treatmentType", "FriendCarousel"},
        {"recommendationList", nlohmann::json::array()},
    };
    j["sorts"] = nlohmann::json::array({std::move(friends), std::move(sort)});
    j["contentMetadata"]["Game"] = std::move(games);

    const std::string body = j.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, body.data(), body.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}
