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
// File: LaunchTicketHandler.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: One-time launch tickets for joining from the website. A signed-in player presses Play, the
//              page mints a ticket for them, and the noobwarrior:// link hands it to the desktop app, which
//              trades it here (POST /emu/v1/launch/redeem) for a login session on this emulator. All the
//              link holds about the player is that ticket, which works once, for two minutes.
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <string>

namespace NoobWarrior {
class ServerEmulator;

class LaunchTicketHandler : public Handler {
public:
    LaunchTicketHandler(ServerEmulator* emu);
    void OnRequest(evhttp_request *req, void *userdata) override;

    // Returns "" when the account already has too many unused tickets.
    std::string Mint(int64_t userId, int64_t placeId);

private:
    struct Ticket {
        int64_t UserId { 0 };
        int64_t PlaceId { 0 };
        std::chrono::steady_clock::time_point Expires;
    };
    void Prune();

    ServerEmulator* mEmu;
    std::map<std::string, Ticket> mTickets;
};
}
