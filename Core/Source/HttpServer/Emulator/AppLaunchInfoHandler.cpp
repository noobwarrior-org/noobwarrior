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
// File: AppLaunchInfoHandler.cpp
// Started by: Hattozo
// Started on: 6/6/2026
// Description:
#include <NoobWarrior/HttpServer/Emulator/AppLaunchInfoHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <nlohmann/json.hpp>

using namespace NoobWarrior;

AppLaunchInfoHandler::AppLaunchInfoHandler(ServerEmulator *emu) : mEmu(emu) {}

void AppLaunchInfoHandler::OnRequest(evhttp_request *req, void *userdata) {
    nlohmann::json j;
    j["ageBracket"] = 0;
    j["countryCode"] = "US";
    j["isPremium"] = false;
    Registry *registry = mEmu->GetCore()->GetRegistry();
    j["id"] = registry->GetKeyValue<int64_t>("user.id").value_or(1);
    j["name"] = registry->GetKeyValue<std::string>("user.name").value_or("Player");
    j["displayName"] = registry->GetKeyValue<std::string>("user.display_name").value_or("Player");
    if (registry->GetKeyValue<bool>("emu.auth.enabled").value_or(false)) {
        if (auto user = mEmu->ResolveJoiningUser(req)) {
            j["id"] = user->id;
            j["name"] = user->name;
            j["displayName"] = user->displayName;
        }
    }

    const std::string body = j.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer* buf = evbuffer_new();
    evbuffer_add_printf(buf, "%s", body.c_str());
    evhttp_send_reply(req, HTTP_OK, nullptr, buf);
    evbuffer_free(buf);
}
