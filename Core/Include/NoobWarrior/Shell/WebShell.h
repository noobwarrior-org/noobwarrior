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
// File: WebShell.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: The shell in the control panel. A page turns its request into a WebSocket, and each
//              socket gets a console signed in as whoever the ticket was made for, the same way an
//              SSH session does. The browser sends keys and gets back what a terminal should show.
#pragma once
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <chrono>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct evhttp_request;

namespace NoobWarrior {
class Core;
class WebShell {
public:
    enum class OpenResult {
        Opened,
        // Not a WebSocket request. libevent has already answered it with 400.
        NotWebSocket,
        BadTicket,
        WrongOrigin,
        TooManySessions
    };

    explicit WebShell(Core *core);
    ~WebShell();

    // Tickets are made once the page has checked the user's password again, so a stolen session
    // cookie isn't enough to get a shell. Each opens one shell and expires after kTicketLifetime.
    std::string MintTicket(const AuthUtil::SessionUser &user);
    // On Opened and NotWebSocket the request has been answered and freed, so nothing may touch it.
    OpenResult Open(evhttp_request *req, const std::string &ticket);
    size_t GetSessionCount() const;

    static constexpr std::chrono::seconds kTicketLifetime { 60 };
    static constexpr size_t kMaxSessions = 16;
    static constexpr size_t kMaxMessage = 64 * 1024;
    // Output held back for a browser that isn't reading. Past this the shell is closed.
    static constexpr size_t kMaxQueuedOutput = 4 * 1024 * 1024;

    struct Session;
    void Remove(Session *session);
private:
    struct Ticket {
        AuthUtil::SessionUser User;
        std::chrono::steady_clock::time_point Expires;
    };

    void ForgetExpiredTickets();

    Core *mCore;
    std::unordered_map<std::string, Ticket> mTickets;
    std::vector<std::unique_ptr<Session>> mSessions;
};
}
