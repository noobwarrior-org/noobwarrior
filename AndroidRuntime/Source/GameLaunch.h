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
// File: GameLaunch.h
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Starts experiences, from the app's own Play buttons or from a
//              launcher-supplied join request.
#pragma once

#include <cstdint>
#include <string>

namespace NoobWarrior::Android {

class ElfImage;
struct JObject;

struct GameLaunchRequest {
    int64_t placeId = 0;
    int64_t userId = 0;
    int64_t conversationId = 0;
    int64_t referredByPlayerId = 0;
    std::string gameInstanceId;
    std::string accessCode;
    std::string linkCode;
    std::string reservedServerAccessCode;
    std::string callId;
    std::string referralPage;
    std::string launchData;
    std::string eventId;
    std::string gameJoinContext;
    std::string joinAttemptId;
    std::string joinAttemptOrigin;
    std::string isoContext;
};

struct GameLaunchContext {
    ElfImage *image = nullptr;
    JObject *glClass = nullptr;
    JObject *surface = nullptr;
    JObject *platformParams = nullptr;
    JObject *activity = nullptr;
    std::string username;
};

bool ParseGameLaunchJson(const std::string &json, GameLaunchRequest &out);
void InitializeGameLaunch(const GameLaunchContext &context);
void SubscribeToExperienceLaunches();
void LaunchGame(const GameLaunchRequest &request);
void LeaveGameAndExit();

}
