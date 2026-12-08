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
// File: WasmClientHandler.h
// Started by: Hattozo
// Started on: 12/8/2026
// Description: Serves installed Roblox WASM WebClient assets (/wasm-client/*), worker bootstrap
//              (/wasm-client-stub.js), WebClientApp client settings, and the Master Server ->
//              Server Emulator reverse proxy (/wasm-proxy/:token/*).
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>

#include <cstdint>
#include <ctime>
#include <map>
#include <mutex>
#include <string>

namespace NoobWarrior {
class HttpServer;

class WasmClientHandler : public Handler {
public:
    explicit WasmClientHandler(HttpServer *server);
    void OnRequest(evhttp_request *req, void *userdata) override;

    // Registers a short-lived reverse proxy session targeting a running emulator at host:port.
    // Returns an opaque hex token used in /wasm-proxy/<token>/<path>.
    std::string RegisterProxySession(const std::string &host, uint16_t port, const std::string &cookie);

private:
    struct ProxySession {
        std::string Host;
        uint16_t Port {0};
        std::string Cookie;
        time_t CreatedAt {0};
    };

    HttpServer *mServer;
    std::mutex mSessionsMutex;
    std::map<std::string, ProxySession> mSessions;

    void ServeStaticFile(evhttp_request *req, const std::string &relPath);
    void ServeWorkerStub(evhttp_request *req);
    void ServeWebClientSettings(evhttp_request *req);
    void ServeProxyRequest(evhttp_request *req, const std::string &path, const std::string &query);
};
}
