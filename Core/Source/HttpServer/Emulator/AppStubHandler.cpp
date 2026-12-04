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
// File: AppStubHandler.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Several account and policy endpoints the modern app queries on
//              startup carry nothing a self-hosted emulator has an opinion
//              about, but a 404 reaches the app's Lua as a rejected promise and
//              can abandon the page that asked. Each route is bound here with
//              the emptiest body of the right shape; the body comes from the
//              handler's userdata so a route needs no new code.
#include <NoobWarrior/HttpServer/Emulator/AppStubHandler.h>

#include <event2/buffer.h>
#include <event2/http.h>

#include <cstring>

using namespace NoobWarrior;

AppStubHandler::AppStubHandler() {}

void AppStubHandler::OnRequest(evhttp_request *req, void *userdata) {
    const char *body = userdata != nullptr ? static_cast<const char *>(userdata) : "{}";
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, body, std::strlen(body));
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
