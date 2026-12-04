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
// File: GameDirectoryHandler.cpp
// Started by: Hattozo
// Started on: 12/4/2026
// Description: /emu/v1/directory lists our games like a master's /v1/games does, and
//              /emu/v1/directory-icon serves their icons by hash.
#include <NoobWarrior/HttpServer/Emulator/GameDirectoryHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>

#include <cstring>
#include <string>

using namespace NoobWarrior;

GameDirectoryHandler::GameDirectoryHandler(ServerEmulator* emu) : mEmu(emu) {}

void GameDirectoryHandler::OnRequest(evhttp_request *req, void *userdata) {
    evbuffer *reply = evbuffer_new();
    if (userdata != nullptr && std::strcmp(static_cast<const char *>(userdata), "icon") == 0) {
        std::string hash;
        evkeyvalq params;
        if (Handler::ParseQuery(evhttp_request_get_uri(req), &params) == 0) {
            if (const char *value = evhttp_find_header(&params, "hash"))
                hash = value;
            evhttp_clear_headers(&params);
        }
        const auto icon = mEmu->GetGameDirectoryIcon(hash);
        if (!icon.has_value()) {
            evbuffer_free(reply);
            evhttp_send_error(req, HTTP_NOTFOUND, "No icon with that hash");
            return;
        }
        evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "image/png");
        evbuffer_add(reply, icon->data(), icon->size());
    } else {
        const std::string body = mEmu->GetGameDirectoryJson();
        evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
        evbuffer_add(reply, body.data(), body.size());
    }
    evhttp_send_reply(req, HTTP_OK, nullptr, reply);
    evbuffer_free(reply);
}
