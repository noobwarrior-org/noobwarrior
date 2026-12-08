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
// File: RccPlaceHandler.cpp
// Started by: Hattozo
// Started on: 12/8/2026
// Description: /emu/v1/rcc-place, the place a headless RCCService loads instead of the stored one.
//              It carries the overlay plugin's console bridge, because RCCService never runs the
//              script in gameserver.json.
#include <NoobWarrior/HttpServer/Emulator/RccPlaceHandler.h>
#include <NoobWarrior/NoobWarrior.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

using namespace NoobWarrior;

void RccPlaceHandler::OnRequest(evhttp_request *req, void *userdata) {
    const char *peerAddress = "";
    uint16_t peerPort {};
    if (evhttp_connection *conn = evhttp_request_get_connection(req))
        evhttp_connection_get_peer(conn, &peerAddress, &peerPort);
    if (peerAddress == nullptr || *peerAddress == '\0' || !IsLoopbackOrEmpty(peerAddress)) {
        evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
        return;
    }

    evkeyvalq query {};
    ParseQuery(evhttp_request_get_uri(req), &query);
    ScopedHeaders queryCleanup(&query);
    const char *placeIdText = evhttp_find_header(&query, "placeId");
    const int64_t placeId = placeIdText != nullptr ? std::strtoll(placeIdText, nullptr, 10) : 0;
    if (placeId <= 0) {
        evhttp_send_error(req, HTTP_BADREQUEST, "Missing placeId");
        return;
    }

    std::ifstream file(mCore->GetRccServerPlacePath(placeId), std::ios::binary);
    if (!file.is_open()) {
        evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
        return;
    }
    const std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/octet-stream");
    evbuffer *out = evbuffer_new();
    evbuffer_add(out, data.data(), data.size());
    evhttp_send_reply(req, HTTP_OK, nullptr, out);
    evbuffer_free(out);
}
