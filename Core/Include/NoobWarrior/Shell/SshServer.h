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
// File: SshServer.h
// Started by: Hattozo
// Started on: 12/6/2026
// Description: Lets people sign in to the shell over SSH with their account's name and password.
//              Each session gets its own console running as that account, so ranks decide what
//              they can do, the same as on the website. It runs on the core's event loop like the
//              HTTP servers do, so it needs no thread of its own.
#pragma once
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct evconnlistener;
struct ssh_bind_struct;

namespace NoobWarrior {
class Core;
class SshServer {
public:
    enum class Response {
        Success,
        AlreadyRunning,
        HostKeyFailed,
        ListenFailed
    };

    explicit SshServer(Core *core);
    ~SshServer();

    Response Start(const std::string &address, uint16_t port);
    void Stop();
    bool IsRunning() const;
    uint16_t GetPort() const;
    size_t GetConnectionCount() const;
    // "SHA256:..." for the host key, which people can compare against what their client shows the
    // first time they connect.
    const std::string &GetHostKeyFingerprint() const;
    std::filesystem::path GetHostKeyPath() const;

    static constexpr int kMaxAuthAttempts = 3;
    static constexpr int kMaxFailuresPerAddress = 10;
    static constexpr std::chrono::minutes kLockoutWindow { 15 };
    static constexpr std::chrono::seconds kLoginGraceTime { 60 };
    static constexpr size_t kMaxConnections = 32;
    static constexpr size_t kMaxConnectionsPerAddress = 4;
    static constexpr size_t kMaxChannelsPerConnection = 4;
    // Output held back for a client that isn't reading. Past this it's disconnected.
    static constexpr size_t kMaxPendingOutput = 4 * 1024 * 1024;

    struct Connection;
    struct Channel;

    // Called by the listener for each new socket.
    void Accept(int64_t fd, const std::string &address);
    // Checks a password login: the account, its bans and whether its rank may use the shell.
    bool Authenticate(Connection *connection, const std::string &name, const std::string &password);
private:
    struct Failures {
        int Count { 0 };
        std::chrono::steady_clock::time_point First;
    };

    bool IsLockedOut(const std::string &address);
    void RecordFailure(const std::string &address);
    void Remove(Connection *connection);
    bool LoadHostKey();

    friend struct Connection;
    friend struct Channel;

    Core *mCore;
    evconnlistener *mListener { nullptr };
    ssh_bind_struct *mBind { nullptr };
    uint16_t mPort { 0 };
    std::string mFingerprint;
    std::vector<std::unique_ptr<Connection>> mConnections;
    std::unordered_map<std::string, Failures> mFailures;
};
}
