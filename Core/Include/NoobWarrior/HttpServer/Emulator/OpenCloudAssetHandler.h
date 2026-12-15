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
// File: OpenCloudAssetHandler.h
// Started by: Hattozo
// Started on: 12/15/2026
// Description: Answers the Open Cloud asset lookup Studio uses to find a place's latest version (apis.roblox.com/assets/user-auth/v1/assets/{assetId}).
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>

namespace NoobWarrior {
class ServerEmulator;

class OpenCloudAssetHandler : public Handler {
public:
    OpenCloudAssetHandler(ServerEmulator *srv, EmuDbManager *dbm);
    void OnRequest(evhttp_request *req, void *userdata) override;
private:
    ServerEmulator *mServerEmulator;
    EmuDbManager *mEmuDbManager;
};
}
