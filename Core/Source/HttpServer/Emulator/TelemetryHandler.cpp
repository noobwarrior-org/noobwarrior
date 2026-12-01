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
// File: TelemetryHandler.cpp
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Accepts client telemetry posts (ecsv2 events, ephemeral counters) and discards them.
#include <NoobWarrior/HttpServer/Emulator/TelemetryHandler.h>

using namespace NoobWarrior;

TelemetryHandler::TelemetryHandler() {}

void TelemetryHandler::OnRequest(evhttp_request *req, void *userdata) {
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer* reply = evbuffer_new();
    evbuffer_add_printf(reply, "%s", "{}");
    evhttp_send_reply(req, 200, nullptr, reply);
    evbuffer_free(reply);
}
