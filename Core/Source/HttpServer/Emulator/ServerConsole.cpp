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
// File: ServerConsole.cpp
// Started by: Hattozo
// Started on: 12/8/2026
// Description: Output, players and pending commands of game servers started headless.
#include <NoobWarrior/HttpServer/Emulator/ServerConsole.h>

#include <algorithm>

using namespace NoobWarrior;

uint64_t ServerConsole::Open(int64_t placeId, uint16_t port, const Engine &engine) {
    std::lock_guard lock(mMutex);
    for (Entry &entry : mEntries) {
        if (entry.Session.PlaceId == placeId && entry.Session.Preparing && !entry.Session.Ended) {
            entry.Session.Preparing = false;
            entry.Session.Port = port;
            entry.Session.Engine = engine;
            entry.Session.StartedAt = std::time(nullptr);
            return entry.Session.Id;
        }
    }
    for (Entry &entry : mEntries)
        if (entry.Session.PlaceId == placeId)
            entry.Session.Ended = true;

    // Ended sessions are kept for their windows; only the newest few are worth holding on to.
    constexpr size_t kMaxSessions = 32;
    while (mEntries.size() >= kMaxSessions) {
        auto ended = std::find_if(mEntries.begin(), mEntries.end(),
            [](const Entry &entry) { return entry.Session.Ended; });
        if (ended == mEntries.end())
            break;
        mEntries.erase(ended);
    }

    Entry entry;
    entry.Session.Id = mNextId++;
    entry.Session.PlaceId = placeId;
    entry.Session.Port = port;
    entry.Session.Engine = engine;
    entry.Session.StartedAt = std::time(nullptr);
    mEntries.push_back(std::move(entry));
    return mEntries.back().Session.Id;
}

uint64_t ServerConsole::OpenPreparing(int64_t placeId, uint16_t port, const Engine &engine) {
    const uint64_t id = Open(placeId, port, engine);
    std::lock_guard lock(mMutex);
    if (Entry *entry = Find(id))
        entry->Session.Preparing = true;
    return id;
}

void ServerConsole::EndPreparing(int64_t placeId) {
    std::lock_guard lock(mMutex);
    for (Entry &entry : mEntries)
        if (entry.Session.PlaceId == placeId && entry.Session.Preparing)
            entry.Session.Ended = true;
}

void ServerConsole::End(uint64_t id) {
    std::lock_guard lock(mMutex);
    if (Entry *entry = Find(id))
        entry->Session.Ended = true;
}

std::vector<std::string> ServerConsole::Report(int64_t placeId, std::vector<ServerConsoleLine> lines,
                                               std::optional<std::vector<ServerConsolePlayer>> players,
                                               std::optional<int> maxPlayers) {
    std::lock_guard lock(mMutex);
    Entry *target = nullptr;
    for (Entry &entry : mEntries)
        if (entry.Session.PlaceId == placeId && !entry.Session.Ended)
            target = &entry;
    if (target == nullptr)
        return {};

    target->Session.LastContact = std::time(nullptr);
    for (ServerConsoleLine &line : lines)
        Append(*target, std::move(line));
    if (players.has_value())
        target->Session.Players = std::move(*players);
    if (maxPlayers.has_value())
        target->Session.MaxPlayers = *maxPlayers;

    std::vector<std::string> commands(target->Commands.begin(), target->Commands.end());
    target->Commands.clear();
    return commands;
}

void ServerConsole::AddLine(uint64_t id, std::string type, std::string message) {
    std::lock_guard lock(mMutex);
    if (Entry *entry = Find(id))
        Append(*entry, {0, std::time(nullptr), std::move(type), std::move(message)});
}

bool ServerConsole::QueueCommand(uint64_t id, const std::string &command) {
    std::lock_guard lock(mMutex);
    Entry *entry = Find(id);
    if (entry == nullptr || entry->Session.Ended || entry->Commands.size() >= kMaxPendingCommands)
        return false;
    entry->Commands.push_back(command);
    Append(*entry, {0, std::time(nullptr), "Command", command});
    return true;
}

std::vector<ServerConsoleSession> ServerConsole::GetSessions() const {
    std::lock_guard lock(mMutex);
    std::vector<ServerConsoleSession> sessions;
    sessions.reserve(mEntries.size());
    for (const Entry &entry : mEntries)
        sessions.push_back(entry.Session);
    return sessions;
}

std::optional<ServerConsoleSession> ServerConsole::GetSession(uint64_t id) const {
    std::lock_guard lock(mMutex);
    if (const Entry *entry = Find(id))
        return entry->Session;
    return std::nullopt;
}

std::vector<ServerConsoleLine> ServerConsole::GetLinesAfter(uint64_t id, uint64_t afterSeq) const {
    std::lock_guard lock(mMutex);
    std::vector<ServerConsoleLine> lines;
    const Entry *entry = Find(id);
    if (entry == nullptr)
        return lines;
    auto first = std::upper_bound(entry->Lines.begin(), entry->Lines.end(), afterSeq,
        [](uint64_t seq, const ServerConsoleLine &line) { return seq < line.Seq; });
    lines.assign(first, entry->Lines.end());
    return lines;
}

ServerConsole::Entry *ServerConsole::Find(uint64_t id) {
    for (Entry &entry : mEntries)
        if (entry.Session.Id == id)
            return &entry;
    return nullptr;
}

const ServerConsole::Entry *ServerConsole::Find(uint64_t id) const {
    for (const Entry &entry : mEntries)
        if (entry.Session.Id == id)
            return &entry;
    return nullptr;
}

void ServerConsole::Append(Entry &entry, ServerConsoleLine line) {
    line.Seq = ++entry.Session.LastSeq;
    if (line.Time == 0)
        line.Time = std::time(nullptr);
    entry.Lines.push_back(std::move(line));
    while (entry.Lines.size() > kMaxLines)
        entry.Lines.pop_front();
}
