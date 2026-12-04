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
// File: LegacySignalRHandler.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Classic ASP.NET SignalR transport for 2023-era UserNotificationHub clients.
#pragma once

#include <NoobWarrior/HttpServer/Base/Handler.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NoobWarrior {
class ServerEmulator;

class LegacySignalRHandler : public Handler {
public:
    explicit LegacySignalRHandler(ServerEmulator *emulator);
    ~LegacySignalRHandler() override;

    void OnRequest(evhttp_request *req, void *userdata) override;

    // Thread-safe. A nullopt userId reaches every connection.
    void Notify(std::optional<int64_t> userId, const std::string &type, const std::string &detail);

    size_t ConnectionCount() const { return mConnections.size(); }

private:
    struct Connection;

    void Negotiate(evhttp_request *req, const std::string &basePath);
    void Connect(evhttp_request *req);
    void Start(evhttp_request *req);
    void Abort(evhttp_request *req);
    void NotifyOnEventLoop(std::optional<int64_t> userId, const std::string &type, const std::string &detail);
    void Remove(Connection *connection);
    friend struct LegacySignalRCallbacks;

    ServerEmulator *mEmulator;
    std::vector<Connection *> mConnections;
    uint64_t mNextMessageId {1};
};
}
