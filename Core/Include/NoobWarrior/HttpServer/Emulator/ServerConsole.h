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
// File: ServerConsole.h
// Started by: Hattozo
// Started on: 12/8/2026
// Description: Output, players and pending commands of game servers started headless. The
//              server's console bridge script reports here through ServerConsoleHandler.
#pragma once
#include <NoobWarrior/Engine.h>

#include <cstdint>
#include <ctime>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace NoobWarrior {
struct ServerConsoleLine {
    uint64_t Seq {0};
    time_t Time {0};
    // Output, Info, Warning, Error, or Command for a line typed into the console.
    std::string Type;
    std::string Message;
};

struct ServerConsolePlayer {
    int64_t UserId {0};
    std::string Name;
};

struct ServerConsoleSession {
    uint64_t Id {0};
    int64_t PlaceId {0};
    uint16_t Port {0};
    NoobWarrior::Engine Engine {};
    time_t StartedAt {0};
    time_t LastContact {0};
    bool Ended {false};
    // The place is still being prepared, so there is no process yet.
    bool Preparing {false};
    std::vector<ServerConsolePlayer> Players;
    int MaxPlayers {0};
    uint64_t LastSeq {0};
};

class ServerConsole {
public:
    static constexpr size_t kMaxLines = 5000;
    static constexpr size_t kMaxPendingCommands = 100;

    // A server about to be launched headless. An earlier session for the same place is ended, unless
    // it is the one OpenPreparing made for this launch, which is reused.
    uint64_t Open(int64_t placeId, uint16_t port, const Engine &engine);
    // A headless server whose place is being prepared, so its window can say so before it launches.
    uint64_t OpenPreparing(int64_t placeId, uint16_t port, const Engine &engine);
    // Ends a session OpenPreparing made whose launch then failed.
    void EndPreparing(int64_t placeId);
    void End(uint64_t id);

    // From the server's bridge script. Returns the commands queued since its last report.
    std::vector<std::string> Report(int64_t placeId, std::vector<ServerConsoleLine> lines,
                                    std::optional<std::vector<ServerConsolePlayer>> players,
                                    std::optional<int> maxPlayers = std::nullopt);

    void AddLine(uint64_t id, std::string type, std::string message);
    bool QueueCommand(uint64_t id, const std::string &command);

    std::vector<ServerConsoleSession> GetSessions() const;
    std::optional<ServerConsoleSession> GetSession(uint64_t id) const;
    std::vector<ServerConsoleLine> GetLinesAfter(uint64_t id, uint64_t afterSeq) const;

private:
    struct Entry {
        ServerConsoleSession Session;
        std::deque<ServerConsoleLine> Lines;
        std::deque<std::string> Commands;
    };

    Entry *Find(uint64_t id);
    const Entry *Find(uint64_t id) const;
    void Append(Entry &entry, ServerConsoleLine line);

    mutable std::mutex mMutex;
    std::vector<Entry> mEntries;
    uint64_t mNextId {1};
};
}
