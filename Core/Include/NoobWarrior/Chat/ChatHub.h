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
// File: ChatHub.h
// Started by: Hattozo
// Started on: 12/12/2026
// Description: Live chat sockets. A page turns its request into a WebSocket filed under a key the
//              page chose (such as "user:42"), and anything can push a text frame to every socket
//              under a key. Browsers only listen on these; they send messages with ordinary requests.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct evhttp_request;

namespace NoobWarrior {
class Core;
class ChatHub {
public:
    enum class OpenResult {
        Opened,
        // Not a WebSocket request. libevent has already answered it with 400.
        NotWebSocket,
        WrongOrigin,
        TooMany
    };

    explicit ChatHub(Core *core);
    ~ChatHub();

    // On Opened and NotWebSocket the request has been answered and freed, so nothing may touch it.
    OpenResult Open(evhttp_request *req, const std::string &key);
    // Returns how many sockets the frame was queued on.
    size_t Push(const std::string &key, const std::string &text);
    size_t Count(const std::string &key) const;
    void Close(const std::string &key);

    // Lets another transport, such as the Roblox app's SignalR hub, see the same pushes.
    using Listener = std::function<void(const std::string &key, const std::string &text)>;
    void AddListener(Listener listener);

    static constexpr size_t kMaxPerKey = 8;
    static constexpr size_t kMaxSockets = 4096;
    static constexpr size_t kMaxQueuedOutput = 1024 * 1024;

    struct Socket;
    void Remove(Socket *socket);
private:
    Core *mCore;
    std::unordered_map<std::string, std::vector<std::unique_ptr<Socket>>> mSockets;
    size_t mTotal { 0 };
    std::vector<Listener> mListeners;
};
}
