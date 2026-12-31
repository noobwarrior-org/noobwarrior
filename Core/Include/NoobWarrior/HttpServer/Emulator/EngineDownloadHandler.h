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
// File: EngineDownloadHandler.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: /emu/v1/engine-download, which lets peers download a matching Roblox engine
//              from the host instead of installing one by hand. Currently serves Clients only;
//              Studio and Server builds may be enabled later.
#pragma once
#include <NoobWarrior/HttpServer/Base/Handler.h>
#include <NoobWarrior/Engine.h>

#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace NoobWarrior {
class ServerEmulator;

class EngineDownloadHandler : public Handler {
public:
    explicit EngineDownloadHandler(ServerEmulator *emu);
    ~EngineDownloadHandler() override;
    void OnRequest(evhttp_request *req, void *userdata) override;

    // Like the proxy handlers, these run when the HTTP server stops and starts. Pause drops
    // waiting requests before libevent frees their connections; the zip build keeps going.
    void Pause();
    void Resume();

private:
    struct Pending {
        evhttp_request *Request { nullptr };
        evhttp_connection *Connection { nullptr };
        bool Connected { false };
        Engine Engine {};
    };
    struct Build {
        std::filesystem::path ZipPath;
    };
    struct Worker {
        std::thread Thread;
        std::shared_ptr<std::atomic<bool>> Done;
    };

    static void OnClientDisconnect(evhttp_connection *conn, void *arg);
    void ReapFinishedWorkers();
    void OnBuildFinished(const std::string &hash, const std::filesystem::path &zipPath,
                         bool ok, const std::string &error);
    void ReplyWithZip(evhttp_request *req, const std::filesystem::path &zipPath, const Engine &engine);
    void ReplyError(evhttp_request *req, int status, const std::string &message, const char *statusText = nullptr);

    ServerEmulator *mEmu;
    bool mActive { true };
    std::atomic<bool> mShuttingDown { false };
    std::shared_ptr<bool> mAlive { std::make_shared<bool>(true) };
    std::map<std::string, Build> mBuilds;
    std::map<std::string, std::vector<std::shared_ptr<Pending>>> mPending;
    std::vector<Worker> mWorkers;
};
}
